#pragma once

#include "private_ps3_manifest.h"
#include "../launcher/backend.h"

namespace cane::sly4 {

// SOURCE empty: an older install is upgraded in place from its own files (manifestUpgradable)
inline void installFromLauncher(LauncherBackend& backend, const std::string& source,
                                const std::atomic<bool>& cancel, const LogFunction& log) {
    const auto target = backend.baseDir(GameId::Sly4);
    std::vector<std::string> arguments{utf8(backend.binary("cane-extractor")), "--game", "sly4"};
    if (!source.empty()) arguments.insert(arguments.end(), {"--source", source});
    arguments.insert(arguments.end(), {"--output", utf8(target), "--non-interactive", "--progress=jsonl"});
    try {
        backend.explainedProcess(arguments, cancel, log);
    } catch (...) {
        if (cancel) {
            // Stop can terminate the extractor before its transaction destructor runs.
            try {
                InstallationTransaction cleanup(target);
            } catch (...) {
            }
        }
        throw;
    }
}

inline bool assetsInstalled(const LauncherBackend& backend) {
    try {
        const auto root = backend.baseDir(GameId::Sly4);
        const auto manifest = readJson(root / "installation.json");
        if (!cane::manifestCurrent(manifest, GameId::Sly4)) return false;
        for (const auto& entry : manifest.at("files")) {   // (sizes only: --verify sly4 hashes them)
            const auto file = safeAssetPath(root, entry.at("path").get<std::string>());
            if (!fs::is_regular_file(file) || fs::file_size(file) != entry.at("size").get<uint64_t>()) return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

// an install from an older asset version that the extractor upgrades in place (no disc needed)
inline bool assetsUpgradable(const LauncherBackend& backend) {
    try {
        return manifestUpgradable(readJson(backend.baseDir(GameId::Sly4) / "installation.json"));
    } catch (...) {
        return false;
    }
}

// Play: Sly4-Release beside the launcher (a CANE_BUILD_SLY4 build), the launcher's runtime contract
// (--data-dir installations/sly4 --user-dir <profile>/sly4), started in its own folder like the other games.
inline bool runtimeAvailable(const LauncherBackend& backend) {
    std::error_code ec;
    return fs::is_regular_file(backend.tools / executableName("Sly4-Release"), ec);
}

inline void play(LauncherBackend& backend, const std::atomic<bool>& cancel, const LogFunction& log) {
    if (!assetsInstalled(backend)) throw std::runtime_error(tr("Install the game with this launcher version first"));
    backend.addTrophiesIfMissing(GameId::Sly4, cancel, log);   // (docs/TROPHIES.md)
    fs::create_directories(backend.userDir(GameId::Sly4));
    backend.syncDebugMode(GameId::Sly4);
    backend.explainedProcess({utf8(backend.binary("Sly4-Release")), "--data-dir", utf8(backend.baseDir(GameId::Sly4)),
                              "--user-dir", utf8(backend.userDir(GameId::Sly4))}, cancel, log);
}

} // namespace cane::sly4
