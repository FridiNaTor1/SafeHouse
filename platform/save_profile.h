#pragma once

#include "install.h"
#include "settings_ini.h"

#include <algorithm>
#include <cstdio>

namespace cane {

// Sly 2's and Sly 3's save slots have the same names (save1 ...) and differ in size only.
inline bool hasGameSaveOfSize(const fs::path& directory, uintmax_t bytes) {
    std::error_code ec;
    for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = ini::lower(utf8(it->path().filename()));
        if (name.size() <= 4 || name.compare(0, 4, "save") ||
            !std::all_of(name.begin() + 4, name.end(), [](char c) { return c >= '0' && c <= '9'; }))
            continue;
        std::error_code entryError;
        if (it->is_regular_file(entryError) && it->file_size(entryError) == bytes && !entryError) return true;
    }
    return false;
}

// Where a game started without --user-dir (not by the launcher) keeps its saves, settings and mods: a folder of its own
// beside the executable, so that Sly 2 and Sly 3 never share Saves/. A folder from before that rule (everything directly
// beside the executable) stays in use. Never stops the game: a save slot of the other game is skipped when the slots are
// read, and setAsideOtherGameSave keeps it when its slot is written.
inline void prepareSeriesSaveProfile(GameId game, uintmax_t saveBytes, uintmax_t otherSaveBytes) {
    if (userOverride.empty()) {
        std::error_code ec;
        const auto exe = executableDirectory();
        const auto separate = exe / cane::game(game).key;
        const bool own = hasGameSaveOfSize(exe / "Saves", saveBytes);
        const bool other = hasGameSaveOfSize(exe / "Saves", otherSaveBytes);
        const bool files = fs::exists(exe / "Settings.ini", ec) || fs::is_directory(exe / "Mods", ec);
        if (fs::exists(separate, ec) || !(own || (files && !other))) userOverride = separate;
    }
    const auto saves = userDirectory() / "Saves";
    if (hasGameSaveOfSize(saves, otherSaveBytes))
        std::fprintf(stderr, "%s also holds saves of another game. They are not used and are kept.\n", utf8(saves).c_str());
}

// Before a slot is written: a save of the other game (its size) under that name is renamed to save1.sly3, save1.sly3-2 ...
inline bool setAsideOtherGameSave(const fs::path& file, uintmax_t otherSaveBytes, GameId other) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec) || fs::file_size(file, ec) != otherSaveBytes || ec) return true;
    fs::path kept = file;
    kept += std::string(".") + cane::game(other).key;
    const fs::path first = kept;
    for (int i = 2; fs::exists(kept, ec); ++i) kept = first, kept += "-" + std::to_string(i);
    fs::rename(file, kept, ec);
    return !ec;
}

} // namespace cane
