#pragma once

#include <nlohmann/json.hpp>
#include <string_view>

namespace cane::sly4 {

// Asset versions: 1 the disc's SLY4.PSARC copied as it is (Havok converted at load); 2 the same plus the levels' native
// Havok overlays (ANIMATIONS/*.hko); 3 our install format shared with the Hackpack (data/index.hpi + .hpk packs:
// content-addressed blobs in their native forms, one copy of every asset the levels share, LZ4-compressed;
// notes/FORMATS.md). 1 and 2 are upgraded in place from their own SLY4.PSARC (no disc needed).
inline constexpr int assetVersion = 3;
inline constexpr int upgradableFrom = 1;
inline constexpr std::string_view titleId = "BCUS98247";
inline constexpr std::string_view archivePath = "SLY4.PSARC";   // (asset versions 1 and 2)
inline constexpr std::string_view installFormat = "HPK1";

inline bool manifestCurrent(const nlohmann::json& manifest) {
    const auto& files = manifest.at("files");
    return manifest.at("asset_version") == assetVersion && manifest.at("serial") == titleId &&
           manifest.value("format", std::string{}) == installFormat && files.is_array() && !files.empty();
}

// an older install that the extractor brings up to date from its own files (cane-extractor --game sly4 --output DIR)
inline bool manifestUpgradable(const nlohmann::json& manifest) {
    try {
        if (manifest.value("game", std::string{}) != "sly4" || manifest.at("serial") != titleId) return false;
        const int version = manifest.at("asset_version").get<int>();
        const auto& files = manifest.at("files");
        return version >= upgradableFrom && version < assetVersion && files.is_array() && !files.empty() &&
               files.front().at("path") == archivePath;
    } catch (...) {
        return false;
    }
}

} // namespace cane::sly4
