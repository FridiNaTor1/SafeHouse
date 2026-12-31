#pragma once
// ShadowNet's client library: shared by the launcher and every game. ShadowNet is powered by WarriorSpy, whose accounts,
// cloud saves, achievements and score boards it uses (that project's docs/PROTOCOL.md).
//
//   shadownet/spy.h       the connection to the server (spy.cpp; the same on every platform)
//   shadownet/shadownet.h this file: platform/version, the session store, the client
//   shadownet/tasks.h     a small background-task helper for game loops and the launcher's UI thread
//
// Sessions: the launcher signs in and keeps the session in <config>/shadownet/session.json (0600, the folder 0700;
// Android: the app's private storage, whose config dir this is). It exports the folder to the games it starts as
// SAFEHOUSE_SHADOWNET_DIR; a game started without it (standalone) has no session and tells the player to sign in
// through the SafeHouse launcher (Android computes the same folder from XDG_CONFIG_HOME, which every process of the
// app sets). The session is a device key: the server made it at the sign-in, it stands for the password on this device
// and ends when the player signs out, changes the password, or does not use it for 180 days. The launcher and the
// games use the same one, also at the same time.
//
// Never log the key or the password. Nothing here starts by itself: whoever calls decides when the network is used.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "shadownet/spy.h"
#if __has_include("safehouse_version.h")
#include "safehouse_version.h"
#endif

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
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
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#ifndef O_CLOEXEC   // (the Switch's newlib: no other program is started from here)
#define O_CLOEXEC 0
#endif

