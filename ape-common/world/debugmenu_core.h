#pragma once
// The PC debug menu shared by the Sanzaru-engine ports (Bentley's Hackpack, Sly 4), built as Sly 2's
// (Sly2-Release/debugmenu.cpp): the same switch, keys, look and behaviour; each game adds its own pages. Not in the
// original games. The pages' model (rows, navigation, sliders, status line): platform/debug_menu.h; the free camera /
// freeze camera / time keys: platform/debug_freeze.h and ../debug_controls.h.
//
// What lives here: the menu's state and navigation, the input filter (F10 / R1 + Select, the F keys, the menu's and
// the free camera's input taken from the game, the release gate), the free camera / freeze camera / game time, the
// shared pages (Speed, Free Camera, Display, Render), the panel / readout / notes drawing (the GUI's own font), the test
// aids (<PREFIX>_DEBUG_OPEN / _CHEATS / _WARP) and the "debug mode was on" flag ShadowNet reads (DebugActive()).
// What the game supplies (Game): its root page and pages, when the menu may open, the world's name, the readout's
// lines, the Follow target, its cheats and test warps, the sounds' pause, its extra render switches.
//
// With Debug mode off (Init's `on` false) nothing here reads or takes any input and every query returns the neutral
// value (not paused, 1x, HUD shown): the game runs exactly as without the menu.
#include "../debug_controls.h"
#include "../mouse_input.h"
#include "../pad_state.h"
#include "agl/agl.h"

#include "debug_menu.h"   // platform/: cane::debugmenu::Menu / Item / Page

#include <functional>
#include <string>
#include <vector>

struct GLFWwindow;

namespace ape::debugmenu {

using Item = cane::debugmenu::Item;
using Page = cane::debugmenu::Page;
using Freeze = cane::debugmenu::Freeze;

// a page's rows, as a game builds them
struct Rows {
    std::vector<Item> items;
    Item* item(const std::string& label, std::function<void()> pfn, const std::string& value = "", bool fSave = false);
    Item* dim(const std::string& label, const std::string& value = "");   // informational / not available
};

// The shared pages' kinds (a game's own kinds stay below kSharedPages; 0 is the root page).
enum SharedPage : int { kSharedPages = 900, PK_Speed = 900, PK_FreeCam, PK_Display, PK_Render };

class Game {
public:
    virtual ~Game() = default;
    // a page of the game's own (kind < kSharedPages; 0 the root): its rows and title
    virtual void PageRows(const Page& page, Rows& rows, std::string* title) = 0;
    // may the menu open now (e.g. not over the legal screens); it opened (F10 / R1 + Select)
    virtual bool CanOpen() { return true; }
    virtual void MenuOpened() {}
    // the world loaded now ("" none): the freeze camera and the frozen time end when it changes
    virtual std::string WorldName() { return {}; }
    // the Position / Level Readout's lines (after the shared perf line) and the camera line's suffix
    virtual void ReadoutLines(std::vector<std::string>& lines) {}
    virtual std::string CameraSuffix() { return {}; }
    // the world's camera transform for the readout (false: no world)
    virtual bool CameraWorld(agl::Mat4* world) { return false; }
    // Freeze Camera Follow's target (world, y up); false: none
    virtual bool FollowTarget(float pos[3]) { return false; }
    // the game's names in <PREFIX>_DEBUG_CHEATS (the shared ones are read too)
    virtual void ApplyCheats(const std::string& cheats) {}
    // <PREFIX>_DEBUG_WARP's targets
    virtual void TestWarp(const std::string& target) {}
    // once a frame before the menu's navigation (the game's pending warps ...)
    virtual void FrameBegin(float dt) {}
    // the menu open or the time frozen: the game's sounds wait
    virtual void PauseSounds(bool paused) {}
    // the game's input while the menu is closed and does not take it: the raw pad (before the filter) and the one the
    // game gets (the noclip's buttons may be taken from it)
    virtual void FilterGameInput(const PadState& raw, PadState& pad, bool shift, bool ctrl) {}
    // the Render page's game-specific switches, and how many of them are on (the root row's value)
    virtual void RenderRows(Rows& rows) {}
    virtual int RenderOn() { return 0; }
    // the prompt line: the last device was a gamepad
    virtual bool LastWasGamepad();
};

struct Setup {
    Game* game = nullptr;
    bool on = false;                         // Debug mode (the game reads Debug Mode.ini / its env override)
    std::string envPrefix;                   // "BENTLEY": BENTLEY_DEBUG_OPEN / _CHEATS / _WARP
    std::function<GLFWwindow*()> window;     // the keys (F1 / F8 / F10 / F11, Shift, Ctrl, the free camera's)
    std::function<int()> frame;              // the main loop's frame (the test aids)
    std::function<double()> clock;           // seconds (the readout's FPS, the Follow aim)
    std::vector<std::string> fonts;          // the GUI fonts to draw with, the first found
    std::string userDir;                     // Draw Dump's <user-dir>/debug/
    std::string renderEnvHint;               // the Render page's note on the start values
};

void Init(const Setup& setup);
void Shutdown();   // (the game object goes away: no more calls into it)
bool On();
// ShadowNet: Debug mode was on in this run (leaderboard / speedrun submissions are refused; shadownet's submit()
// reports it as debug_mode). Sticky for the process.
bool DebugActive();

// ---- the game's side of the frame
void FilterInput(PadState& pad, MouseState& mouse);   // pad 1 and the mouse once a frame, before the game reads them
void Frame(float dt);                                 // before the game's update
bool WorldPaused();                                   // the menu open or the time frozen: skip the game's update
float TimeScale();                                    // the game's speed (1 normal)
bool HudHidden();                                     // F11
void ViewHook(agl::View& view);                       // the world's view hook (the free / frozen view)
void Draw();                                          // after the GUI: the panel, the readouts, the notes

// ---- for the game's pages and actions
cane::debugmenu::Menu& Menu();
void Push(int kind, int arg = 0);
void Close();
void Status(const std::string& text);
void Defer(std::function<void()> fn);                 // run at the next frame, outside the menu's navigation
void ShowNote(const std::string& text);
const PadState& RawPad();                             // pad 1 as read this frame, before the filter
uint32_t RawPressed();
bool Key(int glfwKey);
bool Perf();
bool Readout();

DebugCamera& Camera();
DebugTime& Time();
void SetFreeCam(bool on);
void SetFreeze(Freeze mode);
void SetTimeFrozen(bool frozen);
void SetSpeed(float speed);
void CameraOff();                                     // a warp: the free and freeze cameras off

// the shared rows of a root page (the game puts them in its own order)
void RowSpeed(Rows& rows);
void RowFreeCam(Rows& rows);
void RowDisplay(Rows& rows);
void RowRender(Rows& rows);
void RowClose(Rows& rows);

}  // namespace ape::debugmenu
