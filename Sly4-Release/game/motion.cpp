// The SIXAXIS's motion for Sly 4: see motion.h.
#include "motion.h"

#include "pad_state.h"
#include "pcsettings.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>

#if SLY4_HACKPACK_GUEST
#include "hackpack-engine/game/tilt.h"
#endif

namespace cane::sly4::motion {
namespace {

#if SLY4_HACKPACK_GUEST
namespace tilt = game::tilt;
tilt::ShakeInput g_shake;
tilt::Input g_tilt;

Source from(tilt::Source s) {
    switch (s) {
    case tilt::Source::Gyro: return Source::Gyro;
    case tilt::Source::Mouse: return Source::Mouse;
    case tilt::Source::Stick: return Source::Stick;
    case tilt::Source::Script: return Source::Script;
    default: return Source::None;
    }
}

// the shared [Spark Runner] keys of Sly 4's Settings.ini (missing ones: their defaults, not written)
tilt::Settings settings() {
    tilt::IniKeys keys;
    keys.find = [](const char* key) { return pc::Kept("Spark Runner", key); };
    return tilt::SettingsFrom(keys);
}
#endif

float g_channels[3]{0, -113.0f / 511.0f, 0};
float g_reading[3]{0, -1, 0};
Source g_shakeSource = Source::None, g_tiltSource = Source::None;

}  // namespace

void Update(GLFWwindow* window, const ape::PadState& padIn, bool gamepad, float dt) {
    ape::PadState pad = padIn;
    pad.connected = gamepad;
    double cx = 0, cy = 0;
    bool mouseOk = false, held = false;
#if SLY4_HACKPACK_GUEST
    const tilt::Settings set = settings();
    g_shake.SetSettings(set);
    g_tilt.SetSettings(set);
    if (window && glfwGetWindowAttrib(window, GLFW_FOCUSED)) {
        // (the window's pixels -> the 1280 x 720 GUI space, so the travel is the same at any size: as Spark Runner)
        glfwGetCursorPos(window, &cx, &cy);
        int ww = 1280, wh = 720;
        glfwGetWindowSize(window, &ww, &wh);
        if (ww > 0) cx *= 1280.0 / ww, cy *= 1280.0 / ww;
        mouseOk = !gamepad;
        held = mouseOk && glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT + set.mouseButton) == GLFW_PRESS;
    }
    g_shake.Update(pad, cx, cy, mouseOk);
    const tilt::V3 ch = g_shake.Channels();
    std::copy(ch.begin(), ch.end(), g_channels);
    g_shakeSource = from(g_shake.Active());
    g_tilt.Update(pad, cx, cy, held, dt);
    if (g_tilt.Scripted()) {
        const tilt::V3 r = g_tilt.ScriptedReading();
        std::copy(r.begin(), r.end(), g_reading);
    } else {
        // the pad tilted right by Right(): its reading's x = -Right() (tilt.h SixaxisForWorldTilt, as Spark Runner's
        // verified mapping: the right side down reads -x)
        const tilt::V3 r = tilt::SixaxisForWorldTilt(g_tilt.Right(), g_tilt.Forward());
        std::copy(r.begin(), r.end(), g_reading);
    }
    g_tiltSource = from(g_tilt.Active());
    if (g_tiltSource == Source::None) g_tiltSource = gamepad ? Source::Stick : Source::Mouse;
#else
    // (no shared engine: the stick alone)
    (void)window, (void)dt, (void)cx, (void)cy, (void)mouseOk, (void)held;
    const float x = std::clamp((float(pad.lx) - 128.0f) / 127.0f, -1.0f, 1.0f);
    g_reading[0] = -x, g_reading[1] = -std::sqrt(std::max(0.0f, 1 - x * x)), g_reading[2] = 0;
    g_shakeSource = g_tiltSource = Source::Stick;
#endif
}

const float* ShakeChannels() { return g_channels; }
Source ShakeSource() { return g_shakeSource; }

void TiltReading(float out[3]) { std::copy(g_reading, g_reading + 3, out); }
Source TiltSource() { return g_tiltSource; }
void TiltRecentre() {
#if SLY4_HACKPACK_GUEST
    g_tilt.Recentre();
#endif
}

std::string ShakePrompt() {
    switch (g_shakeSource) {
    case Source::Stick: return "$LSTICK_LR_ANIM $STR_SHAKE";
    case Source::Mouse: return "Move the mouse left and right quickly to shake";
    default: return "";
    }
}

std::string TiltPrompt() {
    switch (g_tiltSource) {
    case Source::Stick: return "$LSTICK_LR_ANIM $STR_ROTATE";
    case Source::Mouse: return "Hold the left mouse button and move the mouse to turn";
    default: return "";
    }
}

}  // namespace cane::sly4::motion
