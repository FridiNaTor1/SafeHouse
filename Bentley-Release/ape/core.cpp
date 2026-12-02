#if BENTLEY_AGL
#include "agl/agl.h"
#endif
#include "core.h"
#include "rng.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "controller_family.h"
#include "gl_context.h"

#include "glfw_platform.h"
#if defined(BENTLEY_SDL2)
#include <SDL.h>
#endif

#include "../game/display.h"
#include "../game/render2d.h"
#include "ape.h"
#include "headless.h"

namespace ape {

Rng& GameRng() {
    static Rng r;
    return r;
}

namespace {
AppState g_state = App_Starting;
uint32_t g_sysEvents = 0;          // 0xea2ee8: 0x10 exit, 4 / 0x80 / 0x100 system menu, 2 resume
GLFWwindow* g_window = nullptr;
std::chrono::steady_clock::time_point g_start, g_last;
float g_dt = 1.0f / 60.0f;
PadState g_pads[2];
#if defined(BENTLEY_SDL2)
SDL_GameController* g_controllers[2] = {nullptr, nullptr};
struct Rumble {
    float strength = 0, duration = 0, remaining = 0;
    std::chrono::steady_clock::time_point lastWrite;
};
Rumble g_rumble[2];

void sendRumble(int port, uint16_t high) {
    if (auto* pad = g_controllers[port]) SDL_GameControllerRumble(pad, 0, high, high ? 120 : 0);
}

void updateRumble() {
    for (int port = 0; port < 2; ++port) {
        auto& r = g_rumble[port];
        if (r.remaining <= 0) continue;
        r.remaining -= g_dt;
        if (r.remaining > 0 && g_last - r.lastWrite < std::chrono::milliseconds(16)) continue;
        const float strength = r.strength * std::max(0.0f, r.remaining) / r.duration;
        sendRumble(port, uint16_t(std::lround(strength * 65535.0f)));
        r.lastWrite = g_last;
    }
}
#endif
bool g_vibrationEnabled = true;
int g_frame = 0;
MouseState g_mouse;
double g_pendingScroll = 0;
InputFilter g_inputFilter = nullptr, g_touchFilter = nullptr;
bool g_padActive = false, g_padConnected = false;
uint32_t g_padCursorInput = 0;
int g_padBinding = -1;
bool g_cursorPadPressed = false, g_desktopInput = false, g_cursorHidden = false;
bool g_desktopInputThisFrame = false;
#if defined(BENTLEY_SDL2) && (defined(__ANDROID__) || defined(CANE_IOS))
// the device's own accelerometer (a phone / tablet: Spark Runner's tilt without a gyro pad), opened at the first use
SDL_Sensor* g_deviceAccel = nullptr;
bool g_deviceAccelTried = false;
// its reading in a pad's frame (SDL's pad axes: x right, y up out of the face, z towards the player) for the display's
// rotation: the device held in landscape like a pad, the screen its face. false without a sensor.
bool deviceAccel(float out[3]) {
    if (!g_deviceAccelTried) {
        g_deviceAccelTried = true;
        if (SDL_InitSubSystem(SDL_INIT_SENSOR) == 0)
            for (int i = 0; i < SDL_NumSensors(); ++i)
                if (SDL_SensorGetDeviceType(i) == SDL_SENSOR_ACCEL) {
                    g_deviceAccel = SDL_SensorOpen(i);
                    if (g_deviceAccel) {
                        std::printf("Tilt: the device's accelerometer (%s)\n", SDL_SensorGetDeviceName(i) ? SDL_SensorGetDeviceName(i) : "?");
                        break;
                    }
                }
        if (!g_deviceAccel) std::printf("Tilt: no accelerometer on this device\n");
    }
    if (!g_deviceAccel) return false;
    SDL_SensorUpdate();
    float d[3] = {0, 0, 0};   // (the device's natural (portrait) frame: x right, y up, z out of the screen)
    if (SDL_SensorGetData(g_deviceAccel, d, 3) != 0) return false;
    float sx = -d[1], sy = d[0];   // landscape, its right side up (SDL_ORIENTATION_LANDSCAPE, Android's ROTATION_90)
    switch (SDL_GetDisplayOrientation(0)) {
    case SDL_ORIENTATION_LANDSCAPE_FLIPPED: sx = d[1], sy = -d[0]; break;
    case SDL_ORIENTATION_PORTRAIT: sx = d[0], sy = d[1]; break;
    case SDL_ORIENTATION_PORTRAIT_FLIPPED: sx = -d[0], sy = -d[1]; break;
    default: break;
    }
    out[0] = sx, out[1] = d[2], out[2] = -sy;   // (the pad's: right, out of its face, towards the player)
    return true;
}
#endif
struct ScriptedPress { int frame, hold; uint32_t bits; int axis = -1, value = 128; };   // axis 0..3: lx ly rx ry, 4..6: SIXAXIS x y z
std::vector<ScriptedPress> g_scripted;

// "start@1600,cross@1750+6" -> presses (6 frames by default)
void parseInput(const std::string& spec) {
    static const struct { const char* name; uint32_t bit; } names[] = {
        {"select", Pad_Select}, {"l3", Pad_L3}, {"r3", Pad_R3}, {"start", Pad_Start}, {"up", Pad_Up}, {"right", Pad_Right},
        {"down", Pad_Down}, {"left", Pad_Left}, {"l2", Pad_L2}, {"r2", Pad_R2}, {"l1", Pad_L1}, {"r1", Pad_R1},
        {"triangle", Pad_Triangle}, {"circle", Pad_Circle}, {"cross", Pad_Cross}, {"square", Pad_Square}};
    size_t i = 0;
    while (i < spec.size()) {
        size_t e = spec.find(',', i);
        if (e == std::string::npos) e = spec.size();
        const std::string item = spec.substr(i, e - i);
        const size_t at = item.find('@');
        if (at != std::string::npos) {
            ScriptedPress sp{std::atoi(item.c_str() + at + 1), 6, 0};
            const size_t plus = item.find('+', at);
            if (plus != std::string::npos) sp.hold = std::max(1, std::atoi(item.c_str() + plus + 1));
            for (const auto& n : names)
                if (item.compare(0, at, n.name) == 0 && std::strlen(n.name) == at) sp.bits = n.bit;
            // a stick: "lx=0@5400+60" (0..255, 128 centre; the reference rig's route "stick" steps)
            static const char* axes[4] = {"lx=", "ly=", "rx=", "ry="};
            for (int k = 0; k < 4; ++k)
                if (item.compare(0, 3, axes[k]) == 0) sp.axis = k, sp.value = std::clamp(std::atoi(item.c_str() + 3), 0, 255);
            // the SIXAXIS: "sz=400@5420+150" (raw 0..1023, the rig's "tilt" steps; Spark Runner)
            static const char* sensors[3] = {"sx=", "sy=", "sz="};
            for (int k = 0; k < 3; ++k)
                if (item.compare(0, 3, sensors[k]) == 0) sp.axis = 4 + k, sp.value = std::clamp(std::atoi(item.c_str() + 3), 0, 1023);
            if (sp.bits || sp.axis >= 0) g_scripted.push_back(sp);
        }
        i = e + 1;
    }
}

// the cursor in the 1280x720 GUI space (render2d's letterbox), clicks as edges
void readMouse() {
    MouseState& m = g_mouse;
    m.scroll = 0;
    m.moved = m.clicked = m.rightClicked = m.leftHeld = false;
    if (!g_window) return;
    double cx, cy;
    int ww, wh;
    glfwGetCursorPos(g_window, &cx, &cy);
    glfwGetWindowSize(g_window, &ww, &wh);
    if (ww <= 0 || wh <= 0) return;
    const auto picture = game::display::PictureSize(ww, wh);
    int w = picture.width, h = picture.width * 9 / 16;
    if (h > picture.height) h = picture.height, w = picture.height * 16 / 9;
    w = std::max(1, w);
    h = std::max(1, h);
    const float x = float((cx - (ww - w) / 2.0) * 1280.0 / w), y = float((cy - (wh - h) / 2.0) * 720.0 / h);
    const bool focused = glfwGetWindowAttrib(g_window, GLFW_FOCUSED) && glfwGetWindowAttrib(g_window, GLFW_HOVERED);
    m.inside = focused && x >= 0 && y >= 0 && x < 1280 && y < 720;
    if (m.inside && (x != m.x || y != m.y) && m.x >= 0) m.moved = true;
    m.x = x, m.y = y;
    if (m.inside) {
        m.scroll = int(std::clamp(g_pendingScroll, -24.0, 24.0));
        g_pendingScroll -= m.scroll;
    } else {
        g_pendingScroll = 0;
    }
    static bool left = false, right = false;
    const bool l = glfwGetMouseButton(g_window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    const bool r = glfwGetMouseButton(g_window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
    m.leftHeld = focused && l;
    if (m.inside && l && !left) m.clicked = true;
    if (m.inside && r && !right) m.rightClicked = true;
    left = l, right = r;
    if (m.moved || m.clicked || m.rightClicked || m.scroll) cane::input::tracker().noteMouse();
}
} // namespace

ApeCoreConfig& Config() {
    static ApeCoreConfig c;
    return c;
}

AppState AppState_Get() { return g_state; }
void AppState_Set(AppState s) { g_state = s; }

void SysUtil_CheckCallback() {
    if (g_window) {
        glfwPollEvents();
        if (glfwWindowShouldClose(g_window)) g_sysEvents |= 0x10;
    }
}

bool SysUtil_Continue() {
    // main()'s block: exit -> 4; the system menu (4 / 0x80 / 0x100) -> 2; resumed (2) -> 1; else stays
    if (g_sysEvents & 0x10) return g_state = App_Exit, false;
    if (g_sysEvents & (4 | 0x80 | 0x100)) g_state = App_SystemMenu;
    else if (g_sysEvents & 2) g_state = App_Running;
    return g_state != App_Exit;
}

bool ApeCore_Init(int stage) {
    TraceCall("ApeCore_Init", "%d", stage);
    ApeCoreConfig& c = Config();
    if (stage == 1) {
        g_start = g_last = std::chrono::steady_clock::now();
        if (!cane::initGlfw()) {
            std::fprintf(stderr, "Bentley-Release: GLFW could not start\n");
            return false;
        }
        // the window and its renderer come from the render layer (agl::OpenWindow; RENDER_API.md): Vulkan (the shared
        // cane layer, BENTLEY_RENDERER=vulkan|opengl) with OpenGL 4.3 as the fallback; the 2D goes through agl
        // (game/render2d_agl.cpp)
        // (the window opens windowed; game/display.cpp then applies Settings.ini's window mode on the chosen monitor,
        // as Sly 2 does: Borderless / Fullscreen on Vulkan as on OpenGL)
        GLFWmonitor* monitor = nullptr;
        int w = c.width, h = c.height;
        bool decorated = true;
#if BENTLEY_AGL
        agl::WindowOptions wo;
        wo.width = w, wo.height = h, wo.visible = !c.hidden, wo.monitor = monitor, wo.decorated = decorated;
        wo.allowVulkan = true;
        wo.renderer = c.renderer;
        g_window = agl::OpenWindow(wo);
#else
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        if (c.hidden) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        if (!decorated) glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
        g_window = glfwCreateWindow(w, h, "Bentley's Hackpack", monitor, nullptr);
#endif
        if (!g_window) {
            std::fprintf(stderr, "Bentley-Release: no OpenGL window\n");
            return false;
        }
#if !defined(__ANDROID__) && !defined(CANE_IOS) && !defined(__SWITCH__) && !defined(CANE_VITA)
        glfwSetCursorPosCallback(g_window, [](GLFWwindow*, double, double) { g_desktopInput = true; });
        glfwSetMouseButtonCallback(g_window, [](GLFWwindow*, int, int action, int) {
            if (action == GLFW_PRESS) g_desktopInput = true;
        });
        glfwSetKeyCallback(g_window, [](GLFWwindow*, int, int, int action, int) {
            if (action == GLFW_PRESS) g_desktopInput = true;
        });
        glfwSetScrollCallback(g_window, [](GLFWwindow*, double, double y) {
            g_pendingScroll = std::clamp(g_pendingScroll + y, -24.0, 24.0);
            g_desktopInput = true;
        });
#endif
        r2d::Config ac;
        ac.window = g_window;
        ac.vsync = c.vsync ? 1 : 0;
        if (!r2d::Init(ac)) return false;
        r2d::MakeCurrent(false);   // the context goes to whichever thread draws (the loading screen first)
#if defined(BENTLEY_SDL2)
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE, "1", SDL_HINT_DEFAULT);
        SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE, "1", SDL_HINT_DEFAULT);
        // (headless: no pads at all, only --input: a pad plugged into the machine must not change a test run)
        if (!Headless()) SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
#if defined(__ANDROID__) || defined(CANE_IOS)
        // the touch controls read SDL's fingers themselves (game/touch.cpp): no mouse made from them; Android's Back
        // reaches the game (Escape: back in the menus, the pause in a stage) instead of closing its activity
        SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
        SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
#endif
#endif
    }
    return true;
}

namespace {
// the PS3 buttons from a pad's buttons (GLFW gamepad indices, 15 / 16 the triggers) by Config().gamepadBindings
// (system_settings.h order: Up, Down, Left, Right, Square, Circle, Cross, Triangle, Start, Select, L1, R1, L2, R2, L3, R3;
// a binding: 0..14 a button, 1000 / 1001 the left / right trigger)
uint32_t boundButtons(const bool phys[17]) {
    static const uint32_t bits[16] = {Pad_Up, Pad_Down, Pad_Left, Pad_Right, Pad_Square, Pad_Circle, Pad_Cross, Pad_Triangle,
                                      Pad_Start, Pad_Select, Pad_L1, Pad_R1, Pad_L2, Pad_R2, Pad_L3, Pad_R3};
    uint32_t out = 0;
    for (int i = 0; i < 16; ++i) {
        const int b = Config().gamepadBindings[i];
        const int k = b == 1000 ? 15 : b == 1001 ? 16 : b;
        if (k >= 0 && k < 17 && phys[k]) out |= bits[i];
    }
    return out;
}
void readPads() {
    g_padBinding = -1;
    for (int port = 0; port < 2; ++port) {
        PadState& p = g_pads[port];
        const uint32_t before = p.buttons;
        p = PadState{};
        bool got = false;
        bool physical[17] = {};
#if defined(BENTLEY_SDL2)
        if (!Headless()) SDL_GameControllerUpdate();
        if (!g_controllers[port]) {
            int found = 0;
            for (int j = 0; j < SDL_NumJoysticks(); ++j)
                if (SDL_IsGameController(j) && found++ == port) g_controllers[port] = SDL_GameControllerOpen(j);
        }
        if (SDL_GameController* gc = g_controllers[port]) {
            if (!SDL_GameControllerGetAttached(gc)) {
                SDL_GameControllerClose(gc);
                g_controllers[port] = nullptr;
                g_rumble[port] = {};
            } else {
                got = true;
                // the pad's buttons as GLFW's gamepad indices (0 A .. 14 d-pad left, 15 LT, 16 RT), then each PS3 button
                // from its binding (Settings.ini [Controller], the launcher's remapping; the default is the identity)
                static const SDL_GameControllerButton sdlOrder[15] = {
                    SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y,
                    SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_BACK,
                    SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_GUIDE, SDL_CONTROLLER_BUTTON_LEFTSTICK,
                    SDL_CONTROLLER_BUTTON_RIGHTSTICK, SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_RIGHT,
                    SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_LEFT};
                for (int k = 0; k < 15; ++k) physical[k] = SDL_GameControllerGetButton(gc, sdlOrder[k]) != 0;
                physical[15] = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000;
                physical[16] = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000;
                auto axis = [&](SDL_GameControllerAxis a) { return uint8_t((SDL_GameControllerGetAxis(gc, a) + 32768) >> 8); };
                p.lx = axis(SDL_CONTROLLER_AXIS_LEFTX), p.ly = axis(SDL_CONTROLLER_AXIS_LEFTY);
                p.rx = axis(SDL_CONTROLLER_AXIS_RIGHTX), p.ry = axis(SDL_CONTROLLER_AXIS_RIGHTY);
                // the accelerometer (DualShock 4 / DualSense / Switch / Steam Deck / Steam Controller ...): enabled
                // once per pad, read every frame (Spark Runner's tilt)
                if (SDL_GameControllerHasSensor(gc, SDL_SENSOR_ACCEL)) {
                    if (!SDL_GameControllerIsSensorEnabled(gc, SDL_SENSOR_ACCEL)) SDL_GameControllerSetSensorEnabled(gc, SDL_SENSOR_ACCEL, SDL_TRUE);
                    float a[3] = {0, 0, 0};
                    if (SDL_GameControllerGetSensorData(gc, SDL_SENSOR_ACCEL, a, 3) == 0) {
                        p.hasAccel = true;
                        p.accel[0] = a[0], p.accel[1] = a[1], p.accel[2] = a[2];
                    }
                }
            }
        }
#endif
        if (!got && !Headless() && glfwJoystickIsGamepad(GLFW_JOYSTICK_1 + port)) {
            GLFWgamepadstate s;
            if (glfwGetGamepadState(GLFW_JOYSTICK_1 + port, &s)) {
                got = true;
                for (int k = 0; k < 15; ++k) physical[k] = s.buttons[k] != 0;
                physical[15] = s.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] > 0.5f;
                physical[16] = s.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] > 0.5f;
                auto axis = [](float v) { return uint8_t(std::min(255.0f, std::max(0.0f, (v + 1.0f) * 127.5f))); };
                p.lx = axis(s.axes[0]), p.ly = axis(s.axes[1]), p.rx = axis(s.axes[2]), p.ry = axis(s.axes[3]);
            }
        }
        p.buttons = boundButtons(physical);
        if (port == 0) {
            uint32_t cursorInput = 0;
            for (int i = 0; i < 17; ++i) {
                if (!physical[i]) continue;
                cursorInput |= 1u << i;
                if (g_padBinding < 0 && i != GLFW_GAMEPAD_BUTTON_GUIDE)
                    g_padBinding = i < 15 ? i : cane::settings::kGamepadLeftTrigger + (i - 15);
            }
            g_padConnected = got;
            g_padActive = got && (p.buttons != 0 || std::abs(int(p.lx) - 128) > 40 || std::abs(int(p.ly) - 128) > 40 ||
                                  std::abs(int(p.rx) - 128) > 40 || std::abs(int(p.ry) - 128) > 40);
            const int axes[] = {p.lx, p.ly, p.rx, p.ry};
            for (int i = 0; i < 4; ++i) {
                if (axes[i] < 110) cursorInput |= 1u << (17 + 2 * i);
                if (axes[i] > 146) cursorInput |= 2u << (17 + 2 * i);
            }
            g_cursorPadPressed = (cursorInput & ~g_padCursorInput) != 0;
            g_padCursorInput = cursorInput;
#if defined(BENTLEY_SDL2)
            if (g_controllers[0] && got && !glfwJoystickIsGamepad(GLFW_JOYSTICK_1) &&
                (g_cursorPadPressed || cane::input::tracker().idle())) {
                auto* controller = g_controllers[0];
                const char* name = SDL_GameControllerName(controller);
                const auto family = cane::input::classify(SDL_GameControllerGetVendor(controller),
                    SDL_GameControllerGetProduct(controller), name ? name : "", name ? name : "", std::getenv("SteamDeck") != nullptr);
                cane::input::tracker().noteMappedGamepad(family);
            }
#endif
#if defined(BENTLEY_SDL2) && (defined(__ANDROID__) || defined(CANE_IOS))
            // no pad with an accelerometer: the device's own (touch play; Spark Runner's tilt), with the Vita's gain
            if (!p.hasAccel && !got && !Headless()) {
                float a[3];
                if (deviceAccel(a)) {
                    p.hasAccel = true, p.accelPhone = true, p.accelGain = 4.5f;
                    p.accel[0] = a[0], p.accel[1] = a[1], p.accel[2] = a[2];
                }
            }
#endif
        }
        if (port == 0 && g_window) {
            // the keyboard on pad 1: Settings.ini's bindings (a key or a mouse button per PS3 button), plus the menu
            // keys every screen understands (arrows, Enter, Escape = back)
            static const uint32_t bits[16] = {Pad_Up, Pad_Down, Pad_Left, Pad_Right, Pad_Square, Pad_Circle, Pad_Cross,
                                              Pad_Triangle, Pad_Start, Pad_Select, Pad_L1, Pad_R1, Pad_L2, Pad_R2, Pad_L3, Pad_R3};
            uint32_t keys = 0;
            for (int i = 0; i < 16; ++i) {
                const int b = Config().keyboardBindings[i];
                if (b >= 2000 && b < 2008) {
                    if (glfwGetMouseButton(g_window, b - 2000) == GLFW_PRESS && g_mouse.inside) keys |= bits[i];
                } else if (b > 0 && b <= GLFW_KEY_LAST && glfwGetKey(g_window, b) == GLFW_PRESS) {
                    keys |= bits[i];
                }
            }
            static const struct { int key; uint32_t bit; } menuKeys[] = {
                {GLFW_KEY_UP, Pad_Up}, {GLFW_KEY_DOWN, Pad_Down}, {GLFW_KEY_LEFT, Pad_Left}, {GLFW_KEY_RIGHT, Pad_Right},
                {GLFW_KEY_ENTER, Pad_Cross}, {GLFW_KEY_KP_ENTER, Pad_Cross}, {GLFW_KEY_ESCAPE, Pad_Circle}};
            for (const auto& k : menuKeys)
                if (glfwGetKey(g_window, k.key) == GLFW_PRESS) keys |= k.bit;
            // (Enter is Start in the bindings and Cross in the menus: the title takes either)
            if (keys) cane::input::tracker().noteKeyboard();
            p.buttons |= keys;
            if (keys & Pad_Left) p.lx = 0;
            if (keys & Pad_Right) p.lx = 255;
            if (keys & Pad_Up) p.ly = 0;
            if (keys & Pad_Down) p.ly = 255;
            got = true;   // (the keyboard is always there)
        }
        if (port == 0) {
            // --input: scripted presses (tests and the comparisons with the reference rig)
            for (const ScriptedPress& sp : g_scripted)
                if (g_frame >= sp.frame && g_frame < sp.frame + sp.hold) {
                    p.buttons |= sp.bits;
                    uint8_t* ax[4] = {&p.lx, &p.ly, &p.rx, &p.ry};
                    if (sp.axis >= 4) p.sixaxis[sp.axis - 4] = sp.value;
                    else if (sp.axis >= 0) *ax[sp.axis] = uint8_t(sp.value);
                }
        }
        p.connected = got;
        p.pressed = p.buttons & ~before;
    }
}
} // namespace

