#pragma once

#include "mod_sdk.h"
#include "loc_core.h"
#include "../../platform/mod_config.h"
#include "../../platform/sly3_settings.h"
#include "../backend.h"

namespace cane::ui::modsdk {
struct LevelLaunch {
    std::string id, region;
};

inline std::vector<std::string> levelArguments(const fs::path& runtime, const fs::path& data,
                                              const fs::path& user, const fs::path& languages, const LevelLaunch& selected) {
    if (!mods::levels::validLevelId(selected.id)) throw std::runtime_error(tr("SlyForge could not complete the request."));
    const auto dir = user / "Mods" / mods::kPackagesFolder / selected.id;
    // The card might still be visible after a disable, update or removal.
    mods::levels::installed(dir, selected.region);
    auto profile = user;
    for (const auto& part : {std::string("LevelPlaytests"), selected.id, selected.region}) {
        profile /= part;
        fs::create_directory(profile);
        mods::config::safePath(profile);
    }
    return {utf8(runtime), "--data-dir", utf8(data), "--user-dir", utf8(profile), "--languages-dir", utf8(languages),
            "--mod-test-world", "--no-mod-packages", "--mod-level-package", utf8(dir)};
}

inline void playLevel(LauncherBackend& backend, const LevelLaunch& selected,
                      const std::atomic<bool>& cancel, const LogFunction& log) {
    constexpr auto gameId = GameId::Sly3;
    if (regionName(backend.selectedRegion(gameId)) != selected.region || backend.needsReextract(gameId) ||
        !backend.assetsInstalled(gameId) || !backend.runtimeAvailable(gameId))
        throw std::runtime_error(tr("Install the game with this launcher version first"));
    const auto runtime = backend.binary(game(gameId).runtime);
    bool supported = false;
    const auto code = runProcess({utf8(runtime), "--mod-level-package-support"}, backend.tools, cancel,
        [&](const std::string& line) { if (line == "slyforge-level-package/1") supported = true; });
    if (cancel) return;
    if (code != 0 || !supported) throw std::runtime_error(tr("Install the game with this launcher version first"));
    const auto args = levelArguments(runtime, backend.dataDir(gameId), backend.userDir(gameId),
                                     backend.languagesDir(gameId), selected);
    if (!cancel) backend.explainedProcess(args, cancel, log);
}

struct SeaLaunch {
    std::string id, digest, region, language;
};

inline bool authorized(const Result& library, const SeaLaunch& selected) {
    const auto found = library.digests.find(selected.id);
    return library.status == Status::Done && library.sea.contains(selected.id) &&
           found != library.digests.end() && found->second == selected.digest;
}

// Read the normal game's preference without copying or migrating its profile.
// The game and the launcher spell Norwegian "no" and "nb" respectively.
inline std::string seaLanguage(const fs::path& user, const fs::path& languages, const std::string& fallback) {
    settings::Sly3Settings options;
    if (settings::loadSly3(user, options) != settings::Sly2Load::Ok || options.game.language.empty()) return fallback;
    const auto& key = options.game.language;
    const auto code = [](const std::string& locale) {
        auto iso = mods::archive_detail::asciiLower(locale.substr(0, locale.find_first_of("-_")));
        if (iso.size() != 2 || iso.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != iso.npos) return std::string{};
        if (iso == "no" || iso == "nn") iso = "nb";
        return iso;
    };
    const auto name = key.substr(0, key.find(" ("));
    if (const auto index = loc::gameLanguage(name); index >= 0) return code(loc::gameCodes()[size_t(index)]);
    for (const auto& language : l10n::languages())
        if (name == language.english) return language.code;
    if (const auto iso = code(name); !iso.empty()) return iso;
    if (key.find('/') != key.npos || !mods::archive_detail::safeComponent(key)) return fallback;
    for (const auto& root : {languages, user / "Mods" / "Languages"}) {
        try {
            const auto meta = mods::config::read(root / mods::pathOf(key) / "language.json");
            if (const auto iso = code(meta.value("code", "")); !iso.empty()) return iso;
        } catch (const std::exception&) {
            // Text-only packs need not supply language metadata.
        }
    }
    return fallback;
}

// Only launch a built-in scenario. No executable, arguments, profile path or
// language come from the package. Check each profile component before use.
inline std::vector<std::string> seaArguments(const fs::path& runtime, const fs::path& data,
                                             const fs::path& user, const fs::path& languages, const SeaLaunch& selected) {
    const auto root = user / "Mods";
    if (!validId(selected.id) || !validDigest(selected.digest) ||
        (selected.region != "Europe" && selected.region != "USA") ||
        selected.language.size() != 2 || selected.language.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos)
        throw std::runtime_error(tr("SlyForge could not complete the request."));
    const auto meta = mods::config::read(root / mods::kPackagesFolder / selected.id / mods::kManifestName);
    if (meta.at("format") != mods::kFormat || meta.at("format_version") != 3 || meta.at("game") != "sly3" ||
        meta.at("id") != selected.id || meta.at("launch") != "sea" || meta.at("runtime").at("abi") != "0.1" ||
        meta.at("runtime").contains("behavior")) throw std::runtime_error(tr("SlyForge could not complete the request."));
    auto profile = user;
    for (const auto& part : {std::string("Playtests"), selected.id, selected.region}) {
        profile /= part;
        fs::create_directory(profile);
        mods::config::safePath(profile);
    }
    return {utf8(runtime), "--data-dir", utf8(data), "--user-dir", utf8(profile), "--languages-dir", utf8(languages),
            "--mods", utf8(root), "--guest-library", utf8(root), "--no-mod-packages",
            "--guest-required", selected.id, "--mod-sea-test", "--sea-actor", "44092",
            "--sea-ai", "off", "--sea-language", seaLanguage(user, languages, selected.language)};
}

inline void playSea(LauncherBackend& backend, const SeaLaunch& selected,
                    const std::atomic<bool>& cancel, const LogFunction& log) {
    constexpr auto gameId = GameId::Sly3;
    if (regionName(backend.selectedRegion(gameId)) != selected.region || backend.needsReextract(gameId) ||
        !backend.assetsInstalled(gameId) || !backend.runtimeAvailable(gameId))
        throw std::runtime_error(tr("Install the game with this launcher version first"));
    const auto user = backend.userDir(gameId);
    // The card may have stayed open during an update or a permission change.
    // Use the same native reader that checked this standalone package for the card.
    Request check{Action::List, user / "Mods", selected.region};
    check.regionalLibrary = true;
    const auto live = dispatch(check, cancel);
    if (cancel) return;
    if (!authorized(live, selected)) throw std::runtime_error(tr("Review mod permissions in SlyForge."));
    auto args = seaArguments(backend.binary(game(gameId).runtime), backend.dataDir(gameId), user,
                             backend.languagesDir(gameId), selected);
    if (!cancel) backend.explainedProcess(args, cancel, log);
}
} // namespace cane::ui::modsdk
