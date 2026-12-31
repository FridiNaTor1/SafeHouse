// The PC display options (game/display.h; notes/QOL.md): Sly2-Release display.cpp's ApplyDisplaySettings and its
// frame-rate cap, for Bentley-Release's window.
#include <cstdlib>
#include "display.h"

#include <algorithm>

#include <GLFW/glfw3.h>

#include "../ape/core.h"
#include "agl/headless.h"
#if BENTLEY_AGL
#include "agl/agl.h"
#endif
#include "frame_pacer.h"
#include "hackpack_settings.h"
#include "monitor_select_glfw.h"

namespace game::display {
namespace {
Options g_opt;
cane::monitor::Placement g_placement;
ape::display::SwapPolicy g_swap;
GLFWwindow* (*g_hostWindow)() = nullptr;
bool g_hostHidden = false;
GLFWwindow* window() { return g_hostWindow ? g_hostWindow() : ape::ApeCore_Window(); }
bool hidden() { return g_hostWindow ? g_hostHidden : ape::Config().hidden; }

int refreshRate(GLFWwindow* window) {
    GLFWmonitor* m = cane::monitor::refreshMonitor(window, g_opt.windowMode, g_opt.monitor);
    const GLFWvidmode* mode = m ? glfwGetVideoMode(m) : nullptr;
    return mode ? mode->refreshRate : 0;
}
} // namespace

Options& Current() { return g_opt; }

void SetWindowHost(GLFWwindow* (*w)(), bool h) { g_hostWindow = w, g_hostHidden = h; }

void Load(const Options& o) {
    g_opt = o;
    g_opt.windowMode = std::clamp(g_opt.windowMode, 0, 2);
    // (developers: BENTLEY_FRAME_RATE=N overrides the cap for a run without touching Settings.ini: device measurements)
    if (const char* e = std::getenv("BENTLEY_FRAME_RATE"); e && std::atoi(e) > 0) g_opt.frameRate = std::atoi(e);
    g_opt.frameRate = std::max(30, g_opt.frameRate);
    g_opt.hudPlacement = std::clamp(g_opt.hudPlacement, 0, 3);
}

void Apply(GLFWwindow* window) {
    if (!window || hidden() || ape::Headless()) return;
    cane::monitor::watchConnections();
    cane::monitor::applyWindowMode(window, g_placement, g_opt.windowMode, g_opt.monitor);
    g_swap.Configure(g_opt.vsync, g_opt.frameRate, g_opt.vsync ? refreshRate(window) : 0,
                     g_opt.windowMode, g_opt.monitor);
#if BENTLEY_AGL
    agl::SetSwapInterval(g_swap.Interval());
#else
    glfwSwapInterval(g_swap.Interval());
#endif
}

void Pace() {
    static cane::FramePacer pacer;
    // a monitor plugged / unplugged: the window mode again
    if (GLFWwindow* w = window(); w && cane::monitor::connectionsChanged(g_placement)) Apply(w);
    if (g_opt.frameRate < ape::display::kUncappedFrameRate)
        pacer.Wait(g_opt.frameRate, g_swap.Paces(), g_swap.Generation());
}

Size PictureSize(int framebufferWidth, int framebufferHeight) {
    const auto& choice = cane::settings::hackpackAspect(g_opt.aspectMode);
    return ape::display::FitPicture({framebufferWidth, framebufferHeight}, {choice.width, choice.height});
}

float HudAspect(float aspect) { return ape::display::HudAspect(aspect, g_opt.hudPlacement); }

#if BENTLEY_AGL
agl::DisplayOptions AglOptions(const cane::settings::Sly2Settings& s) {
    auto d = ape::display::ToRenderOptions({
        .internalHeight = s.system.internalResolutionHeight,
        .msaaEnabled = s.system.msaaEnabled != 0,
        .msaaSamples = s.system.msaaSamples,
        .upscale = s.upscale.enabled != 0,
        .upscalePreset = s.upscale.preset,
        .upscaleSharpness = s.upscale.sharpness,
    });
    if (const char* e = std::getenv("BENTLEY_MSAA")) d.msaa = std::atoi(e);
    if (const char* e = std::getenv("BENTLEY_INTERNAL_RES")) d.internalHeight = std::atoi(e);
    if (const char* e = std::getenv("BENTLEY_FSR")) d.upscale = std::string(e) != "off", d.upscalePreset = d.upscale ? std::atoi(e) : d.upscalePreset;
    if (const char* e = std::getenv("BENTLEY_FSR_SHARPNESS")) d.upscaleSharpness = std::atoi(e);
    return d;
}
#endif

} // namespace game::display
