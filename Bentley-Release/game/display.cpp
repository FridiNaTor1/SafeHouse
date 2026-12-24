// The PC display options (game/display.h; notes/QOL.md): Sly2-Release display.cpp's ApplyDisplaySettings and its
// frame-rate cap, for Bentley-Release's window.
#include <cstdlib>
#include "display.h"

#include <algorithm>
#include <cmath>

#include <GLFW/glfw3.h>

#include "../ape/core.h"
#include "../ape/headless.h"
#if BENTLEY_AGL
#include "../agl/agl.h"
#endif
#include "frame_pacer.h"
#include "hackpack_settings.h"
#include "monitor_select_glfw.h"

namespace game::display {
namespace {
Options g_opt;
cane::monitor::Placement g_placement;
bool g_swapPaces = false;
unsigned g_swapGeneration = 0;

int refreshRate(GLFWwindow* window) {
    GLFWmonitor* m = cane::monitor::refreshMonitor(window, g_opt.windowMode, g_opt.monitor);
    const GLFWvidmode* mode = m ? glfwGetVideoMode(m) : nullptr;
    return mode ? mode->refreshRate : 0;
}
} // namespace

Options& Current() { return g_opt; }

void Load(const Options& o) {
    g_opt = o;
    g_opt.windowMode = std::clamp(g_opt.windowMode, 0, 2);
    // (developers: BENTLEY_FRAME_RATE=N overrides the cap for a run without touching Settings.ini: device measurements)
    if (const char* e = std::getenv("BENTLEY_FRAME_RATE"); e && std::atoi(e) > 0) g_opt.frameRate = std::atoi(e);
    g_opt.frameRate = std::max(30, g_opt.frameRate);
    g_opt.hudPlacement = std::clamp(g_opt.hudPlacement, 0, 3);
}

void Apply(GLFWwindow* window) {
    if (!window || ape::Config().hidden || ape::Headless()) return;
    cane::monitor::watchConnections();
    cane::monitor::applyWindowMode(window, g_placement, g_opt.windowMode, g_opt.monitor);
    // the swap interval (Sly 2): with VSync, 1 when the cap reaches the refresh rate (the swap paces), 2 for a cap of
    // half of it; another cap is held by the timer between the vblanks
    int interval = 0, rate = 0;
    bool paces = false;
    if (g_opt.vsync) {
        interval = 1;
        rate = refreshRate(window);
        const bool truncated = rate < 100 && rate % 10 == 9;   // (Windows reports 59.94 Hz as 59)
        if (rate > 0 && g_opt.frameRate >= rate && !truncated) paces = true;
        else if (rate > 0 && g_opt.frameRate * 2 == rate) interval = 2, paces = true;
    }
#if BENTLEY_AGL
    agl::SetSwapInterval(interval);
#else
    glfwSwapInterval(interval);
#endif
    static int sInterval = -1, sRate = -1, sCap = -1, sMode = -1;
    static std::string sMonitor;
    if (interval != sInterval || rate != sRate || g_opt.frameRate != sCap || g_opt.windowMode != sMode || g_opt.monitor != sMonitor) {
        sInterval = interval, sRate = rate, sCap = g_opt.frameRate, sMode = g_opt.windowMode, sMonitor = g_opt.monitor;
        ++g_swapGeneration;
    }
    g_swapPaces = paces;
}

void Pace() {
    static cane::FramePacer pacer;
    // a monitor plugged / unplugged: the window mode again
    if (GLFWwindow* w = ape::ApeCore_Window(); w && cane::monitor::connectionsChanged(g_placement)) Apply(w);
    if (g_opt.frameRate < 1000) pacer.Wait(g_opt.frameRate, g_swapPaces, g_swapGeneration);
}

Size PictureSize(int framebufferWidth, int framebufferHeight) {
    const int width = std::max(1, framebufferWidth);
    const int height = std::max(1, framebufferHeight);
    const auto& choice = cane::settings::hackpackAspect(g_opt.aspectMode);
    if (!choice.width) return {width, height};
    const double aspect = double(choice.width) / choice.height;
    const int fittedHeight = std::max(1, int(std::lround(width / aspect)));
    if (fittedHeight <= height) return {width, fittedHeight};
    return {std::max(1, int(std::lround(height * aspect))), height};
}

float HudAspect(float a) {
    switch (g_opt.hudPlacement) {
    case 0: return std::min(a, 4.0f / 3.0f);
    case 1: return std::min(a, 16.0f / 9.0f);
    case 2: return std::min(a, 16.0f / 10.0f);
    default: return a;
    }
}

#if BENTLEY_AGL
agl::DisplayOptions AglOptions(const cane::settings::Sly2Settings& s) {
    agl::DisplayOptions d;
    d.internalHeight = s.system.internalResolutionHeight;
#if defined(__SWITCH__) && !defined(__SWITCH2__)
    d.internalHeight = std::min(d.internalHeight, 1080);   // (a larger one set before the page stopped there)
#endif
    d.msaa = s.system.msaaEnabled && s.system.msaaSamples > 1 ? s.system.msaaSamples : 0;
    d.upscale = s.upscale.enabled != 0;
    d.upscalePreset = s.upscale.preset;
    d.upscaleSharpness = s.upscale.sharpness;
    if (const char* e = std::getenv("BENTLEY_MSAA")) d.msaa = std::atoi(e);
    if (const char* e = std::getenv("BENTLEY_INTERNAL_RES")) d.internalHeight = std::atoi(e);
    if (const char* e = std::getenv("BENTLEY_FSR")) d.upscale = std::string(e) != "off", d.upscalePreset = d.upscale ? std::atoi(e) : d.upscalePreset;
    if (const char* e = std::getenv("BENTLEY_FSR_SHARPNESS")) d.upscaleSharpness = std::atoi(e);
    return d;
}
#endif

} // namespace game::display
