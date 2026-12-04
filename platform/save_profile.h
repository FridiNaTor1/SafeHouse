#pragma once

#include "install.h"
#include "settings_ini.h"

#include <algorithm>
#include <fstream>

namespace cane {

inline bool hasGameSaveOfSize(const fs::path& directory, uintmax_t bytes) {
    if (!fs::is_directory(directory)) return false;
    for (const auto& entry : fs::directory_iterator(directory)) {
        const std::string name = ini::lower(utf8(entry.path().filename()));
        if (name.size() <= 4 || name.compare(0, 4, "save") ||
            !std::all_of(name.begin() + 4, name.end(), [](char c) { return c >= '0' && c <= '9'; }))
            continue;
        if (entry.is_regular_file() && entry.file_size() == bytes) return true;
    }
    return false;
}

inline void prepareSeriesSaveProfile(GameId game, uintmax_t saveBytes, uintmax_t otherSaveBytes) {
    const std::string key = cane::game(game).key;
    if (userOverride.empty()) {
        const auto exe = executableDirectory();
        const auto separate = exe / key;
        const auto legacy = exe / "Saves";
        // Standalone builds used to keep their saves beside the executable.
        const bool useLegacy = !fs::exists(separate / "Saves") && hasGameSaveOfSize(legacy, saveBytes) &&
                               !hasGameSaveOfSize(legacy, otherSaveBytes);
        userOverride = useLegacy ? exe : separate;
    }

    const auto saves = userDirectory() / "Saves";
    fs::create_directories(saves);
    const FileLock lock(saves / ".safehouse-profile.lock");
    const auto marker = saves / ".safehouse-profile";
    if (fs::exists(marker)) {
        std::ifstream owner(marker);
        std::string ownerKey;
        if (!std::getline(owner, ownerKey) || ownerKey != key)
            throw std::runtime_error("This save folder belongs to a different game: " + utf8(saves));
    }
    if (hasGameSaveOfSize(saves, otherSaveBytes))
        throw std::runtime_error("This save folder contains saves from a different game: " + utf8(saves));
    if (fs::exists(marker)) return;

    const auto temporary = saves / ".safehouse-profile.tmp";
    std::ofstream owner(temporary, std::ios::trunc);
    owner << key << '\n';
    owner.close();
    if (!owner || !atomicReplace(temporary, marker))
        throw std::runtime_error("Could not assign the save folder to " + key + ": " + utf8(saves));
}

} // namespace cane
