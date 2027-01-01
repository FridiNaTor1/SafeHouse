#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <ctime>
#include <deque>
#include <mutex>
#include <set>
#include <utility>

#include "install.h"
#ifdef CANE_LAUNCHER_EDITOR
#include "../platform/shader_packs.h"
#include "editor/resource_store.h"
#endif
#include "user_folders.h"
#include "process.h"
#include "regions.h"
#if defined(CANE_HACKPACK)
#include "../File Extractor/hackpack/hp_rpcs3.h"
#include "../File Extractor/hackpack/hp_crypto.h"   // hp::KeyFile::check: the key file is checked before it is saved
#endif
namespace cane {
// One installed region of a game (regions.h). Storage: the first region installed keeps the game's original folder
// installations/<game> (so the installs made before regions, and older launchers, keep working, read in place), each
// further region gets installations/<game>-<region> beside it. The region is read from the folder's
// installation.json, never from the folder name. Nothing is ever moved or renamed.
struct Installation {
    GameId game = GameId::Sly1;
    std::string region;   // "usa", "europe", ... ("" when the manifest cannot be read)
    std::string release;  // "Europe v2.01"
    fs::path dir;
    bool current = false;   // installed with this launcher's asset format: playable
    bool outdated = false;  // a valid installation in an older asset format: an update changed it, re-extract
    int assetVersion = 0, wantedVersion = 0;
    std::string iso;        // the disc image it was installed from (its manifest)
    std::string name() const { return release.empty() ? regionName(region) : release; }
};
// The asset version this launcher installs for a game.
inline int currentAssetVersion(GameId game) {
    if (game == GameId::Sly1) return assetVersion;
    if (const DiscImageInstall* d = discImageInstall(game)) return d->assetVersion;
    return 0;
}
// The region a manifest was installed from (old manifests have no "region": Sly 1 asset version 1 and the first
// Sly 2 / Sly 3 installs were USA only).
inline std::pair<std::string, std::string> manifestRegion(const json& m, GameId game) {
    auto text = [&](const char* key) { return m.contains(key) && m.at(key).is_string() ? m.at(key).get<std::string>() : std::string{}; };
    if (game == GameId::Sly1) {
        if (const Sly1Disc* d = sly1DiscFromSha256(text("disc_sha256"))) return {regionKey(d->region), regionName(regionKey(d->region))};
        if (const Sly1Disc* d = sly1DiscFromBootFile(text("disc"))) return {regionKey(d->region), regionName(regionKey(d->region))};
    } else if (const DiscImageInstall* di = discImageInstall(game)) {
        if (const DiscVariant* v = di->variantBySha1(text("disc_sha1"))) return {regionKey(v->region), v->region};
    }
    if (!text("region").empty()) {
        const auto key = regionKey(text("region"));
        return {key, text("region") == "NTSC-U" || text("region") == "PAL" || text("region").rfind("NTSC", 0) == 0 ? regionName(key) : text("region")};
    }
    if (auto r = regionByBootFile(game, text("disc"))) return {r->key, r->name};
    return {"usa", "USA"};
}
inline Installation readInstallation(const fs::path& dir, GameId game) {
    Installation in;
    in.game = game;
    in.dir = dir;
    in.wantedVersion = currentAssetVersion(game);
    try {
        const json m = readJson(dir / "installation.json");
        if (manifestGame(m) != game) return in;
        std::tie(in.region, in.release) = manifestRegion(m, game);
        in.current = manifestCurrent(m, game);
        if (m.contains("asset_version") && m.at("asset_version").is_number_integer()) in.assetVersion = m.at("asset_version").get<int>();
        in.outdated = !in.current && in.assetVersion > 0 && in.assetVersion < in.wantedVersion;
        if (m.contains("iso_path") && m.at("iso_path").is_string()) in.iso = m.at("iso_path").get<std::string>();
    } catch (...) {
    }
    return in;
}
inline std::string executableName(const std::string& name) {
#if defined(CANE_ANDROID)
    return "lib" + name + ".so";  // (the app's JNI libraries; platform/process.h starts them in their own process)
#elif defined(CANE_IOS)
    // (the app's frameworks, relative to SafeHouse.app; platform/process.h runs them in the app, ios/ios_app.h)
    const std::string full = cane::ios::programPath(name), bundle = cane::ios::bundleDirectory() + "/";
    return full.compare(0, bundle.size(), bundle) == 0 ? full.substr(bundle.size()) : full;
#elif defined(_WIN32)
    return name + ".exe";
#else
    return name;
#endif
}
// The profile folders after the one-time move from their old name (platform/user_folders.h), which runs before
// anything opens them.
inline UserPaths upgradedUserPaths(folders::Report* report = nullptr) {
    auto r = folders::migrateLegacyFolders();
    if (report) *report = std::move(r);
    return userPaths();
}
struct LauncherBackend {
    folders::Report folderUpgrade;
    UserPaths locations = upgradedUserPaths(&folderUpgrade);
    // The profile's own user folder (locations.user before Settings > Games "Keep saves in" moves it, saveRoot()).
    const fs::path defaultUser = locations.user;
    fs::path tools = executableDirectory();
    json config = json::object();
    LauncherBackend() {
        for (auto& p :
             {locations.data.parent_path(), locations.user, locations.config, locations.logs})
            fs::create_directories(p);
        // What the folder move did (kept for bug reports; the move only runs while an old folder exists).
        if (folderUpgrade.any()) {
            json record = {{"date", [] { auto t = std::time(nullptr); char b[32]; std::strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S", std::localtime(&t)); return std::string(b); }()},
                           {"renamed", folderUpgrade.renamed}, {"copied", folderUpgrade.copied}, {"duplicates", folderUpgrade.duplicates},
                           {"leftovers", folderUpgrade.leftovers}, {"failed", folderUpgrade.failed}, {"rewritten", folderUpgrade.rewritten},
                           {"moves", json::array()}, {"log", folderUpgrade.lines}};
            for (const auto& m : folderUpgrade.moved) record["moves"].push_back({{"from", utf8(m.from)}, {"to", utf8(m.to)}});
            try {
                writeJson(locations.config / "folder-upgrade.json", record);
            } catch (...) {
            }
            for (const auto& line : folderUpgrade.lines) std::fprintf(stderr, "SafeHouse folders: %s\n", line.c_str());
        }
        {
            FileLock migrationLock(locations.config / "profile-migration.lock");
            importDirectoryIfEmpty(runtimeStorage(locations) / "Saves", locations.user / "Saves");
            importDirectoryIfEmpty(legacyLogDirectory(locations), locations.logs);
            importDirectoryIfEmpty(executableDirectory() / "Saves", locations.user / "Saves");
        }
        fs::create_directories(locations.user / "Saves");
        auto file = locations.config / "launcher.json";
        if (fs::exists(file)) {
            try {
                config = readJson(file);
                if (!config.is_object()) throw std::runtime_error("Invalid launcher configuration");
                for (auto key : {"runtime_dir", "iso_path"})
                    if (config.contains(key) && !config.at(key).is_string())
                        throw std::runtime_error("Invalid launcher configuration field");
                // An unexpected value only disables logging; keep the rest.
                if (config.contains("logging") && !config.at("logging").is_boolean())
                    config.erase("logging");
                // Launcher preferences fall back to their defaults one by one.
                for (auto key : {"sly2_iso_path", "sly3_iso_path", "last_game", "sly2_runtime", "browse_dir", "skipped_update", "install_dir", "iso_library_dir", "user_dir"})
                    if (config.contains(key) && !config.at(key).is_string()) config.erase(key);
                // "sly2_wide_backgrounds" (Sly 2's "Widescreen backgrounds", removed 2026-11-05) is ignored and kept as it is.
                for (auto key : {"show_logs", "start_fullscreen", "sly2_native_preview", "check_updates", "keep_imported_iso"})
                    if (config.contains(key) && !config.at(key).is_boolean()) config.erase(key);
                for (auto key : {"ui_scale", "prompt_style"})
                    if (config.contains(key) && !config.at(key).is_number()) config.erase(key);
                // {"sly1": "europe"}: the region last chosen / played; {"sly1": {"europe": ISO}}: the disc images.
                for (auto key : {"regions", "region_isos"})
                    if (config.contains(key) && !config.at(key).is_object()) config.erase(key);
            } catch (...) {
                auto backup = file;
                backup += ".broken";
                std::error_code ec;
                fs::rename(file, backup, ec);
                config = json::object();
            }
        }
        applySaveRoot();
        if (config.contains("runtime_dir"))
            tools = locations.portable ? runtimeStorage(locations) / "runtime" / "bin"
                                       : path(config.at("runtime_dir").get<std::string>());
        // Recover activation interrupted between its two renames.
        for (const auto& target : {locations.data, runtimeStorage(locations) / "runtime"}) {
            auto previous = target;
            previous += ".previous";
            if (!fs::exists(target) && fs::exists(previous)) {
                try {
                    InstallationTransaction recovery(target);
                } catch (...) {
                }
            }
        }
    }
    // Log files are opt-in: they are only written for bug reports.
    bool loggingEnabled() const { return config.value("logging", false); }
    void setLoggingEnabled(bool enabled) {
        if (enabled)
            config["logging"] = true;
        else
            config.erase("logging");
        saveConfig();
    }
    bool sly2NativePreviewEnabled() const { return config.value("sly2_native_preview", false); }
    void setSly2NativePreviewEnabled(bool enabled) {
        if (sly2NativePreviewEnabled() == enabled) return;
        const auto previous = config;
        config["sly2_native_preview"] = enabled;
        try {
            saveConfig();
        } catch (...) {
            config = previous;
            throw;
        }
    }
    void saveConfig() { writeJson(locations.config / "launcher.json", config); }
    // Settings > Games "Disc images folder" (launcher.json "iso_library_dir"): searched by the install page
    // (iso_scan.h, two levels deep) before the usual folders. Empty: not set.
    fs::path isoLibrary() const {
        if (!config.contains("iso_library_dir") || !config.at("iso_library_dir").is_string()) return {};
        const auto dir = path(config.at("iso_library_dir").get<std::string>());
        return dir.is_absolute() ? dir : fs::path{};
    }
    void setIsoLibrary(const fs::path& requested) {
        fs::path next;
        if (!requested.empty()) {
            next = fs::absolute(requested).lexically_normal();
            std::error_code ec;
            if (!fs::is_directory(next, ec)) throw std::runtime_error(tr("That folder does not exist."));
        }
        const auto oldConfig = config;
        if (next.empty()) config.erase("iso_library_dir");
        else config["iso_library_dir"] = utf8(next);
        try { saveConfig(); }
        catch (...) { config = oldConfig; throw; }
    }
    // The Translate page's layout and recording preferences (launcher.json "loc_layout": {"list": the list's share of the
    // width, "detail": the line's share of the detail panel's height, "ref_volume": the reference's volume while
    // recording, 0..1}). Each value falls back to the page's default on its own.
    double locLayout(const char* key, double fallback) const {
        if (!config.contains("loc_layout") || !config.at("loc_layout").is_object()) return fallback;
        const json& j = config.at("loc_layout");
        return j.contains(key) && j.at(key).is_number() ? j.at(key).get<double>() : fallback;
    }
    void setLocLayout(const char* key, double value) {
        if (!config.contains("loc_layout") || !config.at("loc_layout").is_object()) config["loc_layout"] = json::object();
        config["loc_layout"][key] = std::round(value * 1000.0) / 1000.0;
        try { saveConfig(); }
        catch (...) {}
    }
    // Manifests are parsed again only when they change (Sly 1's lists every file: the pages ask every second).
    Installation cachedInstallation(const fs::path& dir, GameId game) const {
        std::error_code ec;
        const auto file = dir / "installation.json";
        const auto stamp = fs::last_write_time(file, ec);
        const auto size = ec ? 0 : fs::file_size(file, ec);
        std::lock_guard lock(m_cacheMutex);
        for (auto& c : m_cache)
            if (c.file == file && c.stamp == stamp && c.size == size && c.value.game == game) return c.value;
        Installation in = readInstallation(dir, game);
        std::erase_if(m_cache, [&](const auto& c) { return c.file == file; });
        m_cache.push_back({file, stamp, size, in});
        return in;
    }
    struct CacheEntry {
        fs::path file;
        fs::file_time_type stamp;
        uintmax_t size;
        Installation value;
    };
    bool m_saveRootMissing = false;
    mutable std::mutex m_cacheMutex;
    mutable std::vector<CacheEntry> m_cache;
    // The game's original folder (installations/<game>): its first installed region.
    fs::path baseDir(GameId game) const { return gameDataDirectory(locations, game); }
    // ---- Where games install. Default: the profile's installations folder (baseDir's parent), as always. Settings >
    // Games "Install games to" (launcher.json "install_dir") picks another folder, e.g. another drive: new installs go
    // to <that folder>/SafeHouse/<game>[-<region>]. Every installation outside the default folder is remembered in
    // launcher.json "install_paths" ({"sly2": [dir, ...]}), so it is found wherever it is, also after the setting
    // changes again or when its drive was away for a while.
    fs::path defaultInstallRoot() const { return locations.data.parent_path(); }
    // The folder a chosen folder installs into: <chosen>/SafeHouse, unless the chosen folder is the default one, is
    // itself called SafeHouse or already holds SafeHouse installations.
    fs::path installRootFor(const fs::path& chosen) const {
        const fs::path c = fs::absolute(chosen).lexically_normal();
        const auto same = [](const fs::path& a, const fs::path& b) { return folders::detail::comparable(a) == folders::detail::comparable(b); };
        if (same(c, defaultInstallRoot()) || folders::detail::comparable(c.filename()) == folders::detail::comparable(brand::userFolder)) return c;
        std::error_code ec;
        for (GameId g : {GameId::Sly1, GameId::Sly2, GameId::Sly3})
            if (fs::is_regular_file(c / cane::game(g).key / "installation.json", ec)) return c;
        for (const char* name : {"sly3-pal", "sly3-usa"})   // (the folders of the Sly 3 preview builds)
            if (fs::is_regular_file(c / name / "installation.json", ec)) return c;
        return c / brand::userFolder;
    }
    bool customInstallRoot() const {
        return config.contains("install_dir") && config.at("install_dir").is_string() && !config.at("install_dir").get<std::string>().empty();
    }
    fs::path installRoot() const { return customInstallRoot() ? path(config.at("install_dir").get<std::string>()) : defaultInstallRoot(); }
    // chosen: the folder picked (installRootFor() makes the install root); empty: back to the default.
    void setInstallRoot(const fs::path& chosen) {
        const auto previous = config;
        if (chosen.empty()) config.erase("install_dir");
        else {
            const fs::path root = installRootFor(chosen);
            checkWritableFolder(root);
            if (folders::detail::comparable(root) == folders::detail::comparable(defaultInstallRoot())) config.erase("install_dir");
            else config["install_dir"] = utf8(root);
        }
        try {
            saveConfig();
        } catch (...) {
            config = previous;
            throw;
        }
    }
    // The install root must be able to take files: a write test in it, or in its nearest existing parent folder when
    // it is not there yet (permission bits alone do not tell, e.g. a read-only mount or a protected drive). Nothing
    // else is created here; the first install makes the folder.
    static void checkWritableFolder(const fs::path& root) {
        std::error_code ec;
        fs::path where = fs::absolute(root).lexically_normal();
        while (!fs::exists(where, ec) && where.has_relative_path()) where = where.parent_path();
        if (!fs::is_directory(where, ec)) throw std::runtime_error(tr("That folder does not exist."));
        const fs::path probe = where / ".safehouse-write-test";
        bool ok = false;
        {
            std::ofstream out(probe, std::ios::binary | std::ios::trunc);
            ok = out && (out << "safehouse") && (out.flush(), bool(out));
        }
        fs::remove(probe, ec);
        if (!ok) throw std::runtime_error(tr("SafeHouse cannot write to that folder. Choose another one."));
    }
    // ---- Where the saves are kept (Settings > Games "Keep saves in", launcher.json "user_dir"; 2026-11-25). The user
    // folder (locations.user: Sly 1's Saves, Settings.ini and Mods, <game>/ for the later games, Debug Mode.ini, the
    // Collection menu) is the profile's own by default; another one, e.g. on the phone storage, lets the player copy
    // saves in and out with a file manager or a computer. Every game gets it through --user-dir (userDir()). The
    // launcher's own files (launcher.json, logs) stay in locations.config. A chosen folder that is not there at start
    // (a drive that is away) leaves the default in use for that session (saveRootMissing(); Settings says so).
    static constexpr const char* saveFolderName = "SafeHouse Saves";
    static constexpr const char* saveFolderMarker = ".safehouse-saves";
    bool customSaveRoot() const { return config.contains("user_dir") && config.at("user_dir").is_string() && !config.at("user_dir").get<std::string>().empty(); }
    fs::path chosenSaveRoot() const { return customSaveRoot() ? path(config.at("user_dir").get<std::string>()) : defaultUser; }
    fs::path saveRoot() const { return locations.user; }
    bool saveRootMissing() const { return m_saveRootMissing; }
    // The folder a chosen folder keeps the saves in: <chosen>/SafeHouse Saves, unless the chosen folder is the default
    // one, is itself called that or holds a SafeHouse save folder already (its marker file, written by a move).
    fs::path saveRootFor(const fs::path& chosen) const {
        const fs::path c = fs::absolute(chosen).lexically_normal();
        const auto same = [](const fs::path& a, const fs::path& b) { return folders::detail::comparable(a) == folders::detail::comparable(b); };
        std::error_code ec;
        if (same(c, defaultUser) || same(c.filename(), path(saveFolderName)) || fs::is_regular_file(c / saveFolderMarker, ec)) return c;
        return c / saveFolderName;
    }
    // locations.user from launcher.json "user_dir" (the constructor; after a move or a switch).
    void applySaveRoot() {
        m_saveRootMissing = false;
        locations.user = defaultUser;
        if (!customSaveRoot()) return;
        std::error_code ec;
        const fs::path chosen = chosenSaveRoot();
        if (fs::is_directory(chosen, ec)) {
            locations.user = chosen;
            fs::create_directories(chosen / "Saves", ec);
        } else
            m_saveRootMissing = true;
    }
    // Something of the player's in a save folder (more than the marker, the launcher's own files and empty folders).
    bool saveFolderHasFiles(const fs::path& root) const {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            if (it.depth() == 0 && launcherOwned(it->path().filename(), root)) {
                it.disable_recursion_pending();
                continue;
            }
            if (it->is_regular_file(ec) && it->path().filename() != saveFolderMarker) return true;
        }
        return false;
    }
    // The launcher's own files in the default user folder (on Linux and Android it is also the configuration folder):
    // they never move with the saves. Locks and unfinished copies neither.
    bool launcherOwned(const fs::path& name, const fs::path& root) const {
        const std::string n = utf8(name);
        for (const char* suffix : {".lock", ".staging", ".previous", ".broken", ".safehouse-copy"})
            if (n.size() >= std::strlen(suffix) && n.compare(n.size() - std::strlen(suffix), std::string::npos, suffix) == 0) return true;
        if (n == ".safehouse-write-test") return true;
        if (folders::detail::comparable(root) != folders::detail::comparable(locations.config)) return false;
        for (const char* own : {"launcher.json", "logs", "folder-upgrade.json", "update-result.json"})
            if (n == own) return true;
        return false;
    }
    // Switches to another save folder (chosen: what saveRootFor() made; empty: the default). move: the current save
    // folder's files are copied there first, each one read back and compared; a file of the same name already there
    // with other contents is first put aside in "<target>/Replaced <date>/" (nothing of the player's is overwritten).
    // Only when every file is copied and checked is launcher.json changed, and only then are the old copies removed
    // (the launcher's own files stay). A failure or Cancel leaves the setting as it was and takes back what it did in
    // the target. Without move: only the setting (the saves already in that folder are used; the current ones stay).
    // Runs on a job thread: locations.user changes later, on the UI thread (applySaveRoot()), so the pages never read
    // it while it changes. Returns the folder now in use.
    fs::path setSaveRoot(const fs::path& chosen, bool move, const std::atomic<bool>& cancel, const LogFunction& log) {
        const fs::path source = fs::absolute(saveRoot()).lexically_normal();
        const fs::path target = chosen.empty() ? defaultUser : fs::absolute(chosen).lexically_normal();
        const auto inside = [](const fs::path& a, const fs::path& b) {  // a inside (or equal to) b
            const auto x = folders::detail::comparable(a), y = folders::detail::comparable(b);
            return x == y || (x.size() > y.size() && x.compare(0, y.size(), y) == 0 && (x[y.size()] == '/' || y.back() == '/'));
        };
        if (inside(target, source) && inside(source, target)) {
            // (the folder in use already: only the setting, e.g. a chosen folder on a drive that was away and is back)
            if (move) throw std::runtime_error(tr("Your saves are already in that folder."));
            const auto previous = config;
            if (folders::detail::comparable(target) == folders::detail::comparable(defaultUser)) config.erase("user_dir");
            else config["user_dir"] = utf8(target);
            try {
                saveConfig();
            } catch (...) {
                config = previous;
                throw;
            }
            return target;
        }
        if (move && (inside(target, source) || inside(source, target)))
            throw std::runtime_error(tr("Choose a folder outside the current save folder."));
        checkWritableFolder(target);
        std::error_code ec;
        struct File { fs::path rel; uintmax_t size; };
        std::vector<File> files;
        std::vector<fs::path> dirs;
        uintmax_t total = 0;
        if (move) {
            for (fs::recursive_directory_iterator it(source, ec), end; !ec && it != end; it.increment(ec)) {
                if (it.depth() == 0 && launcherOwned(it->path().filename(), source)) {
                    it.disable_recursion_pending();
                    continue;
                }
                const fs::path rel = it->path().lexically_relative(source);
                if (it->is_directory(ec)) dirs.push_back(rel);
                else if (it->is_regular_file(ec) && rel != fs::path(saveFolderMarker)) {
                    files.push_back({rel, it->file_size(ec)});
                    total += files.back().size;
                }
            }
            if (ec) throw std::runtime_error(trf("Copy failed: %s", utf8(source).c_str()));
            fs::path probe = target;
            while (!fs::exists(probe, ec) && probe.has_relative_path()) probe = probe.parent_path();
            if (const auto space = fs::space(probe, ec); !ec && space.available < total + (16ull << 20))
                throw std::runtime_error(trf("Not enough free space there: your saves need %s.", aboutGb(total).c_str()));
        }
        log("Save folder: " + utf8(source) + " -> " + utf8(target) + (move ? " (moving " + std::to_string(files.size()) + " files)" : ""));
        fs::create_directories(target);
        // (the marker names a chosen save folder; the profile's own folder needs none)
        const bool hadMarker = fs::exists(target / saveFolderMarker, ec) ||
                               folders::detail::comparable(target) == folders::detail::comparable(defaultUser);
        // What to take back on a failure: the files made in the target, the ones put aside (from, to).
        std::vector<fs::path> made;
        std::vector<std::pair<fs::path, fs::path>> asideFiles;
        fs::path aside;
        const auto sameBytes = [](const fs::path& a, const fs::path& b) {
            std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
            if (!x || !y) return false;
            char bx[1 << 16], by[1 << 16];
            while (true) {
                x.read(bx, sizeof(bx));
                y.read(by, sizeof(by));
                if (x.gcount() != y.gcount() || std::memcmp(bx, by, size_t(x.gcount())) != 0) return false;
                if (!x || !y) return !x && !y;
            }
        };
        try {
            if (move) {
                for (const auto& d : dirs) fs::create_directories(target / d);
                uintmax_t done = 0;
                for (const auto& f : files) {
                    if (cancel) throw std::runtime_error("Cancelled");
                    const fs::path from = source / f.rel, to = target / f.rel;
                    if (fs::exists(to, ec)) {
                        if (fs::is_regular_file(to, ec) && sameBytes(from, to)) {
                            done += f.size;
                            continue;
                        }
                        if (aside.empty()) {
                            char stamp[32];
                            const std::time_t t = std::time(nullptr);
                            std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H%M%S", std::localtime(&t));
                            aside = target / (std::string("Replaced ") + stamp);
                        }
                        fs::create_directories((aside / f.rel).parent_path());
                        fs::rename(to, aside / f.rel);
                        asideFiles.emplace_back(to, aside / f.rel);
                    }
                    fs::path temp = to;
                    temp += ".safehouse-copy";
                    fs::create_directories(to.parent_path());
                    fs::copy_file(from, temp, fs::copy_options::overwrite_existing);
                    made.push_back(temp);
                    if (!sameBytes(from, temp)) throw std::runtime_error(trf("Copy failed: %s", utf8(from).c_str()));
                    fs::last_write_time(temp, fs::last_write_time(from, ec), ec);   // (the saves keep their dates)
                    fs::rename(temp, to);
                    made.back() = to;
                    done += f.size;
                    log(json({{"stage", "saves"}, {"completed", done}, {"total", total}, {"item", utf8(f.rel)}}).dump());
                }
            }
            if (!hadMarker) {
                std::ofstream(target / saveFolderMarker) << "SafeHouse saves (Sly 1: Saves; Sly 2 / Sly 3: sly2/Saves, sly3/Saves)\n";
                made.push_back(target / saveFolderMarker);
            }
            const auto previous = config;
            if (folders::detail::comparable(target) == folders::detail::comparable(defaultUser)) config.erase("user_dir");
            else config["user_dir"] = utf8(target);
            try {
                saveConfig();
            } catch (...) {
                config = previous;
                throw;
            }
        } catch (...) {
            for (auto it = made.rbegin(); it != made.rend(); ++it) fs::remove(*it, ec);
            for (auto it = asideFiles.rbegin(); it != asideFiles.rend(); ++it) fs::rename(it->second, it->first, ec);
            if (!aside.empty()) fs::remove_all(aside, ec);
            for (auto it = dirs.rbegin(); it != dirs.rend(); ++it)
                if (fs::is_empty(target / *it, ec)) fs::remove(target / *it, ec);
            throw;
        }
        if (move) {
            // (only now: every file is in the new folder, checked, and launcher.json points there)
            size_t left = 0;
            for (const auto& f : files)
                if (!fs::remove(source / f.rel, ec) && ec) ++left;
            for (auto it = dirs.rbegin(); it != dirs.rend(); ++it)
                if (fs::is_empty(source / *it, ec)) fs::remove(source / *it, ec);
            fs::remove(source / saveFolderMarker, ec);
            if (folders::detail::comparable(source) != folders::detail::comparable(defaultUser) && fs::is_empty(source, ec)) fs::remove(source, ec);
            if (left) log(std::to_string(left) + " old file(s) could not be removed from " + utf8(source));
            log(json({{"stage", "saves-moved"}, {"completed", 1}, {"total", 1}}).dump());
        }
        return target;
    }
    std::vector<fs::path> rememberedInstallPaths(GameId game) const {
        std::vector<fs::path> out;
        const char* key = cane::game(game).key;
        if (config.contains("install_paths") && config.at("install_paths").is_object() && config.at("install_paths").contains(key) &&
            config.at("install_paths").at(key).is_array())
            for (const auto& v : config.at("install_paths").at(key))
                if (v.is_string() && !v.get<std::string>().empty()) out.push_back(path(v.get<std::string>()));
        return out;
    }
    void forgetInstallPath(GameId game, const fs::path& dir) {
        const char* key = cane::game(game).key;
        if (!config.contains("install_paths") || !config["install_paths"].is_object() || !config["install_paths"].contains(key) ||
            !config["install_paths"][key].is_array())
            return;
        auto& list = config["install_paths"][key];
        const auto target = folders::detail::comparable(fs::absolute(dir));
        for (size_t i = list.size(); i-- > 0;)
            if (list[i].is_string() && folders::detail::comparable(path(list[i].get<std::string>())) == target) list.erase(i);
        if (list.empty()) config["install_paths"].erase(key);
        if (config["install_paths"].empty()) config.erase("install_paths");
    }
    // Remembers an installation outside the default folder (one inside it is found by name anyway).
    void rememberInstallPath(GameId game, const fs::path& dir) {
        forgetInstallPath(game, dir);
        const fs::path d = fs::absolute(dir).lexically_normal();
        if (folders::detail::comparable(d.parent_path()) == folders::detail::comparable(defaultInstallRoot())) return;
        if (!config.contains("install_paths") || !config["install_paths"].is_object()) config["install_paths"] = json::object();
        auto& list = config["install_paths"][cane::game(game).key];
        if (!list.is_array()) list = json::array();
        list.push_back(utf8(d));
    }
    // Every installed region of a game: the original folder, then installations/<game>-<region> in the order of
    // knownRegions(), then the same names in the chosen install folder, then the remembered installations elsewhere.
    // A folder whose installation.json is missing is not an installation; one that cannot be read still is (it needs
    // repair). Staging / previous folders and locks use a '.' and are never listed. A region found twice is listed
    // once (the first one wins).
    std::vector<Installation> installations(GameId game) const {
        std::vector<Installation> out;
        if (!installable(game)) return out;
        std::error_code ec;
        const fs::path base = baseDir(game);
        if (fs::is_regular_file(base / "installation.json", ec)) out.push_back(cachedInstallation(base, game));
        const std::string prefix = std::string(cane::game(game).key) + "-";
        std::vector<std::string> seen{folders::detail::comparable(base)};
        auto consider = [&](const fs::path& dir, const std::string& regionFromName) {
            const auto id = folders::detail::comparable(dir);
            if (std::find(seen.begin(), seen.end(), id) != seen.end()) return;
            seen.push_back(id);
            if (!fs::is_regular_file(dir / "installation.json", ec)) return;
            Installation in = cachedInstallation(dir, game);
            if (in.region.empty() && !regionFromName.empty()) in.region = regionFromName, in.release = regionName(regionFromName);
            // (a region already in the original folder wins; the duplicate is not listed)
            if (out.empty() || std::none_of(out.begin(), out.end(), [&](const Installation& o) { return o.region == in.region; }))
                out.push_back(in);
        };
        if (game == GameId::Sly3) consider(base.parent_path() / "sly3-pal", "europe");   // (the preview builds' name)
        for (const auto& r : knownRegions(game)) consider(base.parent_path() / (prefix + r.key), r.key);
        if (customInstallRoot()) {
            const fs::path root = installRoot();
            consider(root / cane::game(game).key, {});
            if (game == GameId::Sly3) consider(root / "sly3-pal", "europe");
            for (const auto& r : knownRegions(game)) consider(root / (prefix + r.key), r.key);
        }
        for (const auto& dir : rememberedInstallPaths(game)) {
            std::string fromName;
            for (const auto& r : knownRegions(game))
                if (utf8(dir.filename()) == prefix + r.key) fromName = r.key;
            consider(dir, fromName);
        }
        if (!out.empty() && out[0].region.empty()) out[0].release = tr("Unknown region");
        return out;
    }
    std::optional<Installation> installation(GameId game, const std::string& region) const {
        for (auto& in : installations(game))
            if (in.region == region) return in;
        return std::nullopt;
    }
    // The region the launcher plays: the one chosen last (launcher.json "regions"), else the first playable one.
    std::string selectedRegion(GameId game) const {
        const auto all = installations(game);
        const char* key = cane::game(game).key;
        if (config.contains("regions") && config.at("regions").contains(key) && config.at("regions").at(key).is_string()) {
            const auto chosen = config.at("regions").at(key).get<std::string>();
            for (const auto& in : all)
                if (in.region == chosen) return chosen;
        }
        for (const auto& in : all)
            if (in.current) return in.region;
        return all.empty() ? std::string{} : all[0].region;
    }
    void setSelectedRegion(GameId game, const std::string& region) {
        const char* key = cane::game(game).key;
        if (config.contains("regions") && config["regions"].contains(key) && config["regions"][key] == region) return;
        if (!config.contains("regions")) config["regions"] = json::object();
        config["regions"][cane::game(game).key] = region;
        saveConfig();
    }
    // Where a region installs: its existing folder; else, in the install folder (installRoot()), <game> when that is
    // free (the default folder: when the game has no installation there) or <game>-<region>.
    fs::path regionDir(GameId game, const std::string& region) const {
        if (auto in = installation(game, region)) return in->dir;
        return newRegionDir(game, region, installRoot());
    }
    fs::path newRegionDir(GameId game, const std::string& region, const fs::path& root) const {
        std::error_code ec;
        const fs::path base = root / cane::game(game).key;
        if (folders::detail::comparable(root) == folders::detail::comparable(defaultInstallRoot())) {
            if (!fs::exists(base / "installation.json", ec)) return base;
        } else if (!fs::exists(base, ec) || (fs::is_directory(base, ec) && fs::is_empty(base, ec)))
            return base;
        return root / (std::string(cane::game(game).key) + "-" + region);
    }
    // The selected region's folder (the game's original folder when nothing is installed).
    fs::path dataDir(GameId game) const {
        if (game == GameId::Hackpack) return hackpackDir();
        const auto region = selectedRegion(game);
        if (auto in = installation(game, region)) return in->dir;
        return baseDir(game);
    }
    // Bentley's Hackpack has one release, so no region folders: where it is installed (the default folder, the install
    // folder, a remembered one), else where it installs: installRoot().
    fs::path hackpackDir() const {
        std::error_code ec;
        const char* key = cane::game(GameId::Hackpack).key;
        std::vector<fs::path> places{baseDir(GameId::Hackpack)};
        if (customInstallRoot()) places.push_back(installRoot() / key);
        for (const auto& dir : rememberedInstallPaths(GameId::Hackpack)) places.push_back(dir);
        for (const auto& dir : places)
            if (fs::is_regular_file(dir / "installation.json", ec)) return dir;
        return installRoot() / key;
    }
    fs::path userDir(GameId game) const { return gameUserDirectory(locations, game); }
    // The game selected in the sidebar when the launcher last closed.
    GameId lastGame() const {
        if (config.contains("last_game"))
            if (auto id = gameFromKey(config.at("last_game").get<std::string>())) return *id;
        return GameId::Sly1;
    }
    void setLastGame(GameId game) {
        if (lastGame() == game && (config.contains("last_game") || game == GameId::Sly1)) return;
        config["last_game"] = cane::game(game).key;
        saveConfig();
    }
    // The game's runtime program is next to the launcher (or in the custom
    // runtime folder).
    bool runtimeAvailable(GameId game) const {
#if defined(CANE_HACKPACK)
        if (game == GameId::Hackpack) return hackpackRuntimeAvailable();
#endif
        const char* runtime = cane::game(game).runtime;
        std::error_code ec;
        return runtime && fs::is_regular_file(tools / executableName(runtime), ec);
    }
    // The installation manifest matches this launcher's asset format.
    bool assetsInstalled(GameId game) const {
#if defined(CANE_HACKPACK)
        if (game == GameId::Hackpack) return !hackpackLicense().empty();
#endif
        auto in = installation(game, selectedRegion(game));
        return in && in->current;
    }
    // Files from an older or damaged installation are present.
    bool needsRepair(GameId game) const {
        auto in = installation(game, selectedRegion(game));
        return in && !in->current;
    }
    // The selected installation is valid but in an older asset format: an update changed the game's file format.
    bool needsReextract(GameId game) const {
        auto in = installation(game, selectedRegion(game));
        return in && in->outdated;
    }
    fs::path binary(const std::string& name) const {
        auto p = tools / executableName(name);
        if (!fs::is_regular_file(p))
            throw std::runtime_error("Missing bundled program: " + utf8(p));
        return p;
    }
    // Ready to play: current assets and the runtime program. Sly 1 by default.
    bool installed(GameId game = GameId::Sly1) const {
        return assetsInstalled(game) && runtimeAvailable(game);
    }
    static const char* isoKey(GameId game) {
        return game == GameId::Sly1 ? "iso_path" : game == GameId::Sly3 ? "sly3_iso_path" : "sly2_iso_path";
    }
    // The disc image a region was installed from: launcher.json "region_isos", the pre-region keys (for the game's
    // original folder), then the installation's manifest. Region "" = the selected one.
    std::string rememberedIso(GameId game = GameId::Sly1, std::string region = {}) const {
        if (region.empty()) region = selectedRegion(game);
        const char* key = cane::game(game).key;
        if (config.contains("region_isos") && config.at("region_isos").contains(key) && config.at("region_isos").at(key).is_object() &&
            config.at("region_isos").at(key).contains(region) && config.at("region_isos").at(key).at(region).is_string())
            return config.at("region_isos").at(key).at(region).get<std::string>();
        const auto in = installation(game, region);
        if ((!in || in->dir == baseDir(game)) && config.contains(isoKey(game))) return config.at(isoKey(game)).get<std::string>();
        return in ? in->iso : std::string{};
    }
    void install(const std::string& iso, const std::atomic<bool>& cancel, const LogFunction& log) {
        install(iso, GameId::Sly1, cancel, log);
    }
    // A failure's hint (the tag platform/safe_paths.h puts into a converter / extractor error), the tag removed from
    // `reason`: path too long -> a shorter folder; access denied -> antivirus / Controlled folder access / permissions;
    // a file in use -> antivirus / OneDrive / try again; disk full -> space.
    static std::string withInstallHint(std::string reason) {
        struct HINT { const char* tag; const char* text; };
        static const HINT s_ahint[] = {
            {"[path-too-long]", N_("The installation folder's path is too long for Windows. Choose a shorter installation folder (for "
                                   "example C:\\Games) in Settings > Games, or move the SafeHouse folder closer to the drive's root.")},
            {"[access-denied]", N_("Windows refused to write the file. Check that your antivirus or Windows Security's Controlled folder "
                                   "access is not blocking SafeHouse, and that the folder is not read-only, then try again.")},
            {"[file-in-use]", N_("Another program kept a file open (an antivirus, OneDrive or the search indexer). Try again, or choose an "
                                 "installation folder outside OneDrive.")},
            {"[disk-full]", N_("The drive is full. Free some space or choose another installation folder.")},
        };
        std::string hint;
        for (const HINT& h : s_ahint)
            for (std::size_t at; (at = reason.find(h.tag)) != std::string::npos;) {
                reason.erase(at > 0 && reason[at - 1] == ' ' ? at - 1 : at, std::strlen(h.tag) + (at > 0 && reason[at - 1] == ' ' ? 1 : 0));
                if (hint.empty()) hint = tr(h.text);
            }
        return hint.empty() ? reason : reason + "\n\n" + hint;
    }
    // The install page's note when the folder a new install goes to has a long path (Windows' 260-character limit:
    // a Sly 2 installation adds about 110 characters; SafeHouse handles longer paths, other tools may not). "" when short.
    std::string longInstallPathNote(GameId game) const {
        const fs::path dir = fs::absolute(regionDir(game, "usa"));
        const std::size_t n = paths::pathUnits(dir);
        if (n <= 150) return {};
        return trf("The installation folder's path is long (%d characters): %s. If the installation fails, choose a shorter "
                   "installation folder in Settings > Games, e.g. C:\\Games.", int(n), utf8(dir).c_str());
    }
#if defined(CANE_HACKPACK)
    // Bentley's Hackpack (CANE_BUILD_BENTLEY; Bentley-Release/notes/LAUNCHER.md): a regular game of the launcher in
    // builds that have it. It installs from the PSN .pkg + .rap or an RPCS3 game folder (not a disc image, so games.h's
    // installable() stays false for it). A PS3 constants file can still be passed with the command-line --keys option.
    fs::path hackpackKeyFile() const { return locations.config / "keys" / "ps3-keys.txt"; }
    // The translated text for a key file problem (hp::KeyFile::check): what the file is and what is needed; a parse
    // problem names the line and the constant, never a value.
    static std::string hackpackKeyProblemText(const hp::KeyFileProblem& p) {
        using K = hp::KeyFileProblem;
        const char* f = p.file.c_str();
        const std::string hint = std::string(" ") + tr("The PS3 key file is a small text file (ps3-keys.txt) with one PS3 constant per line, "
                                                       "like RAP_KEY = <32 hex digits>. It is not the game's .pkg or .rap.");
        switch (p.kind) {
        case K::None: return {};
        case K::Unreadable: return trf("Can't read \"%s\".", f);
        case K::Empty: return trf("\"%s\" is empty, so it isn't the PS3 key file.", f) + hint;
        case K::TooBig:
            return trf("\"%s\" is too big to be the PS3 key file (%s).", f, (std::to_string((p.size + (1u << 20) - 1) >> 20) + " MB").c_str()) + hint;
        case K::Pkg: return trf("\"%s\" is a game package (.pkg), not the PS3 key file.", f) + hint;
        case K::Rap: return trf("\"%s\" is a license file (.rap), not the PS3 key file: keep it beside the .pkg.", f) + hint;
        case K::Edat:
        case K::Self:
        case K::Psarc: return trf("\"%s\" is one of the game's encrypted files, not the PS3 key file.", f) + hint;
        case K::DiscImage: return trf("\"%s\" is a disc image, not the PS3 key file.", f) + hint;
        case K::Archive: return trf("\"%s\" is an archive (.zip, .7z, .rar). Unpack it and choose the key file inside.", f) + hint;
        case K::Binary: return trf("\"%s\" isn't a text file, so it isn't the PS3 key file.", f) + hint;
        case K::NoConstants: return trf("\"%s\" has no lines like RAP_KEY = <32 hex digits>, so it isn't the PS3 key file.", f) + hint;
        case K::BadHex: return trf("\"%s\", line %d (%s): the value must be hex digits (0-9, A-F).", f, p.line, p.name.c_str());
        case K::OddHex: return trf("\"%s\", line %d (%s): the value has an odd number of hex digits.", f, p.line, p.name.c_str());
        case K::WrongSize:
            return trf("\"%s\", line %d (%s): the value has %d bytes; it needs %d.", f, p.line, p.name.c_str(), int(p.got), int(p.need));
        case K::Missing: return trf("\"%s\" lacks these PS3 constants: %s.", f, p.missing.c_str());
        }
        return {};
    }
    // Checks the chosen key file (hp::KeyFile::check: size, kind, every line, the constants the Hackpack needs) and only
    // then copies it to hackpackKeyFile() (owner-only on Unix; through a temporary file, so a failed copy leaves the
    // old one). A wrong file throws the translated text and is never copied: a user once picked the game's 1.95 GB .pkg.
    void setHackpackKeyFile(const fs::path& chosen) {
        const fs::path dst = hackpackKeyFile();
        const hp::KeyFile base = hp::KeyFile::builtin();   // (a file of only some constants is fine over the built-in ones)
        if (const auto p = hp::KeyFile::check(chosen, nullptr, utf8(chosen.filename()), hackpackBuiltinKeys() ? &base : nullptr))
            throw std::runtime_error(hackpackKeyProblemText(p));
        std::error_code ec;
        if (fs::equivalent(chosen, dst, ec)) return;
        fs::create_directories(dst.parent_path());
        fs::path tmp = dst;
        tmp += ".new";
        fs::copy_file(chosen, tmp, fs::copy_options::overwrite_existing);
        fs::permissions(tmp, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ec);
        std::lock_guard lock(m_hpKeyMutex);
        fs::rename(tmp, dst);
        m_hpKeyStamp = {};
        m_hpKeyNote.clear();
    }
    static constexpr bool hackpackBuiltinKeys() { return hp::KeyFile::hasBuiltin(); }
    // Restore the built-in constants if an older launcher saved an invalid override.
    bool hackpackOwnKeys() {
        std::lock_guard lock(m_hpKeyMutex);
        const fs::path keyFile = hackpackKeyFile();
        std::error_code ec;
        if (!fs::is_regular_file(keyFile, ec)) return m_hpKeyStamp = {}, false;
        const KeyStamp stamp{fs::file_size(keyFile, ec), static_cast<long long>(fs::last_write_time(keyFile, ec).time_since_epoch().count()), true};
        if (stamp.size == m_hpKeyStamp.size && stamp.time == m_hpKeyStamp.time && m_hpKeyStamp.known) return m_hpKeyStamp.ok;
        const hp::KeyFile base = hp::KeyFile::builtin();
        const auto p = hp::KeyFile::check(keyFile, nullptr, "ps3-keys.txt", hackpackBuiltinKeys() ? &base : nullptr);
        m_hpKeyStamp = stamp;
        m_hpKeyStamp.ok = !p;
        if (p && p.kind != hp::KeyFileProblem::Unreadable) {
            m_hpKeyNote = trf("The saved PS3 key file was not usable and was removed: %s", hackpackKeyProblemText(p).c_str());
            fs::remove(keyFile, ec);
            m_hpKeyStamp = {};
        }
        return m_hpKeyStamp.ok;
    }
    std::string takeHackpackKeyNote() {
        std::lock_guard lock(m_hpKeyMutex);
        return std::exchange(m_hpKeyNote, {});
    }
    struct KeyStamp {
        std::uintmax_t size = 0;
        long long time = 0;
        bool known = false, ok = false;
    };
    KeyStamp m_hpKeyStamp;          // (the last check of the saved key file; the page and an install job ask)
    std::string m_hpKeyNote;
    std::mutex m_hpKeyMutex;
    // "full" / "trial" from the installation's manifest, "" when it is not installed
    std::string hackpackLicense() const {
        try {
            const auto m = readJson(hackpackDir() / "installation.json");
            if (m.value("game", std::string{}) == "hackpack") return m.value("license", std::string{"trial"});
        } catch (...) {
        }
        return {};
    }
    // Play: Bentley-Release beside the launcher (a CANE_BUILD_BENTLEY build), the launcher's runtime contract
    // (--data-dir installations/hackpack --user-dir <profile>/hackpack). games.h keeps the Hackpack's runtime unset (the
    // builds without it say "in development"); runtimeAvailable / assetsInstalled / play answer for it here.
    bool hackpackRuntimeAvailable() const {
        std::error_code ec;
        return fs::is_regular_file(tools / executableName("Bentley-Release"), ec);
    }
    // the installation's asset version (0 when not installed) and the source it was installed from ("" if gone)
    int hackpackInstalledVersion() const {
        try {
            const auto m = readJson(hackpackDir() / "installation.json");
            if (m.value("game", std::string{}) == "hackpack" && m.contains("asset_version") && m.at("asset_version").is_number_integer())
                return m.at("asset_version").get<int>();
        } catch (...) {
        }
        return 0;
    }
    std::string hackpackInstalledSource() const {
        try {
            const auto m = readJson(hackpackDir() / "installation.json");
            const std::string p = m.contains("source") && m.at("source").is_object() ? m.at("source").value("path", std::string{}) : std::string{};
            std::error_code ec;
            if (!p.empty() && fs::exists(path(p), ec)) return p;
        } catch (...) {
        }
        return {};
    }
    // an installation in an older asset format (cane::hackpackAssetVersion): Play updates it first, in place when it
    // is from cane::hackpackUpgradableFrom on (the extractor writes only what changed), else it asks for a reinstall
    bool hackpackOutdated() const {
        const int v = hackpackInstalledVersion();
        return v > 0 && v < hackpackAssetVersion;
    }
    void playHackpack(const std::atomic<bool>& cancel, const LogFunction& log) {
        if (hackpackLicense().empty()) throw std::runtime_error(tr("Install the game with this launcher version first"));
        if (hackpackOutdated()) {
            if (hackpackInstalledVersion() < hackpackUpgradableFrom)
                throw std::runtime_error(tr("These game files are from an older SafeHouse version: reinstall the game to keep playing."));
            log("Updating the installation (asset version " + std::to_string(hackpackInstalledVersion()) + " -> " +
                std::to_string(hackpackAssetVersion) + ")");
#if defined(CANE_ANDROID)
            // (the phone / tablet apps: the picked files' copy was removed after the install; the update reads the game's
            // executable again, so the files are chosen once more and the install updates in place: hp_install.h)
            if (hackpackInstalledSource().empty() && findHackpackSource().empty())
                throw std::runtime_error("This installation needs an update: choose your .pkg + .rap (or the RPCS3 folder) again with "
                                         "\"Install from\"; it updates in place (dev)");
#endif
            installHackpack(hackpackInstalledSource(), cancel, log);
            if (hackpackOutdated()) throw std::runtime_error(tr("The game files could not be updated: reinstall the game."));
        }
        addTrophiesIfMissing(GameId::Hackpack, cancel, log);
        fs::create_directories(userDir(GameId::Hackpack));
        syncDebugMode(GameId::Hackpack);
        SpeedrunScope speedrun(*this, GameId::Hackpack);
        explainedProcess({utf8(binary("Bentley-Release")), "--data-dir", utf8(hackpackDir()), "--user-dir",
                          utf8(speedrun.userDir)}, cancel, log);
    }
#if defined(CANE_ANDROID)
    // the first install source in the app's folders on the storage (and the storage itself with All files access): an
    // RPCS3 game folder (NPUA80882), a dev_hdd0 / rpcs3 folder, or a folder with the Hackpack's .pkg; "" when none
    std::string findHackpackSource() const {
        std::error_code ec;
        auto hasPkg = [&](const fs::path& d) {
            for (auto& f : fs::directory_iterator(d, ec)) {
                std::string ext = utf8(f.path().extension());
                for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
                if (ext == ".pkg") return true;
            }
            return false;
        };
        for (const auto& [folder, kind] : android::externalFolders()) {
            const fs::path base = path(folder);
            std::vector<fs::path> bases{base};
            if (kind == "shared" || kind == "card") bases.push_back(base / "Download");
            for (const auto& b : bases) {
                for (const fs::path& c : {b / "NPUA80882", b / "dev_hdd0", b / "rpcs3" / "dev_hdd0", b / "RPCS3" / "dev_hdd0"}) {
                    if (fs::is_regular_file(c / "USRDIR" / "EBOOT.BIN", ec)) return utf8(c);
                    if (fs::is_regular_file(c / "game" / "NPUA80882" / "USRDIR" / "EBOOT.BIN", ec)) return utf8(c);
                }
                for (auto& d : fs::directory_iterator(b, ec))
                    if (d.is_directory(ec) && (utf8(d.path().filename()).find("ackpack") != std::string::npos) && hasPkg(d.path()))
                        return utf8(d.path());
                if (kind != "shared" && kind != "card" && hasPkg(b)) return utf8(b);
            }
        }
        return {};
    }
#else
    std::string findHackpackSource() const {
        const auto folder = hp::findRpcs3GameFolder();
        return folder ? utf8(*folder) : std::string{};
    }
#endif
    // source: a .pkg, the folder with the .pkg and .rap, an RPCS3 game folder, or "" (RPCS3's, found by the extractor)
    void installHackpack(const std::string& source, const std::atomic<bool>& cancel, const LogFunction& log) {
        const bool ownKeys = hackpackOwnKeys();
        const bool haveKeys = ownKeys || hackpackBuiltinKeys();
        if (const std::string note = takeHackpackKeyNote(); !note.empty()) {   // (a saved copy was removed: why)
            if (!haveKeys) throw std::runtime_error(note);
            log(note);
        }
        if (!haveKeys) throw std::runtime_error("This build needs a PS3 key file. Use --install-hackpack SOURCE --keys FILE.");
        const fs::path target = hackpackDir();
        std::vector<std::string> arguments{utf8(binary("cane-extractor")), "--game", "hackpack", "--output",
                                           utf8(target), "--require-full", "--non-interactive", "--progress=jsonl"};
        // (the user's own key file when saved; else the extractor's built-in constants)
        if (ownKeys) arguments.insert(arguments.end(), {"--keys", utf8(hackpackKeyFile())});
        std::string from = source;
#if defined(CANE_ANDROID)
        // Android: no RPCS3 to find; the files a computer put in the app's own folder on the storage (Android/data/
        // org.safehouse.android/files, no permission needed) or, with All files access, on the storage itself
        if (from.empty()) from = findHackpackSource();
        if (from.empty())
            throw std::runtime_error("No Bentley's Hackpack files were found. Choose the .pkg and .rap (or the RPCS3 game folder) "
                                     "with \"Install from files\".");
        // (the document picker's copy, files/imports/hackpack: removed after the install, as a disc image's copy)
        struct ImportCleanup {
            fs::path dir;
            ~ImportCleanup() {
                std::error_code ec;
                if (!dir.empty()) fs::remove_all(dir, ec);
            }
        } importCleanup;
        if (const char* home = std::getenv("HOME"); home && *home) {
            std::error_code ec;
            const fs::path imports = fs::weakly_canonical(path(home) / "imports" / "hackpack", ec);
            const std::string chosen = utf8(fs::weakly_canonical(path(from), ec));
            if (!imports.empty() && chosen.rfind(utf8(imports), 0) == 0 && !config.value("keep_imported_iso", false)) importCleanup.dir = imports;
        }
#endif
        if (!from.empty()) arguments.insert(arguments.end(), {"--source", from});
        std::string reason;
        const LogFunction watch = [&](const std::string& line) {
            if (!line.empty() && line.front() == '{') {
                const auto event = json::parse(line, nullptr, false);
                if (event.is_object() && event.value("stage", std::string{}) == "error") reason = event.value("item", std::string{});
            }
            log(line);
        };
        try {
            checkedProcess(arguments, tools, cancel, watch);
        } catch (...) {
            try {
                InstallationTransaction cleanup(target);
            } catch (...) {
            }
            if (cancel || reason.empty()) throw;
            throw std::runtime_error(reason);
        }
        rememberInstallPath(GameId::Hackpack, target);
        saveConfig();
    }
#endif
    // Installs a disc image into its region's folder (regionDir): the disc decides the region, so another region's
    // disc installs beside the existing ones and the same region's disc replaces (re-extracts) that one.
    void install(const std::string& iso, GameId game, const std::atomic<bool>& cancel, const LogFunction& log) {
        if (!installable(game))
            throw std::runtime_error(trf("%s cannot be installed yet", cane::game(game).title));
#if defined(CANE_MOBILE)
        // (the phone / tablet apps install only the games whose program is in the app; Sly 1's level tools run in
        // cane-extractor's own process there, cmake/sly1_pcbrx.cmake)
        if (!runtimeAvailable(game))
            throw std::runtime_error(trf("%s cannot be installed yet", cane::game(game).title));
#endif
        const DiscCheck check = checkDisc(path(iso), game);
        if (!check.ok()) throw std::runtime_error(check.message);
        const std::string region = check.region->key;
        const auto target = regionDir(game, region);
        log("Disc: " + check.label() + " -> " + utf8(target));
        std::vector<std::string> arguments{utf8(binary("cane-extractor")), "--iso", iso, "--output", utf8(target),
                                           "--non-interactive", "--progress=jsonl"};
        if (game != GameId::Sly1) arguments.insert(arguments.begin() + 1, {"--game", cane::game(game).key});
        // (Sly 2, Sly 3: the disc's languages go into the shared languages folder, langstore.h)
        if (sharesLanguages(game)) arguments.insert(arguments.end(), {"--languages-dir", utf8(languagesDir(game))});
        // The extractor's reason for a failure (its "error" progress event, else its last plain lines) replaces the bare
        // exit code in the message the install page shows.
        std::string reason;
        std::deque<std::string> lastLines;
        const LogFunction watch = [&](const std::string& line) {
            if (!line.empty() && line.front() == '{') {
                const auto event = json::parse(line, nullptr, false);
                if (event.is_object() && event.value("stage", std::string{}) == "error") reason = event.value("item", std::string{});
            } else if (!line.empty() && line.rfind("crash: ", 0) != 0 && line.rfind("hang: ", 0) != 0) {
                lastLines.push_back(line);
                if (lastLines.size() > 2) lastLines.pop_front();
            }
            log(line);
        };
        try {
            checkedProcess(arguments, tools, cancel, watch);
        } catch (...) {
            // The extractor may be terminated without running destructors.
            // Acquire its released lock before discarding incomplete staging.
            try {
                InstallationTransaction cleanup(target);
            } catch (...) {
            }
            if (cancel || (reason.empty() && lastLines.empty())) throw;
            // (a crash keeps its own message and report, process.h ProcessFailure: not its stack's last lines)
            try {
                throw;
            } catch (const ProcessFailure& failure) {
                if (failure.crashed) throw;
            } catch (...) {
            }
            if (reason.empty()) {
                // (no error event: the exit code, then what the extractor said last)
                try {
                    throw;
                } catch (const std::exception& e) {
                    reason = e.what();
                } catch (...) {
                }
                for (const auto& line : lastLines) reason += (reason.empty() ? "" : " ") + line;
            }
            throw std::runtime_error(withInstallHint(reason));
        }
        if (target == baseDir(game)) config[isoKey(game)] = iso;
        rememberInstallPath(game, target);
        if (!config.contains("region_isos")) config["region_isos"] = json::object();
        if (!config["region_isos"].contains(cane::game(game).key) || !config["region_isos"][cane::game(game).key].is_object())
            config["region_isos"][cane::game(game).key] = json::object();
        config["region_isos"][cane::game(game).key][region] = iso;
        if (!config.contains("regions")) config["regions"] = json::object();
        config["regions"][cane::game(game).key] = region;
        saveConfig();
#if defined(CANE_ANDROID) || defined(CANE_IOS)
        // Android: the document picker copied the disc image into the app (files/imports, native_dialog.h); once the game is
        // installed that copy only takes space (2.7 GB for Sly 2), unless Settings > Games "Keep imported disc images" is on.
        // Only a file inside files/imports is ever removed; a re-extract asks for the disc image again. (iOS: Documents/imports)
        if (!config.value("keep_imported_iso", false)) {
            std::error_code ec;
#if defined(CANE_IOS)
            const fs::path imports = fs::weakly_canonical(path(cane::ios::importsDirectory()), ec);
#else
            const char* home = std::getenv("HOME");
            const fs::path imports = home && *home ? fs::weakly_canonical(path(home) / "imports", ec) : fs::path{};
#endif
            const fs::path file = fs::weakly_canonical(path(iso), ec);
            if (!imports.empty() && !ec && file.parent_path() == imports && fs::is_regular_file(file, ec) && fs::remove(file, ec))
                log("Removed the app's copy of the disc image (" + utf8(file.filename()) + ")");
        }
#endif
    }
    // Removes the selected region's installed files. Saves and settings are kept.
    void uninstall(GameId game) {
        const auto target = fs::absolute(dataDir(game));
        auto lock = target;
        lock += ".lock";
        FileLock guard(lock);
        for (const char* suffix : {"", ".previous", ".staging"}) {
            auto p = target;
            p += suffix;
            fs::remove_all(paths::longPath(p));   // (\\?\: the files can be deeper than Windows' MAX_PATH)
        }
        forgetInstallPath(game, target);
        saveConfig();
    }
    // Moves an installed region to another install folder (Settings > Games "Move <region> to the install folder"; --move-install passes
    // installRootFor(the folder given)), named like a new install there. One rename on the same drive; else a copy into "<target>.staging" (sizes checked file by
    // file), renamed into place when complete, and only then is the old folder removed. Saves are not touched.
    fs::path moveInstallation(GameId game, const std::string& region, const fs::path& installFolder, const std::atomic<bool>& cancel,
                              const LogFunction& log) {
        const auto in = installation(game, region);
        if (!in) throw std::runtime_error(trf("%s has no %s installation", cane::game(game).shortName, tr(regionName(region)).c_str()));
        const fs::path source = fs::absolute(in->dir).lexically_normal();
        const fs::path root = fs::absolute(installFolder).lexically_normal();
        const fs::path target = fs::absolute(newRegionDir(game, in->region.empty() ? std::string("other") : in->region, root)).lexically_normal();
        const auto inside = [](const fs::path& a, const fs::path& b) {  // a inside (or equal to) b
            const auto x = folders::detail::comparable(a), y = folders::detail::comparable(b);
            return x == y || (x.size() > y.size() && x.compare(0, y.size(), y) == 0 && x[y.size()] == '/');
        };
        if (inside(target, source) || inside(source, target) ||
            folders::detail::comparable(source.parent_path()) == folders::detail::comparable(root))
            throw std::runtime_error(tr("The installation is already in that folder"));
        std::error_code ec;
        if (fs::exists(target, ec) && !fs::is_empty(target, ec))
            throw std::runtime_error(trf("%s already exists. Choose another folder", utf8(target).c_str()));
        auto sourceLock = source;
        sourceLock += ".lock";
        FileLock guard(sourceLock);
        fs::create_directories(root);
        fs::remove(target, ec);  // (an empty folder)
        log("Moving " + utf8(source) + " -> " + utf8(target));
        ec.clear();
        if (folders::detail::renameAllowed()) fs::rename(source, target, ec);
        else ec = std::make_error_code(std::errc::cross_device_link);  // (test hook: as if on another drive)
        if (ec) {
            // another drive: copy, check, switch, then remove the original (\\?\ paths: the files can be deeper than
            // Windows' MAX_PATH, platform/safe_paths.h)
            const fs::path sourceIo = paths::longPath(source);
            std::vector<std::pair<fs::path, uintmax_t>> files;
            uintmax_t total = 0;
            for (fs::recursive_directory_iterator it(sourceIo), end; it != end; ++it)
                if (it->is_regular_file()) files.emplace_back(it->path(), it->file_size()), total += files.back().second;
            if (const auto space = fs::space(root, ec); !ec && space.available < total + (256ull << 20))
                throw std::runtime_error(trf("Not enough free space in %s: the installation needs %s", utf8(root).c_str(), aboutGb(total).c_str()));
            InstallationTransaction transaction(target);
            uintmax_t done = 0;
            size_t lastMiB = 0;
            const fs::path stageIo = paths::longPath(transaction.directory());
            for (fs::recursive_directory_iterator it(sourceIo), end; it != end; ++it) {
                if (cancel) throw std::runtime_error("Cancelled");
                const fs::path to = stageIo / it->path().lexically_relative(sourceIo);
                if (it->is_directory()) fs::create_directories(to);
                else if (it->is_regular_file()) {
                    fs::create_directories(to.parent_path());
                    fs::copy_file(it->path(), to, fs::copy_options::overwrite_existing);
                    if (fs::file_size(to) != it->file_size()) throw std::runtime_error(trf("Copy failed: %s", utf8(to).c_str()));
                    done += it->file_size();
                    if (const size_t mib = size_t(done >> 20); mib >= lastMiB + 16 || done == total)
                        log(json({{"stage", "move"}, {"completed", lastMiB = mib}, {"total", size_t(total >> 20)},
                                  {"item", utf8(it->path().lexically_relative(sourceIo))}})
                                .dump());
                }
            }
            for (const auto& [file, size] : files)
                if (fs::file_size(stageIo / file.lexically_relative(sourceIo), ec) != size || ec)
                    throw std::runtime_error(trf("Copy failed: %s", utf8(file).c_str()));
            transaction.commit();
            fs::remove_all(sourceIo, ec);
            if (ec) log("The old folder could not be removed completely: " + utf8(source));
        }
        forgetInstallPath(game, source);
        rememberInstallPath(game, target);
        saveConfig();
        log(json({{"stage", "moved"}, {"completed", 1}, {"total", 1}}).dump());
        return target;
    }
    void play(const std::atomic<bool>& cancel, const LogFunction& log) { play(GameId::Sly1, cancel, log); }
    // Speedrunner mode (shadownet/speedrun.h; the game page's "Speedrunner mode"): the next start of a game runs with
    // SAFEHOUSE_SPEEDRUN=<board> and a temporary user folder for this session: Speedrun/<key> in the profile, emptied
    // first (a fresh game every time), with the game's settings files copied and its other folders (mods, texture
    // packs) linked, never its Saves. The player's own saves are never touched.
    std::string speedrunBoard;   // for the next start only ("": a normal start)
    fs::path speedrunDir(GameId game) const { return locations.user / "Speedrun" / cane::game(game).key; }
    fs::path prepareSpeedrun(GameId game) const {
        const fs::path dir = speedrunDir(game), from = userDir(game);
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
        if (ec) throw std::runtime_error(tr("Cannot prepare the speedrun folder"));
        for (const auto& e : fs::directory_iterator(from, ec)) {
            const std::string name = utf8(e.path().filename());
            if (name == "Saves" || name == "Speedrun" || name == "shadownet") continue;
            if (game == GameId::Sly1 && gameFromKey(name)) continue;   // (Sly 1's folder is the profile: the other games')
            std::error_code ec2;
            if (e.is_regular_file(ec2)) fs::copy_file(e.path(), dir / e.path().filename(), ec2);
#if !defined(_WIN32)
            else if (e.is_directory(ec2)) fs::create_directory_symlink(e.path(), dir / e.path().filename(), ec2);
#endif
        }
        return dir;
    }
    // The user folder and SAFEHOUSE_SPEEDRUN for one start (both back to normal afterwards).
    struct SpeedrunScope {
        fs::path userDir;
        bool active = false;
        SpeedrunScope(LauncherBackend& b, GameId game) {
            const std::string board = std::move(b.speedrunBoard);
            b.speedrunBoard.clear();
            active = !board.empty();
            userDir = active ? b.prepareSpeedrun(game) : b.userDir(game);
            if (active) {
                setSpeedrunEnv(board.c_str());
                // (and in the folder: Android starts the games without the launcher's environment)
                std::ofstream(userDir / "speedrun.txt") << board << '\n';
                // the trophies earned in a speedrun go to the real user folder's file (shadownet/trophies.h directory)
                std::ofstream(userDir / "trophies_dir.txt") << utf8(b.userDir(game) / "Saves") << '\n';
            }
        }
        ~SpeedrunScope() {
            if (active) setSpeedrunEnv(nullptr);
        }
        static void setSpeedrunEnv(const char* value) {
#ifdef _WIN32
            _wputenv_s(L"SAFEHOUSE_SPEEDRUN", value ? path(value).wstring().c_str() : L"");
#else
            if (value) setenv("SAFEHOUSE_SPEEDRUN", value, 1);
            else unsetenv("SAFEHOUSE_SPEEDRUN");
#endif
        }
    };
    // Settings > Advanced > Debug mode: one Debug Mode.ini in the profile root (Sly 1's user folder). Sly 2 and Sly 3 run
    // with --user-dir <profile>/KEY, where cane::debugMode() looks, so each start copies the switch there (the root
    // file wins; a missing root file is off).
    fs::path debugModeFile() const { return locations.user / "Debug Mode.ini"; }
    void syncDebugMode(GameId game) const {
        const fs::path target = userDir(game) / "Debug Mode.ini";
        if (target == debugModeFile()) return;
        const bool enabled = debugModeIn(debugModeFile());
        std::ofstream(target) << "[Debug]\nDebug Mode=" << (enabled ? 1 : 0) << '\n';
    }
    // Earlier installations can still use artwork from their saved or detected RPCS3 folder.
    fs::path shortcutArtwork(GameId id) const {
#if defined(CANE_HACKPACK)
        if (id == GameId::Hackpack) {
            std::error_code ec;
            const auto hasArtwork = [&](const fs::path& dir) {
                return !dir.empty() && (fs::is_regular_file(dir / "ICON0.PNG", ec) || fs::is_regular_file(dir / "PIC1.PNG", ec));
            };
            const auto artwork = baseDir(id) / "artwork";
            if (hasArtwork(artwork)) return artwork;
            const auto source = path(hackpackInstalledSource());
            if (hasArtwork(source)) return source;
            auto detected = path(findHackpackSource());
            if (!detected.empty() && fs::is_directory(detected / "game" / hp::kTitleId, ec)) detected /= fs::path("game") / hp::kTitleId;
            if (hasArtwork(detected)) return detected;
        }
#else
        (void)id;
#endif
        return {};
    }

    // Runtime contract (all games): <runtime> --data-dir <installations/KEY>
    // --user-dir <profile>[/KEY], started in the runtime's own folder.
    // The region played is the selected one (`region`, when given, is selected first and so remembered).
    // vr: Sly 2 in VR (Sly2-Release --vr: an OpenXR headset; the game runs flat when it finds none). The launcher's
    // "Play in VR" (ui/game_page.h, vr_probe.h) and `--play-vr sly2`.
    void play(GameId game, const std::atomic<bool>& cancel, const LogFunction& log, const std::string& region = {}, bool vr = false) {
#if defined(CANE_HACKPACK)
        if (game == GameId::Hackpack) return playHackpack(cancel, log);
#endif
        if (!region.empty()) {
            if (!installation(game, region))
                throw std::runtime_error(trf("%s has no %s installation", cane::game(game).shortName, tr(regionName(region)).c_str()));
            setSelectedRegion(game, region);
        }
        if (needsReextract(game))
            throw std::runtime_error(trf("An update changed the format of the %s game files. Open SafeHouse and re-extract your disc to keep playing",
                                         cane::game(game).shortName));
        if (game == GameId::Sly1 && !installed())
            throw std::runtime_error(tr("Install the game with this launcher version first"));
        if (game != GameId::Sly1) {
            if (!assetsInstalled(game))
                throw std::runtime_error(tr("Install the game with this launcher version first"));
            if (!runtimeAvailable(game))
                throw std::runtime_error(trf("%s is still in development", cane::game(game).title));
        }
        fs::create_directories(userDir(game));
        syncDebugMode(game);
        // Sly 2 runs the native port (Sly2-Release, from its boot sequence). The emulated runtime and its
        // "sly2_runtime" / "sly2_native_preview" options are gone; the keys are ignored if present. So is
        // "sly2_wide_backgrounds" (the "Widescreen backgrounds" toggle, removed 2026-11-05 as redundant: Sly2-Release's
        // widescreen backgrounds are always on; --wide-backgrounds 0 / SLY2N_WIDEBG=0 still turn them off by hand).
        const std::string runtime = cane::game(game).runtime;
        SpeedrunScope speedrun(*this, game);
        std::vector<std::string> arguments{utf8(binary(runtime)), "--data-dir", utf8(dataDir(game)),
                                           "--user-dir", utf8(speedrun.userDir)};
        for (auto& a : ps3HdArguments(game)) arguments.push_back(a);
        if (game == GameId::Sly2) {
            // (a languages folder from before the Japanese font was imported: taken from the Japan installation now,
            // so that Japanese shows its text on the other discs; the game starts either way)
            try {
                if (japaneseFontSource()) addJapaneseFont(cancel, [](const std::string&) {});
            } catch (...) {
            }
        }
        if (game == GameId::Sly3) {
            // (the same for a languages folder made before the discs' fonts and lengths were taken along: the letters
            // with accents on the other discs)
            try {
                if (const auto in = languageFontSource(game)) addLanguageFonts(*in, cancel, [](const std::string&) {}, game);
            } catch (...) {
            }
        }
        if (sharesLanguages(game)) arguments.insert(arguments.end(), {"--languages-dir", utf8(languagesDir(game))});
        if (game == GameId::Sly2 && vr) arguments.push_back("--vr");
        explainedProcess(arguments, cancel, log);
    }
    // The trophy set (docs/TROPHIES.md) into an install made before trophies existed: once per launcher run before Play,
    // from the source the install records (else RPCS3's copy: cane-extractor --add-trophies). A failure only logs: the
    // game plays the same without it (its trophy list then shows numbers instead of names and icons).
    void addTrophiesIfMissing(GameId game, const std::atomic<bool>& cancel, const LogFunction& log) {
        static std::array<bool, kGameCount> tried{};
        if (tried[static_cast<size_t>(game)]) return;
        tried[static_cast<size_t>(game)] = true;
        const fs::path dir = game == GameId::Hackpack ? hackpackDir() : baseDir(game);
        try {
            if (readJson(dir / "installation.json").contains("trophies")) return;
        } catch (...) {
            return;
        }
        std::vector<std::string> arguments{utf8(binary("cane-extractor")), "--game", cane::game(game).key, "--output", utf8(dir),
                                           "--add-trophies", "--non-interactive"};
#if defined(CANE_HACKPACK)
        if (game == GameId::Hackpack && hackpackOwnKeys()) arguments.insert(arguments.end(), {"--keys", utf8(hackpackKeyFile())});
#endif
        try {
            checkedProcess(arguments, tools, cancel, log);
        } catch (const std::exception& e) {
            log(std::string("Trophy names and icons were not added: ") + e.what());
        }
    }
    // checkedProcess, but a failure's message is the program's own reason (its last line that reads as an error, else
    // its last line) with the exit code, not "Details are in the launcher output" (the toast is all a phone shows).
    // A crash or a hang (the program's "crash:" / "hang:" report, platform/crash_report.h, or a crash's exit code) is
    // said as such (ProcessFailure::crashed: the launcher offers the log folder with the report), never as an unrelated
    // last line (a crash used to read as the warning printed before it).
    void explainedProcess(const std::vector<std::string>& arguments, const std::atomic<bool>& cancel, const LogFunction& log) {
        std::string last, lastError, exitReason, graphics;
        CrashWatch crash;
        const int code = runProcess(arguments, tools, cancel, [&](const std::string& line) {
            // (Android: why a game ended without its exit code, process.h; said instead of an unrelated last line)
            if (line.rfind("exit reason: ", 0) == 0) exitReason = line.substr(13);
            // (a game that neither renderer runs on this device: platform/older_vulkan.h cannotRun)
            if (line.rfind("graphics: ", 0) == 0) graphics = line.substr(10);
            if (crash.feed(line) && !line.empty() && line.front() != '{') {
                last = line;
                std::string lower = line;
                std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                for (const char* word : {"error", "fail", "required", "cannot", "could not", "once per app start"})
                    if (lower.find(word) != std::string::npos) lastError = line;
            }
            log(line);
        });
        if (code == 0) return;
        const std::string program = utf8(path(arguments[0]).filename());
        if (!cancel)
            if (auto failure = crash.failure(program, code)) throw *failure;
        if (!cancel && !graphics.empty())
            throw ProcessFailure(std::string(tr("The graphics chip of this device, or its driver, cannot run this game. A newer graphics driver may help.")) +
                                     " (" + graphics + "; " + program + ", " + describeExitCode(code) + ")", false);
        const std::string& reason = !exitReason.empty() ? exitReason : lastError.empty() ? last : lastError;
        if (cancel || reason.empty())
            throw ProcessFailure(arguments[0] + " failed (" + describeExitCode(code) + "). Details are in the launcher output.", false);
        throw ProcessFailure(reason + " (" + program + ", " + describeExitCode(code) + ")", false);
    }
    // The texture dump is optional. Generate it in the selected region's installation without re-extracting the game.
    bool texturesMissing(GameId game) const {
        if ((game != GameId::Sly2 && game != GameId::Sly3) || !installed(game)) return false;
        std::error_code error;
        return !fs::exists(dataDir(game) / "Textures", error) && !error;
    }
    void exportTextures(GameId game, const std::atomic<bool>& cancel, const LogFunction& log) {
        if ((game != GameId::Sly2 && game != GameId::Sly3) || !installed(game))
            throw std::runtime_error(tr("Install the game with this launcher version first"));
        const auto data = dataDir(game);
        const auto textures = data / "Textures";
        fs::create_directories(userDir(game));
        // Sly 3 can load a packed disc.iso directly, so pass the containing installation as the output location.
        if (fs::exists(textures)) return;
        checkedProcess({utf8(binary(cane::game(game).runtime)), "--data-dir", utf8(data), "--user-dir",
                        utf8(userDir(game)), "--mods", "", "--no-mod-packages", "--export-textures", "--out", utf8(textures)},
                       tools, cancel, [&](const std::string& line) {
                           size_t done = 0, total = 0;
                           char item[256] = {};
                           if (std::sscanf(line.c_str(), "textures %zu %zu %255s", &done, &total, item) >= 2)
                               log(json({{"stage", "textures"}, {"completed", done}, {"total", total}, {"item", item}}).dump());
                           else
                               log(line);
                       });
    }
    // ---- The PS3 HD textures: The Sly Collection's (PS3) redrawn textures as a texture pack for
    // Sly 1, Sly 2 and Sly 3. The game program builds it (--ps3-hd-textures SOURCE OUT: the extracted disc, its .iso or a
    // .zip of that, streamed) into <user dir>/PS3 HD/Textures.pak (or, to edit them, PS3 HD/Textures, the PNG files:
    // --ps3-hd-png), named after the installed textures they replace. The game loads it under the player's own Mods
    // (--texture-pack) while it is turned on (launcher.json "ps3_hd").
    // (Sly 1: the fork's ps3hd.cpp / texmod.cpp, Sly1/Sly1-Release)
    static bool ps3HdGame(GameId game) { return game == GameId::Sly1 || game == GameId::Sly2 || game == GameId::Sly3; }
    fs::path ps3HdDir(GameId game) const { return userDir(game) / "PS3 HD"; }
    struct Ps3HdPack {
        bool installed = false, enabled = false;
        bool png = false;   // (the PNG files in a Textures folder, not Textures.pak)
        int textures = 0;
        double megabytes = 0;
        std::string source, date;
    };
    Ps3HdPack ps3HdPack(GameId game) const {
        Ps3HdPack pack;
        if (!ps3HdGame(game)) return pack;
        std::error_code ec;
        // (a Textures folder: imported as PNG files, or before Textures.pak)
        pack.png = !fs::is_regular_file(ps3HdDir(game) / "Textures.pak", ec);
        if (pack.png && !fs::is_directory(ps3HdDir(game) / "Textures", ec)) return pack;
        pack.installed = true;
        try {
            const json m = readJson(ps3HdDir(game) / "pack.json");
            pack.textures = m.value("textures", 0);
            pack.megabytes = m.value("megabytes", 0.0);
            pack.source = m.value("source", std::string{});
            pack.date = m.value("date", std::string{});
        } catch (...) {
        }
        pack.enabled = !(config.contains("ps3_hd") && config.at("ps3_hd").is_object() && config.at("ps3_hd").contains(cane::game(game).key) &&
                         config.at("ps3_hd").at(cane::game(game).key) == false);
        return pack;
    }
    void setPs3HdEnabled(GameId game, bool enabled) {
        if (!config.contains("ps3_hd") || !config.at("ps3_hd").is_object()) config["ps3_hd"] = json::object();
        if (enabled) config["ps3_hd"].erase(cane::game(game).key);
        else config["ps3_hd"][cane::game(game).key] = false;
        saveConfig();
    }
    // The next import's form: the PNG files (launcher.json "ps3_hd_png"), else Textures.pak
    bool ps3HdPng(GameId game) const {
        const auto it = config.find("ps3_hd_png");
        return it != config.end() && it->is_object() && it->value(cane::game(game).key, false);
    }
    void setPs3HdPng(GameId game, bool png) {
        if (!config.contains("ps3_hd_png") || !config.at("ps3_hd_png").is_object()) config["ps3_hd_png"] = json::object();
        if (png) config["ps3_hd_png"][cane::game(game).key] = true;
        else config["ps3_hd_png"].erase(cane::game(game).key);
        saveConfig();
    }
    void removePs3Hd(GameId game) {
        std::error_code ec;
        for (const char* suffix : {"", ".staging", ".previous"}) {
            auto p = ps3HdDir(game);
            p += suffix;
            fs::remove_all(p, ec);
        }
    }
    // Imports the pack from a disc source (png: as PNG files); the old pack (if any) is replaced only when the new one is
    // complete. The game program's "ps3hd: error: ..." line becomes the error shown.
    void importPs3Hd(GameId game, const std::string& source, bool png, const std::atomic<bool>& cancel, const LogFunction& log) {
        if (!ps3HdGame(game)) throw std::runtime_error(tr("The PS3 HD textures are for Sly 1, Sly 2 and Sly 3"));
        if (!assetsInstalled(game)) throw std::runtime_error(trf("Install %s first: the HD textures replace its installed ones", cane::game(game).shortName));
        if (!runtimeAvailable(game))
            throw std::runtime_error(game == GameId::Sly2 ? std::string(tr("Sly 2 is still in development")) : trf("%s is still in development", cane::game(game).title));
        std::error_code ec;
        fs::create_directories(userDir(game), ec);
        if (const auto space = fs::space(userDir(game), ec); !ec && space.available < (2ull << 30))
            throw std::runtime_error(tr("Not enough free disk space: the PS3 HD textures need about 1 GB (Sly 1: 0.6 GB, Sly 2: 0.3 GB, Sly 3: 0.8 GB)"));
        auto staging = ps3HdDir(game);
        staging += ".staging";
        fs::remove_all(staging, ec);
        std::string error, summary, lastItem;
        auto run = [&] {
            std::vector<std::string> arguments{utf8(binary(cane::game(game).runtime)), "--data-dir", utf8(dataDir(game)), "--user-dir",
                                               utf8(userDir(game)), "--ps3-hd-textures", source, utf8(staging)};
            if (png) arguments.push_back("--ps3-hd-png");
            return runProcess(arguments, tools, cancel, [&](const std::string& line) {
                                  char what[32] = {}, item[256] = {};
                                  unsigned long long done = 0, total = 0;
                                  if (std::sscanf(line.c_str(), "ps3hd-progress %31s %llu %llu %255[^\n]", what, &done, &total, item) >= 3) {
                                      // one bar: the read of the disc (the worlds are matched as they are read; the
                                      // last one is the item), after Sly 1's look at its installed levels
                                      const std::string w = what;
                                      if (w == "textures") lastItem = item;
                                      else
                                          log(json({{"stage", w == "read" ? (lastItem.empty() ? "ps3-read" : "ps3-textures") : "ps3-prepare"},
                                                    {"completed", done}, {"total", total}, {"item", w == "read" ? lastItem : std::string(item)}})
                                                  .dump());
                                      return;
                                  }
                                  if (line.rfind("ps3hd: error: ", 0) == 0) error = line.substr(14);
                                  else if (line.find(" HD textures written") != std::string::npos) summary = line;
                                  log(line);
                              });
        };
        int code = 1;
        try {
            code = run();
        } catch (...) {
            fs::remove_all(staging, ec);
            throw;
        }
        if (code != 0 || !(png ? fs::is_directory(staging / "Textures", ec) : fs::is_regular_file(staging / "Textures.pak", ec))) {
            fs::remove_all(staging, ec);
            if (!error.empty()) {
                if (error.back() == '.') error.pop_back();
                throw std::runtime_error(error);
            }
            throw std::runtime_error(trf("%s could not import the PS3 HD textures (exit %d). Details are in the launcher output", cane::game(game).runtime, code));
        }
        // pack.json: what the Settings page shows
        int textures = 0;
        double megabytes = 0;
        if (const auto at = summary.find(" levels, "); at != std::string::npos) std::sscanf(summary.c_str() + at + 9, "%d HD textures written (%lf MB", &textures, &megabytes);
        else if (const auto at2 = summary.find(" worlds, "); at2 != std::string::npos) std::sscanf(summary.c_str() + at2 + 9, "%d HD textures written (%lf MB", &textures, &megabytes);
        writeJson(staging / "pack.json", json{{"source", source}, {"textures", textures}, {"megabytes", megabytes},
                                              {"date", [] { auto t = std::time(nullptr); char b[32]; std::strftime(b, sizeof(b), "%Y-%m-%d", std::localtime(&t)); return std::string(b); }()},
                                              {"from", "The Sly Collection (PS3)"}});
        auto previous = ps3HdDir(game);
        previous += ".previous";
        fs::remove_all(previous, ec);
        if (fs::exists(ps3HdDir(game), ec)) fs::rename(ps3HdDir(game), previous);
        fs::rename(staging, ps3HdDir(game));
        fs::remove_all(previous, ec);
        setPs3HdEnabled(game, true);
        log(json({{"stage", "ps3-done"}, {"completed", 1}, {"total", 1}}).dump());
    }
    // ---- Sly 2's and Sly 3's languages (Sly2-Release/langstore.h, Sly3-Release/langstore.h, notes/LANG_2026-11-10.md):
    // one languages folder per game shared by every region's installation, sly2-languages / sly3-languages beside them. The converter puts each installed disc's languages there
    // (cane-extractor --languages-dir); other discs' languages are imported into it (a disc image, an older
    // installation's own, The Sly Collection's French / Spanish subtitles). The game offers them all on the title.
    static bool sharesLanguages(GameId game) { return game == GameId::Sly2 || game == GameId::Sly3; }
    fs::path languagesDir(GameId game) const {
        return baseDir(game).parent_path() / (std::string(cane::game(game).key) + "-languages");
    }
    struct LanguageInfo {
        std::string key;            // the folder name ("French", "English (UK)"): Settings.ini's Language value
        std::string source;         // the disc it came from
        bool text = false, voice = false, movies = false;
        bool wide = false;          // Japanese or Korean script: its text needs the Japanese / Korean disc's font
        std::string script = "latin";   // "latin", "japanese", "korean" (language.json "script")
        bool font = false;          // the languages folder has its script's font (Font.bin): every disc shows its text
                                    // (Sly 2: wide only; Sly 3: the accents of Latin text too)
        bool disc = false;          // one of an installation's own (its world files)
    };
    // The languages the game offers on the selected region (langstore.cpp InitLanguageStore of its program, the same
    // rules): its installation's own, then the languages folder's and the mods folder's Mods/Languages/ that have text,
    // except those taken from a disc of the selected region's own family ("English (UK)" on Europe); the game's order,
    // then by name. Another region's own languages appear once shared into the folder (Settings > Games).
    std::vector<LanguageInfo> gameLanguages(GameId game) const {
        static const char* const order[] = {"English", "French", "Italian", "German", "Spanish", "Dutch", "Portuguese",
                                            "Danish", "Finnish", "Norwegian", "Swedish", "Japanese", "Korean", "Chinese"};
        std::map<std::string, LanguageInfo> all;
        std::error_code ec;
        const std::string selected = selectedRegion(game);
        std::string family;
        auto regionFamily = [](const std::string& disc) { return disc.substr(0, disc.find(' ')); };
        for (const auto& in : installations(game)) {
            if (in.region != selected) continue;
            family = regionFamily(in.name());
            try {
                // (the manifest's "languages" near its start: the whole file is megabytes)
                std::ifstream f(in.dir / "extraction_manifest.json", std::ios::binary);
                std::string head(8192, '\0');
                f.read(head.data(), std::streamsize(head.size()));
                head.resize(size_t(f.gcount()));
                const auto at = head.find("\"languages\"");
                const auto open = at == std::string::npos ? at : head.find('[', at);
                const auto close = open == std::string::npos ? open : head.find(']', open);
                if (close == std::string::npos) continue;
                for (const auto& l : json::parse(head.substr(open, close - open + 1))) {
                    auto& info = all[l.get<std::string>()];
                    info.key = l.get<std::string>();
                    info.disc = info.text = info.voice = info.movies = true;
                    info.wide = info.key == "Japanese" || info.key == "Korean";
                    if (info.wide) info.script = info.key == "Korean" ? "korean" : "japanese";
                    if (info.source.empty()) info.source = in.name();
                }
            } catch (...) {
            }
            // (Sly 3 as its disc image, without a manifest: the disc's languages)
            if (game == GameId::Sly3 && all.empty())
                for (const char* key : order) {
                    const std::string k = key;
                    if (selected == "europe" ? k == "Japanese" || k == "Korean" || k == "Chinese" : k != (selected == "korea" ? "Korean" : "English")) continue;
                    auto& info = all[k];
                    info.key = k, info.source = in.name();
                    info.disc = info.text = info.voice = info.movies = true;
                    if ((info.wide = k == "Korean")) info.script = "korean";
                }
        }
        std::map<std::string, LanguageInfo> folder;
        for (const fs::path& dir : {languagesDir(game), userDir(game) / "Mods" / "Languages"}) {
            if (!fs::is_directory(dir, ec)) continue;
            for (const auto& e : fs::directory_iterator(dir, ec)) {
                if (!e.is_directory(ec)) continue;
                const std::string key = utf8(e.path().filename());
                if (key.empty() || key[0] == '.') continue;
                auto& info = folder[key];
                info.key = key;
                info.text = info.text || fs::is_regular_file(e.path() / "Text.json", ec);
                info.voice = info.voice || fs::is_directory(e.path() / "Dialog", ec);
                info.movies = info.movies || fs::is_directory(e.path() / "Movies", ec);
                bool script = false;
                try {
                    const json j = readJson(e.path() / "language.json");
                    if (info.source.empty()) info.source = j.value("source", std::string{});
                    if (j.contains("text") && !info.text) info.text = info.voice;  // (a dub that names its text)
                    if (j.contains("script")) {
                        script = true;
                        const std::string sc = j.value("script", std::string{});
                        if (sc == "japanese" || sc == "korean") info.wide = true, info.script = sc;
                    }
                } catch (...) {
                }
                if (!script && (key == "Japanese" || key == "Korean" || key == "Chinese"))
                    info.wide = true, info.script = key == "Korean" ? "korean" : "japanese";
                info.font = info.font || fs::is_regular_file(e.path() / "Font.bin", ec);
            }
        }
        if (game == GameId::Sly3) {
            // (Sly3-Release/langstore.cpp LoadStoreFonts: a font serves every language of its script; the USA disc's has
            // no accents)
            for (const auto& [key, info] : std::map<std::string, LanguageInfo>(folder))
                if (info.font && regionFamily(info.source) != "USA")
                    for (auto& [k, other] : folder) other.font = other.font || other.script == info.script;
            // (the same disc language in another disc's wording: "English (USA)" on the European disc, its text only)
            if (const auto it = folder.find("English"); it != folder.end() && all.count("English") && it->second.text && !it->second.source.empty() &&
                                                        regionFamily(it->second.source) != family) {
                const std::string key = "English (" + regionFamily(it->second.source) + ")";
                if (!folder.count(key)) {
                    LanguageInfo info = it->second;
                    info.key = key, info.voice = true, info.movies = false;
                    folder[key] = info;
                }
            }
        }
        // (a Japanese / Korean text variant without a font of its own is drawn with the "Japanese" / "Korean" folder's:
        // langstore.cpp)
        for (const char* base : {"Japanese", "Korean"})
            if (const auto it = folder.find(base); it != folder.end() && it->second.font)
                for (auto& [key, info] : folder) info.font = info.font || (info.wide && info.script == it->second.script);
        for (auto& [key, info] : folder) {
            if (all.count(key)) {
                // (a disc language the folder adds to: still the disc's)
                auto& d = all[key];
                d.voice = d.voice || info.voice, d.movies = d.movies || info.movies;
                continue;
            }
            if (!info.text) continue;
            if (!family.empty() && !info.source.empty() && regionFamily(info.source) == family) continue;
            all[key] = info;
        }
        std::vector<LanguageInfo> out;
        for (auto& [k, v] : all) out.push_back(v);
        auto rank = [&](const std::string& key) {
            const std::string base = key.substr(0, key.find(" ("));
            for (size_t i = 0; i < std::size(order); ++i)
                if (base == order[i]) return int(i) * 2 + (base == key ? 0 : 1);
            return 100;
        };
        std::stable_sort(out.begin(), out.end(), [&](const auto& a, const auto& b) {
            return rank(a.key) != rank(b.key) ? rank(a.key) < rank(b.key) : a.key < b.key;
        });
        return out;
    }
    // ---- Sly 1's language (Sly1-Release/content.cpp): the selected installation's manifest lists its languages
    // ("languages", Japan also "voiceLanguages"); the choice is <profile>/content_settings.json "languages" {serial:
    // name}, which the game reads at start and its PAL menu writes. Nothing else changes: the same file and names.
    struct Sly1Languages {
        std::string serial, region;           // "SCES-509.17", "PAL"
        std::vector<std::string> languages;   // text languages, then voice-only ones (Japan: "English" voices)
        std::vector<std::string> voiceOnly;
        std::string selected;                 // the saved choice, else the game's default
    };
    Sly1Languages sly1Languages() const {
        Sly1Languages out;
        const auto in = installation(GameId::Sly1, selectedRegion(GameId::Sly1));
        if (!in) return out;
        try {
            const json m = readJson(in->dir / "extraction_manifest.json");
            out.serial = m.value("serial", std::string{});
            out.region = m.value("region", std::string{});
            if (m.contains("languages") && m["languages"].is_array())
                for (const auto& l : m["languages"])
                    if (l.is_string()) out.languages.push_back(l.get<std::string>());
            if (m.contains("voiceLanguages") && m["voiceLanguages"].is_array())
                for (const auto& l : m["voiceLanguages"])
                    if (l.is_string() && std::find(out.languages.begin(), out.languages.end(), l.get<std::string>()) == out.languages.end())
                        out.languages.push_back(l.get<std::string>()), out.voiceOnly.push_back(l.get<std::string>());
        } catch (...) {
            return {};
        }
        if (out.languages.empty()) out.languages.push_back("English");
        out.selected = out.region == "NTSC-J" ? "Japanese" : out.region == "NTSC-K" ? "Korean" : "English";
        try {
            const json s = readJson(userDir(GameId::Sly1) / "content_settings.json");
            if (s.contains("languages") && s["languages"].is_object() && s["languages"].contains(out.serial) && s["languages"][out.serial].is_string())
                out.selected = s["languages"][out.serial].get<std::string>();
        } catch (...) {
        }
        return out;
    }
    void setSly1Language(const std::string& serial, const std::string& language) const {
        if (serial.empty()) return;
        const fs::path file = userDir(GameId::Sly1) / "content_settings.json";
        json s = json::object();
        try {
            s = readJson(file);
            if (!s.is_object()) s = json::object();
        } catch (...) {
        }
        if (!s.contains("languages") || !s["languages"].is_object()) s["languages"] = json::object();
        s["languages"][serial] = language;
        writeJson(file, s);
    }
    // An installation that still keeps its languages in its own folder (installed before the languages folder):
    // "share" moves them there, so the other regions offer them too.
    std::vector<Installation> installationsWithOwnLanguages(GameId game) const {
        std::vector<Installation> out;
        for (const auto& in : installations(game)) {
            if (!in.current) continue;
            std::error_code ec;
            if (fs::is_directory(in.dir / "Dialog", ec)) out.push_back(in);
        }
        return out;
    }
    // The Sly Collection's languages (French, Spanish) the game has neither on an installation nor in the folder.
    std::vector<std::string> ps3MissingLanguages(GameId game) const {
        std::vector<std::string> out;
        const auto have = gameLanguages(game);
        for (const char* key : {"French", "Spanish"})
            if (std::none_of(have.begin(), have.end(), [&](const LanguageInfo& l) { return l.key == key && l.text; })) out.push_back(key);
        return out;
    }
    // Runs the game program's language import (its "progress N M item" lines as the job's).
    void runLanguageTool(std::vector<std::string> arguments, const char* stage, const std::atomic<bool>& cancel, const LogFunction& log,
                         GameId game = GameId::Sly2) {
        if (!runtimeAvailable(game))
            throw std::runtime_error(game == GameId::Sly2 ? std::string(tr("Sly 2 is still in development")) : trf("%s is still in development", cane::game(game).title));
        std::error_code ec;
        fs::create_directories(userDir(game), ec);
        fs::create_directories(languagesDir(game), ec);
        std::string error;
        arguments.insert(arguments.begin(), utf8(binary(cane::game(game).runtime)));
        const int code = runProcess(arguments, tools, cancel, [&](const std::string& line) {
            unsigned long long done = 0, total = 0;
            char item[256] = {};
            if (std::sscanf(line.c_str(), "progress %llu %llu %255[^\n]", &done, &total, item) >= 2) {
                log(json({{"stage", stage}, {"completed", done}, {"total", total}, {"item", item}}).dump());
                return;
            }
            if (line.rfind("ps3lang: error: ", 0) == 0) error = line.substr(16);
            else if (line.rfind("import-languages: ", 0) == 0 && line.find(" files written") == std::string::npos) error = line.substr(18);
            log(line);
        });
        if (cancel) throw std::runtime_error("Cancelled");
        if (code != 0) throw std::runtime_error(error.empty() ? trf("The language import failed (exit %d). Details are in the launcher output", code) : error);
        log(json({{"stage", stage}, {"completed", 1}, {"total", 1}}).dump());
    }
    // Japanese is in the languages folder without the Japanese disc's text font (imported by a SafeHouse before the
    // font was taken along): the USA / European discs then play its voices over their own text.
    bool japaneseFontMissing() const {
        std::error_code ec;
        const fs::path dir = languagesDir(GameId::Sly2) / "Japanese";
        return fs::is_regular_file(dir / "Text.json", ec) && !fs::is_regular_file(dir / "Font.bin", ec);
    }
    // The installed Japan disc, when it can supply that font.
    std::optional<Installation> japaneseFontSource() const {
        if (!japaneseFontMissing()) return std::nullopt;
        for (const auto& in : installations(GameId::Sly2))
            if (in.region == "japan" && in.current) return in;
        return std::nullopt;
    }
    // Adds the font from the Japan installation (the game program's language import: it writes only what the folder
    // lacks; a few seconds).
    void addJapaneseFont(const std::atomic<bool>& cancel, const LogFunction& log) {
        const auto in = japaneseFontSource();
        if (!in) return;
        runLanguageTool({"--data-dir", utf8(in->dir), "--user-dir", utf8(userDir(GameId::Sly2)), "--languages-dir",
                         utf8(languagesDir(GameId::Sly2)), "--import-languages", utf8(languagesDir(GameId::Sly2)), "--only-language", "Japanese"},
                        "languages", cancel, log);
    }
    // Sly 3: the installed disc whose languages are in the folder without its text fonts (Font.bin; a folder made before the
    // import took them along). The other discs then draw their letters without accents.
    std::optional<Installation> languageFontSource(GameId game) const {
        std::error_code ec;
        for (fs::directory_iterator it(languagesDir(game), ec), end; !ec && it != end; it.increment(ec)) {
            const fs::path dir = it->path();
            std::error_code ecFile;
            if (!fs::is_regular_file(dir / "Text.json", ecFile) || fs::is_regular_file(dir / "Font.bin", ecFile)) continue;
            json info;
            try {
                info = readJson(dir / "language.json");
            } catch (...) {
                continue;   // (a player's own folder)
            }
            if (!info.is_object() || !info.contains("source") || !info.at("source").is_string()) continue;
            const std::string region = regionKey(info.at("source").get<std::string>());
            for (const auto& in : installations(game))
                if (in.current && in.region == region) return in;
        }
        return std::nullopt;
    }
    // Adds what the folder lacks of an installed disc's languages (the game program's language import; under half a minute).
    void addLanguageFonts(const Installation& in, const std::atomic<bool>& cancel, const LogFunction& log, GameId game) {
        runLanguageTool({"--data-dir", utf8(in.dir), "--user-dir", utf8(userDir(game)), "--languages-dir", utf8(languagesDir(game)),
                         "--import-languages", utf8(languagesDir(game))},
                        "languages", cancel, log, game);
    }
    // A disc image's languages (Europe: 11, Japan: Japanese, Korea: Korean, USA: English) into the folder, without
    // installing it.
    void importLanguagesFromDisc(const std::string& iso, const std::atomic<bool>& cancel, const LogFunction& log, GameId game = GameId::Sly2) {
        const DiscCheck check = checkDisc(path(iso), game);
        if (!check.ok()) throw std::runtime_error(check.message);
        runLanguageTool({"--disc", iso, "--user-dir", utf8(userDir(game)), "--languages-dir", utf8(languagesDir(game)),
                         "--import-languages", utf8(languagesDir(game))},
                        "languages", cancel, log, game);
    }
    // An older installation's own languages moved into the folder (its manifests point there afterwards).
    void shareInstallationLanguages(const std::string& region, const std::atomic<bool>& cancel, const LogFunction& log, GameId game = GameId::Sly2) {
        const auto in = installation(game, region);
        if (!in) throw std::runtime_error(trf("%s has no %s installation", cane::game(game).shortName, tr(regionName(region)).c_str()));
        auto lock = fs::absolute(in->dir);
        lock += ".lock";
        FileLock guard(lock);
        runLanguageTool({"--data-dir", utf8(in->dir), "--user-dir", utf8(userDir(game)), "--languages-dir",
                         utf8(languagesDir(game)), "--import-languages", utf8(languagesDir(game)), "--move-languages"},
                        "languages", cancel, log, game);
    }
    // The folder's languages that can be deleted: imported ones (language.json names the disc or The Sly Collection; a
    // player's own folder is theirs to delete) that no installation plays from (a shared installation's manifest names its
    // files there, "@languages/French/...").
    std::vector<std::string> removableLanguages(GameId game) const {
        std::vector<std::string> out;
        std::error_code ec;
        const fs::path dir = languagesDir(game);
        if (!fs::is_directory(dir, ec)) return out;
        std::set<std::string> used;
        for (const auto& in : installations(game)) {
            const auto names = manifestLanguageFolders(in.dir / "extraction_manifest.json");
            used.insert(names.begin(), names.end());
        }
        bool english = false;   // (English (UK)'s voices are the English folder's)
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            const std::string key = utf8(e.path().filename());
            if (!e.is_directory(ec) || key.empty() || key[0] == '.' || used.count(key)) continue;
            try {
                if (readJson(e.path() / "language.json").value("source", std::string{}).empty()) continue;
            } catch (...) {
                continue;
            }
            english = english || key.rfind("English (", 0) == 0;
            out.push_back(key);
        }
        if (english) std::erase(out, std::string("English"));
        std::sort(out.begin(), out.end());
        return out;
    }
    void removeLanguage(GameId game, const std::string& key) const {
        const auto can = removableLanguages(game);
        if (std::find(can.begin(), can.end(), key) == can.end())
            throw std::runtime_error(key + ": an installation plays from this language, or it was not imported");
        fs::remove_all(languagesDir(game) / path(key));
    }
    // The folders of the languages folder an installation's manifest names (read again only when it changed).
    std::set<std::string> manifestLanguageFolders(const fs::path& manifest) const {
        std::error_code ec;
        const auto time = fs::last_write_time(manifest, ec);
        if (ec) return {};
        static std::mutex mutex;
        static std::map<fs::path, std::pair<fs::file_time_type, std::set<std::string>>> known;
        std::lock_guard guard(mutex);
        if (const auto it = known.find(manifest); it != known.end() && it->second.first == time) return it->second.second;
        std::ifstream f(manifest, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(f)), {});
        std::set<std::string> names;
        static const std::string mark = "\"@languages/";
        for (size_t at = text.find(mark); at != std::string::npos; at = text.find(mark, at)) {
            at += mark.size();
            const size_t end = text.find_first_of("/\"", at);
            if (end == std::string::npos) break;
            names.insert(text.substr(at, end - at));
        }
        known[manifest] = {time, names};
        return names;
    }
    // The Sly Collection's (PS3) French and Spanish (text: subtitles over the English voices), when missing.
    void importPs3Languages(const std::string& source, const std::atomic<bool>& cancel, const LogFunction& log, GameId game = GameId::Sly2) {
        if (game == GameId::Sly2 && !assetsInstalled(game)) throw std::runtime_error(tr("Install Sly 2 first (the USA or a European disc)"));
        if (game == GameId::Sly3 && !assetsInstalled(game)) throw std::runtime_error(trf("Install %s", cane::game(game).title));
        runLanguageTool({"--data-dir", utf8(dataDir(game)), "--user-dir", utf8(userDir(game)), "--languages-dir",
                         utf8(languagesDir(game)), "--import-ps3-languages", source, utf8(languagesDir(game))},
                        "ps3-languages", cancel, log, game);
    }
    // The game's --texture-pack argument while the pack is installed and on.
    std::vector<std::string> ps3HdArguments(GameId game) const {
#ifdef CANE_LAUNCHER_EDITOR
        if (game == GameId::Sly3) {
            const auto modsRoot = userDir(game) / "Mods";
            // An interrupted texture pack change that cannot be undone here is the Mods page's business: the game starts
            // without the pack.
            try {
                mods::resource::recover(modsRoot);
                auto path = slyforge::packs::selectedResources(modsRoot);
                if (!path.empty()) return {"--texture-pack", utf8(path)};
            } catch (const std::exception& e) {
                std::fprintf(stderr, "texture packs: %s\n", e.what());
            }
        }
#endif
        const Ps3HdPack pack = ps3HdPack(game);
        if (!pack.installed || !pack.enabled) return {};
        return {"--texture-pack", utf8(ps3HdDir(game))};
    }
    void buildSource(const fs::path& checkout, const std::atomic<bool>& cancel,
                     const LogFunction& log) {
        auto source = fs::absolute(checkout);
        if (!fs::is_regular_file(source / "CMakeLists.txt") || !fs::is_regular_file(source / "cmake" / "sly1.cmake"))
            throw std::runtime_error(
                "Select a SafeHouse checkout containing the portable CMake build");
        // (Sly 1 is the Sly1 submodule: a checkout cloned without --recursive has an empty folder there)
        if (!fs::is_regular_file(source / "Sly1" / "Sly1-Release" / "Sly1-Release.vcxproj"))
            throw std::runtime_error(
                "The checkout has no Sly 1 sources: run \"git submodule update --init\" in it (or clone with --recursive)");
        fs::create_directories(runtimeStorage(locations));
        FileLock buildLock(runtimeStorage(locations) / "source-build.lock");
        auto build = runtimeStorage(locations) / "source-build";
        std::ifstream cache(build / "CMakeCache.txt");
        std::string line;
        while (std::getline(cache, line)) {
            constexpr const char* prefix = "CMAKE_HOME_DIRECTORY:INTERNAL=";
            if (line.starts_with(prefix) &&
                fs::weakly_canonical(path(line.substr(std::char_traits<char>::length(prefix)))) !=
                    fs::weakly_canonical(source)) {
                cache.close();
                fs::remove_all(build);
                break;
            }
        }
        try {
            checkedProcess({"cmake", "--version"}, source, cancel, log);
        } catch (...) {
            if (cancel) throw;
            throw std::runtime_error(
                "CMake is missing or cannot run. Install CMake 3.22+ and add it to PATH, then "
                "restart the launcher.");
        }
        std::vector<std::string> configure = {"cmake",
                                              "-S",
                                              utf8(source),
                                              "-B",
                                              utf8(build),
                                              "-DCMAKE_BUILD_TYPE=Release",
                                              "-DCANE_BUILD_LAUNCHER=OFF",
                                              "-DBUILD_TESTING=OFF"};
        try {
            checkedProcess(configure, source, cancel, log);
        } catch (...) {
            if (cancel) throw;
#ifdef _WIN32
            throw std::runtime_error(
                "Configuration failed. Install Visual Studio 2022 with Desktop development with "
                "C++, or check the build log for missing dependencies.");
#else
            throw std::runtime_error(
                "Configuration failed. Install a C++20 compiler, make/Ninja, and the development "
                "packages listed in README.md. See the build log for the exact missing tool or "
                "library.");
#endif
        }
        checkedProcess({"cmake", "--build", utf8(build), "--config", "Release", "--parallel", "2"},
                       source, cancel, log);
        auto runtime = runtimeStorage(locations) / "runtime";
        InstallationTransaction transaction(runtime);
        checkedProcess({"cmake", "--install", utf8(build), "--config", "Release", "--prefix",
                        utf8(transaction.directory())},
                       source, cancel, log);
        for (auto name : {"cane-extractor", "Sly1-Release"})
            if (!fs::is_regular_file(transaction.directory() / "bin" / executableName(name)))
                throw std::runtime_error(tr("Build did not install required programs"));
        transaction.commit();
        tools = runtime / "bin";
        config["runtime_dir"] =
            utf8(locations.portable ? fs::relative(tools, locations.config) : tools);
        writeJson(locations.config / "launcher.json", config);
    }
};
}  // namespace cane
