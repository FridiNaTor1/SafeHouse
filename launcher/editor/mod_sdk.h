#pragma once

#include "mod_archive.h"
#include "mod_guest.h"
#include "../../platform/shader_packs.h"
#include "core/spawn.h"
#include <atomic>
#include <future>
#include <map>
#include <set>
#include <thread>

namespace cane::ui::modsdk {
namespace fs = std::filesystem;

// Keep the SDK's stricter package naming rules separate from legacy mod IDs.
inline bool validId(const std::string& id) {
    constexpr auto letters = "abcdefghijklmnopqrstuvwxyz0123456789";
    return !id.empty() && id.size() <= 64 && id.find_first_of(letters) == 0 &&
           id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_.-") == std::string::npos &&
           !id.ends_with(".disabled") && mods::archive_detail::safeComponent(id);
}

inline bool plainPath(const fs::path& path, bool directory) {
#ifdef _WIN32
    const auto flags = GetFileAttributesW(path.c_str());
    if (flags == INVALID_FILE_ATTRIBUTES || (flags & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
#endif
    std::error_code ec;
    const auto status = fs::symlink_status(path, ec);
    return directory ? fs::is_directory(status) : fs::is_regular_file(status);
}

inline fs::path sidecarCover(const fs::path& package, const std::string& id) {
    if (!validId(id) || package.filename() != id || !plainPath(package, true)) return {};
    const auto library = package.parent_path().parent_path() / ".slyforge";
    const auto covers = library / "covers";
    const auto png = covers / (id + ".png");
    return plainPath(library, true) && plainPath(covers, true) && plainPath(png, false) ? png : fs::path{};
}

inline bool validDigest(const std::string& value) {
    return value.size() == 64 && value.find_first_not_of("0123456789ABCDEF") == std::string::npos;
}

// This is a routing hint only. The selected reader validates the complete package before any grant.
inline bool regionalManifest(const nlohmann::json& manifest) {
    return manifest.contains("launch") || manifest.contains("atmospheres") ||
           (manifest.contains("levelParts") && manifest["levelParts"].is_object());
}

enum class Action { List, Import, ImportShader, Manage, Disable, Approve, Remove, OpenSdk };
enum class Status { Failed, Missing, Cancelled, Done, Review, NotShader };
struct Request {
    Action action;
    fs::path mods;
    std::string region;
    std::string id;
    fs::path archive;
    std::shared_ptr<modguest::Review> review;   // Approve
    std::string digest;
    bool regionalLibrary = false;
};
struct Result {
    Status status = Status::Failed;
    std::map<std::string, bool> enabled;
    std::vector<std::string> blocked;           // approved, but something they need is missing
    std::shared_ptr<modguest::Review> review;   // Status::Review: the player decides
    std::string error;
    std::map<std::string, std::string> digests, dependents;
    bool cleanupPending = false;
    std::set<std::string> sea;
    bool shaderEngine = false;
};

inline Result readList(const std::string& output, const std::string& region) {
    const auto entries = nlohmann::json::parse(output, nullptr, false);
    if (!entries.is_array()) return {};
    Result result{Status::Done};
    for (const auto& entry : entries) {
        if (!entry.is_object() || !entry.contains("Id") || !entry["Id"].is_string() ||
            !entry.contains("Enabled") || !entry["Enabled"].is_boolean() ||
            !entry.contains("Regions") || !entry["Regions"].is_array() ||
            !entry.contains("ActiveRegions") || !entry["ActiveRegions"].is_array()) return {};
        const auto id = entry["Id"].get<std::string>();
        const auto& regions = entry["Regions"];
        const auto& active = entry["ActiveRegions"];
        const bool granted = entry["Enabled"].get<bool>();
        const bool running = std::find(active.begin(), active.end(), region) != active.end();
        if (!validId(id)) continue;
        // Removal affects all regions. Remember the reviewed digest even for
        // a disabled package or one which cannot run in the current region.
        if (entry.contains("Digest")) {
            if (!entry["Digest"].is_string()) return {};
            auto digest = entry["Digest"].get<std::string>();
            if (!validDigest(digest) || !result.digests.emplace(id, std::move(digest)).second) return {};
        }
        if (granted && entry.contains("Dependencies")) {
            if (!entry["Dependencies"].is_array()) return {};
            for (const auto& dep : entry["Dependencies"]) {
                if (!dep.is_object() || !dep.contains("Id") || !dep["Id"].is_string()) return {};
                result.dependents.emplace(dep["Id"].get<std::string>(), id);
            }
        }
        if (std::find(regions.begin(), regions.end(), region) == regions.end()) continue;
        if (running && !granted) return {};
        // As in runNative, allow a blocked grant to be switched off without opening the SDK.
        if (!result.enabled.emplace(id, granted).second) return {};
        if (granted && !running) result.blocked.push_back(id);
        if (running && (region == "Europe" || region == "USA") && result.digests.contains(id) &&
            entry.contains("Launch") && entry["Launch"] == "sea" &&
            entry.contains("Abi") && entry["Abi"] == "0.1") result.sea.insert(id);
    }
    return result;
}

inline Result readRemoval(const std::string& output, const Request& request) {
    const auto reply = nlohmann::json::parse(output, nullptr, false);
    if (!reply.is_object() || !reply.contains("Id") || reply["Id"] != request.id ||
        !reply.contains("Digest") || reply["Digest"] != request.digest ||
        !reply.contains("Removed") || reply["Removed"] != true ||
        !reply.contains("CleanupPending") || !reply["CleanupPending"].is_boolean()) return {};
    Result result{Status::Done};
    result.cleanupPending = reply["CleanupPending"].get<bool>();
    return result;
}

#ifdef _WIN32
inline fs::path findSdk() {
    // A portable release bundles both tools beside the launcher. Never search
    // PATH, the working directory, the selected archive or a game's Mods folder.
    wchar_t path[32768];
    const auto length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    if (length && length < std::size(path)) {
        const auto portable = fs::path(path).parent_path() / "SlyForge";
        const auto program = portable / "SlySdk.exe";
        if (portable.is_absolute() && plainPath(portable, true) && plainPath(program, false) &&
            plainPath(portable / "SlyForge.Cli.exe", false)) return program;
    }

    DWORD bytes = sizeof(path);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\SlySDK", L"ModReviewExecutable", RRF_RT_REG_SZ,
                     nullptr, path, &bytes) != ERROR_SUCCESS || bytes != (std::wcslen(path) + 1) * sizeof(wchar_t)) return {};
    const fs::path program(path);
    if (!program.is_absolute() || program.root_name().native().size() != 2 ||
        CompareStringOrdinal(program.filename().c_str(), -1, L"SlySdk.exe", -1, TRUE) != CSTR_EQUAL ||
        !plainPath(program, false)) return {};
    return program;
}

// Only the two designated standard streams can be inherited by the CLI.
struct CliOutput {
    using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
    Handle input{nullptr, CloseHandle}, output{nullptr, CloseHandle}, nullDevice{nullptr, CloseHandle};
    std::vector<unsigned char> storage;
    LPPROC_THREAD_ATTRIBUTE_LIST attributes = nullptr;
    HANDLE handles[2]{};

