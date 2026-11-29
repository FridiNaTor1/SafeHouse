#pragma once
// The PC QoL in the game's own menus (notes/QOL.md), as Sly 2 added them to its menus:
// - Exit Game (Quit to Launcher when the Collection launcher started the game: SAFEHOUSE_LAUNCHER=collection) on
//   the main menu and the minigames' pause menu, a copy of the menus' own rows; asked first with the game's Prompt
//   (the same "Are you sure ...?" box and × Yes / ○ No as the pause menu's Restart / Exit), then a clean shutdown.
// - More Settings: video, audio and controls in the original Options frame. The two binding pages
//   write to the same Settings.ini as the launcher.
#include <cstdint>
#include <string>

namespace gui { class Widget; struct MenuNav; }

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

// the Options page's More Settings row (under the page's last row) in the frame `page` ("Common.3DElements.Options_Game")
void EnsureMoreRow(const std::string& page);
// the More Settings page in that frame: Open hides the page's rows and shows ours; Update true when it is closed (○:
// the settings saved, the page's own rows back)
void MorePage_Open(const std::string& page, gui::MenuNav& nav);
bool MorePage_Update(gui::MenuNav& nav, float dt, uint32_t pressed, uint32_t held);
bool MorePage_IsOpen();

} // namespace game::qol
