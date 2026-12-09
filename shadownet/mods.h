#pragma once
// Which mods count for the leaderboards (server/shadownet/API.md: a run with "any mod active" is refused). The rule
// for now (2026-12-01, the user decides on texture packs and language mods later):
//   counts:        mod packages (Mods/Packages/<id>, the map editor's play-test package), and the Mods folder's loose
//                  files that replace installed game files (levels, scripts, sounds, movies, ...)
//   does not count: the PS3 HD textures and other texture packs (Mods/Textures, Textures.pak), language mods
//                  (Mods/Languages/<Language>, and a package whose files are only a language: files/Languages/...)
// The games pass what they loaded (the packages' ids, whether any installed file was replaced); this file looks at the
// folders to tell a language package or loose language / texture files from a gameplay mod.
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include <nlohmann/json.hpp>

namespace shadownet::mods {
namespace fs = std::filesystem;

inline bool sameFolderName(const fs::path& p, const char* name) {
    std::string a = p.filename().string(), b = name;
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    return true;
}
// folders a texture pack or a language lives in (not gameplay)
inline bool notGameplayFolder(const fs::path& p) {
    return sameFolderName(p, "Languages") || sameFolderName(p, "Textures") || sameFolderName(p, "TexturePacks");
}
// a regular file somewhere below dir, outside the not-gameplay folders at its top
inline bool hasGameplayFiles(const fs::path& dir) {
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (e.is_directory(ec)) {
            if (notGameplayFolder(e.path()) || sameFolderName(e.path(), "Packages")) continue;
            for (const auto& f : fs::recursive_directory_iterator(e.path(), fs::directory_options::skip_permission_denied, ec))
                if (f.is_regular_file(ec)) return true;
        } else if (e.is_regular_file(ec)) {
            const std::string ext = e.path().extension().string();
            // (notes and archives lying in the folder are not mods)
            if (ext != ".txt" && ext != ".md" && ext != ".zip" && ext != ".json") return true;
        }
    }
    return false;
}
// The package folder of id under <mods>/Packages (empty: not there, e.g. the map editor's play-test package)
inline fs::path packageFolder(const fs::path& modsDir, const std::string& id) {
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(modsDir / "Packages", ec)) {
        std::ifstream in(e.path() / "mod.json", std::ios::binary);
        if (!in) continue;
        const auto j = nlohmann::json::parse(in, nullptr, false);
        if (j.is_object() && j.value("id", std::string()) == id) return e.path();
    }
    return {};
}
// A package that is only a language (its files/ holds Languages/ alone, no worlds of its own)
inline bool languageOnlyPackage(const fs::path& dir) {
    if (dir.empty()) return false;
    std::ifstream in(dir / "mod.json", std::ios::binary);
    const auto j = nlohmann::json::parse(in, nullptr, false);
    if (j.is_object() && j.contains("worlds") && j["worlds"].is_array() && !j["worlds"].empty()) return false;
    if (j.is_object() && (j.contains("custom_tasks") || j.contains("cutscenes") || j.contains("map_states") || j.contains("entries")))
        return false;
    std::error_code ec;
    bool any = false;
    for (const auto& e : fs::directory_iterator(dir / "files", ec)) {
        if (!(e.is_directory(ec) && sameFolderName(e.path(), "Languages"))) return false;
        any = true;
    }
    return any;
}

// The mods that count (ids; "mods-folder" for loose files): packages as loaded, minus the language-only ones; the
// loose folder when an installed file was replaced and the folder has files outside the languages / textures.
inline std::vector<std::string> active(const fs::path& modsDir, const std::vector<std::string>& packages, bool installedFilesReplaced) {
    std::vector<std::string> out;
    for (const auto& id : packages)
        if (!languageOnlyPackage(modsDir.empty() ? fs::path() : packageFolder(modsDir, id))) out.push_back(id);
    if (installedFilesReplaced && !modsDir.empty() && hasGameplayFiles(modsDir)) out.push_back("mods-folder");
    return out;
}

} // namespace shadownet::mods