    ~CliOutput() { if (attributes) DeleteProcThreadAttributeList(attributes); }
    bool prepare(STARTUPINFOEXW& start) {
        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
        HANDLE reader, writer;
        if (!CreatePipe(&reader, &writer, &security, 0)) return false;
        input.reset(reader);
        output.reset(writer);
        if (!SetHandleInformation(reader, HANDLE_FLAG_INHERIT, 0)) return false;
        HANDLE device = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (device == INVALID_HANDLE_VALUE) return false;
        nullDevice.reset(device);
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        if (!bytes) return false;
        storage.resize(bytes);
        auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(list, 1, 0, &bytes)) return false;
        attributes = list;
        handles[0] = writer;
        handles[1] = device;
        if (!UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr))
            return false;
        start.lpAttributeList = list;
        start.StartupInfo.cb = sizeof(start);
        start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        start.StartupInfo.hStdOutput = writer;
        start.StartupInfo.hStdInput = start.StartupInfo.hStdError = device;
        return true;
    }

    bool drain(std::string& data) const {
        DWORD available = 0;
        while (PeekNamedPipe(input.get(), nullptr, 0, nullptr, &available, nullptr) && available) {
            char buffer[8192];
            DWORD count = 0;
            if (!ReadFile(input.get(), buffer, std::min<DWORD>(sizeof(buffer), available), &count, nullptr) ||
                !count || data.size() + count > 4 * 1024 * 1024) return false;
            data.append(buffer, count);
        }
        return true;
    }
};

