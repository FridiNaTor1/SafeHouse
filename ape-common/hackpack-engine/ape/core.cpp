#if BENTLEY_AGL
#include "agl/agl.h"
#endif
#include "core.h"
#include "rng.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <optional>

#include "controller_family.h"
#include "gl_context.h"

#include "glfw_platform.h"
#if defined(BENTLEY_SDL2)
#include <SDL.h>
#endif

#include "../../input_script.h"
#include "../game/display.h"
#include "../../agl/render2d.h"
#include "ape.h"
#include "agl/headless.h"

namespace ape {

Rng& GameRng() {
    static Rng r;
    return r;
}

namespace {
AppLifecycle g_lifecycle;
GLFWwindow* g_window = nullptr;
FrameClock g_clock{1.0f / 60.0f};
PadInput g_pads[2];
#if defined(BENTLEY_SDL2)
SDL_GameController* g_controllers[2] = {nullptr, nullptr};
PadRumbleEnvelope g_rumble[2];

void sendRumble(int port, uint16_t high) {
    if (auto* pad = g_controllers[port]) SDL_GameControllerRumble(pad, 0, high, high ? 120 : 0);
}

void updateRumble() {
    for (int port = 0; port < 2; ++port)
        if (const auto high = g_rumble[port].Step(g_clock.StepSeconds(), g_clock.LastSample()))
            sendRumble(port, *high);
}
#endif
bool g_vibrationEnabled = true;
MouseState g_mouse;
double g_pendingScroll = 0;
InputFilter g_inputFilter = nullptr, g_touchFilter = nullptr;
PhysicalPadStatus g_physicalPad;
bool g_desktopInput = false, g_cursorHidden = false;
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
    const auto [x, y, inside] = MapGuiMousePosition(cx, cy, ww, wh, picture.width, picture.height);
    const bool focused = glfwGetWindowAttrib(g_window, GLFW_FOCUSED) && glfwGetWindowAttrib(g_window, GLFW_HOVERED);
    m.inside = focused && inside;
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

AppState AppState_Get() { return g_lifecycle.State(); }
void AppState_Set(AppState s) { g_lifecycle.SetState(s); }

void SysUtil_CheckCallback() {
    if (g_window) {
        glfwPollEvents();
        if (glfwWindowShouldClose(g_window)) g_lifecycle.PostEvent(AppEvent::Exit);
    }
}

bool SysUtil_Continue() { return g_lifecycle.ApplyEvents(); }

bool ApeCore_Init(int stage) {
    TraceCall("ApeCore_Init", "%d", stage);
    ApeCoreConfig& c = Config();
    if (stage == 1) {
        g_clock.Start(std::chrono::steady_clock::now());
        if (!cane::initGlfw()) {
            std::fprintf(stderr, "Bentley-Release: GLFW could not start\n");
            return false;
        }
        // the window and its renderer come from the render layer (agl::OpenWindow; RENDER_API.md): Vulkan (the shared
        // cane layer, BENTLEY_RENDERER=vulkan|opengl) with OpenGL 4.3 as the fallback; the 2D goes through agl
        // (ape-common/agl/render2d.cpp)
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
static_assert(PadLeftTriggerBinding == cane::settings::kGamepadLeftTrigger);
static_assert(PadRightTriggerBinding == cane::settings::kGamepadRightTrigger);

std::optional<uint32_t> readKeyboard() {
    if (!g_window) return std::nullopt;
    // Settings bindings can refer to keys or to mouse buttons.
    uint32_t keys = 0;
    for (size_t i = 0; i < PadBindingBits.size(); ++i) {
        const int b = Config().keyboardBindings[i];
        if (b >= 2000 && b < 2008) {
            if (glfwGetMouseButton(g_window, b - 2000) == GLFW_PRESS && g_mouse.inside) keys |= PadBindingBits[i];
        } else if (b > 0 && b <= GLFW_KEY_LAST && glfwGetKey(g_window, b) == GLFW_PRESS) {
            keys |= PadBindingBits[i];
        }
    }
    static const struct { int key; uint32_t bit; } menuKeys[] = {
        {GLFW_KEY_UP, Pad_Up}, {GLFW_KEY_DOWN, Pad_Down}, {GLFW_KEY_LEFT, Pad_Left}, {GLFW_KEY_RIGHT, Pad_Right},
        {GLFW_KEY_ENTER, Pad_Cross}, {GLFW_KEY_KP_ENTER, Pad_Cross}, {GLFW_KEY_ESCAPE, Pad_Circle}};
    for (const auto& k : menuKeys)
        if (glfwGetKey(g_window, k.key) == GLFW_PRESS) keys |= k.bit;
    // Enter can also be Start through Settings.ini.
    if (keys) cane::input::tracker().noteKeyboard();
    return keys;
}

// (tests: BENTLEY_INPUT2=SPEC, the second player's pad port scripted as --input scripts port 0: the 2-player minigames)
const InputScript* input2() {
    static const std::optional<InputScript> script = []() -> std::optional<InputScript> {
        if (const char* e = std::getenv("BENTLEY_INPUT2"); e && *e) return InputScript(e);
        return std::nullopt;
    }();
    return script ? &*script : nullptr;
}

void readPads(const InputScript& input) {
    for (int port = 0; port < 2; ++port) {
        PadState p;
        bool& got = p.connected;
        PhysicalPadButtons physical{};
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
        p.buttons = MapPadButtons(physical, Config().gamepadBindings);
        if (port == 0) {
            g_physicalPad = g_pads[port].TrackPhysical(p, physical);
#if defined(BENTLEY_SDL2)
            if (g_controllers[0] && got && !glfwJoystickIsGamepad(GLFW_JOYSTICK_1) &&
                (g_physicalPad.cursorPressed || cane::input::tracker().idle())) {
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
        if (port == 0) g_pads[port].Read(p, readKeyboard(), &input, g_clock.Frame());
        else g_pads[port].Read(p, std::nullopt, input2(), g_clock.Frame());
    }
}
} // namespace

void ApeCore_Update(int mode) {
    TraceCall("ApeCore_Update", "%d", mode);
    // the clock: dt of the last frame, clamped to the config's largest step (0.25 s)
    const auto now = std::chrono::steady_clock::now();
    const auto& config = Config();
    std::optional<float> fixedStep;
    if (config.fixedStep) {
        static const float step = [] {
            const char* env = std::getenv("BENTLEY_FIXED_DT");
            const float seconds = env ? float(std::atof(env)) : 0.0f;
            return seconds > 0 ? seconds : 1.0f / 59.94f;
        }();
        fixedStep = step;
    }
    g_clock.Sample(now, config.fixedDt, fixedStep);
    static const InputScript input = [] {
        InputScript script(Config().input);
        cane::input::tracker().forceFromEnv();
        return script;
    }();
    readMouse();
    readPads(input);
#if defined(BENTLEY_SDL2)
    updateRumble();
#endif
    cane::input::tracker().pollGamepads();
#if !defined(__ANDROID__) && !defined(CANE_IOS) && !defined(__SWITCH__) && !defined(CANE_VITA)
    g_desktopInputThisFrame = g_desktopInput;
    const bool hideCursor = !g_desktopInput && (g_physicalPad.cursorPressed || g_cursorHidden);
    if (!Headless() && g_window && hideCursor != g_cursorHidden) {
        glfwSetInputMode(g_window, GLFW_CURSOR, hideCursor ? GLFW_CURSOR_HIDDEN : GLFW_CURSOR_NORMAL);
        g_cursorHidden = hideCursor;
        TraceCall("Input_Cursor", "%s @%d", hideCursor ? "controller" : "keyboard/mouse", Frame());
    }
    g_desktopInput = false;
#endif
    g_pads[0].ApplyFilters(g_mouse, g_touchFilter, g_inputFilter);
}

void SetInputFilter(InputFilter f) { g_inputFilter = f; }
void SetTouchFilter(InputFilter f) { g_touchFilter = f; }
bool PadPhysicalActive() { return g_physicalPad.active; }
bool PadPhysicalConnected() { return g_physicalPad.connected; }
int PadPhysicalBinding() { return g_physicalPad.binding; }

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
    if (!g_vibrationEnabled || port < 0 || port >= 2) return;
    const auto request = PadRumbleRequest::Normalize(strength, duration);
    if (!request) return;
    TraceCall("Pad_Rumble", "%d %.3f %.3f @%d", port, request->strength, request->duration, Frame());
#if defined(BENTLEY_SDL2)
    auto* pad = g_controllers[port];
    if (!pad || !SDL_GameControllerHasRumble(pad)) return;
    // FUN_0042d378 drives the small motor by pulse density with a linear decay.
    // SDL's high-frequency motor accepts the corresponding strength directly.
    sendRumble(port, g_rumble[port].Start(*request, g_clock.LastSample()));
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

void ApeCore_GuestBegin(GLFWwindow* window) {
    g_window = window;
    g_clock.Start(std::chrono::steady_clock::now());
}

void ApeCore_GuestFrame(float dt, const PadState& pad, const PadState* pad2) {
    g_clock.Sample(std::chrono::steady_clock::now(), Config().fixedDt, dt);
    readMouse();
    g_pads[0].Read(pad, std::nullopt);
    g_pads[0].ApplyFilters(g_mouse, g_touchFilter, g_inputFilter);
    // the second player's pad (the host's seat 2: a 2-player minigame), else nothing; BENTLEY_INPUT2 scripts it in tests
    g_pads[1].Read(pad2 ? *pad2 : PadState{}, std::nullopt, input2(), g_clock.Frame());
}

void ApeCore_GuestEnd() { g_window = nullptr; }
float Clock_FrameDt() { return g_clock.StepSeconds(); }
double Clock_Seconds() { return g_clock.ElapsedSeconds(std::chrono::steady_clock::now()); }
const PadState& Pad(int port) { return g_pads[port & 1].State(); }
int Frame() { return g_clock.Frame(); }
void Frame_Advance() { g_clock.AdvanceFrame(); }
const MouseState& Mouse() { return g_mouse; }

} // namespace ape
