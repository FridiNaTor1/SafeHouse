// Bentley's Hackpack's Settings.ini (platform/hackpack_settings.h): the Hackpack's defaults (HUD Placement Match Screen),
// the PC options Bentley-Release's PC Settings page and the launcher write round trip, the game's own extra keys
// ([Graphics] Edge Smoothing, [Spark Runner]) are kept, Sly-only keys are not in the file (Bentley-Release/notes/QOL.md).
#include "hackpack_settings.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
namespace st = cane::settings;
namespace fs = std::filesystem;
int s_checks = 0, s_failures = 0;
void check(bool ok, const char* what) {
    ++s_checks;
    if (!ok) ++s_failures, std::printf("FAIL: %s\n", what);
}
std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}
} // namespace

int main(int argc, char** argv) {
    const fs::path work = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "cane-hackpack-settings-test";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);

    // a fresh file: the Hackpack's defaults
    st::HackpackSettings s;
    check(st::loadHackpack(work, s) == st::Sly2Load::Missing, "no file yet");
    check(s.hudPlacement == st::HudPlacement_Match, "HUD Placement defaults to Match Screen");
    check(s.system.aspectMode == st::Aspect_Fit, "Aspect Ratio defaults to Fit");
    check(s.system.frameRate == 60, "60 FPS by default");
    check(s.system.keyboardBindings[10] == 341 && s.system.keyboardBindings[11] == 340,
          "left Ctrl and left Shift are the arcade turn defaults");
    check(!st::hackpackLod0(s), "LOD 0 forced off by default");
    check(!s.system.msaaEnabled && !s.upscale.enabled && s.system.internalResolutionHeight == 0,
          "MSAA off, upscaling (FSR) off, internal resolution native by default (every platform)");
    check(st::saveHackpack(work, s), "saved");
    const std::string text = slurp(st::sly2SettingsPath(work));
    check(text.find("Bentley's Hackpack") != std::string::npos, "the title line");
    check(text.find("HUD Placement = Match Screen") != std::string::npos, "HUD Placement written");
    for (int mode = 0; mode < st::kHackpackAspectCount; ++mode) {
        s.system.aspectMode = mode;
        const std::string keyValue = std::string("Aspect Ratio = ") + st::kHackpackAspects[mode].name;
        check(st::saveHackpack(work, s), "wrote aspect ratio");
        check(slurp(st::sly2SettingsPath(work)).find(keyValue) != std::string::npos, "aspect ratio label written");
        st::HackpackSettings readBack;
        check(st::loadHackpack(work, readBack) == st::Sly2Load::Ok && readBack.system.aspectMode == mode, "aspect ratio round trip");
    }
    check(st::hackpackFromIni("[Display]\nAspect Ratio = PS2 4:3\n").system.aspectMode == st::Aspect_4_3, "legacy 4:3 value");
    check(st::hackpackFromIni("[Display]\nAspect Ratio = PS2 16:9\n").system.aspectMode == st::Aspect_16_9, "legacy 16:9 value");
    check(text.find("Mouse Aim In Hacking") == std::string::npos && text.find("3D Mode") == std::string::npos, "no Sly-only keys");

    // the PC Settings page's values and the game's own keys round trip
    s.system.windowMode = 1, s.system.vsyncEnabled = 1, s.system.frameRate = 144, s.system.renderer = 2;
    s.system.promptStyle = 2, s.hudPlacement = st::HudPlacement_16_9, s.game.outputDevice = "Headphones";
    s.system.keyboardBindings[6] = 75;   // (Cross on K)
    s.system.gamepadBindings[6] = 1;     // (Cross on the B button)
    s.unknown.set("Graphics", "Edge Smoothing", "Off");
    s.unknown.set("Graphics", st::kHackpackLod0Key, "On");
    s.unknown.set("Spark Runner", "Tilt Input", "Mouse");
    // (hp-aa: the display options the renderer now applies, the game's Brightness slider)
    s.system.msaaEnabled = 1, s.system.msaaSamples = 8, s.system.internalResolutionHeight = 1080;
    s.upscale.enabled = 1, s.upscale.preset = 3, s.upscale.sharpness = 60;
    s.unknown.set("Graphics", "Brightness", "70");
    check(st::saveHackpack(work, s), "saved again");
    st::HackpackSettings r;
    check(st::loadHackpack(work, r) == st::Sly2Load::Ok, "read back");
    check(r.system.windowMode == 1 && r.system.vsyncEnabled == 1 && r.system.frameRate == 144 && r.system.renderer == 2,
          "display options round trip");
    check(r.system.promptStyle == 2 && r.hudPlacement == st::HudPlacement_16_9 && r.game.outputDevice == "Headphones",
          "icons, HUD placement and the output device round trip");
    check(r.system.keyboardBindings[6] == 75 && r.system.gamepadBindings[6] == 1, "bindings round trip");
    const std::string* aa = r.unknown.find("Graphics", "Edge Smoothing");
    const std::string* tilt = r.unknown.find("Spark Runner", "Tilt Input");
    check(st::hackpackLod0(r), "LOD 0 round trip");
    check(aa && *aa == "Off" && tilt && *tilt == "Mouse", "the game's own keys kept");
    check(r.system.msaaEnabled == 1 && r.system.msaaSamples == 8 && r.system.internalResolutionHeight == 1080, "MSAA / internal resolution round trip");
    check(r.upscale.enabled == 1 && r.upscale.preset == 3 && r.upscale.sharpness == 60, "upscaling round trip");
    const std::string* bright = r.unknown.find("Graphics", "Brightness");
    check(bright && *bright == "70", "Brightness kept");
    const std::string written = slurp(st::sly2SettingsPath(work));
    check(written.find("Anti-Aliasing = 8x") != std::string::npos && written.find("Upscaling = On") != std::string::npos &&
              written.find("Upscaling Preset = Performance") != std::string::npos,
          "the display keys written as Sly 2's");
    s.system.frameRate = 1000;
    st::saveHackpack(work, s);
    st::loadHackpack(work, r);
    check(r.system.frameRate >= 1000 && slurp(st::sly2SettingsPath(work)).find("Frame Rate Limit = Uncapped") != std::string::npos,
          "Uncapped");

    // revision 2 (hp-phoneaa): a file written before it (Android's Sly 2 default, 720 lines) gets Native once; a value
    // chosen after it is kept
    check(slurp(st::sly2SettingsPath(work)).find("Hackpack Revision = 3") != std::string::npos, "the revision written");
    {
        std::ofstream f(st::sly2SettingsPath(work), std::ios::binary | std::ios::trunc);
        f << "[Graphics]\nInternal Resolution = 720\nAnti-Aliasing = Off\n[SafeHouse]\nVersion = 1\n";
    }
    bool upgraded = false;
    check(st::loadHackpack(work, r, nullptr, &upgraded) == st::Sly2Load::Ok && upgraded && r.system.internalResolutionHeight == 0,
          "an older file's 720 becomes Native");
    check(st::hackpackFromIni("[Graphics]\nInternal Resolution = 720\n").system.internalResolutionHeight == 0, "the same from text");
    r.system.internalResolutionHeight = 720;
    check(st::saveHackpack(work, r), "saved with 720 chosen");
    st::HackpackSettings again;
    upgraded = true;
    st::loadHackpack(work, again, nullptr, &upgraded);
    check(again.system.internalResolutionHeight == 720 && !upgraded, "720 chosen after the upgrade is kept");
    const std::string up = slurp(st::sly2SettingsPath(work));
    check(up.find("Hackpack Revision = 3") != std::string::npos && up.find("Hackpack Revision", up.find("Hackpack Revision") + 1) == std::string::npos,
          "the revision written once");

    check(st::hackpackFromIni("[SafeHouse]\nHackpack Revision = 2\n[Keyboard]\nL1 = 1\nR1 = Left Shift\n")
              .system.keyboardBindings[10] == 341, "revision 2's default 1 is updated");
    check(st::hackpackFromIni("[SafeHouse]\nHackpack Revision = 2\n[Keyboard]\nL1 = Q\nR1 = Left Shift\n")
              .system.keyboardBindings[10] == 81, "an older custom turn key is kept");
    check(st::hackpackFromIni("[SafeHouse]\nHackpack Revision = 3\n[Keyboard]\nL1 = 1\nR1 = Left Shift\n")
              .system.keyboardBindings[10] == 49, "1 can still be bound after migration");

    fs::remove_all(work, ec);
    std::printf("hackpack-settings: %d checks, %d failures\n", s_checks, s_failures);
    return s_failures ? 1 : 0;
}
