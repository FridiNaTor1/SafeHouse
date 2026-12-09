#pragma once
// ApeCore: the engine's config, init / update, the app state, the PS3 sysutil events and the clock
// (main() fills the config at 0xebd6a0; ApeCore_Init 0x4a6db0, ApeCore_Update 0x460ff4).
#include <cstdint>
#include <string>

#include "../../app_lifecycle.h"
#include "../../pad_input.h"

struct GLFWwindow;

namespace ape {

// the config main() fills before ParseCommandLine (0x32ffa8: app name, heap sizes, title id ...). The heap sizes are
// the PS3's budgets; kept for reference, our allocators do not need them.
struct ApeCoreConfig {
    const char* appName = "Sly4HackPack";    // 0xebd6a0
    const char* titleId = "NPUA80882";       // 0xebd8b8
    const char* storageName = "storage";     // 0xebd87c
    uint32_t mainHeap = 0x1900000, vramHeap = 0x800000, streamHeap = 0xc8000;   // 0xebd880 / 888 / 884
    float guiWidth = 300.0f, guiHeight = 50.0f;   // 0xebd728 / 72c (0x43960000, 0x42480000)
    float fixedDt = 0.25f;                   // 0xebd6d8 (0x3e800000: the clock's largest step)
    bool packedLevels = false;               // 0xebd74a
    bool looseLevels = false;                // 0xebd749
    bool cookedSceneNames = true;            // 0xebd74b
    // ours (the launcher's runtime contract and the dev options)
    std::string dataDir;                     // --data-dir: installations/hackpack
    std::string userDir;                     // --user-dir: <profile>/hackpack
    std::string bootTrace;                   // --boot-trace FILE
    int frames = 0;                          // --frames N: quit after N frames of the main loop (tests)
    std::string screenshot;                  // --screenshot FILE.ppm: the last frame (with --frames)
    std::string loadingScreenshot;           // --loading-screenshot FILE.ppm: the loading screen's first frame
    int width = 1280, height = 720;
    bool hidden = false;                     // --hidden: no visible window (tests / checks)
    // from Settings.ini ([Display] Window Mode, V-Sync)
    int windowMode = 0;                      // 0 windowed, 1 borderless, 2 fullscreen (game/display.cpp applies it)
    bool vsync = true;
    std::string audioOutput;                 // [Audio] Output Device ("" the system default)
    float volumes[3] = {1, 1, 1};            // [Audio] Sound Effects / Music / Dialogue Volume (0..1)
    int renderer = 0;                        // [Graphics] Renderer: 0 Auto, 1 Vulkan, 2 OpenGL (BENTLEY_RENDERER wins)
    // from Settings.ini: the keyboard bindings (system_settings.h order: Up, Down, Left, Right, Square, Circle, Cross,
    // Triangle, Start, Select, L1, R1, L2, R2, L3, R3; GLFW keys or mouse buttons), the prompt icons, the language
    int keyboardBindings[16] = {87, 83, 65, 68, 2000, 69, 32, 81, 257, 259, 341, 340, 50, 51, 258, 2001};
    // the controller bindings (GLFW gamepad buttons 0..14, 1000 / 1001 the triggers; the launcher's remapping), the same order
    int gamepadBindings[16] = {11, 13, 14, 12, 2, 1, 0, 3, 7, 6, 4, 5, 1000, 1001, 9, 10};
    int promptStyle = 0, alwaysOriginalPsPrompts = 0;
    std::string language;                    // [Language] Language: "" = Auto (the PC's), else a name ("French")
    bool languageMenu = false;               // --language-menu: the title's language menu (state 3) as if
                                             // Game.LanguageSelectEnabled were on
    // tests / comparisons: a fixed 1/59.94 s step per frame, no pacing (the reference rig's virtual clock)
    bool fixedStep = false;
    std::string input;                       // --input "start@1600,cross@1750+6": pad 1 presses at main-loop frames
    std::string shots;                       // --shots "title@1500,menu@1700": screenshots (PPM) at frames
    std::string shotDir = ".";               // --shot-dir DIR
    std::string shotFormat;                  // --shot-format png|ppm (png when headless, else ppm)
    std::string startLevel;                  // --level NAME: straight into a minigame stage (SystemCrackerA)
};
ApeCoreConfig& Config();

// The app state the main loop runs on (DAT_00d05a5c).
AppState AppState_Get();
void AppState_Set(AppState s);

// SysUtil_CheckCallback (cellSysutilCheckCallback + the game's callback 0xcb6e10): the window's close button is the
// PS3's "exit game" event (flag 0x10 in 0xea2ee8)
void SysUtil_CheckCallback();
// the repeated block after each SysUtil_CheckCallback in main(): the event flags -> the app state; false: exit
bool SysUtil_Continue();

// ApeCore_Init 0x4a6db0: 1 = memory, allocators, debug font, the window and the render device; -2 = after the
// shaders are mounted (the second stage)
bool ApeCore_Init(int stage);
void ApeCore_Update(int mode);   // 0x460ff4: the clock, input, the job scheduler
void ApeCore_Shutdown();

GLFWwindow* ApeCore_Window();
// the engine as a guest in another game (ape-common/minigames/hackpack_guest.h, game/guest.cpp): the host's window
// (its renderer already running), then each frame the host's step and pad 1 instead of ApeCore_Update's own reading
void ApeCore_GuestBegin(GLFWwindow* window);
// pad2: the second player's pad (port 1: a 2-player minigame), null: none
void ApeCore_GuestFrame(float dt, const PadState& pad, const PadState* pad2 = nullptr);
void ApeCore_GuestEnd();

// the clock (DAT_0100c418: the frame's dt, seconds; the timebase in DAT_00f95ad8)
float Clock_FrameDt();
double Clock_Seconds();   // since start (the PS3's timebase / 79.8 MHz)

const PadState& Pad(int port);
void PadRumble(int port, float strength, float duration);
void SetControllerVibration(bool enabled);
void NotePadTilt();
// the main loop's frame number (0 = the first frame after the loading screen)
int Frame();
void Frame_Advance();

const MouseState& Mouse();

// a filter over pad 1 and the mouse once a frame, after they are read and before the game sees them (the debug menu,
// game/debugmenu.cpp: the menu's and the free camera's input taken from the game)
void SetInputFilter(InputFilter f);
// the touch controls' filter (game/touch.cpp), before the debug menu's: the on-screen sticks and buttons into pad 1,
// taps into the mouse (the menus)
void SetTouchFilter(InputFilter f);
// pad 1 had a real controller this frame (SDL / GLFW gamepad), and any of its buttons or sticks moved
bool PadPhysicalActive();
bool PadPhysicalConnected();
// First physical button down on pad 1 in the binding format, or -1.
int PadPhysicalBinding();

} // namespace ape