inline Result run(const Request& request, const std::atomic<bool>& stop) {
    const auto action = request.action;
    const bool cli = action == Action::List || action == Action::Disable || action == Action::Remove;
    if (request.region != "Europe" && request.region != "USA") return {};
    if ((action == Action::Disable || action == Action::Manage || action == Action::OpenSdk) && !validId(request.id)) return {};
    if (action == Action::Remove && (!validId(request.id) || !validDigest(request.digest))) return {};
    const auto sdk = findSdk();
    if (sdk.empty()) return {Status::Missing};
    const auto program = cli ? sdk.parent_path() / "SlyForge.Cli.exe" : sdk;
    if (!plainPath(program, false)) return {Status::Missing};
    using cane::editor::quoteArg;
    const auto root = quoteArg(fs::absolute(request.mods).native());
    const auto region = mods::pathOf(request.region).native();
    std::wstring line = quoteArg(program.native());
    switch (action) {
        case Action::Import: line += L" --review-mod " + quoteArg(fs::absolute(request.archive).native()) + L" " + root + L" " + region; break;
        case Action::OpenSdk:
        case Action::Manage: line += L" --review-library " + root + L" " + region + L" " + quoteArg(mods::pathOf(request.id).native()); break;
        case Action::Disable: line += L" library disable " + root + L" " + quoteArg(mods::pathOf(request.id).native()); break;
        case Action::Remove: line += L" library remove " + root + L" " + quoteArg(mods::pathOf(request.id).native())
                                     + L" " + mods::pathOf(request.digest).native(); break;
        case Action::List: line += L" library list " + root; break;
        case Action::ImportShader:
        case Action::Approve: return {};
    }
    STARTUPINFOEXW start{};
    start.StartupInfo.cb = sizeof(STARTUPINFOW);
    CliOutput pipe;
    if (cli && !pipe.prepare(start)) return {};
    PROCESS_INFORMATION process{};
    const DWORD flags = cli ? CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT : 0;
    if (stop || !CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, cli, flags, nullptr,
                                                  program.parent_path().c_str(), &start.StartupInfo, &process)) return {};
    CloseHandle(process.hThread);
    CliOutput::Handle child(process.hProcess, CloseHandle);
    pipe.output.reset();
    std::string data;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!stop) {
        const auto state = WaitForSingleObject(child.get(), 15);
        if (cli && !pipe.drain(data)) return {};
        if (state == WAIT_TIMEOUT) {
            if (cli && std::chrono::steady_clock::now() >= deadline) return {};
            continue;
        }
        DWORD code;
        if (state != WAIT_OBJECT_0 || !GetExitCodeProcess(child.get(), &code)) return {};
        if (!cli && code == 2) return {Status::Cancelled};
        if (code != 0) return {};
        if (action == Action::List) return readList(data, request.region);
        if (action == Action::Remove) return readRemoval(data, request);
        return {Status::Done};
    }
    return {};
}
#endif

