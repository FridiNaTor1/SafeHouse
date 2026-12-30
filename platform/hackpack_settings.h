#pragma once
// Bentley's Hackpack's settings file: <user-dir>/Settings.ini (the launcher's <profile>/hackpack), the same commented
// INI format as Sly 2's and Sly 3's (sly2_settings.h: comments, forgiving key spellings, defaults for unreadable values,
// unknown keys kept, atomic writes). The schema is Sly 3's (sly3_settings.h) without its Sly-only keys: the PC options
// (display, graphics, audio, controller / keyboard bindings) apply to the Hackpack as they are; the game's own options
// (its Options menu) are extra keys (Brightness, Movie Volume, Edge Smoothing, [Spark Runner]). Bentley-Release reads
// it at start (main.cpp) and its menus' Options / PC Settings write it (Bentley-Release/notes/QOL.md).
#include <string>
#include <string_view>
#include "sly3_settings.h"

namespace cane::settings {

struct HackpackAspect {
    const char* name;
    int width, height;
};
inline constexpr HackpackAspect kHackpackAspects[] = {
    {"Fit", 0, 0}, {"4:3", 4, 3}, {"16:9", 16, 9}, {"16:10", 16, 10}, {"21:9", 21, 9}, {"32:9", 32, 9},
};
inline constexpr int kHackpackAspectCount = int(std::size(kHackpackAspects));

inline const HackpackAspect& hackpackAspect(int mode) {
    return kHackpackAspects[std::clamp(mode, 0, kHackpackAspectCount - 1)];
}

inline bool hackpackHasKey(std::string_view section, std::string_view key) {
    if (!sly3HasKey(section, key)) return false;
    if (section == "Mouse") return false;                       // (no mouse aim in the Hackpack's games)
    if (section == "Graphics" && key == "3D Mode") return false;
    if (section == "Display" && key == "Trophy Messages") return false;   // (Sly 1, 2 and 3 only)
    if (key == "Brightness" || key == "Dead Zone") return false;   // (its own Brightness is an extra key, 0 to 100)
    if (section == "Controller") {
        for (const char* kind : kSly3CameraKinds)
            if (key.substr(0, std::string_view(kind).size()) == kind) return false;
    }
    return true;
}

inline const std::vector<Sly2Key>& hackpackSchema() {
    static const std::vector<Sly2Key> schema = [] {
        std::vector<Sly2Key> k;
        for (const Sly2Key& key : sly3Schema()) {
            if (!hackpackHasKey(key.section, key.key)) continue;
            if (std::string_view(key.section) == "Display" && std::string_view(key.key) == "Aspect Ratio") {
                std::vector<names::Named> choices;
                for (int i = 0; i < kHackpackAspectCount; ++i) choices.push_back({i, kHackpackAspects[i].name});
                Sly2Key aspect = detail::choiceKey("Display", "Aspect Ratio", "Fit, 4:3, 16:9, 16:10, 21:9 or 32:9",
                                                  &SystemSettings::aspectMode, choices);
                const auto read = aspect.read;
                aspect.read = [read](Sly2Settings& settings, const std::string& value) {
                    // Previous Hackpack files shared the Sly 2 schema even though the picture always filled the screen.
                    const std::string name = ini::keyForm(value);
                    if (name == "auto" || name == "matchscreen") return read(settings, "Fit");
                    if (name == "ps24:3") return read(settings, "4:3");
                    if (name == "ps216:9") return read(settings, "16:9");
                    return read(settings, value);
                };
                k.push_back(std::move(aspect));
            } else {
                k.push_back(key);
            }
        }
        return k;
    }();
    return schema;
}

inline const std::vector<std::pair<const char*, const char*>>& hackpackSections() {
    static const std::vector<std::pair<const char*, const char*>> sections = [] {
        std::vector<std::pair<const char*, const char*>> v;
        for (const auto& section : sly3Sections())
            if (std::string_view(section.first) != "Mouse") v.push_back(section);
        return v;
    }();
    return sections;
}

// The Hackpack's own defaults (Sly 2's otherwise): HUD Placement Match Screen (the HUDs out to the window's sides, as the
// game has always drawn them: notes/GUI.md "Wider than 16:9"; 4:3 / 16:9 / 16:10 keep them inside that box); Internal
// Resolution Native on every platform (Sly 2's phones / iOS start at 720 lines; the Hackpack runs at 60 at the phone's
// native size: Bentley-Release/notes/RENDER.md "Mobile / tile GPUs")
inline Sly2Settings hackpackDefaults() {
    Sly2Settings s;
    s.hudPlacement = HudPlacement_Match;
    s.system.internalResolutionHeight = 0;
    s.system.keyboardBindings[10] = 341;  // Left Ctrl (arcade turn left)
    return s;
}

inline const GameIniLayout& hackpackLayout() {
    static const GameIniLayout layout{ hackpackSchema, hackpackSections, "SafeHouse - Bentley's Hackpack settings.", false, hackpackDefaults };
    return layout;
}

using HackpackSettings = Sly2Settings;

// The file's revision ([SafeHouse] Hackpack Revision; kept among the unknown keys, written by every save). Files without
// it (or older) are updated once on reading (hackpackUpgrade):
//   2 (hp-phoneaa, 2026-11-25): Internal Resolution Native. The files written before were made with Sly 2's defaults,
//     720 lines on Android / iOS, which the game did not apply until hp-aa (nobody could choose it), so an older file's
//     value is not the user's: it becomes Native (the Hackpack's default; 60 fps at the phone's 3120 x 1440).
//   3 (2026-11-29): Ctrl / Shift replaces 1 / Shift for arcade turns.
inline constexpr int kHackpackRevision = 3;
inline constexpr const char* kHackpackRevisionKey = "Hackpack Revision";
inline int hackpackRevision(const HackpackSettings& s) {
    const std::string* v = s.unknown.find(kSly2MetaSection, kHackpackRevisionKey);
    if (!v) return 1;
    try { return std::stoi(*v); } catch (...) { return 1; }
}
inline void stampHackpackRevision(HackpackSettings& s) {
    if (hackpackRevision(s) < kHackpackRevision) s.unknown.set(kSly2MetaSection, kHackpackRevisionKey, std::to_string(kHackpackRevision));
}
inline void hackpackUpgrade(HackpackSettings& s) {
    if (hackpackRevision(s) < 2) s.system.internalResolutionHeight = hackpackDefaults().system.internalResolutionHeight;
    if (hackpackRevision(s) < 3 && s.system.keyboardBindings[10] == 49 && s.system.keyboardBindings[11] == 340)
        s.system.keyboardBindings[10] = hackpackDefaults().system.keyboardBindings[10];
    stampHackpackRevision(s);
}

inline constexpr const char* kHackpackLod0Key = "Always Show LOD 0";
inline bool hackpackLod0(const HackpackSettings& settings) {
    const auto* v = settings.unknown.find("Graphics", kHackpackLod0Key);
    return v && ini::keyForm(*v) == "on";
}

inline HackpackSettings hackpackFromIni(std::string_view text, std::vector<std::string>* invalidOut = nullptr) {
    HackpackSettings s = gameFromIni(text, hackpackLayout(), invalidOut);
    hackpackUpgrade(s);
    return s;
}
// upgradedOut: the file was an older revision (the caller may write it back, so the upgrade happens once)
inline Sly2Load loadHackpack(const fs::path& userDir, HackpackSettings& out, std::vector<std::string>* invalidOut = nullptr,
                             bool* upgradedOut = nullptr) {
    const Sly2Load result = loadGameIni(userDir, hackpackLayout(), out, invalidOut);
    const bool older = (result == Sly2Load::Ok || result == Sly2Load::Migrated) && hackpackRevision(out) < kHackpackRevision;
    if (older) hackpackUpgrade(out);
    else stampHackpackRevision(out);   // (the defaults are the current revision's)
    if (upgradedOut) *upgradedOut = older;
    return result;
}
inline bool saveHackpack(const fs::path& userDir, const HackpackSettings& s) {
    HackpackSettings copy = s;
    stampHackpackRevision(copy);
    return saveGameIni(userDir, hackpackLayout(), copy);
}

} // namespace cane::settings
