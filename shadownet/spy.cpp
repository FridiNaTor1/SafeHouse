// ShadowNet's connection to its server (spy.h).
#include "shadownet/spy.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <future>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#if defined(__SWITCH__)
#include <mutex>
#include <switch.h>
#include "platform/switch/network.h"
#elif defined(__linux__) && !defined(__ANDROID__)
#include <sys/random.h>
#endif
#endif

#include "monocypher.h"

namespace shadownet::spy {
namespace {
using Clock = std::chrono::steady_clock;
using Key = std::array<uint8_t, 32>;
constexpr std::string_view kMagic = "WSA1", kInfo = "WarriorSpy account v1";
constexpr size_t kTag = 16;
constexpr int kConnectMs = 10000, kWaitMs = 30000;   // (the longest silence of the server)
constexpr int kLookMs = 100;                         // (how often a wait looks whether requests are refused by now)
std::atomic<bool> g_refused{false};

// The server of WarriorSpy's games and its account key, as `warriorspy public-key` prints it
constexpr const char* kHost = "warriorspy.fridinator.fo";
constexpr uint16_t kPort = 29901;
constexpr const char* kPin = "91637235837841213b65b94e76d411032441761c6834c24c208fd2a3dfba8a0e";

const uint8_t* bytes(std::string_view s) { return reinterpret_cast<const uint8_t*>(s.data()); }
uint8_t* bytes(std::string& s) { return reinterpret_cast<uint8_t*>(s.data()); }
std::string_view view(const Key& k) { return {reinterpret_cast<const char*>(k.data()), k.size()}; }

void require(bool ok, const char* why) {
    if (!ok) throw Failure(why);
}

// ------------------------------------------------------------------------------------------------ the operating system
#if defined(_WIN32)
using Socket = SOCKET;
constexpr Socket kNone = INVALID_SOCKET;
void closeSocket(Socket s) { closesocket(s); }
int pollSocket(Socket s, short events, int ms) {
    WSAPOLLFD f{s, events, 0};
    return WSAPoll(&f, 1, ms);
}
bool interrupted() { return false; }
#else
using Socket = int;
constexpr Socket kNone = -1;
void closeSocket(Socket s) { ::close(s); }
int pollSocket(Socket s, short events, int ms) {
    pollfd f{s, events, 0};
    return ::poll(&f, 1, ms);
}
bool interrupted() { return errno == EINTR; }
#endif

// What the sockets need to work: held by a connection, and by a search for the server's address
#if defined(__SWITCH__)
using Network = CaneSwitch::Network;
#else
struct Network {
    bool Connected() const {
#if defined(_WIN32)
        static const int started = [] {
            WSADATA data;
            return WSAStartup(MAKEWORD(2, 2), &data);
        }();
        return started == 0;
#else
        return true;
#endif
    }
};
#endif

void randomBytes(uint8_t* out, size_t size) {
#if defined(_WIN32)
    require(BCryptGenRandom(nullptr, out, ULONG(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0, "No random numbers");
#elif defined(__SWITCH__)
    randomGet(out, size);
#elif defined(__linux__) && !defined(__ANDROID__)
    require(::getrandom(out, size, 0) == ssize_t(size), "No random numbers");
#else
    ::arc4random_buf(out, size);
#endif
}

struct Address {
    sockaddr_storage at{};
    socklen_t size = 0;
};
#if defined(__SWITCH__)
// The searches under way, by the handle that ends one (refuse)
std::mutex g_searchLock;
std::vector<u32> g_searches;
#endif
// The resolver cannot be interrupted: its thread is left behind when it takes too long. (IPv6 is for networks that have
// nothing else and translate to the server's IPv4 address, as many phones' do.)
std::vector<Address> resolve(const std::string& host, uint16_t port) {
    std::promise<std::vector<Address>> promise;
    auto found = promise.get_future();
    std::thread([host, port, promise = std::move(promise)]() mutable {
        [[maybe_unused]] const Network network{};
        addrinfo hints{}, *list = nullptr;
#if defined(__SWITCH__)
        hints.ai_family = AF_INET;
        const u32 handle = resolverGetCancelHandle();
        {
            std::lock_guard lock(g_searchLock);
            if (g_refused) return;
            g_searches.push_back(handle);
        }
#else
        hints.ai_family = AF_UNSPEC;
#endif
        hints.ai_socktype = SOCK_STREAM;
        std::vector<Address> all;
        if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &list) == 0) {
            for (const addrinfo* a = list; a && all.size() < 4; a = a->ai_next) {
                Address one;
                if (size_t(a->ai_addrlen) > sizeof one.at) continue;
                std::memcpy(&one.at, a->ai_addr, size_t(a->ai_addrlen));
                one.size = socklen_t(a->ai_addrlen);
                all.push_back(one);
            }
            freeaddrinfo(list);
        }
#if defined(__SWITCH__)
        {
            std::lock_guard lock(g_searchLock);
            std::erase(g_searches, handle);
        }
#endif
        promise.set_value(std::move(all));
    }).detach();
    for (int waited = 0; found.wait_for(std::chrono::milliseconds(kLookMs)) != std::future_status::ready; waited += kLookMs)
        require(waited < kConnectMs && !g_refused, "The server's address was not found in time");
    auto all = found.get();
    require(!all.empty(), "The server's address was not found");
    return all;
}

class Tcp {
public:
    Tcp(const std::string& host, uint16_t port) {
        require(!g_refused && m_network.Connected(), "No network");
        const auto until = Clock::now() + std::chrono::milliseconds(kConnectMs);
        for (const Address& to : resolve(host, port)) {
            m_socket = ::socket(to.at.ss_family, SOCK_STREAM, 0);
            if (m_socket == kNone) continue;
            if (connect(to, until)) return;
            closeSocket(m_socket);
        }
        throw Failure("The server cannot be reached");
    }
    ~Tcp() { closeSocket(m_socket); }
    Tcp(const Tcp&) = delete;
    Tcp& operator=(const Tcp&) = delete;

