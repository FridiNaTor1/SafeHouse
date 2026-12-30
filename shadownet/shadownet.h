#pragma once
// ShadowNet client library (server/shadownet/API.md): shared by the launcher and every game.
//
//   shadownet/http.h      the HTTPS transport per platform
//   shadownet/shadownet.h this file: build state (app key), platform/version, the session store, the API client
//   shadownet/tasks.h     a small background-task helper for game loops and the launcher's UI thread
//
// Sessions: the launcher signs in and keeps the session in <config>/shadownet/session.json (0600, the folder 0700;
// Android: the app's private storage, whose config dir this is). It exports the folder to the games it starts as
// SAFEHOUSE_SHADOWNET_DIR; a game started without it (standalone) has no session and tells the player to sign in
// through the SafeHouse launcher (Android computes the same folder from XDG_CONFIG_HOME, which every process of the
// app sets). The refresh token is single-use, so every process refreshes under an exclusive lock on
// <dir>/session.lock and re-reads the file first: whoever refreshes writes the new pair (and the access token, shared
// for its 15 minutes) back atomically, and the others use it.
//
// Never log tokens, the password or the app key.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "shadownet/http.h"
#if __has_include("shadownet/app_key.h")
#include "shadownet/app_key.h"
#endif
#ifndef SHADOWNET_ENABLED
#define SHADOWNET_ENABLED 0
#endif
#if __has_include("safehouse_version.h")
#include "safehouse_version.h"
#endif

#if defined(_WIN32)
#include <io.h>
#else
#include <fcntl.h>
#if !defined(__SWITCH__)
#include <sys/file.h>
#endif
#include <sys/stat.h>
#include <unistd.h>
#endif
#if defined(__ANDROID__)
#include <sys/system_properties.h>
#endif
#ifndef O_CLOEXEC   // (the Switch's newlib: no other program is started from here)
#define O_CLOEXEC 0
#endif

namespace shadownet {
using json = nlohmann::json;
namespace fs = std::filesystem;

inline constexpr const char* kDefaultBaseUrl = "https://master.thiefrush.fo/shadownet";
inline constexpr const char* kDirEnv = "SAFEHOUSE_SHADOWNET_DIR";
inline constexpr const char* kGames[] = {"sly1", "sly2", "sly3", "hackpack", "sly4"};

// ------------------------------------------------------------------------------------------------ build state
// true in official builds (the app key was in the environment at configure time; cmake/shadownet.cmake)
inline constexpr bool kOfficialBuild = SHADOWNET_ENABLED != 0;
inline std::string appKey() {
#if SHADOWNET_ENABLED
    std::string key(detail::kKeyLength, '\0');
    for (unsigned i = 0; i < detail::kKeyLength; ++i) key[i] = static_cast<char>(detail::kKeyA[i] ^ detail::kKeyB[i]);
    return key;
#else
    return {};
#endif
}
inline std::string env(const char* name) {
    const char* v = std::getenv(name);
    return v ? v : "";
}
// The server's address. SHADOWNET_URL may point a test at a local server (http://127.0.0.1:PORT) or another path on
// the official host; anything else is ignored, so a build never sends its key elsewhere.
inline std::string baseUrl() {
    std::string u = env("SHADOWNET_URL");
    while (!u.empty() && u.back() == '/') u.pop_back();
    if (u.rfind("http://127.0.0.1:", 0) == 0 || u.rfind("https://master.thiefrush.fo/", 0) == 0) return u;
    return kDefaultBaseUrl;
}
// Why ShadowNet cannot be used in this build / on this platform ("" when it can).
enum class Availability { Available, UnofficialBuild, NoTransport };
inline Availability availability() {
    if (!http::transportAvailable()) return Availability::NoTransport;
    if (!kOfficialBuild) return Availability::UnofficialBuild;
    return Availability::Available;
}

// ------------------------------------------------------------------------------------------------ this client
inline std::string version() {
#ifdef SAFEHOUSE_VERSION
    std::string v = SAFEHOUSE_VERSION;
    if (!v.empty()) return v;
#ifdef SAFEHOUSE_COMMIT
    std::string c = SAFEHOUSE_COMMIT;
    if (!c.empty()) return "dev-" + c;
#endif
#endif
    return "dev";
}
inline std::string readSmallFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::string s;
    std::getline(f, s);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}