void ApeCore_Update(int mode) {
    TraceCall("ApeCore_Update", "%d", mode);
    // the clock: dt of the last frame, clamped to the config's largest step (0.25 s)
    const auto now = std::chrono::steady_clock::now();
    g_dt = std::min(Config().fixedDt, std::chrono::duration<float>(now - g_last).count());
    if (Config().fixedStep) {
        // (BENTLEY_FIXED_DT=S: another fixed step, e.g. 0.0667 to match an RPCS3 interpreter run's game steps)
        static const float step = [] { const char* e = std::getenv("BENTLEY_FIXED_DT"); const float v = e ? float(std::atof(e)) : 0.0f; return v > 0 ? v : 1.0f / 59.94f; }();
        g_dt = step;
    }
    g_last = now;
    static bool parsed = false;
    if (!parsed) parsed = true, parseInput(Config().input), cane::input::tracker().forceFromEnv();   // (tests: the env's family)
    const uint32_t prevButtons = g_pads[0].buttons;   // (the last frame's, after the filters: readPads' own edge too)
    readMouse();
    readPads();
#if defined(BENTLEY_SDL2)
    updateRumble();
#endif
    cane::input::tracker().pollGamepads();
#if !defined(__ANDROID__) && !defined(CANE_IOS) && !defined(__SWITCH__) && !defined(CANE_VITA)
    g_desktopInputThisFrame = g_desktopInput;
    const bool hideCursor = !g_desktopInput && (g_cursorPadPressed || g_cursorHidden);
    if (!Headless() && g_window && hideCursor != g_cursorHidden) {
        glfwSetInputMode(g_window, GLFW_CURSOR, hideCursor ? GLFW_CURSOR_HIDDEN : GLFW_CURSOR_NORMAL);
        g_cursorHidden = hideCursor;
        TraceCall("Input_Cursor", "%s @%d", hideCursor ? "controller" : "keyboard/mouse", Frame());
    }
    g_desktopInput = false;
#endif
    if (g_touchFilter) {
        g_touchFilter(g_pads[0], g_mouse);   // (the touch controls: game/touch.cpp)
        g_pads[0].pressed = g_pads[0].buttons & ~prevButtons;
    }
    if (g_inputFilter) g_inputFilter(g_pads[0], g_mouse);   // (the debug menu: game/debugmenu.cpp)
}