    void write(std::string_view data) {
        while (!data.empty()) {
            require(wait(POLLOUT, kWaitMs), "The server does not read");
#if defined(MSG_NOSIGNAL)
            constexpr int flags = MSG_NOSIGNAL;
#else
            constexpr int flags = 0;
#endif
            const auto n = ::send(m_socket, data.data(), int(data.size()), flags);
            if (n < 0 && interrupted()) continue;
            require(n > 0, "The connection was lost");
            data.remove_prefix(size_t(n));
        }
    }
    std::string read(size_t count) {
        std::string out(count, '\0');
        for (size_t have = 0; have < count;) {
            require(wait(POLLIN, kWaitMs), "The server does not answer");
            const auto n = ::recv(m_socket, out.data() + have, int(count - have), 0);
            if (n < 0 && interrupted()) continue;
            require(n > 0, "The connection was closed");
            have += size_t(n);
        }
        return out;
    }

private:
    bool connect(const Address& to, Clock::time_point until) {
#if defined(_WIN32)
        u_long on = 1;
        if (ioctlsocket(m_socket, FIONBIO, &on) != 0) return false;
#else
        if (::fcntl(m_socket, F_SETFL, ::fcntl(m_socket, F_GETFL) | O_NONBLOCK) == -1) return false;
#endif
        int yes = 1;
        ::setsockopt(m_socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&yes), sizeof yes);
#if defined(SO_NOSIGPIPE)
        ::setsockopt(m_socket, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof yes);
#endif
        if (::connect(m_socket, reinterpret_cast<const sockaddr*>(&to.at), to.size) == 0) return true;
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - Clock::now()).count();
        int error = 0;
        socklen_t size = sizeof error;
        return wait(POLLOUT, int(std::max<long long>(left, 0))) &&
               ::getsockopt(m_socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) == 0 && !error;
    }
    bool wait(short events, int ms) const {
        const auto until = Clock::now() + std::chrono::milliseconds(ms);
        for (;;) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - Clock::now()).count();
            if (g_refused) return false;
            const int n = pollSocket(m_socket, events, int(std::clamp<long long>(left, 0, kLookMs)));
            if (n > 0) return true;
            if (n == 0 ? left <= kLookMs : !interrupted()) return false;
        }
    }
    const Network m_network{};
    Socket m_socket = kNone;
};

