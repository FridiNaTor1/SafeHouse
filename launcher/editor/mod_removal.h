#pragma once

#include "mod_sdk.h"
#include "../../platform/mod_config.h"

namespace cane::ui::modremoval {
namespace fs = std::filesystem;

// Legacy packages have no exhaustive file list. Keep the whole directory,
// including any user additions, outside the game's package search path.
inline std::string reviewLegacy(const fs::path& modsDir, const fs::path& package,
                                const std::string& id, const std::string& game) try {
    if (!mods::validId(id) || !mods::archive_detail::safeComponent(id) ||
        mods::archive_detail::asciiLower(id).ends_with(".disabled") ||
        package.parent_path() != modsDir / mods::kPackagesFolder ||
        (package.filename() != id && package.filename() != id + ".disabled")) return {};
    const auto file = package / mods::kManifestName;
    mods::config::safePath(file);
    if (!fs::is_regular_file(file) || fs::hard_link_count(file) != 1 || fs::file_size(file) > 512 * 1024) return {};
    mods::Manifest manifest;
    std::string error;
    if (!mods::readManifest(package, manifest, error) || manifest.id != id ||
        (!manifest.game.empty() && manifest.game != game)) return {};
    return mods::manifestToJson(manifest).dump();
} catch (const std::exception&) {
    return {};
}

inline std::string legacyDependent(const fs::path& packages, const std::string& id) {
    for (const auto& entry : fs::directory_iterator(packages)) {
        const auto name = mods::utf8Of(entry.path().filename());
        if (name.empty() || name.front() == '.' || name.ends_with(".disabled") ||
            !modsdk::plainPath(entry.path(), true) || !modsdk::plainPath(entry.path() / mods::kManifestName, false)) continue;
        mods::Manifest other;
        std::string error;
        if (!mods::readManifest(entry.path(), other, error) || other.id == id) continue;
        for (const auto& dep : other.dependencies)
            if (dep.id == id) return other.id;
    }
    return {};
}

inline bool retireLegacy(const fs::path& modsDir, const fs::path& package, const std::string& id,
                         const std::string& game, const std::string& reviewed) try {
    if (reviewed.empty() || reviewLegacy(modsDir, package, id, game) != reviewed ||
        !legacyDependent(package.parent_path(), id).empty()) return false;
    const auto removed = modsDir / "Removed";
    fs::create_directory(removed);
    mods::config::safePath(removed);
    const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
    const auto bucket = removed / std::to_string(stamp);
    if (!fs::create_directory(bucket)) return false;
    mods::config::safePath(bucket);
    // Same-volume rename only. Never copy, follow links or recursively delete.
    fs::rename(package, bucket / package.filename());
    return true;
} catch (const std::exception&) {
    return false;
}
} // namespace cane::ui::modremoval
