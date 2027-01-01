#pragma once
// Sly 4's PC settings file: <user-dir>/Settings.ini (the launcher's <profile>/sly4). Sly 4 runs on the Hackpack's
// engine, so the file is the Hackpack's schema (hackpack_settings.h: display, graphics, the audio output device, the
// language, the controller bindings, the button icons) with its own title; the game's own options (subtitles, radar,
// brightness, the volumes, vibration) stay in sly4-options.ini, the in-game Options page's file (2026-12-02).
#include "hackpack_settings.h"

namespace cane::settings {

using Sly4Settings = Sly2Settings;

inline Sly2Settings sly4Defaults() { return hackpackDefaults(); }

inline const GameIniLayout& sly4Layout() {
    static const GameIniLayout layout{ hackpackSchema, hackpackSections, "SafeHouse - Sly Cooper: Thieves in Time settings.", false, sly4Defaults };
    return layout;
}

inline Sly2Load loadSly4(const fs::path& userDir, Sly4Settings& out, std::vector<std::string>* invalidOut = nullptr) {
    return loadGameIni(userDir, sly4Layout(), out, invalidOut);
}
inline bool saveSly4(const fs::path& userDir, const Sly4Settings& s) { return saveGameIni(userDir, sly4Layout(), s); }

} // namespace cane::settings