void SetInputFilter(InputFilter f) { g_inputFilter = f; }
void SetTouchFilter(InputFilter f) { g_touchFilter = f; }
bool PadPhysicalActive() { return g_padActive; }
bool PadPhysicalConnected() { return g_padConnected; }
int PadPhysicalBinding() { return g_padBinding; }

void NotePadTilt() {
#if !defined(__ANDROID__) && !defined(CANE_IOS) && !defined(__SWITCH__) && !defined(CANE_VITA)
    if (!Headless() && g_window && !g_desktopInputThisFrame && !g_cursorHidden) {
        glfwSetInputMode(g_window, GLFW_CURSOR, GLFW_CURSOR_HIDDEN);
        g_cursorHidden = true;
        TraceCall("Input_Cursor", "controller tilt @%d", Frame());
    }
#endif
}

void PadRumble(int port, float strength, float duration) {
    if (!g_vibrationEnabled || port < 0 || port >= 2 || !std::isfinite(strength) || !std::isfinite(duration)) return;
    strength = std::clamp(strength, 0.0f, 1.0f);
    if (duration <= 0) duration = 1.0f / 60.0f;
    TraceCall("Pad_Rumble", "%d %.3f %.3f @%d", port, strength, duration, Frame());
#if defined(BENTLEY_SDL2)
    auto* pad = g_controllers[port];
    if (!pad || !SDL_GameControllerHasRumble(pad)) return;
    // FUN_0042d378 drives the small motor by pulse density with a linear decay.
    // SDL's high-frequency motor accepts the corresponding strength directly.
    g_rumble[port] = {strength, duration, strength > 0 ? duration : 0, g_last};
    sendRumble(port, uint16_t(std::lround(strength * 65535.0f)));
#endif
}

