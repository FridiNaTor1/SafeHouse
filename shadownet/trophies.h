#pragma once
// Trophies (server/shadownet/API.md "Trophies"): the local trophy file every trophy game keeps next to its saves, the
// union merge, and the sync of that file with the ShadowNet account. Shared by the games (ape-common/trophies) and the
// launcher (its Trophies tab); header-only like the rest of shadownet/.
//
// Local first: a game unlocks into <saves>/trophies.json and works fully offline without an account. Signed in, the
// whole local set is PUT to the account, which merges it into its own (union by id, the earliest unlock time) and
// answers the union; that answer is merged back into the file under its lock (a trophy earned meanwhile stays). The
// file's "dirty" flag means "earned since the last successful sync": the next start / unlock / sign-in retries. Merging
// is commutative and idempotent, so any order of devices, retries and processes ends with every earned trophy kept.
//
// File (UTF-8 JSON, written atomically): {"schema": 1, "game": "hackpack", "unlocked": [{"id": 3, "at": 1796000000}],
// "dirty": true, "synced_at": 0}
#include <functional>
#include <map>

#include "shadownet/shadownet.h"

namespace shadownet::trophies {

using Set = std::map<int, int64_t>;   // trophy id -> unlock time (UNIX seconds)

// The games with a trophy set: the set's size (ids 0..count-1, the original PS3 set's) and its platinum (-1: none).
struct GameSet {
    const char* game;
    const char* npcommid;
    int count;
    int platinum;
};
inline constexpr GameSet kGameSets[] = {
    {"hackpack", "NPWR04194_00", 15, -1},
    {"sly4", "NPWR03581_00", 50, 0},
};
inline const GameSet* gameSet(const std::string& game) {
    for (const auto& g : kGameSets)
        if (game == g.game) return &g;
    return nullptr;
}

// Union by id; per id the earlier time (a time <= 0 counts as unknown and loses to any real one).
inline Set merge(const Set& a, const Set& b) {
    Set out = a;
    for (const auto& [id, at] : b) {
        auto it = out.find(id);
        if (it == out.end()) out.emplace(id, at);
        else if (at > 0 && (it->second <= 0 || at < it->second)) it->second = at;
    }
    return out;
}
// true when `sub` holds nothing that `super` lacks (no id missing, no earlier time)
inline bool covered(const Set& sub, const Set& super) {
    for (const auto& [id, at] : sub) {
        auto it = super.find(id);
        if (it == super.end()) return false;
        if (at > 0 && (it->second <= 0 || at < it->second)) return false;
    }
    return true;
}

// ------------------------------------------------------------------------------------------------ the local file
struct Local {
    std::string game;
    Set unlocked;
    bool dirty = false;        // earned since the last successful sync (or never synced)
    int64_t syncedAt = 0;      // the last successful sync (UNIX seconds)
};

// Where a game keeps the file: SAFEHOUSE_TROPHIES_DIR (the launcher sets it for a speedrun's temporary user folder so
// that its trophies land in the real one), else <userDir>/trophies_dir.txt (the same for Android, whose games start
// without the launcher's environment), else <userDir>/Saves (next to the saves).
inline constexpr const char* kDirEnv = "SAFEHOUSE_TROPHIES_DIR";
inline fs::path directory(const fs::path& userDir) {
    if (auto d = env(kDirEnv); !d.empty()) return fs::path(d);
    if (!userDir.empty()) {
        std::ifstream f(userDir / "trophies_dir.txt", std::ios::binary);
        std::string s;
        if (std::getline(f, s)) {
            while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
            if (!s.empty()) return fs::path(s);
        }
    }
    return userDir.empty() ? fs::path() : userDir / "Saves";
}
inline fs::path file(const fs::path& dir) { return dir / "trophies.json"; }

inline Local parse(const json& j) {
    Local l;
    if (!j.is_object()) return l;
    l.game = j.value("game", "");
    l.dirty = j.value("dirty", false);
    l.syncedAt = j.value("synced_at", int64_t(0));
    if (j.contains("unlocked") && j["unlocked"].is_array())
        for (const auto& e : j["unlocked"])
            if (e.is_object() && e.contains("id") && e["id"].is_number_integer()) {
                const int id = e["id"].get<int>();
                if (id >= 0 && id < 256) l.unlocked = merge(l.unlocked, Set{{id, e.value("at", int64_t(0))}});
            }
    return l;
}
inline json toJson(const Local& l) {
    json list = json::array();
    for (const auto& [id, at] : l.unlocked) list.push_back({{"id", id}, {"at", at}});
    return {{"schema", 1}, {"game", l.game}, {"unlocked", list}, {"dirty", l.dirty}, {"synced_at", l.syncedAt}};
}
// Missing: an empty set. Unreadable JSON: an empty set, and the damaged file is kept beside it (trophies.json.bad).
inline Local read(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    const json j = json::parse(f, nullptr, false);
    f.close();
    if (j.is_discarded() || !j.is_object()) {
        std::error_code ec;
        fs::path bad = path;
        bad += ".bad";
        fs::copy_file(path, bad, fs::copy_options::overwrite_existing, ec);
        return {};
    }
    return parse(j);
}
inline bool write(const fs::path& path, const Local& l) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << toJson(l).dump(1);
        if (!f.flush()) return false;
    }