namespace shadownet {
using json = nlohmann::json;
namespace fs = std::filesystem;

inline constexpr const char* kDirEnv = "SAFEHOUSE_SHADOWNET_DIR";
inline constexpr const char* kGames[] = {"sly1", "sly2", "sly3", "hackpack", "sly4"};

inline std::string env(const char* name) {
    const char* v = std::getenv(name);
    return v ? v : "";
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
// The platforms' names in saves and scores: linux | windows | macos | android | ios | switch | quest | steamframe | steamdeck | other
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
// The version as the server compares it: numbers first
inline std::string wireVersion() {
    const std::string v = version();
    return (std::isdigit(static_cast<unsigned char>(v[0])) ? v : "0.0.0-" + v).substr(0, 32);
}

// ------------------------------------------------------------------------------------------------ errors
struct Error {
    int status = 0;          // the server's status; 0: no answer, or nothing was asked
    std::string code;        // "network", "signed_out", "invalid_credentials", "no_save", "save_conflict", ... (Client::errorOf)
    std::string message;     // English, for the log
    json data;               // "save_conflict": {"current": the save that is there now, or null}
    explicit operator bool() const { return !code.empty(); }
};
template <class T>
struct Result {
    T value{};
    Error error;
    bool ok() const { return !error; }
};

inline std::string sha256Hex(const std::string& data) { return spy::hex(spy::sha256(data)); }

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
    std::string key;   // the device key, 32 bytes
    json account = json::object();   // {"id", "thieftag"}, or nothing: always an object
    bool valid() const { return key.size() == 32; }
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
        // (a file of the first ShadowNet has none: signed out)
        if (j.contains("device_key") && j["device_key"].is_string()) s.key = spy::unhex(j["device_key"].get<std::string>());
        if (const json a = j.value("account", json()); a.is_object() && a.value("id", json()).is_number_integer() && a.value("thieftag", json()).is_string())
            s.account = {{"id", a["id"]}, {"thieftag", a["thieftag"]}};
        else s.key.clear();
        return s;
    }
    // Atomically replaces the file (0600). Call with the lock held.
    bool write(const Session& s) const {
        if (!ensureDir()) return false;
        const json j = {{"device_key", spy::hex(s.key)}, {"account", s.account.is_object() ? s.account : json::object()}};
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

// ------------------------------------------------------------------------------------------------ the client
// The score boards: Bentley's Hackpack has one for each stage, 20 in each arcade. A board's id is
// "hackpack.<arcade>.<stage>", its name on the server the stage's.
inline constexpr const char* kArcades[] = {"SparkRunner", "SystemCracker", "AlterEgo"};
inline constexpr int kStages = 20;
inline std::string stageBoard(const std::string& id) {   // the stage of an id; "" when there is no such board
    for (const std::string arcade : kArcades) {
        const std::string head = "hackpack." + arcade + "." + arcade;
        if (id.size() == head.size() + 1 && id.rfind(head, 0) == 0 && id.back() >= 'A' && id.back() < 'A' + kStages) return arcade + id.back();
    }
    return {};
}
// Which part of a board: from a rank on, the lines around the player, the player's friends
enum class View { Global, Friends, Around };

// Thread-safe; every call that asks the server blocks (run it on a worker: tasks.h). `component`: "launcher", "sly2", ...
class Client {
public:
    explicit Client(std::string component, fs::path dir = sessionDir()) : m_component(std::move(component)), m_store(std::move(dir)) {}

    bool hasSessionStore() const { return m_store.usable(); }
    const SessionStore& store() const { return m_store; }

    // The stored account (nothing is asked): signed in when there is a device key.
    bool signedIn() const { return session().valid(); }
    json account() const { return session().account; }

    // ---- the account: a ThiefTag of 3 to 16 letters and digits, and a password of 8 to 30 characters
    Result<json> registerAccount(const std::string& thieftag, const std::string& password) {
        if (!validThieftag(thieftag)) return {{}, {0, "invalid_thieftag", "Not a ThiefTag", {}}};
        if (!validPassword(password)) return {{}, {0, "weak_password", "Not a password", {}}};
        const auto r = ask(spy::Create, home(), {thieftag, password, wireVersion(), platform()});
        if (!r.ok()) return {{}, r.error};
        if (r.value.status != spy::Ok && r.value.status != spy::Taken) return {{}, errorOf(r.value)};
        auto signedIn = login(thieftag, password);
        // Taken: by this player, when the answer to an earlier try was lost
        if (r.value.status == spy::Taken && !signedIn.ok() && signedIn.error.code == "invalid_credentials") signedIn.error = errorOf(r.value);
        return signedIn;
    }
    Result<json> login(const std::string& thieftag, const std::string& password) {
        if (thieftag.empty() || thieftag.size() > 30 || password.empty() || password.size() > 30) return {{}, wrongPassword("invalid_credentials")};
        const auto r = ask(spy::GetKey, home(), {thieftag, password, wireVersion(), platform(), "SafeHouse on " + platform()});
        if (!r.ok()) return {{}, r.error};
        if (r.value.status == spy::Denied || r.value.status == spy::BadRequest) return {{}, wrongPassword("invalid_credentials")};
        if (r.value.status != spy::Ok) return {{}, errorOf(r.value)};
        Session s;
        s.key = r.value.at(3);
        if (!s.valid()) return {{}, badAnswer()};
        s.account = {{"id", number(r.value.at(0))}, {"thieftag", line(r.value.at(1), 30)}};
        std::lock_guard g(m_mutex);
        if (!m_store.usable() || !m_store.ensureDir()) return {{}, {0, "storage", "Cannot store the ShadowNet session", {}}};
        FileLock lock(m_store.lockFile());
        if (!m_store.write(s)) return {{}, {0, "storage", "Cannot store the ShadowNet session", {}}};
        return {{{"account", s.account}}, {}};
    }
    // Asks whether the session still counts, and for the ThiefTag as it is now.
    Result<json> refreshAccount() {
        std::string asked;
        const auto r = withKey([&](const std::string& key) {
            asked = key;
            return spy::Connection().request(spy::SignIn, home(), {"", key});
        });
        if (!r.ok()) return {{}, r.error};
        std::lock_guard g(m_mutex);
        FileLock lock(m_store.lockFile());
        Session s = m_store.read();
        const json account = {{"id", number(r.value.at(0))}, {"thieftag", line(r.value.at(1), 30)}};
        if (s.key == asked && s.account != account) {   // (another account may be signed in by now)
            s.account = account;
            m_store.write(s);
        }
        return {{{"account", account}}, {}};
    }
    // These need the password, not only the session.
    Result<json> changePassword(const std::string& current, const std::string& next) {
        if (!validPassword(next)) return {{}, {0, "weak_password", "Not a password", {}}};
        const std::string tag = account().value("thieftag", "");
        const auto r = manage(current, "password", next);
        // (every session ended with the old password, this one too)
        return r.ok() ? login(tag, next) : r;
    }
    Result<json> deleteAccount(const std::string& password) {
        auto r = manage(password, "delete", {});
        if (r.ok()) forget();
        return r;
    }
    Result<json> signOutEverywhere(const std::string& password) {
        auto r = manage(password, "signout", {});
        if (r.ok()) forget();
        return r;
    }
    // Ends the session on the server when it can be reached, and always on this device.
    Result<json> logout() {
        const std::string key = session().key;
        forget();
        if (!key.empty()) ask(spy::EndKey, home(), {key});
        return {json::object(), {}};
    }
    void forget() {
        std::lock_guard g(m_mutex);
        if (!m_store.usable()) return;
        FileLock lock(m_store.lockFile());
        m_store.erase();
    }

    // ---- Cross-Saves: one save for each game. A save is described by {"game", "revision", "summary", "progress",
    // "safehouse_version", "platform", "uploaded_at", "client_saved_at", "size", "sha256"}.
    Result<json> saves() { return savesOf("sly1 sly2 sly3 hackpack sly4"); }   // {"saves": [...]}
    // {"save": {...}}; error code "no_save" when the game has none
    Result<json> saveMeta(const std::string& game) {
        auto r = savesOf(game);
        if (!r.ok()) return r;
        if (r.value["saves"].empty()) return {{}, {spy::Empty, "no_save", "There is no cloud save", {}}};
        return {{{"save", r.value["saves"][0]}}, {}};
    }
    struct Download {
        std::string data;
        int revision = 0;
        std::string sha256;
    };
    // The save's bytes, checked against their SHA-256 (error "checksum_mismatch" otherwise).
    Result<Download> downloadSave(const std::string& game) {
        Result<Download> out;
        out.error = withKey([&](const std::string& key) {
            spy::Connection c;
            auto r = c.request(spy::Download, game, {"", key});
            if (r.status != spy::Ok) return r;
            const int64_t size = number(r.at(0));
            if (size <= 0 || size > kMaxSave) throw spy::Failure("The answer was damaged");
            std::string data;
            while (int64_t(data.size()) < size) {
                const std::string part = c.receive();
                if (part.empty() || int64_t(data.size() + part.size()) > size) throw spy::Failure("The answer was damaged");
                data += part;
            }
            out.value = {std::move(data), revisionOf(r.at(1)), spy::hex(r.at(1))};
            return r;
        }).error;
        if (!out.error && sha256Hex(out.value.data) != out.value.sha256)
            out.error = {0, "checksum_mismatch", "The downloaded save does not match its checksum", {}};
        return out;
    }
    // replaceRevision: the revision the player saw (0 = there was no cloud save); -1 overwrites whatever is there. When
    // another save is there: "save_conflict" with it as data.current, and nothing was changed.
    Result<json> uploadSave(const std::string& game, const std::string& data, const std::string& summary, const json& progress,
                            int64_t clientSavedAt, int replaceRevision) {
        if (int64_t(data.size()) > kMaxSave) return {{}, {spy::TooLarge, "save_too_large", "The save is too large", {}}};
        std::string replaces = replaceRevision < 0 ? "*" : "";
        if (replaceRevision > 0) {
            replaces = shaOf(game, replaceRevision);
            if (replaces.empty()) {   // (not seen by this process: ask what is there)
                auto now = saveMeta(game);
                if (!now.ok() && now.error.code != "no_save") return now;
                replaces = shaOf(game, replaceRevision);
                if (replaces.empty()) return {{}, conflict(now.ok() ? now.value["save"] : json())};
            }
        }
        json told = {{"summary", shortened(summary, 200)}, {"progress", progress.is_object() ? progress : json::object()}};
        std::string described = told.dump(-1, ' ', false, json::error_handler_t::replace);
        if (described.size() > 5120) {
            told["progress"] = json::object();
            described = told.dump(-1, ' ', false, json::error_handler_t::replace);
        }
        const auto r = withKey([&](const std::string& key) {
            spy::Connection c;
            auto first = c.request(spy::Upload, game, {"", key, std::to_string(data.size()), spy::sha256(data), platform(), version().substr(0, 32),
                                                       "SafeHouse", std::to_string(std::clamp<int64_t>(clientSavedAt, 0, now())),
                                                       std::to_string(described.size()), replaces});
            if (first.status != spy::Ok) return first;
            c.send(described);
            for (size_t at = 0; at < data.size(); at += spy::kRecord) c.send(std::string_view(data).substr(at, spy::kRecord));
            return c.reply();
        });
        if (r.error.code == "save_conflict") {
            size_t at = 1;
            return {{}, conflict(r.value.at(0) == "1" ? metaOf(game, r.value.fields, at) : json())};
        }
        if (!r.ok()) return {{}, r.error};
        auto fields = r.value.fields;
        fields.push_back("0");   // (the answer has no description)
        size_t at = 0;
        json meta = metaOf(game, fields, at);
        meta["summary"] = told["summary"], meta["progress"] = told["progress"];
        return {{{"save", meta}}, {}};
    }
    Result<json> deleteSave(const std::string& game) {
        const auto r = signedAsk(spy::DeleteSave, game, {});
        return {json::object(), r.error};
    }

    // ---- leaderboards: each player's best score, the highest first
    // {"boards": [{"id", "title", "kind": "score"}]}; the list is known here.
    Result<json> boards(const std::string& game) const {
        json list = json::array();
        if (game == "hackpack")
            for (const std::string arcade : kArcades)
                for (int i = 0; i < kStages; ++i) {
                    const std::string stage = arcade + char('A' + i);
                    list.push_back({{"id", "hackpack." + arcade + "." + stage}, {"title", stage}, {"kind", "score"}});
                }
        return {{{"boards", list}}, {}};
    }
    // {"total", "entries": [{"rank", "account_id", "thieftag", "value", "safehouse_version", "platform", "created_at"}]}.
    // Global needs no account; offset only counts there. Friends: the player and their friends; Around: the player in
    // the middle (no entries without an own score).
    Result<json> board(const std::string& id, int offset = 0, int limit = 50, View view = View::Global) {
        const std::string stage = stageBoard(id);
        if (stage.empty()) return {{}, unknownBoard()};
        static constexpr const char* names[] = {"rank", "friends", "around"};
        const std::vector<std::string> fields = {wireVersion(), stage, names[int(view)], view == View::Around ? "" : std::to_string(offset + 1),
                                                 std::to_string(std::clamp(limit, 1, 100))};
        auto r = view == View::Global ? anonymousAsk(spy::Scores, "hackpack", fields) : signedAsk(spy::Scores, "hackpack", fields);
        if (!r.ok()) return {{}, r.error};
        return {{{"board", {{"id", id}, {"title", stage}, {"kind", "score"}}}, {"offset", offset}, {"total", number(r.value.at(0))},
                 {"entries", entriesOf(r.value)}}, {}};
    }
    // {"best": the player's entry, or null}
    Result<json> myBest(const std::string& id) {
        const std::string stage = stageBoard(id);
        if (stage.empty()) return {{}, unknownBoard()};
        const auto r = signedAsk(spy::Scores, "hackpack", {wireVersion(), stage, "player", "", "1"});
        if (!r.ok()) return {{}, r.error};
        const json entries = entriesOf(r.value);
        return {{{"best", entries.empty() ? json() : entries[0]}}, {}};
    }
    // Hands in a score, and those that could not be handed in before. debugMode / mods: reported truthfully; such a
    // score is refused (cheat_flags), and callers should not even offer it. {"personal_best", "best": {"value", "rank"}}
    Result<json> submit(const std::string& id, int64_t value, bool debugMode, const std::vector<std::string>& mods) {
        if (debugMode || !mods.empty()) return {{}, {0, "cheat_flags", "Not with Debug mode or mods", {}}};
        const std::string stage = stageBoard(id);
        if (stage.empty()) return {{}, unknownBoard()};
        const Session s = session();
        if (!s.valid()) return {{}, signedOut()};
        const std::string owner = std::to_string(s.account.value("id", int64_t(0)));
        updateScores([&](json& all) {
            json& best = all[owner][stage];
            if (!best.is_number_integer() || best.get<int64_t>() < value) best = value;
        });
        return handIn(owner, stage);
    }
    // Hands in the scores of this account that wait on this device (nothing is asked when there are none). The error of
    // the last one tried: "network" says that nothing else will come through now either.
    Error handInWaitingScores() {
        const Session s = session();
        return s.valid() ? handIn(std::to_string(s.account.value("id", int64_t(0))), {}).error : Error();
    }

    // ---- trophies: id -> the time it was earned (UNIX seconds). Merges `earned` into the account's; the answer is all.
    Result<std::map<int, int64_t>> trophies(const std::string& game, const std::map<int, int64_t>& earned) {
        std::vector<std::string> parts(1);
        for (const auto& [id, at] : earned) {
            if (id < 0 || id > 255) continue;
            if (parts.back().size() == 19 * 13) parts.emplace_back();
            std::string& p = parts.back();
            p += char(uint8_t(id));
            for (int i = 56; i >= 0; i -= 8) p += char(uint8_t(uint64_t(at > 0 ? at : now()) >> i));
            p.append({0, 0, 0, 1});
        }
        Result<std::map<int, int64_t>> out;
        spy::Reply all;
        for (const auto& p : parts) {
            auto r = signedAsk(spy::Achievements, game, p.empty() ? std::vector<std::string>{} : std::vector<std::string>{p});
            if (!r.ok()) {
                out.error = r.error;
                return out;
            }
            all = std::move(r.value);
        }
        for (const auto& field : all.fields)
            for (size_t at = 0; at + 13 <= field.size(); at += 13) {
                uint64_t when = 0;
                for (size_t i = 1; i < 9; ++i) when = when << 8 | uint8_t(field[at + i]);
                if (when) out.value[uint8_t(field[at])] = int64_t(when);
            }
        return out;
    }

    static bool validThieftag(const std::string& s) {
        const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
        return s.size() >= 3 && s.size() <= 16 && letter(s[0]) &&
               std::all_of(s.begin(), s.end(), [&](char c) { return letter(c) || (c >= '0' && c <= '9'); });
    }
    static bool validPassword(const std::string& s) {
        return s.size() >= 8 && s.size() <= 30 && std::all_of(s.begin(), s.end(), [](char c) { return c >= 32 && c < 127; });
    }

private:
    using Answer = Result<spy::Reply>;
    static constexpr int64_t kMaxSave = 4 << 20;

    // The title that account requests name; every game shares the accounts.
    std::string home() const {
        for (const std::string g : kGames)
            if (g == m_component) return g;
        return "sly1";
    }
    Session session() const {
        std::lock_guard g(m_mutex);
        if (!m_store.usable()) return {};
        std::error_code ec;
        if (!fs::exists(m_store.file(), ec)) return {};
        FileLock lock(m_store.lockFile());
        return m_store.read();
    }

    static Error signedOut() { return {0, "signed_out", "Not signed in", {}}; }
    static Error badAnswer() { return {0, "bad_answer", "The server sent something unexpected", {}}; }
    static Error unknownBoard() { return {0, "unknown_board", "There is no such leaderboard", {}}; }
    static Error wrongPassword(const char* code) { return {spy::Denied, code, "Wrong ThiefTag or password", {}}; }
    static Error conflict(json current) { return {spy::Changed, "save_conflict", "Another cloud save is there now", {{"current", std::move(current)}}}; }
    static Error errorOf(const spy::Reply& r) {
        struct Word {
            const char *code, *message;
        };
        static constexpr Word words[] = {
            {"", ""}, {"bad_request", "The server did not understand the request"}, {"signed_out", "The ShadowNet session ended"},
            {"thieftag_taken", "The ThiefTag is taken"}, {"rate_limited", "Too many requests"}, {"server_full", "The server cannot store anything now"},
            {"not_served", "The server does not serve this game"}, {"save_too_large", "The save is too large"}, {"no_save", "There is nothing"},
            {"banned", "The account is suspended"}, {"update_required", "This version of SafeHouse is too old"},
            {"implausible", "The server does not believe this score"}, {"unknown_board", "There is no such leaderboard"},
            {"save_conflict", "Another cloud save is there now"}};
        if (r.status == spy::Ok) return {};
        if (r.status < 0 || r.status >= int(std::size(words))) return badAnswer();
        return {r.status, words[r.status].code, words[r.status].message, {}};
    }

    // One request on a connection of its own; the answer may have any status.
    static Answer ask(spy::Op op, const std::string& title, const std::vector<std::string>& fields) {
        try {
            return {spy::Connection().request(op, title, fields), {}};
        } catch (const std::exception& e) {
            return {{}, {0, "network", std::string("Cannot reach ShadowNet: ") + e.what(), {}}};
        }
    }
    // Something done with the session's key. When the server does not take it any more, the player is signed out.
    template <class F>
    Answer withKey(F&& fn) {
        const std::string key = session().key;
        if (key.empty()) return {{}, signedOut()};
        Answer out;
        try {
            out.value = fn(key);
        } catch (const std::exception& e) {
            out.error = {0, "network", std::string("Cannot reach ShadowNet: ") + e.what(), {}};
            return out;
        }
        out.error = errorOf(out.value);
        if (out.value.status == spy::Denied || out.value.status == spy::Suspended) {
            std::lock_guard g(m_mutex);
            FileLock lock(m_store.lockFile());
            if (m_store.read().key == key) m_store.erase();   // (unless the player signed in again meanwhile)
        }
        return out;
    }
    Answer signedAsk(spy::Op op, const std::string& title, const std::vector<std::string>& fields) {
        return withKey([&](const std::string& key) {
            std::vector<std::string> all = {"", key};
            all.insert(all.end(), fields.begin(), fields.end());
            return spy::Connection().request(op, title, all);
        });
    }
    static Answer anonymousAsk(spy::Op op, const std::string& title, const std::vector<std::string>& fields) {
        std::vector<std::string> all = {"", ""};
        all.insert(all.end(), fields.begin(), fields.end());
        Answer r = ask(op, title, all);
        if (r.ok()) r.error = errorOf(r.value);
        return r;
    }
    Result<json> manage(const std::string& password, const char* what, const std::string& value) {
        const Session s = session();
        if (!s.valid()) return {{}, signedOut()};
        if (password.empty() || password.size() > 30) return {{}, wrongPassword("wrong_password")};
        const auto r = ask(spy::Manage, home(), {s.account.value("thieftag", ""), password, what, value});
        if (!r.ok()) return {{}, r.error};
        if (r.value.status == spy::Denied) return {{}, wrongPassword("wrong_password")};
        return {json::object(), errorOf(r.value)};
    }

    // ---- what the answers say. Words come from other players' programs too: only plain text gets through.
    static int64_t number(const std::string& s) {
        int64_t v = 0;
        for (char c : s) {
            if (c < '0' || c > '9' || v > (INT64_MAX - 9) / 10) return 0;
            v = v * 10 + (c - '0');
        }
        return v;
    }
    static std::string shortened(const std::string& s, size_t most) {   // (UTF-8: whole characters)
        size_t n = std::min(s.size(), most);
        while (n > 0 && n < s.size() && (uint8_t(s[n]) & 0xc0) == 0x80) --n;
        return s.substr(0, n);
    }
    static std::string line(const std::string& s, size_t most) {
        std::string out;
        for (char c : s)
            if (c >= 32 && c < 127 && out.size() < most) out += c;
        return out;
    }
    // The games tell saves apart by a number: the beginning of the save's SHA-256, never 0.
    static int revisionOf(const std::string& sha) {
        uint32_t v = 0;
        for (size_t i = 0; i < 4 && i < sha.size(); ++i) v = v << 8 | uint8_t(sha[i]);
        return int(std::max(v & 0x7fffffffu, 1u));
    }
    std::string shaOf(const std::string& game, int revision) const {
        std::lock_guard g(m_mutex);
        const auto it = m_seen.find(game);
        return it != m_seen.end() && revisionOf(it->second) == revision ? it->second : std::string();
    }
    // Seven fields of the save, the number of parts of its description, and those
    json metaOf(const std::string& game, const std::vector<std::string>& f, size_t& at) {
        const auto next = [&] { return at < f.size() ? f[at++] : std::string(); };
        const int64_t size = number(next());
        const std::string sha = next();
        json m = {{"game", game}, {"size", size}, {"sha256", spy::hex(sha)}, {"revision", revisionOf(sha)}, {"summary", ""}, {"progress", json::object()}};
        m["uploaded_at"] = number(next());
        m["platform"] = line(next(), 32);
        m["safehouse_version"] = line(next(), 32);
        next();   // (the profile)
        m["client_saved_at"] = number(next());
        std::string described;
        for (int64_t parts = number(next()); parts > 0 && at < f.size(); --parts) described += next();
        const json told = json::parse(described, nullptr, false);
        if (told.is_object()) {
            if (told.contains("summary") && told["summary"].is_string()) m["summary"] = told["summary"];
            if (told.contains("progress") && told["progress"].is_object()) m["progress"] = told["progress"];
        }
        std::lock_guard g(m_mutex);
        m_seen[game] = sha;
        return m;
    }
    Result<json> savesOf(const std::string& games) {
        const auto r = signedAsk(spy::Saves, home(), {games});
        if (!r.ok()) return {{}, r.error};
        json list = json::array();
        for (size_t at = 0; at + 9 <= r.value.fields.size();) {
            const std::string game = line(r.value.fields[at++], 32);
            list.push_back(metaOf(game, r.value.fields, at));
        }
        return {{{"saves", list}}, {}};
    }
    static json entriesOf(const spy::Reply& r) {
        json entries = json::array();
        const int64_t width = number(r.at(1));
        if (width < 7 || width > 100) return entries;
        for (size_t at = 2; at + size_t(width) <= r.fields.size(); at += size_t(width))
            entries.push_back({{"rank", number(r.fields[at])}, {"account_id", number(r.fields[at + 1])}, {"thieftag", line(r.fields[at + 2], 30)},
                               {"value", number(r.fields[at + 3])}, {"safehouse_version", line(r.fields[at + 4], 32)},
                               {"platform", line(r.fields[at + 5], 32)}, {"created_at", number(r.fields[at + 6])}});
        return entries;
    }

    // ---- scores that wait: <dir>/scores.json, {account id: {stage: the best score not handed in yet}}
    json updateScores(const std::function<void(json&)>& fn) const {
        std::lock_guard g(m_mutex);
        if (!m_store.ensureDir()) return json::object();
        FileLock lock(m_store.dir() / "scores.lock");
        const fs::path file = m_store.dir() / "scores.json";
        json all;
        {
            std::ifstream f(file, std::ios::binary);
            if (f) all = json::parse(f, nullptr, false);
        }
        if (!all.is_object()) all = json::object();
        for (auto& [owner, waiting] : all.items()) {
            json kept = json::object();   // (the file may have been damaged)
            if (waiting.is_object())
                for (const auto& [stage, best] : waiting.items())
                    if (best.is_number_integer()) kept[stage] = best;
            waiting = kept;
        }
        const json before = all;
        fn(all);
        if (all != before) std::ofstream(file, std::ios::binary | std::ios::trunc) << all.dump();
        return all;
    }
    // Hands in what waits for `owner`, the wanted stage first; its answer is the result. Stops at the first silence.
    Result<json> handIn(const std::string& owner, const std::string& wanted) {
        const json all = updateScores([](json&) {});
        const json waiting = all.contains(owner) ? all[owner] : json::object();
        std::vector<std::string> stages;
        if (!wanted.empty()) stages.push_back(wanted);
        for (const auto& [stage, value] : waiting.items())
            if (stage != wanted) stages.push_back(stage);
        Result<json> out;
        for (const auto& stage : stages) {
            if (!waiting.contains(stage) || !waiting[stage].is_number_integer()) continue;
            const int64_t value = waiting[stage].get<int64_t>();
            const auto r = signedAsk(spy::HandIn, "hackpack", {wireVersion(), platform(), stage, std::to_string(value)});
            if (wanted.empty()) out.error = r.error;
            if (stage == wanted) {
                out.error = r.error;
                if (r.ok())
                    out.value = {{"personal_best", r.value.at(0) == "1"}, {"total", number(r.value.at(3))},
                                 {"best", {{"value", number(r.value.at(1))}, {"rank", number(r.value.at(2))}}}};
            }
            // Until the server has it, or says that it never will
            if (r.value.status == spy::Ok || r.value.status == spy::Implausible)
                updateScores([&](json& now) {
                    if (now.contains(owner) && now[owner].value(stage, int64_t(-1)) == value) now[owner].erase(stage);
                    if (now.contains(owner) && now[owner].empty()) now.erase(owner);
                });
            else if (r.value.status != spy::NotCounted) break;
        }
        return out;
    }

    std::string m_component;
    SessionStore m_store;
    mutable std::mutex m_mutex;
    std::map<std::string, std::string> m_seen;   // game -> the SHA-256 of the cloud save last told of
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