void SetControllerVibration(bool enabled) {
    if (g_vibrationEnabled == enabled) return;
    g_vibrationEnabled = enabled;
#if defined(BENTLEY_SDL2)
    if (!enabled)
        for (int port = 0; port < 2; ++port) {
            g_rumble[port] = {};
            sendRumble(port, 0);
        }
#endif
}

void ApeCore_Shutdown() {
    r2d::MakeCurrent(true);
    r2d::Shutdown();
    if (g_window) {
        cane::gl::DestroyContext(g_window);
        glfwDestroyWindow(g_window);
    }
    g_window = nullptr;
    glfwTerminate();
#if defined(BENTLEY_SDL2)
    for (int port = 0; port < 2; ++port) {
        if (!g_controllers[port]) continue;
        sendRumble(port, 0);
        SDL_GameControllerClose(g_controllers[port]);
        g_controllers[port] = nullptr;
    }
    if (!Headless()) SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
#endif
}

GLFWwindow* ApeCore_Window() { return g_window; }
float Clock_FrameDt() { return g_dt; }
double Clock_Seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count(); }
const PadState& Pad(int port) { return g_pads[port & 1]; }
int Frame() { return g_frame; }
void Frame_Advance() { ++g_frame; }
const MouseState& Mouse() { return g_mouse; }

std::array<float, 2> MouseOrbit::Apply(float stickX, float stickY) {
    const auto& mouse = Mouse();
    if (mouse.clicked && mouse.leftHeld) {
        m_x = mouse.x;
        m_y = mouse.y;
        m_dragging = true;
    }
    if (!mouse.leftHeld) m_dragging = false;
    if (!m_dragging) return {stickX, stickY};
    constexpr float range = 220.0f;
    return {std::clamp((mouse.x - m_x) / range, -1.0f, 1.0f),
            std::clamp((mouse.y - m_y) / range, -1.0f, 1.0f)};
}

} // namespace ape