// The API's platform names: linux | windows | macos | android | ios | switch | quest | steamframe | steamdeck | other
inline std::string platform() {
#if defined(_WIN32)
    return "windows";
#elif defined(__ANDROID__)
    char maker[PROP_VALUE_MAX] = {};
    __system_property_get("ro.product.manufacturer", maker);
    std::string m = maker;
    for (char& c : m) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return m == "oculus" || m == "meta" ? "quest" : "android";
#elif defined(__APPLE__)
#if TARGET_OS_IPHONE
    return "ios";
#else
    return "macos";
#endif
#elif defined(__SWITCH__) || defined(CANE_SWITCH)
    return "switch";
#else
    const std::string vendor = readSmallFile("/sys/class/dmi/id/board_vendor"), product = readSmallFile("/sys/class/dmi/id/product_name");
    if (vendor == "Valve" && (product == "Jupiter" || product == "Galileo")) return "steamdeck";
#if defined(__aarch64__)
    if (vendor == "Valve" || !env("STEAM_FRAME").empty()) return "steamframe";
#endif
    return "linux";
#endif
}
inline std::string clientHeader(const std::string& component) {
    return "SafeHouse/" + version() + " (" + platform() + "; " + component + ")";
}

// ------------------------------------------------------------------------------------------------ errors
struct Error {
    int status = 0;          // HTTP status; 0: no answer
    std::string code;        // the API's code, or "network", "unavailable", "signed_out", "bad_answer"
    std::string message;     // English (the server's message or the transport's reason)
    json data;               // the error object (extra fields: attempts_left, current, reason, banned_until, fields ...)
    explicit operator bool() const { return !code.empty(); }
};
template <class T>
struct Result {
    T value{};
    Error error;
    bool ok() const { return !error; }
};

// ------------------------------------------------------------------------------------------------ base64 / sha256
inline std::string base64(const std::string& in) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        const uint32_t v = (uint8_t(in[i]) << 16) | (uint8_t(in[i + 1]) << 8) | uint8_t(in[i + 2]);
        out += t[v >> 18], out += t[(v >> 12) & 63], out += t[(v >> 6) & 63], out += t[v & 63];
    }
    if (i + 1 == in.size()) {
        const uint32_t v = uint8_t(in[i]) << 16;
        out += t[v >> 18], out += t[(v >> 12) & 63], out += "==";
    } else if (i + 2 == in.size()) {
        const uint32_t v = (uint8_t(in[i]) << 16) | (uint8_t(in[i + 1]) << 8);
        out += t[v >> 18], out += t[(v >> 12) & 63], out += t[(v >> 6) & 63], out += '=';
    }
    return out;
}
// (a small SHA-256: the games do not all have platform/sha256.h's include path set up the same way)
inline std::string sha256Hex(const std::string& data) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
        0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
        0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    auto rotr = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
    std::string m = data;
    const uint64_t bits = uint64_t(data.size()) * 8;
    m += char(0x80);
    while (m.size() % 64 != 56) m += char(0);
    for (int i = 7; i >= 0; --i) m += char((bits >> (i * 8)) & 0xff);
    for (size_t off = 0; off < m.size(); off += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint8_t(m[off + i * 4]) << 24) | (uint8_t(m[off + i * 4 + 1]) << 16) | (uint8_t(m[off + i * 4 + 2]) << 8) | uint8_t(m[off + i * 4 + 3]);
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
    }
    static const char* hex = "0123456789abcdef";
    std::string out;
    for (uint32_t v : h)
        for (int i = 28; i >= 0; i -= 4) out += hex[(v >> i) & 15];
    return out;
}

// ------------------------------------------------------------------------------------------------ the session store
// The folder: SAFEHOUSE_SHADOWNET_DIR (set by the launcher for itself and the games it starts); on Android the app's
// config dir. Empty: no session can exist (a game started without the launcher).
inline fs::path sessionDir() {
    if (auto d = env(kDirEnv); !d.empty()) return fs::path(d);
#if defined(__ANDROID__)
    if (auto c = env("XDG_CONFIG_HOME"); !c.empty()) return fs::path(c) / "SafeHouse" / "shadownet";
#endif
    return {};
}