#if defined(_WIN32)
    return MoveFileExW(tmp.wstring().c_str(), path.wstring().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    fs::rename(tmp, path, ec);
    return !ec;
#endif
}
// A read-modify-write under <file>.lock (the game's threads, the launcher and a second game process may all touch it).
inline Local update(const fs::path& path, const std::function<void(Local&)>& fn) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    fs::path lockPath = path;
    lockPath += ".lock";
    FileLock lock(lockPath);
    Local l = read(path);
    const json before = toJson(l);
    fn(l);
    if (toJson(l) != before || !fs::exists(path, ec)) write(path, l);
    return l;
}
inline Local load(const fs::path& path) {
    fs::path lockPath = path;
    lockPath += ".lock";
    std::error_code ec;
    if (!fs::exists(path, ec)) return {};
    FileLock lock(lockPath);
    return read(path);
}
// Adds the trophy (now, unless given) when it is not in the file yet; true when it was new.
inline bool unlock(const fs::path& path, const std::string& game, int id, int64_t at = 0) {
    bool added = false;
    update(path, [&](Local& l) {
        if (l.game.empty()) l.game = game;
        if (l.unlocked.count(id)) return;
        l.unlocked[id] = at > 0 ? at : now();
        l.dirty = true;
        added = true;
    });
    return added;
}

// ------------------------------------------------------------------------------------------------ the API
inline Set setFromJson(const json& j) {
    Set s;
    if (j.is_object() && j.contains("trophies") && j["trophies"].is_array())
        for (const auto& e : j["trophies"])
            if (e.is_object() && e.contains("id") && e["id"].is_number_integer())
                s = merge(s, Set{{e["id"].get<int>(), e.value("unlocked_at", int64_t(0))}});
    return s;
}
inline Result<json> getAll(Client& c) { return c.call("GET", "/v1/trophies", {}, true); }
inline Result<Set> get(Client& c, const std::string& game) {
    Result<Set> out;
    auto r = c.call("GET", "/v1/trophies/" + game, {}, true);
    if (!r.ok()) out.error = r.error;
    else out.value = setFromJson(r.value);
    return out;
}
// Merges `s` into the account's set; the answer is the union.
inline Result<Set> put(Client& c, const std::string& game, const Set& s) {
    json list = json::array();
    for (const auto& [id, at] : s) list.push_back({{"id", id}, {"unlocked_at", at > 0 ? at : now()}});
    Result<Set> out;
    auto r = c.call("PUT", "/v1/trophies/" + game, {{"trophies", list}, {"safehouse_version", version()}, {"platform", platform()}}, true);
    if (!r.ok()) out.error = r.error;
    else out.value = setFromJson(r.value);
    return out;
}

// Can this process sync now (an official build with a transport, signed in)? No request.
inline bool canSync(const Client& c) { return availability() == Availability::Available && c.hasSessionStore() && c.signedIn(); }

// The sync: the local set PUT to the account, the union merged back into the file. Blocking (run it on a worker:
// tasks.h). Error "signed_out" / "unavailable" without a request when it cannot run; the file keeps "dirty" on any
// failure, so the next sync retries.
inline Result<Set> sync(Client& c, const fs::path& path, const std::string& game) {
    Result<Set> out;
    if (availability() != Availability::Available) {
        out.error = {0, "unavailable", "ShadowNet is not available in this build", {}};
        return out;
    }
    if (!c.hasSessionStore() || !c.signedIn()) {
        out.error = {0, "signed_out", "Not signed in", {}};
        return out;
    }
    const Local snapshot = load(path);
    auto r = put(c, game, snapshot.unlocked);
    if (!r.ok()) {
        out.error = r.error;
        return out;
    }
    const Set remote = r.value;
    const Local after = update(path, [&](Local& l) {
        if (l.game.empty()) l.game = game;
        l.unlocked = merge(l.unlocked, remote);
        l.dirty = !covered(l.unlocked, remote);   // (earned during the request: still to upload)
        l.syncedAt = now();
    });
    out.value = after.unlocked;
    return out;
}

} // namespace shadownet::trophies