// ------------------------------------------------------------------------------------------------ SHA-256, HKDF, records
std::string hmac(std::string_view key, std::string_view data) {   // (keys of up to 64 bytes)
    std::string inner(64, '\x36'), outer(64, '\x5c');
    for (size_t i = 0; i < key.size(); ++i) inner[i] = char(inner[i] ^ key[i]), outer[i] = char(outer[i] ^ key[i]);
    return sha256(outer + sha256(inner + std::string(data)));
}
// The two keys: the client's first, then the server's
std::string deriveKeys(std::string_view secret, std::string_view salt) {
    const std::string prk = hmac(salt, secret), info(kInfo);
    const std::string first = hmac(prk, info + '\x01');
    return first + hmac(prk, first + info + '\x02');
}

std::array<uint8_t, 12> nonceOf(uint64_t counter) {
    std::array<uint8_t, 12> n{};
    for (int i = 0; i < 8; ++i) n[size_t(4 + i)] = uint8_t(counter >> (8 * (7 - i)));
    return n;
}
std::string seal(const Key& key, uint64_t counter, std::string_view plain) {
    std::string out(plain.size() + kTag, '\0');
    crypto_aead_ctx ctx;
    crypto_aead_init_ietf(&ctx, key.data(), nonceOf(counter).data());
    crypto_aead_write(&ctx, bytes(out), bytes(out) + plain.size(), nullptr, 0, bytes(plain), plain.size());
    crypto_wipe(&ctx, sizeof ctx);
    return out;
}
bool open(const Key& key, uint64_t counter, std::string_view aad, std::string_view sealed, std::string& plain) {
    if (sealed.size() < kTag) return false;
    const size_t size = sealed.size() - kTag;
    plain.assign(size, '\0');
    crypto_aead_ctx ctx;
    crypto_aead_init_ietf(&ctx, key.data(), nonceOf(counter).data());
    const bool ok = crypto_aead_read(&ctx, bytes(plain), bytes(sealed) + size, bytes(aad), aad.size(), bytes(sealed), size) == 0;
    crypto_wipe(&ctx, sizeof ctx);
    return ok;
}
} // namespace

std::string sha256(std::string_view data) {
    static constexpr uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
        0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
        0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const auto rotr = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
    std::string m(data);
    const uint64_t bits = uint64_t(data.size()) * 8;
    m += char(0x80);
    m.append((120 - m.size() % 64) % 64, '\0');
    for (int i = 7; i >= 0; --i) m += char(uint8_t(bits >> (i * 8)));
    for (size_t off = 0; off < m.size(); off += 64) {
        const uint8_t* p = bytes(std::string_view(m)) + off;
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) w[i] = uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
        for (int i = 16; i < 64; ++i)
            w[i] = w[i - 16] + (rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] +
                   (rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10));
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], x = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t t1 = x + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            x = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += x;
    }
    std::string out;
    for (uint32_t v : h)
        for (int i = 24; i >= 0; i -= 8) out += char(uint8_t(v >> i));
    return out;
}
std::string hex(std::string_view data) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(data.size() * 2);
    for (unsigned char c : data) out += digits[c >> 4], out += digits[c & 15];
    return out;
}
std::string unhex(std::string_view text) {
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    std::string out;
    if (text.size() % 2) return out;
    for (size_t i = 0; i < text.size(); i += 2) {
        const int a = digit(text[i]), b = digit(text[i + 1]);
        if (a < 0 || b < 0) return {};
        out += char(a << 4 | b);
    }
    return out;
}