// An exclusive lock on <dir>/session.lock between the launcher and the games (and their threads).
class FileLock {
public:
    explicit FileLock(const fs::path& file) {
#if defined(_WIN32)
        m_h = CreateFileW(file.wstring().c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                          OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (m_h != INVALID_HANDLE_VALUE) {
            OVERLAPPED o{};
            if (!LockFileEx(m_h, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &o)) {
                CloseHandle(m_h);
                m_h = INVALID_HANDLE_VALUE;
            }
        }
#else
#if defined(__SWITCH__)
        // (no flock there; the console runs one program at a time, so the lock is between its threads)
        (void)file;
        mutex().lock();
#else
        m_fd = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (m_fd >= 0 && ::flock(m_fd, LOCK_EX) != 0) {
            ::close(m_fd);
            m_fd = -1;
        }
#endif
#endif
    }
    ~FileLock() {
#if defined(_WIN32)
        if (m_h != INVALID_HANDLE_VALUE) {
            OVERLAPPED o{};
            UnlockFileEx(m_h, 0, 1, 0, &o);
            CloseHandle(m_h);
        }
#elif defined(__SWITCH__)
        mutex().unlock();
#else
        if (m_fd >= 0) {
            ::flock(m_fd, LOCK_UN);
            ::close(m_fd);
        }
#endif
    }
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;

private:
#if defined(_WIN32)
    HANDLE m_h = INVALID_HANDLE_VALUE;
#elif defined(__SWITCH__)
    static std::mutex& mutex() {
        static std::mutex s_mutex;
        return s_mutex;
    }
#else
    int m_fd = -1;
#endif
};

struct Session {
    std::string refreshToken, accessToken;
    int64_t accessExpires = 0;   // UNIX seconds
    json account;                // the API's Account object
    bool valid() const { return !refreshToken.empty(); }
};

inline int64_t now() { return static_cast<int64_t>(std::time(nullptr)); }

class SessionStore {
public:
    explicit SessionStore(fs::path dir = sessionDir()) : m_dir(std::move(dir)) {}
    const fs::path& dir() const { return m_dir; }
    bool usable() const { return !m_dir.empty(); }
    fs::path file() const { return m_dir / "session.json"; }
    fs::path lockFile() const { return m_dir / "session.lock"; }
    bool ensureDir() const {
        if (m_dir.empty()) return false;
        std::error_code ec;
        fs::create_directories(m_dir, ec);
#if !defined(_WIN32)
        ::chmod(m_dir.c_str(), 0700);
#endif
        return fs::is_directory(m_dir, ec);
    }
    // Call with the lock held.
    Session read() const {
        Session s;
        if (m_dir.empty()) return s;
        std::ifstream f(file(), std::ios::binary);
        if (!f) return s;
        const json j = json::parse(f, nullptr, false);
        if (!j.is_object()) return s;
        s.refreshToken = j.value("refresh_token", "");
        s.accessToken = j.value("access_token", "");
        s.accessExpires = j.value("access_expires_at", int64_t(0));
        if (j.contains("account") && j["account"].is_object()) s.account = j["account"];
        return s;
    }
    // Atomically replaces the file (0600). Call with the lock held.
    bool write(const Session& s) const {
        if (!ensureDir()) return false;
        const json j = {{"refresh_token", s.refreshToken}, {"access_token", s.accessToken}, {"access_expires_at", s.accessExpires},
                        {"account", s.account.is_object() ? s.account : json::object()}};
        const std::string text = j.dump();
        const fs::path tmp = m_dir / ("session.json.tmp" + std::to_string(processId()));
#if defined(_WIN32)
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            f << text;
            if (!f.flush()) return false;
        }
        return MoveFileExW(tmp.wstring().c_str(), file().wstring().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
        const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd < 0) return false;
        ::fchmod(fd, 0600);
        size_t done = 0;
        while (done < text.size()) {
            const ssize_t n = ::write(fd, text.data() + done, text.size() - done);
            if (n <= 0) break;
            done += size_t(n);
        }
        const bool ok = done == text.size() && ::fsync(fd) == 0;
        ::close(fd);
        if (!ok || ::rename(tmp.c_str(), file().c_str()) != 0) {
            ::unlink(tmp.c_str());
            return false;
        }
        return true;
#endif
    }
    void erase() const {
        if (m_dir.empty()) return;
        std::error_code ec;
        fs::remove(file(), ec);
    }

private:
    static long processId() {
#if defined(_WIN32)
        return static_cast<long>(GetCurrentProcessId());
#else
        return static_cast<long>(::getpid());
#endif
    }
    fs::path m_dir;
};

