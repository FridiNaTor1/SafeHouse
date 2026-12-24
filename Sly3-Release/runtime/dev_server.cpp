#ifndef _WIN32
#include "dev_server.h"

#include <cstdio>

// The editor and its inspector are Windows programs. Elsewhere there is nothing to connect, so nothing listens.
namespace slyforge::dev {
struct Server::Impl {};
Server::Server() = default;
Server::~Server() = default;
bool Server::start(bool, ReloadQueue::Loader, std::string, bool)
{
    std::fprintf(stderr, "sly-runtime: --dev-inspect is only available on Windows\n");
    return false;
}
void Server::pumpReload(const Snapshot&, const ReloadQueue::Apply&, const std::string&) {}
void Server::pump(const Snapshot&, const std::function<bool(float)>&) {}
void Server::publish(Snapshot) {}
} // namespace slyforge::dev
#else
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <sddl.h>
#include <bcrypt.h>
#include <shlobj.h>

#include "dev_server.h"
#include "shader_api.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <mutex>
#include <thread>

namespace slyforge::dev {
namespace {
struct Handle {
    HANDLE value{};
    Handle() = default;
    explicit Handle(HANDLE h): value(h) {}
    Handle(const Handle&) = delete;
    ~Handle() { if (*this) CloseHandle(value); }
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
};
struct Local {
    void* ptr{};
    ~Local() { LocalFree(ptr); }
};

std::wstring user(HANDLE process)
{
    Handle token;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token.value)) return {};
    alignas(TOKEN_USER) BYTE bytes[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    DWORD size{};
    if (!GetTokenInformation(token.value, TokenUser, bytes, sizeof(bytes), &size)) return {};
    LPWSTR text{};
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(bytes)->User.Sid, &text)) return {};
    Local local{text};
    return text;
}

std::string randomHex()
{
    std::array<unsigned char, 32> data;
    if (BCryptGenRandom(nullptr, data.data(), data.size(), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return {};
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (auto byte : data) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}

bool sameUser(HANDLE pipe, const std::wstring& sid)
{
    ULONG pid{};
    if (!GetNamedPipeClientProcessId(pipe, &pid)) return false;
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    return process && user(process.value) == sid;
}

std::optional<uint64_t> threadCpuTime() {
    FILETIME created{}, exited{}, kernel{}, userTime{};
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &userTime)) return {};
    const auto ticks = [](FILETIME t) { return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return (ticks(kernel) + ticks(userTime)) * 100;
}
}