void refuse(bool on) {
    g_refused = on;
#if defined(__SWITCH__)
    if (!on) return;
    std::lock_guard lock(g_searchLock);
    for (const u32 handle : g_searches) resolverCancel(handle);
#endif
}

Server server() {
    if (const char* v = std::getenv("SHADOWNET_SERVER")) {
        const std::string s = v, local = "127.0.0.1:";
        const size_t colon = s.find(':', local.size());
        if (s.rfind(local, 0) == 0 && colon != std::string::npos && s.size() == colon + 65)
            return {"127.0.0.1", uint16_t(std::atoi(s.c_str() + local.size())), s.substr(colon + 1)};
    }
    return {kHost, kPort, kPin};
}

struct Connection::Channel {
    Tcp socket;
    Key outbound{}, inbound{};
    uint64_t sent = 0, received = 1;   // (the server's first record was its proof)

    explicit Channel(const Server& s) : socket(s.host, s.port) {
        Key secret, own;
        randomBytes(secret.data(), secret.size());
        crypto_x25519_public_key(own.data(), secret.data());
        std::string hello(kMagic);
        hello += view(own);
        socket.write(hello);
        const std::string answer = socket.read(64 + kTag);
        const std::string_view shown = std::string_view(answer).substr(0, 32);
        require(hex(shown) == s.pin, "This is not ShadowNet's server");
        const std::string transcript = sha256(hello + answer.substr(0, 64));
        std::string shared(64, '\0');
        crypto_x25519(bytes(shared), secret.data(), bytes(answer) + 32);
        crypto_x25519(bytes(shared) + 32, secret.data(), bytes(answer));
        std::string keys = deriveKeys(shared, transcript);
        std::memcpy(outbound.data(), keys.data(), 32);
        std::memcpy(inbound.data(), keys.data() + 32, 32);
        crypto_wipe(secret.data(), secret.size());
        crypto_wipe(shared.data(), shared.size());
        crypto_wipe(keys.data(), keys.size());
        // It proves that it holds the key it shows, before any password is sent.
        std::string nothing;
        require(open(inbound, 0, transcript, std::string_view(answer).substr(64), nothing), "ShadowNet's server could not prove its key");
    }
    ~Channel() {
        crypto_wipe(outbound.data(), outbound.size());
        crypto_wipe(inbound.data(), inbound.size());
    }
    void send(std::string_view plain) {
        const std::string sealed = seal(outbound, sent++, plain);
        socket.write(std::string{char(uint8_t(sealed.size() >> 8)), char(uint8_t(sealed.size()))} + sealed);
    }
    std::string receive() {
        const std::string head = socket.read(2);
        const size_t size = size_t(uint8_t(head[0])) << 8 | uint8_t(head[1]);
        std::string plain;
        require(open(inbound, received++, {}, socket.read(size), plain), "The answer was damaged");
        return plain;
    }
};

Connection::Connection() : m(std::make_unique<Channel>(server())) {}
Connection::~Connection() = default;

Reply Connection::request(Op op, const std::string& title, const std::vector<std::string>& fields) {
    std::string plain(1, char(op));
    const auto add = [&](const std::string& f) {
        require(f.size() < 256, "A field is too long");
        plain += char(uint8_t(f.size()));
        plain += f;
    };
    add(title);
    for (const auto& f : fields) add(f);
    require(plain.size() <= 496, "The request is too long");
    m->send(plain);
    crypto_wipe(plain.data(), plain.size());
    return reply();
}
Reply Connection::reply() {
    const std::string plain = m->receive();
    require(!plain.empty(), "The answer was damaged");
    Reply r;
    r.status = uint8_t(plain[0]);
    for (size_t at = 1; at < plain.size();) {
        const size_t n = uint8_t(plain[at]);
        require(at + 1 + n <= plain.size(), "The answer was damaged");
        r.fields.push_back(plain.substr(at + 1, n));
        at += 1 + n;
    }
    return r;
}
void Connection::send(std::string_view data) { m->send(data); }
std::string Connection::receive() { return m->receive(); }

} // namespace shadownet::spy