// ------------------------------------------------------------------------------------------------ the API client
// Thread-safe; every call blocks (run it on a worker: tasks.h). `component`: "launcher", "sly2", ...
class Client {
public:
    explicit Client(std::string component, fs::path dir = sessionDir()) : m_component(std::move(component)), m_store(std::move(dir)) {}

    Availability availability() const { return shadownet::availability(); }
    bool hasSessionStore() const { return m_store.usable(); }
    const SessionStore& store() const { return m_store; }

    // The stored account (no request): signed in when it has a refresh token.
    bool signedIn() const {
        std::lock_guard g(m_mutex);
        if (!m_store.usable()) return false;
        FileLock lock(m_store.lockFile());
        return m_store.read().valid();
    }
    json account() const {
        std::lock_guard g(m_mutex);
        if (!m_store.usable()) return {};
        FileLock lock(m_store.lockFile());
        return m_store.read().account;
    }

    // ---- accounts
    Result<json> registerAccount(const std::string& thieftag, const std::string& email, const std::string& password, const std::string& country,
                                 const std::string& device = {}) {
        json body = {{"thieftag", thieftag}, {"email", email}, {"password", password}, {"country", country}};
        if (!device.empty()) body["device"] = device;
        return startSession(call("POST", "/v1/auth/register", body, false));
    }
    Result<json> login(const std::string& login, const std::string& password, const std::string& device = {}) {
        json body = {{"login", login}, {"password", password}};
        if (!device.empty()) body["device"] = device;
        return startSession(call("POST", "/v1/auth/login", body, false));
    }
    Result<json> verifyEmail(const std::string& code) { return keepAccount(call("POST", "/v1/auth/verify-email", {{"code", code}}, true)); }
    Result<json> resendVerification() { return call("POST", "/v1/auth/resend-verification", json::object(), true); }
    Result<json> forgotPassword(const std::string& email) { return call("POST", "/v1/auth/forgot-password", {{"email", email}}, false); }
    Result<json> resetPassword(const std::string& email, const std::string& code, const std::string& newPassword) {
        return call("POST", "/v1/auth/reset-password", {{"email", email}, {"code", code}, {"new_password", newPassword}}, false);
    }
    Result<json> refreshAccount() { return keepAccount(call("GET", "/v1/account", {}, true)); }
    Result<json> updateAccount(const json& changes) { return keepAccount(call("PATCH", "/v1/account", changes, true)); }
    Result<json> changePassword(const std::string& current, const std::string& next) {
        auto r = call("POST", "/v1/account/password", {{"current_password", current}, {"new_password", next}}, true);
        return r;
    }
    Result<json> deleteAccount(const std::string& password) {
        auto r = call("POST", "/v1/account/delete", {{"password", password}}, true);
        if (r.ok()) forget();
        return r;
    }
    // Ends this session on the server (best effort) and always deletes the stored tokens.
    Result<json> logout(bool everywhere = false) {
        Result<json> r;
        if (signedIn()) r = call("POST", everywhere ? "/v1/auth/logout-all" : "/v1/auth/logout", json::object(), true);
        forget();
        return r;
    }
    void forget() {
        std::lock_guard g(m_mutex);
        if (!m_store.usable()) return;
        FileLock lock(m_store.lockFile());
        m_store.erase();
    }

    // ---- reference data
    Result<json> countries() { return call("GET", "/v1/countries", {}, false); }
    Result<json> games() { return call("GET", "/v1/games", {}, false); }

