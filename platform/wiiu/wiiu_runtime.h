#pragma once
// The Wii U build's runtime (platform/wiiu/wiiu_runtime.cpp): the program's entry (ProcUI, the SD card), the folders,
// the log, and the pieces the shared platform code asks of a console (the audio output, the graphics backend).
//
// The SD card (fs:/vol/external01):
//   wiiu/apps/sly2wiiu/sly2.wuhb    the program
//   wiiu/sly2/data/                 the converted game (the PC SafeHouse's Sly 2 installation folder, as it is)
//   wiiu/sly2/user/                 saves and settings
//   wiiu/sly2/log.txt               the log (stdout and stderr)
#include <cstddef>
#include <cstdint>
#include <string>

namespace CaneWiiU
{
struct Paths
{
    std::string base;   // fs:/vol/external01/wiiu/sly2
    std::string data;   // base/data
    std::string user;   // base/user
};
const Paths& GetPaths();

// The graphics backend (platform/wiiu/gl_gx2*.cpp): the OpenGL subset the game uses on GX2.
struct Graphics
{
    bool (*initialize)(unsigned width, unsigned height);
    void (*shutdown)();
    void (*present)();
    void (*setSwapInterval)(int interval);
    void* (*procAddress)(const char* name);
};
const Graphics& GetGraphics();

// ProcUI: false once the program must end (HOME menu: Close Software). Polled by glfwPollEvents.
bool MainLoop();
// True while the program is in the foreground (not in the HOME menu).
extern bool g_fSmoothEdges; // the edges smoothed in the copy to the screen (the display options' Anti-Aliasing)
extern bool g_fOnGamePad;   // the picture is on the GamePad, not the TV (a tap on its screen changes it)
// The panel shown on the GamePad while the game is on the TV (shop.cpp DrawPadPanel): its texture (0: none, the GamePad
// shows g_uIdleTexture), counted up at each new picture; the taps on it (the screen's fractions) outside the corner that moves
// the game's picture.
extern unsigned g_uPanelTexture, g_cPanelDrawn;
extern unsigned g_uIdleTexture;   // (the GamePad's picture while there is no panel: shop.cpp LoadPadIdlePicture)
extern volatile unsigned g_cPanelTap;
extern volatile float g_xPanelTap, g_yPanelTap;
// The binocucom's view (cplcy.cpp CPRECON::Update, on the step's thread): how far the GamePad was turned to the right and up since the last
// step, in radians; false when it is not the controller used. The view is shown on the GamePad meanwhile, the game's own
// on the TV: every other picture is the one's or the other's (game.cpp).
bool GamePadLook(float* pdradRight, float* pdradUp);
extern volatile unsigned g_cLook;       // (its steps)
extern int g_nLookFrame;                // (this picture: 0 as always, 1 the view's, for the GamePad, 2 the TV's meanwhile)
bool GamePadUsed();         // (the controller used last is the GamePad)
void SoundToScreen();       // (the game's main thread: the sound to the screen that has the picture; audio_wiiu.cpp)
bool Foreground();
// True on Cemu, false on a console (by where the code runs: Cemu loads it at 0x02000000, the console's loader
// 0x0A000000 higher). For Cemu's workarounds that cost a console time.
bool IsCemu();
// While a world loads (on the game's main thread, seconds): the last picture, the wipe's mask, shown again and again a little
// larger and smaller. LoadPictures begins and ends it, LoadTick, called all over the loading (szWhere: what was just done,
// for the log), draws one when it is time.
void LoadPictures(bool fOn);
void LoadTick(const char* szWhere);
// How often the foreground was released to the HOME menu.
unsigned Releases();
// (gl_gx2.cpp) From the profiler's alarm: notes when the GPU finished the last frame.
void GpuTick();
// The game's next step beside the drawing (game.cpp): a thread of its own on core 2. StartStep hands it the work, WaitStep
// returns when it is done (both on the game's main thread).
bool SwitchOn(const char* name);      // (a file of that name in wiiu/sly2 on the SD card)
void StartStep(void (*pfn)());
void WaitStep();
bool OnStepThread();
void StepAllocOn();                    // (step_alloc.cpp)
extern bool g_fStepBusy;              // (between the two)
extern volatile unsigned g_cStepsAhead, g_usStepAhead, g_usStepWait;   // (since the last log line)
// The game's Quit: the Wii U Menu is launched and ProcUI serviced until it ends the program (MainLoop's exit). Does
// not return.
[[noreturn]] void QuitToMenu();

// (audio_wiiu.cpp) Stops the mixer thread and the AX output before the program ends.
void StopAudio();

// A line in the log (also what printf writes).
void Log(const char* format, ...) __attribute__((format(printf, 1, 2)));
}  // namespace CaneWiiU