struct Server::Impl {
    explicit Impl(History& events) : history(events) {}
    History& history;
    uint64_t stream{};
    Handle stop{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Handle done{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Handle pipe, discovery;
    std::wstring sid;
    std::string secret;
    std::mutex guard;
    Snapshot latest{};
    std::atomic<bool> published{false};
    std::unique_ptr<CameraQueue> edits;
    std::unique_ptr<ReloadQueue> reloads;
    std::unique_ptr<DebugControl> debugger;
    std::unique_ptr<ShaderQueue> shaders;
    FrameHistory frames;
    std::thread worker;

    ~Impl() {
        if (debugger && activeDebug == debugger.get()) activeDebug = nullptr;
        if (worker.joinable()) {
            SetEvent(stop.value);
            worker.join();
        }
    }

    bool open(bool edit, ReloadQueue::Loader reload, std::string debugProject, bool shader) {
        if (!stop || !done) return false;
        auto probe = [this] {
            DWORD available{};
            return WaitForSingleObject(stop.value, 0) == WAIT_TIMEOUT &&
                   PeekNamedPipe(pipe.value, nullptr, 0, nullptr, &available, nullptr);
        };
        if (int(edit) + int(bool(reload)) + int(!debugProject.empty()) + int(shader) > 1) return false;
        if (!debugProject.empty()) {
            if (activeDebug) return false;
            debugger = std::make_unique<DebugControl>(std::move(debugProject), probe);
        }
        if (shader) shaders = std::make_unique<ShaderQueue>(probe);
        if (edit) edits = std::make_unique<CameraQueue>(probe);
        if (reload) reloads = std::make_unique<ReloadQueue>(std::move(reload), probe);
        sid = user(GetCurrentProcess());
        if (sid.empty()) return false;
        const auto acl = L"O:" + sid + L"D:P(A;;GA;;;" + sid + L")";
        Local descriptor;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
                acl.c_str(), SDDL_REVISION_1, &descriptor.ptr, nullptr)) return false;
        SECURITY_ATTRIBUTES sa{sizeof(sa), descriptor.ptr, FALSE};
        auto suffix = randomHex();
        secret = randomHex();
        if (suffix.empty() || secret.empty()) return false;
        // A server generation distinct from the authentication secret and
        // per-connection handles. Reconnecting clients must check it first.
        if (std::from_chars(suffix.data()+32, suffix.data()+48, stream, 16).ec != std::errc{} || !stream)
            return false;
        const auto pid = std::to_string(GetCurrentProcessId());
        const auto name = "SlyForge-" + pid + "-" + suffix.substr(0, 32);
        pipe.value = CreateNamedPipeA(("\\\\.\\pipe\\" + name).c_str(),
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 4096, 4096, 0, &sa);
        if (!pipe) return false;

        PWSTR base{};
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base))) return false;
        std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> known(base, CoTaskMemFree);
        auto path = std::filesystem::path(base);
        for (auto sub : {L"SlyForge", L"Sessions"}) {
            path /= sub;
            if (!CreateDirectoryW(path.c_str(), &sa) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
            const DWORD flags = GetFileAttributesW(path.c_str());
            if ((flags & FILE_ATTRIBUTE_REPARSE_POINT) || !(flags & FILE_ATTRIBUTE_DIRECTORY)) return false;
        }
        path /= pid + ".json";
        discovery.value = CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE,
            &sa, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (!discovery) return false;
        auto record = "{\"pid\":" + pid + ",\"pipe\":\"" + name + "\",\"token\":\"" + secret + "\"}";
        DWORD wrote{};
        if (!WriteFile(discovery.value, record.data(), DWORD(record.size()), &wrote, nullptr)
                || wrote != record.size()) return false;
        worker = std::thread([this] { serve(); });
        if (debugger) activeDebug = debugger.get();
        return true;
    }

    // One overlapped operation at a time. Drain cancellation before releasing
    // either the stack OVERLAPPED or its buffer.
    bool wait(OVERLAPPED& op, DWORD& count, DWORD timeout) {
        HANDLE events[]{stop.value, done.value};
        if (WaitForMultipleObjects(2, events, FALSE, timeout) == WAIT_OBJECT_0 + 1)
            return GetOverlappedResult(pipe.value, &op, &count, FALSE);
        CancelIoEx(pipe.value, &op);
        GetOverlappedResult(pipe.value, &op, &count, TRUE);
        return false;
    }

    bool transfer(bool write, char* buffer, DWORD bytes, ULONGLONG deadline) {
        while (bytes) {
            const auto now = GetTickCount64();
            if (now >= deadline || WaitForSingleObject(stop.value, 0) != WAIT_TIMEOUT) return false;
            OVERLAPPED op{};
            op.hEvent = done.value;
            ResetEvent(done.value);
            DWORD count{};
            bool ok = write ? WriteFile(pipe.value, buffer, bytes, &count, &op)
                            : ReadFile(pipe.value, buffer, bytes, &count, &op);
            if (!ok && (GetLastError() != ERROR_IO_PENDING || !wait(op, count, DWORD(deadline-now))))
                return false;
            if (!count || count > bytes) return false;
            buffer += count;
            bytes -= count;
        }
        return true;
    }

    void session() {
        if (!sameUser(pipe.value, sid)) return;
        const auto nonce = randomHex();
        if (nonce.empty()) return;
        uint64_t seed{};
        if (std::from_chars(nonce.data(), nonce.data()+16, seed, 16).ec != std::errc{} || !seed) return;
        Session client(seed, edits.get(), reloads.get(), &history, stream, debugger.get(), &frames, shaders.get());
        const auto end = GetTickCount64() + 15000;
        for (unsigned i=0; i<MaxSessionRequests; ++i) {
            const auto until = std::min(end, GetTickCount64() + 3000);
            DWORD size{}; // Windows x64 little-endian uint32
            if (!transfer(false, reinterpret_cast<char*>(&size), 4, until) || !size || size > MaxFrame) return;
            std::string text(size, '\0');
            if (!transfer(false, text.data(), size, until)) return;
            Snapshot copy;
            { std::lock_guard lock(guard); if (published.load()) copy = latest; }
            const auto now = GetTickCount64();
            if (now >= until) return;
            const auto budget = std::min<ULONGLONG>(1000, until - now - 1);
            auto reply = respond(text, secret, client, copy, std::chrono::milliseconds(budget));
            if (reply.empty() || reply.size() > MaxFrame) return;
            size = DWORD(reply.size());
            if (!transfer(true, reinterpret_cast<char*>(&size), 4, until) ||
                !transfer(true, reply.data(), size, until)) return;
        }
        // DisconnectNamedPipe drops unread bytes. Give a sequential reader time
        // to consume the last response without ever blocking on FlushFileBuffers.
        char next{};
        transfer(false, &next, 1, std::min(end, GetTickCount64() + 3000));
    }

    void serve() {
        while (WaitForSingleObject(stop.value, 0) == WAIT_TIMEOUT) {
            OVERLAPPED op{};
            op.hEvent = done.value;
            ResetEvent(done.value);
            DWORD count{};
            bool connected = ConnectNamedPipe(pipe.value, &op);
            if (!connected) {
                auto error = GetLastError();
                connected = error == ERROR_PIPE_CONNECTED ||
                    (error == ERROR_IO_PENDING && wait(op, count, INFINITE));
            }
            if (connected) {
                try { session(); } catch (...) { /* Drop this connection only. */ }
            }
            DisconnectNamedPipe(pipe.value);
            if (!connected) WaitForSingleObject(stop.value, 25);
        }
    }
};

Server::Server() = default;
Server::~Server() = default;
bool Server::start(bool edit, ReloadQueue::Loader reload, std::string debugProject, bool shader) {
    try {
        auto instance = std::make_unique<Impl>(events);
        if (!instance->open(edit, std::move(reload), std::move(debugProject), shader)) return false;
        impl = std::move(instance);
        return true;
    } catch (...) { return false; }
}
void Server::pumpReload(const Snapshot& state, const ReloadQueue::Apply& apply, const std::string& project) {
    if (impl && impl->reloads) impl->reloads->pump(state, apply, &events, project);
}
void Server::pump(const Snapshot& state, const std::function<bool(float)>& apply) {
    if (impl && impl->edits) impl->edits->pump(state, apply);
    if (impl && impl->shaders) impl->shaders->pump(state);
}
void Server::publish(Snapshot next) {
    if (impl) {
        if (impl->shaders && !next.inWorld) impl->shaders->revoke();
        if (impl->debugger) impl->debugger->pump(next);
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        impl->frames.publish(next, std::chrono::duration_cast<std::chrono::nanoseconds>(now).count(), threadCpuTime());
        // Never lose a one-shot unload notification to a concurrent reader.
        if (!next.inWorld) impl->published.store(false);
        std::unique_lock lock(impl->guard, std::try_to_lock);
        if (lock) {
            impl->latest = std::move(next);
            impl->published.store(true);
        }
    }
}
}
#endif