    // ---- Cross-Saves
    Result<json> saves() { return call("GET", "/v1/saves", {}, true); }
    // {"save": SaveMeta}; error code "no_save" when the game has none
    Result<json> saveMeta(const std::string& game) { return call("GET", "/v1/saves/" + game, {}, true); }
    struct Download {
        std::string data;
        int revision = 0;
        std::string sha256;
    };
    // The raw save bytes, checked against the server's SHA-256 (error "checksum_mismatch" otherwise).
    Result<Download> downloadSave(const std::string& game) {
        Result<Download> out;
        http::Response resp;
        out.error = raw("GET", "/v1/saves/" + game + "/data", nullptr, true, resp);
        if (out.error) return out;
        out.value.data = std::move(resp.body);
        out.value.sha256 = resp.headers.count("x-shadownet-sha256") ? resp.headers["x-shadownet-sha256"] : "";
        out.value.revision = resp.headers.count("x-shadownet-revision") ? std::atoi(resp.headers["x-shadownet-revision"].c_str()) : 0;
        if (!out.value.sha256.empty() && sha256Hex(out.value.data) != out.value.sha256)
            out.error = {resp.status, "checksum_mismatch", "The downloaded save does not match its checksum", {}};
        return out;
    }
    // replaceRevision: the revision the player saw (0 = there was no cloud save); -1 overwrites unconditionally.
    Result<json> uploadSave(const std::string& game, const std::string& data, const std::string& summary, const json& progress,
                            int64_t clientSavedAt, int replaceRevision) {
        json body = {{"data_base64", base64(data)}, {"sha256", sha256Hex(data)}, {"summary", summary.substr(0, 200)},
                     {"progress", progress.is_object() ? progress : json::object()}, {"safehouse_version", version()}, {"platform", platform()},
                     {"client_saved_at", clientSavedAt}};
        if (replaceRevision >= 0) body["replace_revision"] = replaceRevision;
        return call("PUT", "/v1/saves/" + game, body, true);
    }
    Result<json> deleteSave(const std::string& game) { return call("DELETE", "/v1/saves/" + game, {}, true); }

    // ---- leaderboards
    Result<json> boards(const std::string& game) { return call("GET", "/v1/boards?game=" + game, {}, false); }
    Result<json> board(const std::string& id, int offset = 0, int limit = 50, const std::string& platformFilter = {},
                       const std::string& versionFilter = {}) {
        std::string q = "/v1/boards/" + id + "?offset=" + std::to_string(offset) + "&limit=" + std::to_string(limit);
        if (!platformFilter.empty()) q += "&platform=" + urlEncode(platformFilter);
        if (!versionFilter.empty()) q += "&version=" + urlEncode(versionFilter);
        return call("GET", q, {}, false);
    }
    Result<json> myBest(const std::string& id) { return call("GET", "/v1/boards/" + id + "/me", {}, true); }
    // debugMode / mods: reported truthfully (the server refuses them: cheat_flags); callers should not even offer it.
    Result<json> submit(const std::string& id, int64_t value, bool debugMode, const std::vector<std::string>& mods, const json& details = {},
                        const std::string& proofUrl = {}) {
        json body = {{"value", value}, {"safehouse_version", version()}, {"platform", platform()}, {"debug_mode", debugMode},
                     {"mods_active", !mods.empty()}, {"mods", mods}};
        if (details.is_object()) body["details"] = details;
        if (!proofUrl.empty()) body["proof_url"] = proofUrl;
        return call("POST", "/v1/boards/" + id + "/entries", body, true);
    }

    // ---- admin (admin role)
    Result<json> adminAccounts(const std::string& query, int offset = 0) {
        return call("GET", "/v1/admin/accounts?q=" + urlEncode(query) + "&offset=" + std::to_string(offset) + "&limit=50", {}, true);
    }
    Result<json> adminBan(int64_t id, const std::string& reason, int days) {
        json body = {{"reason", reason}};
        if (days > 0) body["days"] = days;
        return call("POST", "/v1/admin/accounts/" + std::to_string(id) + "/ban", body, true);
    }
    Result<json> adminUnban(int64_t id) { return call("POST", "/v1/admin/accounts/" + std::to_string(id) + "/unban", json::object(), true); }
    Result<json> adminSetEmail(int64_t id, const std::string& email, bool verified) {
        return call("PUT", "/v1/admin/accounts/" + std::to_string(id) + "/email", {{"email", email}, {"verified", verified}}, true);
    }
    Result<json> adminDeleteEntry(int64_t entry) { return call("DELETE", "/v1/admin/entries/" + std::to_string(entry), {}, true); }

