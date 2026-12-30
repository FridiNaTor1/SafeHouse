#pragma once
// Sly 3's settings file: <user-dir>/Settings.ini (the launcher's <profile>/sly3), the same commented INI format as
// Sly 2's (sly2_settings.h: comments, forgiving key spellings, defaults for unreadable values, unknown keys kept,
// atomic writes) with Sly 3's own schema. The game (Sly3-Release display.cpp, menu.cpp) and the launcher's Settings
// page read and write it through this one table. Sly3-Release/notes/QOL3_2026-11-10.md.
//
// The schema is Sly 2's keys that Sly 3 has (the PC options and the original options both games share: vibration,
// speakers, music / effects volume, USB Headset, the audio devices, the language: the PS3 import's French / Spanish)
// without Sly 2's own: the original's Invert Binocucom / Invert Turret (Sly 3's Camera Options instead), the
// keyboard's tank tracks, the hacking minigame's mouse aim and the VR section (no VR for Sly 3 yet).
//
// Migration: with no Settings.ini the old Saves/system_settings.dat is read once (as for Sly 2). Sly 3 never had a
// playable save to take options from, so there are no pending save options.
#include <string_view>
#include "sly1_settings.h"   // (Brightness and Dead Zone, as Sly 1's)

namespace cane::settings {

inline bool sly3HasKey(std::string_view section, std::string_view key) {
    if (section == "VR") return false;
    if (section == "Language" && key == "Voices") return false;   // (Sly 3: English voices only, nothing to choose)
    if (section == "Controller" && (key == kSaveOptionInvertBinocucom || key == kSaveOptionInvertTurret)) return false;
    if (section == "Keyboard" && (key == "Tank Left Track" || key == "Tank Right Track")) return false;
    if (section == "Mouse" && key == "Mouse Aim In Hacking") return false;
    return true;
}

// Sly 3's Camera Options pages (the menu's 0x88..0x8E, one per camera kind: orig3 0x345F90), each with Left/Right
// and Up/Down Default / Reversed (0x8F..0x92). The game resolves linked axes before mirroring them into a save.
inline constexpr const char* kSly3CameraKinds[7] = { "Camera", "Binocucom", "Grapple-Cam", "Turret", "Strafe", "Swimming", "Harpoon" };

// The PS2's own choices per axis are 0 and 1; "Camera" (2) follows the normal view on that axis. The default is the
// PS2's (0), for new profiles too.
inline constexpr int kSly3FollowCamera = 2;
inline constexpr bool sly3CanFollowCamera(int kind) { return kind == 1 || kind == 4; }

inline bool sly3CameraReversed(const int prefs[8][2], int kind, int axis, bool padInvert) {
    if (prefs[kind][axis] != kSly3FollowCamera || !sly3CanFollowCamera(kind)) return prefs[kind][axis] == 1;
    const bool reversed = prefs[0][axis] == 1;
    // Strafe shares the follow camera's orbit and stick inversion. Binocucom
    // uses the left stick directly and pans the view instead of orbiting it.
    if (kind == 4) return reversed;
    return (reversed != padInvert) != (axis == 0);
}

// Sly 3 can skip the cel pass entirely. Keep the Sly 2 minimum unchanged.
inline constexpr int kSly3OutlineThicknessMin = 0;

inline const std::vector<Sly2Key>& sly3Schema() {
    static const std::vector<Sly2Key> schema = [] {
        std::vector<Sly2Key> k;
        for (const Sly2Key& key : sly2Schema()) {
            if (!sly3HasKey(key.section, key.key)) continue;
            k.push_back(key);
            if (std::string_view(key.section) == "Graphics" && std::string_view(key.key) == "Outline Thickness") {
                k.back().comment = "0 turns off outlines. 25 to 300% adjusts their thickness. The original width is 100%.";
                k.back().read = [read = key.read](Sly2Settings& s, const std::string& value) {
                    int n = -1;
                    if (!names::parseInt(value, n) || n != 0) return read(s, value);
                    s.outlineThickness = 0;
                    return true;
                };
            }
        }
#ifdef _WIN32
        k.push_back(detail::gameBoolKey("Audio", "Controller Speaker",
                                        "Play dialogue through a compatible PlayStation controller speaker over USB or Bluetooth",
                                        &Sly2GameOptions::controllerSpeaker));
#endif
        static std::vector<std::string> names;   // (the keys' storage: Sly2Key holds pointers)
        names.reserve(14);
        for (int kind = 0; kind < 7; ++kind)
            for (int axis = 0; axis < 2; ++axis) {
                names.push_back(std::string(kSly3CameraKinds[kind]) + (axis ? " Up/Down" : " Left/Right"));
                k.push_back({ "Controller", names.back().c_str(),
                              kind == 0 && axis == 0 ? "Default or Reversed. Use Camera for Binocucom or Strafe to follow the normal view per axis." : nullptr,
                              [kind, axis](const Sly2Settings& s) {
                                  const int choice = s.game.camReverse[kind][axis];
                                  return std::string(choice == kSly3FollowCamera ? "Camera" : choice ? "Reversed" : "Default");
                              },
                              [kind, axis](Sly2Settings& s, const std::string& v) {
                                  const std::string f = ini::keyForm(v);
                                  if (sly3CanFollowCamera(kind) && f == "camera") return s.game.camReverse[kind][axis] = kSly3FollowCamera, true;
                                  if (f == "reversed" || f == "on") return s.game.camReverse[kind][axis] = 1, true;
                                  if (f == "default" || f == "off") return s.game.camReverse[kind][axis] = 0, true;
                                  return false;
                              } });
            }
        k.push_back(detail::gameBoolKey("Controller", "Tunnel Left Stick Swims",
                                        "The dive through the tunnel at Kaine Island. Off: as on the PS2 (the left stick aims, a button press is one stroke).\n"
                                        "On: the left stick swims, the right stick aims, held buttons go on swimming",
                                        &Sly2GameOptions::tunnelStick));
        k.push_back(detail::sly1PercentKey("Controller", "Dead Zone", "5 to 50 (%): how far a stick moves before it counts",
                                           &Sly1Options::deadZone, 5, 50));
        k.push_back(detail::sly1PercentKey("Graphics", "Brightness", "50 to 150 (%): the picture's gamma; 100 is the original's",
                                           &Sly1Options::gamma, 50, 150));
        // (s3-3dtoggle) the original's 3-D (anaglyph) mode: off by default (never asked, not offered)
        k.push_back(detail::gameBoolKey("Graphics", "3D Mode",
                                "On: the original's red / cyan 3-D glasses mode is offered (the 3-D question, the job chooser's\n"
                                "\"in 3-D\" start). Off: never asked, the normal picture",
                                &Sly2GameOptions::mode3d));
#ifdef _WIN32
        k.push_back({ "Graphics", "OpenGL Presentation", "Automatic or Native. Takes effect the next time the game starts.",
                      [](const Sly2Settings& s) { return std::string(s.game.nativeOpenGLPresentation ? "Native" : "Automatic"); },
                      [](Sly2Settings& s, const std::string& v) {
                          const std::string mode = ini::keyForm(v);
                          if (mode != "automatic" && mode != "native") return false;
                          s.game.nativeOpenGLPresentation = mode == "native";
                          return true;
                      } });
#endif
        return k;
    }();
    return schema;
}

inline const std::vector<std::pair<const char*, const char*>>& sly3Sections() {
    static const std::vector<std::pair<const char*, const char*>> sections = [] {
        std::vector<std::pair<const char*, const char*>> v;
        for (const auto& section : sly2Sections())
            if (sly3HasKey(section.first, "")) v.push_back(section);
        return v;
    }();
    return sections;
}

inline const GameIniLayout& sly3Layout() {
    static const GameIniLayout layout{ sly3Schema, sly3Sections, "SafeHouse - Sly 3: Honor Among Thieves settings.", false };
    return layout;
}

using Sly3Settings = Sly2Settings;
inline void normalizeSly3ControllerSpeaker(Sly3Settings& s) {
#ifdef _WIN32
    // Older builds stored the controller choice in the USB headset output field.
    if (s.game.headsetOutputDevice == "DS4 speaker" || s.game.headsetOutputDevice == "PS5 speaker") {
        s.game.controllerSpeaker = 1;
        s.game.headsetOutputDevice.clear();
    }
#else
    (void)s;
#endif
}
inline fs::path sly3SettingsPath(const fs::path& userDir) { return sly2SettingsPath(userDir); }
inline std::string sly3ToIni(const Sly3Settings& s) { return gameToIni(s, sly3Layout()); }
inline Sly3Settings sly3FromIni(std::string_view text, std::vector<std::string>* invalidOut = nullptr) {
    Sly3Settings s = gameFromIni(text, sly3Layout(), invalidOut);
    normalizeSly3ControllerSpeaker(s);
    return s;
}
inline Sly2Load loadSly3(const fs::path& userDir, Sly3Settings& out, std::vector<std::string>* invalidOut = nullptr) {
    const Sly2Load result = loadGameIni(userDir, sly3Layout(), out, invalidOut);
    normalizeSly3ControllerSpeaker(out);
    return result;
}
inline bool saveSly3(const fs::path& userDir, const Sly3Settings& s) { return saveGameIni(userDir, sly3Layout(), s); }

} // namespace cane::settings