// The launcher's own review, wherever no SlyForge program is installed.
inline Result runNative(const Request& request) {
    if (!modguest::supported()) return {Status::Missing};
    try {
        Result result{Status::Done};
        switch (request.action) {
            case Action::List:
                for (const auto& [id, state] : modguest::list(request.mods, request.region)) {
                    result.enabled[id] = state.approved;
                    if (state.approved && !state.runs) result.blocked.push_back(id);
                    if (validDigest(state.digest)) {
                        result.digests.emplace(id, state.digest);
                        if (state.sea) result.sea.insert(id);
                        if (state.shaderEngine) result.shaderEngine = true;
                    }
                    for (const auto& dependency : state.dependencies) result.dependents.emplace(dependency, id);
                }
                break;
            case Action::ImportShader:
            case Action::Import:
                result = {Status::Review};
                result.review = modguest::reviewArchive(request.archive, request.mods, request.region,
                                                        request.action == Action::ImportShader);
                break;
            case Action::OpenSdk:
            case Action::Manage:
                result = {Status::Review};
                result.review = modguest::reviewInstalled(request.mods, request.id, request.region);
                break;
            case Action::Approve:
                if (!request.review) return {};
                modguest::approve(request.mods, *request.review);
                break;
            case Action::Disable: modguest::disable(request.mods, request.id); break;
            case Action::Remove:
                if (!validId(request.id) || !validDigest(request.digest)) return {};
                result.cleanupPending = modguest::retire(request.mods, request.id, request.digest);
                break;
        }
        return result;
    } catch (const modguest::NotShader& e) {
        if (request.action == Action::ImportShader) return {Status::NotShader};
        Result failed;
        failed.error = e.what();
        return failed;
    } catch (const std::exception& e) {
        Result failed;
        failed.error = e.what();
        return failed;
    }
}

// Review and removal use the same verified package inventory.
inline Result dispatch(const Request& request, const std::atomic<bool>& stop) {
#ifdef _WIN32
    if (request.action != Action::Approve && request.action != Action::ImportShader &&
        (request.region == "Europe" || request.region == "USA") && !findSdk().empty()) {
        // Older SDKs can reject an inventory containing regional files or a standalone launch.
        // Keep the explicit SlyForge button and use the game's reader for regional libraries.
        if (request.action == Action::OpenSdk || !modguest::supported()) return run(request, stop);
        // Keep the Shader Engine review in the same window as the pending
        // resource pack. The native reviewer still validates all grants,
        // dependencies and guest code, even when Studio is installed.
        bool native = request.regionalLibrary || request.id == slyforge::packs::engine;
        if (!native && request.action == Action::Import) {
            mods::archive_detail::Contents archive;
            mods::archive_detail::open(archive, request.archive);
            const auto mod = nlohmann::json::parse(archive.manifest, nullptr, false);
            native = regionalManifest(mod) || (mod.contains("id") && mod["id"] == slyforge::packs::engine);
        }
        if (!native) return run(request, stop);
    }
#endif
    if (stop) return {Status::Cancelled};
    return runNative(request);
}

// The worker owns its arguments and all OS handles. Closing the launcher stops
// the wait without terminating a review dialog or an installation in progress.
class Job {
public:
    Job() = default;
    ~Job() { finish(); }
    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;
    bool busy() const { return m_result.valid(); }
    Action action() const { return m_action; }
    void start(Request request) {
        m_action = request.action;
        finish();
        m_stop = false;
        std::packaged_task<Result()> task([this, request = std::move(request)]() -> Result {
            return dispatch(request, m_stop);
        });
        m_result = task.get_future();
        m_worker = std::thread(std::move(task));
    }
    bool poll(Result& result) {
        if (!busy() || m_result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        try { result = m_result.get(); }
        catch (const std::exception&) { result = {}; }
        return true;
    }
private:
    void finish() {
        m_stop = true;
        if (m_worker.joinable()) m_worker.join();
    }
    Action m_action = Action::List;
    std::future<Result> m_result;
    std::atomic<bool> m_stop{false};
    std::thread m_worker;  // (std::jthread is missing from Apple's standard library)
};
}  // namespace cane::ui::modsdk