    static std::string urlEncode(const std::string& s) {
        static const char* hex = "0123456789ABCDEF";
        std::string out;
        for (unsigned char c : s) {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += char(c);
            else out += '%', out += hex[c >> 4], out += hex[c & 15];
        }
        return out;
    }

    // One JSON request. auth: with the session's access token (refreshed once on 401 token_invalid).
    Result<json> call(const std::string& method, const std::string& path, const json& body, bool auth) {
        Result<json> out;
        http::Response resp;
        std::string text;
        const bool hasBody = !body.is_null();
        if (hasBody) text = body.dump();
        out.error = raw(method, path, hasBody ? &text : nullptr, auth, resp);
        if (out.error) return out;
        if (resp.body.empty()) {
            out.value = json::object();
            return out;
        }
        out.value = json::parse(resp.body, nullptr, false);
        if (out.value.is_discarded()) out.error = {resp.status, "bad_answer", "The server sent something unexpected", {}};
        return out;
    }

private:
    Error raw(const std::string& method, const std::string& path, const std::string* body, bool auth, http::Response& resp) {
        switch (shadownet::availability()) {
        case Availability::UnofficialBuild: return {0, "unavailable", "ShadowNet is only available in official SafeHouse builds", {}};
        case Availability::NoTransport: return {0, "unavailable", "ShadowNet is not available on this platform yet", {}};
        default: break;
        }
        std::string token;
        if (auth) {
            Error e;
            token = accessToken(false, {}, e);
            if (e) return e;
        }
        for (int attempt = 0; attempt < 2; ++attempt) {
            http::Request q;
            q.method = method;
            q.url = baseUrl() + path;
            q.headers = {"X-ShadowNet-App-Key: " + appKey(), "X-ShadowNet-Client: " + clientHeader(m_component), "Accept: application/json"};
            if (body) {
                q.body = *body;
                q.hasBody = true;
                q.headers.push_back("Content-Type: application/json");
            }
            if (auth) q.headers.push_back("Authorization: Bearer " + token);
            resp = http::send(q);
            if (resp.status == 0) return {0, "network", "Cannot reach ShadowNet: " + resp.error, {}};
            if (resp.status >= 200 && resp.status < 300) return {};
            Error e = parseError(resp);
            if (auth && attempt == 0 && resp.status == 401 && (e.code == "token_invalid" || e.code == "unauthorized")) {
                Error re;
                token = accessToken(true, token, re);
                if (re) return re;
                continue;
            }
            return e;
        }
        return {401, "signed_out", "Signed out", {}};
    }
    static Error parseError(const http::Response& resp) {
        Error e;
        e.status = resp.status;
        const json j = json::parse(resp.body, nullptr, false);
        if (j.is_object() && j.contains("error") && j["error"].is_object()) {
            e.data = j["error"];
            e.code = e.data.value("code", "");
            e.message = e.data.value("message", "");
        }
        if (e.code.empty()) e.code = resp.status == 429 ? "rate_limited" : "http_" + std::to_string(resp.status);
        if (e.message.empty()) e.message = "ShadowNet answered " + std::to_string(resp.status);
        if (resp.status == 429 && resp.headers.count("retry-after")) e.data["retry_after"] = resp.headers.at("retry-after");
        return e;
    }
    // The access token: the stored one while it is fresh (and not the one the server just refused), else a refresh
    // under the lock. A refused refresh (refresh_invalid / refresh_reused / banned) signs out.
    std::string accessToken(bool force, const std::string& refused, Error& e) {
        std::lock_guard g(m_mutex);
        if (!m_store.usable()) {
            e = {0, "signed_out", "Sign in through the SafeHouse launcher", {}};
            return {};
        }
        m_store.ensureDir();
        FileLock lock(m_store.lockFile());
        Session s = m_store.read();
        if (!s.valid()) {
            e = {0, "signed_out", "Not signed in", {}};
            return {};
        }
        if (!s.accessToken.empty() && s.accessExpires > now() + 30 && !(force && s.accessToken == refused)) return s.accessToken;
        http::Request q;
        q.method = "POST";
        q.url = baseUrl() + "/v1/auth/refresh";
        q.headers = {"X-ShadowNet-App-Key: " + appKey(), "X-ShadowNet-Client: " + clientHeader(m_component), "Accept: application/json",
                     "Content-Type: application/json"};
        q.body = json({{"refresh_token", s.refreshToken}}).dump();
        q.hasBody = true;
        const http::Response resp = http::send(q);
        if (resp.status == 0) {
            e = {0, "network", "Cannot reach ShadowNet: " + resp.error, {}};
            return {};
        }
        if (resp.status >= 200 && resp.status < 300) {
            const json j = json::parse(resp.body, nullptr, false);
            if (!adopt(j, s)) {
                e = {resp.status, "bad_answer", "The server sent something unexpected", {}};
                return {};
            }
            m_store.write(s);
            return s.accessToken;
        }
        e = parseError(resp);
        if (resp.status == 401 || resp.status == 403) {
            m_store.erase();
            if (e.code != "banned") e.code = "signed_out", e.message = "Your ShadowNet session ended. Sign in again";
        }
        return {};
    }
    static bool adopt(const json& j, Session& s) {
        if (!j.is_object() || !j.contains("access_token") || !j.contains("refresh_token")) return false;
        s.accessToken = j.value("access_token", "");
        s.refreshToken = j.value("refresh_token", "");
        s.accessExpires = now() + j.value("expires_in", int64_t(900));
        if (j.contains("account") && j["account"].is_object()) s.account = j["account"];
        return !s.accessToken.empty() && !s.refreshToken.empty();
    }
    Result<json> startSession(Result<json> r) {
        if (!r.ok()) return r;
        std::lock_guard g(m_mutex);
        if (!m_store.usable()) return r;
        Session s;
        if (!adopt(r.value, s)) {
            r.error = {0, "bad_answer", "The server sent something unexpected", {}};
            return r;
        }
        m_store.ensureDir();
        FileLock lock(m_store.lockFile());
        if (!m_store.write(s)) r.error = {0, "storage", "Cannot store the ShadowNet session", {}};
        // (the tokens are not handed back to the caller)
        json account = r.value.value("account", json::object());
        r.value = {{"account", account}};
        return r;
    }
    Result<json> keepAccount(Result<json> r) {
        if (!r.ok() || !r.value.contains("account")) return r;
        std::lock_guard g(m_mutex);
        if (!m_store.usable()) return r;
        FileLock lock(m_store.lockFile());
        Session s = m_store.read();
        if (s.valid()) {
            s.account = r.value["account"];
            m_store.write(s);
        }
        return r;
    }

    std::string m_component;
    SessionStore m_store;
    mutable std::mutex m_mutex;
};

// ------------------------------------------------------------------------------------------------ helpers for screens
// "2026-12-01 14:05" in local time
inline std::string formatTime(int64_t unix) {
    if (unix <= 0) return {};
    const std::time_t t = static_cast<std::time_t>(unix);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", &tm);
    return buf;
}
// "1:02:03.456" / "2:03.456" for speedrun milliseconds
inline std::string formatTimeMs(int64_t ms) {
    if (ms < 0) ms = 0;
    const int64_t h = ms / 3600000, m = ms / 60000 % 60, s = ms / 1000 % 60, f = ms % 1000;
    char buf[48];
    if (h) std::snprintf(buf, sizeof buf, "%lld:%02lld:%02lld.%03lld", (long long)h, (long long)m, (long long)s, (long long)f);
    else std::snprintf(buf, sizeof buf, "%lld:%02lld.%03lld", (long long)m, (long long)s, (long long)f);
    return buf;
}

} // namespace shadownet
