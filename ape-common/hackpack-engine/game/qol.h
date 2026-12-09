#pragma once
// The PC QoL in the game's own menus (notes/QOL.md), as Sly 2 added them to its menus:
// - Exit Game (Quit to Launcher when the Collection launcher started the game: SAFEHOUSE_LAUNCHER=collection) on
//   the main menu and the minigames' pause menu, a copy of the menus' own rows; asked first with the game's Prompt
//   (the same "Are you sure ...?" box and × Yes / ○ No as the pause menu's Restart / Exit), then a clean shutdown.
// - More Settings: video, audio and controls in the original Options frame. The two binding pages
//   write to the same Settings.ini as the launcher.
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

struct GLFWwindow;
namespace gui { class Widget; struct MenuNav; }
namespace cane::settings { struct Sly2Settings; }

namespace game::qol {

// the texts in the game's language (game::Language_Get; English for the others)
enum class Txt {
    ExitGame, QuitLauncher, QuitConfirm, MoreSettings, WindowMode, Windowed, Borderless, Fullscreen, VSync, FrameRate,
    Uncapped, HudPlacement, MatchScreen, EdgeSmoothing, Renderer, Auto, AudioOutput, SystemDefault, ButtonIcons,
    AfterRestart, KeyboardControls,
    TapToStart,   // (touch play: the title's "Press START button", game/frontend.cpp)
    Resolution, Native, Upscaling, UpscalePreset, UpscaleSharpness, UltraQuality, Quality, Balanced, Performance,
    AspectRatio,
    DeleteSave, DeleteSaveConfirm, NoSaves, UnreadableSave, SaveFailed, Stages, Challenges, LoadSaveConfirm,
    SparkRunnerTilt, TiltMouse, TiltStick,
    VideoSettings, AudioSettings, Controls, ControllerControls, AlwaysShowLod0, PressStart, Language,
    // ShadowNet (game/cloud.h): the Load screen's Cross-Saves, the online boards, the startup notice
    UploadToCloud, CrossSaves, CloudWait, CloudUploadAsk, CloudReplace, CloudNoSave, CloudDownloadAsk, CloudSlotsFull,
    CloudUploaded, CloudDownloaded, CloudNetwork, CloudFailed, CloudSignIn, CloudVerify, CloudOfficial, ShadowNetNotice,
    ScoresLocal, ScoresOnline, ScoresLoading, ScoresNoDebug, SpeedrunSent,
    MotionControls,   // (Sly 4: the tilt row's label, Host::motionRow)
    Count
};
const char* Text(Txt t);

// "Exit Game" (or "Quit to Launcher")
std::string ExitLabel();
// a row named "ExitGame" under `menu` (a copy of its row `tmplName`, at y), made once; returns it
gui::Widget* EnsureExitRow(gui::Widget* menu, const char* tmplName, float y);
// the game's Prompt HUD with the quit question (the pause menu's confirm box); false: no Prompt HUD in this level
void ShowExitPrompt();
// a clean shutdown at the next frame (the window's close: the PS3's exit event -> Game_Shutdown)
void ExitGame();

// The game the page runs in (2026-12-02: Sly 4 shares this page with the Hackpack). Every member left empty
// keeps the Hackpack's own behaviour (its engine core's window, Config().userDir, Language_Get, SoundMgr, the front
// end's languages, ape::PadPhysicalBinding); a host sets what differs before opening the page.
struct Host {
    GLFWwindow* (*window)() = nullptr;                       // the game's window
    std::string (*userDir)() = nullptr;                      // the folder of its Settings.ini
    // the file's own layout (Sly 4: platform/sly4_settings.h); empty: the Hackpack's loadHackpack / saveHackpack
    void (*loadSettings)(const std::string& userDir, cane::settings::Sly2Settings& out) = nullptr;
    bool (*saveSettings)(const std::string& userDir, const cane::settings::Sly2Settings& settings) = nullptr;
    int (*language)() = nullptr;                             // the texts' column (English 0 ... Russian 12)
    void (*play)(const char* sound) = nullptr;               // ".PauseMenu_Select", ".TurnPage", ...
    void (*pageSounds)() = nullptr;                          // a page change
    bool (*offered)(const char* rowId) = nullptr;            // a row ("PcVideo", "PcSparkRunnerTilt" ...) the game has
    // (Sly 4) the tilt row is the game's motion input for every SIXAXIS use (the QTE's shake, the safe's tilt gear): its
    // label "Motion Controls" instead of "Spark Runner Tilt" (the same [Spark Runner] Tilt Input key)
    bool motionRow = false;
    // the Language row: its choices (setting, label; the first: the system's) and a change (applied at once)
    std::vector<std::pair<std::string, std::string>> (*languages)() = nullptr;
    void (*setLanguage)(const std::string& setting) = nullptr;
    void (*setPromptStyle)(int style) = nullptr;             // Button Icons
    void (*setBindings)(const int* keyboard, const int* gamepad) = nullptr;   // the 16 PS3 buttons' keys / pad buttons
    void (*setOutputDevice)(const std::string& device) = nullptr;
    int (*padBinding)(bool* connected) = nullptr;            // the pad button held now (-1 none; the controller page)
    // the original Options frame's rows the page copies (its Data label and Menu value; the row the More Settings
    // row copies) and the More Settings row's place under the page's last row
    const char* rowTemplate = "Vibration";
    const char* moreTemplate = "ResetDefaults";
    float moreStep = 70.0f;
    float rowSpacing = 45.0f;                                // the page's rows, at most this far apart
    float rowsHeight = 8 * 45.0f;                            // the height more rows share (closer and a little smaller)
};
void SetHost(const Host& host);
const Host& GetHost();

// the Options page's More Settings row (under the page's last row) in the frame `page` ("Common.3DElements.Options_Game")
void EnsureMoreRow(const std::string& page);
// the More Settings page in that frame: Open hides the page's rows and shows ours; Update true when it is closed (○:
// the settings saved, the page's own rows back)
void MorePage_Open(const std::string& page, gui::MenuNav& nav);
bool MorePage_Update(gui::MenuNav& nav, float dt, uint32_t pressed, uint32_t held);
bool MorePage_IsOpen();

} // namespace game::qol
