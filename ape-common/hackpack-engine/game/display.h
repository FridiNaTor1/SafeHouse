#pragma once
// The PC display options (QoL, notes/QOL.md): Settings.ini [Display] Window Mode / Monitor / VSync / Frame Rate Limit /
// HUD Placement and [Graphics] Renderer / Edge Smoothing, the same keys and behaviour as Sly 2's (Sly2-Release
// display.cpp): the window mode on the chosen monitor (platform/monitor_select_glfw.h), the swap interval from VSync and
// the cap, the frame-rate cap's pacer (platform/frame_pacer.h). The game's logic keeps the original's variable step at
// any rate (the PS3 game advances by the frame's measured dt, Havok in substeps of at most 1/15 s: notes/QOL.md).
#include "../../display.h"

struct GLFWwindow;
namespace cane::settings { struct Sly2Settings; }
namespace agl { struct DisplayOptions; }

namespace game::display {

struct Options {
    int windowMode = 0;        // 0 windowed, 1 borderless, 2 fullscreen
    std::string monitor;       // "" primary (monitor_select.h identifier)
    bool vsync = false;
    int frameRate = 60;        // the cap; >= 1000 uncapped
    int aspectMode = 0;       // [Display] Aspect Ratio (Fit)
    int hudPlacement = 3;      // Sly2HudPlacement: 0 4:3, 1 16:9, 2 16:10, 3 Match Screen (the default here)
};
Options& Current();
// the options from the settings file (main.cpp, at start; the PC Settings page on a change)
void Load(const Options& o);
// another game's window (Sly 4): its window for the monitor watch and whether it is hidden; without this
// the Hackpack's engine core's window and Config().hidden
void SetWindowHost(GLFWwindow* (*window)(), bool hidden);
// the window mode and the swap interval for the current options (again when they change; nothing for a hidden window)
void Apply(GLFWwindow* window);
// the main loop's wait after a presented frame: the cap (with or without VSync); nothing when uncapped
void Pace();
// the aspect the side HUDs are placed for on a window of this aspect (HUD Placement: never wider than the window)
float HudAspect(float pictureAspect);

using ape::display::Size;
// Fit the chosen picture inside the framebuffer. Presentation and input center this rectangle.
Size PictureSize(int framebufferWidth, int framebufferHeight);

// the renderer's display options from Settings.ini (Sly 2's keys: [Graphics] Internal Resolution, Anti-Aliasing (MSAA),
// [Display] Upscaling / Upscaling Preset / Upscaling Sharpness; agl.h DisplayOptions); developers' overrides for a run:
// BENTLEY_MSAA=N, BENTLEY_INTERNAL_RES=H, BENTLEY_FSR=off|0..3, BENTLEY_FSR_SHARPNESS=N
agl::DisplayOptions AglOptions(const cane::settings::Sly2Settings& s);

} // namespace game::display
