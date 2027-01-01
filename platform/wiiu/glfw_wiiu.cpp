// GLFW on Cafe OS: the API subset Sly2-Release and the shared platform headers use, after platform/switch/glfw_switch.cpp.
//
// - The window is the TV screen, 1280x720; the graphics backend (wiiu_runtime.h Graphics) owns its buffers.
// - The GamePad (VPAD), the Wii U Pro Controllers / Classic Controllers (KPAD) and the GameCube controllers on the USB
//   adapter (HPAD, as in the Simpsons port) read together as one gamepad, jid 0. Its name and ids are those of the
//   controller used last, so the automatic button icons (controller_family.h) follow it. Its buttons are positional
//   like GLFW's: GLFW's A is the south button, which Nintendo labels B (the GameCube's: its big A).
// - The GamePad's touch screen is the mouse's position; a tap moves the picture between the TV and the GamePad.
// - Focus follows ProcUI (the HOME menu); Close Software closes the window.
#include "wiiu_runtime.h"
#include <cstdio>

#include <nn/hpad.h>
#include <padscore/kpad.h>
#include <padscore/wpad.h>
#include <vpad/input.h>
#include <coreinit/time.h>

#ifndef GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_NONE
#endif
#include <GLFW/glfw3.h>
#include <glad/glad.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

struct GLFWmonitor { int dummy; };
struct GLFWcursor { int dummy; };
struct GLFWwindow
{
    bool close = false;
    bool focused = true;
    double x = 0, y = 0;
    int cursorMode = GLFW_CURSOR_NORMAL;
    bool touching = false;
    GLFWframebuffersizefun framebuffer = nullptr;
    GLFWwindowsizefun size = nullptr;
    GLFWcursorposfun cursor = nullptr;
    GLFWmousebuttonfun mouse = nullptr;
    GLFWscrollfun scroll = nullptr;
    GLFWkeyfun key = nullptr;
    GLFWcharfun character = nullptr;
    GLFWcursorenterfun enter = nullptr;
    GLFWwindowfocusfun focus = nullptr;
    GLFWwindowclosefun closeCallback = nullptr;
};

namespace
{
bool g_graphicsReady = false;
GLFWwindow* g_window = nullptr;
GLFWmonitor g_monitor{};
GLFWmonitor* g_monitors[] = {&g_monitor};
GLFWvidmode g_mode{1280, 720, 8, 8, 8, 60};
GLFWerrorfun g_errorCallback = nullptr;
GLFWjoystickfun g_joystickCallback = nullptr;
std::string g_errorDescription;
int g_errorCode = 0;
std::string g_clipboard;
const auto g_epoch = std::chrono::steady_clock::now();
bool g_padsReady = false;

// One controller's state, its buttons as GLFW's
struct PAD
{
    bool f = false;                        // (connected)
    uint32_t b = 0;                        // (1 << GLFW_GAMEPAD_BUTTON_*)
    bool zl = false, zr = false;
    float lx = 0, ly = 0, rx = 0, ry = 0;  // (up positive)
};
enum PADKIND { PADKIND_GamePad, PADKIND_Pro, PADKIND_Classic, PADKIND_GameCube };
struct PADKINDINFO { const char* szName; const char* szGuid; };
// (SDL's GUID layout, Nintendo's vendor id 057e; 0330: the family by the name, 0337: the GameCube adapter)
constexpr PADKINDINFO s_akind[] = {{"Wii U GamePad", "050000007e0500003003000000000000"},
                                   {"Wii U Pro Controller", "050000007e0500003003000000000000"},
                                   {"Wii Classic Controller", "050000007e0500003003000000000000"},
                                   {"Nintendo GameCube Controller", "030000007e0500003703000000000000"}};
// The pads' state, read once per glfwPollEvents: every controller together
volatile float g_radTurn = 0.0f, g_radLean = 0.0f;   // (the GamePad's: to the right, up)
struct PADS
{
    PAD pad;
    bool touch = false;
    float tx = 0, ty = 0;                  // (0..1)
} g_pads;
PAD g_apad[9];                             // (the GamePad, 4 KPAD channels, 4 GameCube ports)
PADKIND g_akindPad[9] = {};
PADKIND g_kindUsed = PADKIND_GamePad;      // (the controller used last)
bool g_fHpad = false;

void Error(int code, const char* message)
{
    g_errorCode = code;
    g_errorDescription = message;
    std::fprintf(stderr, "glfw: %s\n", message);
    std::fprintf(stderr, "glfw: %s\n", message);
    if (g_errorCallback) g_errorCallback(code, message);
}

void EnsurePads()
{
    if (g_padsReady) return;
    VPADInit();
    KPADInit();
    WPADEnableURCC(TRUE);
    g_padsReady = true;
}

unsigned g_cPollIdle = 0;   // (the polls since anything was pressed or moved)
float Dead(float v) { return std::fabs(v) < 0.12f ? 0.0f : std::clamp(v, -1.0f, 1.0f); }

struct BTNMAP { uint32_t grf; int button; };
template <size_t N> uint32_t Buttons(const BTNMAP (&amap)[N], uint32_t hold)
{
    uint32_t b = 0;
    for (const BTNMAP& m : amap)
        if (hold & m.grf) b |= 1u << m.button;
    return b;
}
constexpr BTNMAP s_amapVpad[] = {
    {VPAD_BUTTON_B, GLFW_GAMEPAD_BUTTON_A}, {VPAD_BUTTON_A, GLFW_GAMEPAD_BUTTON_B}, {VPAD_BUTTON_Y, GLFW_GAMEPAD_BUTTON_X},
    {VPAD_BUTTON_X, GLFW_GAMEPAD_BUTTON_Y}, {VPAD_BUTTON_L, GLFW_GAMEPAD_BUTTON_LEFT_BUMPER},
    {VPAD_BUTTON_R, GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER}, {VPAD_BUTTON_MINUS, GLFW_GAMEPAD_BUTTON_BACK},
    {VPAD_BUTTON_PLUS, GLFW_GAMEPAD_BUTTON_START}, {VPAD_BUTTON_STICK_L, GLFW_GAMEPAD_BUTTON_LEFT_THUMB},
    {VPAD_BUTTON_STICK_R, GLFW_GAMEPAD_BUTTON_RIGHT_THUMB}, {VPAD_BUTTON_UP, GLFW_GAMEPAD_BUTTON_DPAD_UP},
    {VPAD_BUTTON_RIGHT, GLFW_GAMEPAD_BUTTON_DPAD_RIGHT}, {VPAD_BUTTON_DOWN, GLFW_GAMEPAD_BUTTON_DPAD_DOWN},
    {VPAD_BUTTON_LEFT, GLFW_GAMEPAD_BUTTON_DPAD_LEFT}};
constexpr BTNMAP s_amapPro[] = {
    {WPAD_PRO_BUTTON_B, GLFW_GAMEPAD_BUTTON_A}, {WPAD_PRO_BUTTON_A, GLFW_GAMEPAD_BUTTON_B},
    {WPAD_PRO_BUTTON_Y, GLFW_GAMEPAD_BUTTON_X}, {WPAD_PRO_BUTTON_X, GLFW_GAMEPAD_BUTTON_Y},
    {WPAD_PRO_TRIGGER_L, GLFW_GAMEPAD_BUTTON_LEFT_BUMPER}, {WPAD_PRO_TRIGGER_R, GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER},
    {WPAD_PRO_BUTTON_MINUS, GLFW_GAMEPAD_BUTTON_BACK}, {WPAD_PRO_BUTTON_PLUS, GLFW_GAMEPAD_BUTTON_START},
    {WPAD_PRO_BUTTON_STICK_L, GLFW_GAMEPAD_BUTTON_LEFT_THUMB}, {WPAD_PRO_BUTTON_STICK_R, GLFW_GAMEPAD_BUTTON_RIGHT_THUMB},
    {WPAD_PRO_BUTTON_UP, GLFW_GAMEPAD_BUTTON_DPAD_UP}, {WPAD_PRO_BUTTON_RIGHT, GLFW_GAMEPAD_BUTTON_DPAD_RIGHT},
    {WPAD_PRO_BUTTON_DOWN, GLFW_GAMEPAD_BUTTON_DPAD_DOWN}, {WPAD_PRO_BUTTON_LEFT, GLFW_GAMEPAD_BUTTON_DPAD_LEFT}};
constexpr BTNMAP s_amapClassic[] = {
    {WPAD_CLASSIC_BUTTON_B, GLFW_GAMEPAD_BUTTON_A}, {WPAD_CLASSIC_BUTTON_A, GLFW_GAMEPAD_BUTTON_B},
    {WPAD_CLASSIC_BUTTON_Y, GLFW_GAMEPAD_BUTTON_X}, {WPAD_CLASSIC_BUTTON_X, GLFW_GAMEPAD_BUTTON_Y},
    {WPAD_CLASSIC_BUTTON_L, GLFW_GAMEPAD_BUTTON_LEFT_BUMPER}, {WPAD_CLASSIC_BUTTON_R, GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER},
    {WPAD_CLASSIC_BUTTON_MINUS, GLFW_GAMEPAD_BUTTON_BACK}, {WPAD_CLASSIC_BUTTON_PLUS, GLFW_GAMEPAD_BUTTON_START},
    {WPAD_CLASSIC_BUTTON_UP, GLFW_GAMEPAD_BUTTON_DPAD_UP}, {WPAD_CLASSIC_BUTTON_RIGHT, GLFW_GAMEPAD_BUTTON_DPAD_RIGHT},
    {WPAD_CLASSIC_BUTTON_DOWN, GLFW_GAMEPAD_BUTTON_DPAD_DOWN}, {WPAD_CLASSIC_BUTTON_LEFT, GLFW_GAMEPAD_BUTTON_DPAD_LEFT}};
// (by place, as SDL has the pad: B west, X east, Z the right bumper)
constexpr BTNMAP s_amapGameCube[] = {
    {HPAD_BUTTON_A, GLFW_GAMEPAD_BUTTON_A}, {HPAD_BUTTON_X, GLFW_GAMEPAD_BUTTON_B}, {HPAD_BUTTON_B, GLFW_GAMEPAD_BUTTON_X},
    {HPAD_BUTTON_Y, GLFW_GAMEPAD_BUTTON_Y}, {HPAD_TRIGGER_Z, GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER},
    {HPAD_BUTTON_START, GLFW_GAMEPAD_BUTTON_START}, {HPAD_BUTTON_UP, GLFW_GAMEPAD_BUTTON_DPAD_UP},
    {HPAD_BUTTON_RIGHT, GLFW_GAMEPAD_BUTTON_DPAD_RIGHT}, {HPAD_BUTTON_DOWN, GLFW_GAMEPAD_BUTTON_DPAD_DOWN},
    {HPAD_BUTTON_LEFT, GLFW_GAMEPAD_BUTTON_DPAD_LEFT}};
// (the buttons a GameCube controller lacks: Z held and the d-pad; Z itself is then not pressed)
constexpr BTNMAP s_amapGameCubeZ[] = {
    {HPAD_BUTTON_UP, GLFW_GAMEPAD_BUTTON_RIGHT_THUMB}, {HPAD_BUTTON_DOWN, GLFW_GAMEPAD_BUTTON_LEFT_THUMB},
    {HPAD_BUTTON_LEFT, GLFW_GAMEPAD_BUTTON_BACK}, {HPAD_BUTTON_RIGHT, GLFW_GAMEPAD_BUTTON_LEFT_BUMPER}};

void ReadKpad(int chan)
{
    PAD& pad = g_apad[1 + chan];
    KPADStatus ks{};
    KPADError ke = KPAD_ERROR_OK;
    if (KPADReadEx(KPADChan(chan), &ks, 1, &ke) <= 0 || ke != KPAD_ERROR_OK)
    {
        if (ke != KPAD_ERROR_NO_SAMPLES) pad = {};   // (no new sample this time: the last state stays)
        return;
    }
    pad = {};
    if (ks.extensionType == WPAD_EXT_PRO_CONTROLLER)
    {
        g_akindPad[1 + chan] = PADKIND_Pro;
        const uint32_t k = ks.pro.hold;
        pad = {true, Buttons(s_amapPro, k), (k & WPAD_PRO_TRIGGER_ZL) != 0, (k & WPAD_PRO_TRIGGER_ZR) != 0,
               ks.pro.leftStick.x, ks.pro.leftStick.y, ks.pro.rightStick.x, ks.pro.rightStick.y};
    }
    else if (ks.extensionType == WPAD_EXT_CLASSIC || ks.extensionType == WPAD_EXT_MPLUS_CLASSIC)
    {
        g_akindPad[1 + chan] = PADKIND_Classic;
        const uint32_t k = ks.classic.hold;
        pad = {true, Buttons(s_amapClassic, k), (k & WPAD_CLASSIC_BUTTON_ZL) != 0, (k & WPAD_CLASSIC_BUTTON_ZR) != 0,
               ks.classic.leftStick.x, ks.classic.leftStick.y, ks.classic.rightStick.x, ks.classic.rightStick.y};
    }
}

// (the adapter's news for the log: "a GameCube controller does nothing" looked the same there as one not used)
struct GCNOTE { unsigned cRead = 0, cSample = 0, cError = 0, cHeld = 0; int rLast = 0, eLast = 0; HPADStatus hs{}; } g_agcnote[4];
void LogGameCube()
{
    static int s_nPrev = -1;
    HPADGGGGStatus gs{};
    const int r = int(HPADGetGGGGStatus(HPAD_GGGG_CHAN_0, &gs));
    const int n = r ? 0x100 : (gs.connected ? 1 : 0) | (gs.powerSupplyConnected ? 2 : 0) | (gs.active ? 4 : 0);
    if (n != s_nPrev) CaneWiiU::Log("GameCube adapter: %s, power %s, %s (%d)", gs.connected ? "connected" : "not connected",
                                    gs.powerSupplyConnected ? "yes" : "no", gs.active ? "active" : "not active", r);
    s_nPrev = n;
    static unsigned s_c = 0;
    if (++s_c % 5 != 0 && s_c > 5) return;   // (the counts: at first every 5 s, then every 25 s)
    for (int port = 0; port < 4; ++port)
    {
        GCNOTE& g = g_agcnote[port];
        if (g.cSample || g.cError)
            CaneWiiU::Log("GameCube port %d: %u reads, %u with a sample, %u with a button held, %u errors (last %d, result %d); held %X, stick %d %d, C %d %d, status %X, %s",
                          port + 1, g.cRead, g.cSample, g.cHeld, g.cError, g.eLast, g.rLast, unsigned(g.hs.hold), g.hs.stickX, g.hs.stickY, g.hs.substickX, g.hs.substickY,
                          unsigned(g.hs.status), g_apad[5 + port].f ? "in use" : "not in use");
        g = {};
    }
}

// The adapter's library started once the game runs (build 158: the one run where the pad worked had it appear then; found
// while the game still loaded, it was never heard from again), and the adapter reset when a pad once found stays silent.
unsigned g_cSilent = 0;   // (polls since the last sample of a pad that was found; 0: none found)
void StartGameCube()
{
    static unsigned s_cPoll = 0;
    if (s_cPoll > 120 || ++s_cPoll != 120) return;
    // (nogcadapter.txt on the SD card: the GameCube adapter left alone)
    if (CaneWiiU::IsCemu() || CaneWiiU::SwitchOn("nogcadapter.txt")) return;
    const int r = int(HPADInit());
    g_fHpad = r == 0;
    CaneWiiU::Log("GameCube adapter: init %d", r);
}
void WakeGameCube()
{
    static unsigned s_cReset = 0;
    if (!g_cSilent || ++g_cSilent < 240 || s_cReset >= 3) return;
    g_cSilent = 1;
    HPADGGGGStatus gs{};
    if (HPADGetGGGGStatus(HPAD_GGGG_CHAN_0, &gs) != 0 || !gs.connected) return;
    ++s_cReset;
    const int r = int(HPADResetDevice(HPAD_GGGG_CHAN_0, [](HPADGGGGChan, int32_t) {}));
    CaneWiiU::Log("GameCube adapter: silent, reset (%d)", r);
}

void ReadGameCube(int port)
{
    PAD& pad = g_apad[5 + port];
    static unsigned s_acMiss[4] = {};
    // (an empty port is looked at twice a second)
    if (!pad.f && ++s_acMiss[port] % 30 != unsigned(port)) return;
    HPADStatus ahs[16]{};
    const int c = std::min<int>(HPADRead(HPADChan(port), ahs, 16), 16);
    const HPADStatus* phs = nullptr;
    for (int i = 0; i < c && !phs; ++i)
        if (ahs[i].error == 0) phs = &ahs[i];
    GCNOTE& note = g_agcnote[port];
    ++note.cRead;
    note.rLast = c;
    if (phs) ++note.cSample, note.cHeld += (uint32_t(phs->hold) & 0xFFF) != 0, note.hs = *phs;
    else if (c > 0) ++note.cError, note.eLast = int(ahs[0].error);
    if (!phs)
    {
        if (pad.f && ++s_acMiss[port] > 15)
        {
            pad = {}, s_acMiss[port] = 0;
            static unsigned s_cLost = 0;
            if (++s_cLost <= 20) CaneWiiU::Log("GameCube controller in port %d: no more news from it (%d)", port + 1, c);
        }   // (no new sample: the last state for a while)
        return;
    }
    if (!pad.f) CaneWiiU::Log("GameCube controller in port %d", port + 1);
    s_acMiss[port] = 0;
    g_cSilent = 1;
    g_akindPad[5 + port] = PADKIND_GameCube;
    const uint32_t k = uint32_t(phs->hold);
    auto stick = [](int v, float vMax) { return std::clamp(float(v) / vMax, -1.0f, 1.0f); };
    const uint32_t bZ = (k & HPAD_TRIGGER_Z) ? Buttons(s_amapGameCubeZ, k) : 0;
    pad = {true, bZ ? bZ | Buttons(s_amapGameCube, k & ~uint32_t(HPAD_TRIGGER_Z | HPAD_BUTTON_UP | HPAD_BUTTON_DOWN | HPAD_BUTTON_LEFT | HPAD_BUTTON_RIGHT))
                    : Buttons(s_amapGameCube, k),
           (k & HPAD_TRIGGER_L) || phs->triggerL > HPAD_TRIGGER_MAX / 2, (k & HPAD_TRIGGER_R) || phs->triggerR > HPAD_TRIGGER_MAX / 2,
           stick(phs->stickX, HPAD_STICK_AXIS_MAX), stick(phs->stickY, HPAD_STICK_AXIS_MAX),
           stick(phs->substickX, HPAD_SUBSTICK_AXIS_MAX), stick(phs->substickY, HPAD_SUBSTICK_AXIS_MAX)};
}

// The vibration: the game's two motors (rumble.cpp) on the one of the controller used last, each step as long as the game
// has it. The GamePad's takes a pattern of bits, 120 a second: a step goes to it whole, with its length (turned on and then
// off a tenth of a second later, a blow could be cancelled before it had begun); the big motor's strength is how many of
// the bits are on. The others know on and off only.
int g_iPadUsed = -1;                       // (g_apad's, the one used last)
struct MOTOR
{
    std::mutex mtx;
    int nSent = 0, iPad = -1;              // (0..255; the pad it was sent to)
    OSTime tOff = 0;                       // (a Pro Controller's: when its motor goes off, 0: not waiting)
    unsigned c = 0;
} g_motor;
int SendMotor(int iPad, int n, int ms)     // (the system's answer)
{
    if (iPad == 0)
    {
        if (!n) { VPADStopMotor(VPAD_CHAN_0); return 0; }
        const int cbit = std::clamp((ms * 120 + 500) / 1000, 1, 120);
        uint8_t ab[15] = {};
        for (int i = 0, sum = 254; i < cbit; ++i)
            if ((sum += n) >= 255) sum -= 255, ab[i / 8] |= uint8_t(0x80 >> (i % 8));
        return int(VPADControlMotor(VPAD_CHAN_0, ab, uint8_t(cbit)));
    }
    if (iPad >= 1 && iPad <= 4) { WPADControlMotor(WPADChan(iPad - 1), n != 0); return WPADIsMotorEnabled() ? 0 : -100; }
    if (iPad >= 5 && g_fHpad) return int(HPADControlMotor(HPADChan(iPad - 5), n ? HPAD_MOTOR_COMMAND_RUMBLE : HPAD_MOTOR_COMMAND_STOP));
    return -101;
}
// (the DualShock's heavy motor turns on for a moment once it is off, as the GameCube controller's does by itself; the
// GamePad's and the Pro Controller's small ones stop at once: they get a tenth of a second more, the GamePad's fading)
constexpr int MS_COAST = 100;
void EndMotor()   // (each reading of the pads)
{
    std::lock_guard<std::mutex> lock(g_motor.mtx);
    MOTOR& m = g_motor;
    if (!m.tOff || OSGetTime() < m.tOff) return;
    SendMotor(m.iPad, 0, 0);
    m.tOff = 0;
    m.nSent = 0;
}
void StepMotor(int n, int ms, bool fNow)   // (n 0: off; fNow: also what the GamePad still has)
{
    std::lock_guard<std::mutex> lock(g_motor.mtx);
    MOTOR& m = g_motor;
    if (!g_padsReady) return;
    const int iPad = g_iPadUsed < 0 ? 0 : g_iPadUsed;
    if (!n && !fNow && m.nSent && iPad == m.iPad)
    {
        if (iPad == 0)
        {
            static const uint8_t s_abFade[15] = {0xED, 0x50};   // (12 bits)
            VPADControlMotor(VPAD_CHAN_0, s_abFade, MS_COAST * 120 / 1000);
            m.nSent = 0;
            return;
        }
        if (iPad <= 4)
        {
            if (!m.tOff) m.tOff = OSGetTime() + OSMillisecondsToTicks(MS_COAST);
            return;
        }
    }
    m.tOff = 0;
    if (m.nSent && iPad != m.iPad) SendMotor(m.iPad, 0, 0), m.nSent = 0;   // (another controller taken up)
    if (n || (m.nSent && (iPad != 0 || fNow)))
    {
        const int r = SendMotor(iPad, n, ms);
        if (n && !m.nSent && ++m.c <= 60) CaneWiiU::Log("vibration: %d for %d ms on %s (%d)", n, ms, s_akind[g_akindPad[iPad]].szName, r);
    }
    m.iPad = iPad;
    m.nSent = n;
}

void PollPads()
{
    EnsurePads();
    static PAD s_apadPrev[9];
    std::copy(std::begin(g_apad), std::end(g_apad), std::begin(s_apadPrev));
    PADS p{};
    VPADStatus vs{};
    VPADReadError ve = VPAD_READ_SUCCESS;
    if (VPADRead(VPAD_CHAN_0, &vs, 1, &ve) > 0 && ve == VPAD_READ_SUCCESS)
    {
        const uint32_t v = vs.hold;
        g_apad[0] = {true, Buttons(s_amapVpad, v), (v & VPAD_BUTTON_ZL) != 0, (v & VPAD_BUTTON_ZR) != 0,
                     vs.leftStick.x, vs.leftStick.y, vs.rightStick.x, vs.rightStick.y};
        // (its attitude as VPAD keeps it: x its right side, y the screen's normal, z its lower edge; along each the room's
        // right, up and toward the player. Measured on a console (Cemu's MotionSample.h): turned to the right x.z grows,
        // raised from flat to upright z.y goes from 0 to 1)
        g_radTurn = std::atan2(vs.direction.x.z, vs.direction.x.x);
        g_radLean = std::atan2(vs.direction.z.y, vs.direction.y.y);
        VPADTouchData touch{};
        VPADGetTPCalibratedPoint(VPAD_CHAN_0, &touch, &vs.tpNormal);
        if (touch.touched && !touch.validity)
        {
            p.touch = true;
            p.tx = float(touch.x) / 1280.0f;
            p.ty = float(touch.y) / 720.0f;
        }
    }
    else if (ve == VPAD_READ_NO_SAMPLES)
    {
        // (no new sample this time: keep the last state)
        p.touch = g_pads.touch; p.tx = g_pads.tx; p.ty = g_pads.ty;
    }
    else g_apad[0] = {};
    for (int chan = 0; chan < 4; ++chan) ReadKpad(chan);
    StartGameCube();
    if (g_fHpad)
    {
        for (int port = 0; port < 4; ++port) ReadGameCube(port);
        WakeGameCube();
    }

    // (test: SLY2N_PADSTUCK=1: a GameCube controller with Up held from poll 10 to 600 and again from 800, the GamePad's
    // button at 300 and 1000; the buttons of all together in the log)
    static const bool s_fStuck = std::getenv("SLY2N_PADSTUCK") != nullptr;
    static int s_cPoll = 0;
    if (s_fStuck)
    {
        ++s_cPoll;
        const uint32_t up = 1u << GLFW_GAMEPAD_BUTTON_DPAD_UP, a = 1u << GLFW_GAMEPAD_BUTTON_A;
        g_akindPad[5] = PADKIND_GameCube;
        g_apad[5] = {true, (s_cPoll >= 10 && s_cPoll < 600) || s_cPoll >= 800 ? up : 0u};
        g_apad[0] = {true, (s_cPoll >= 300 && s_cPoll < 310) || (s_cPoll >= 1000 && s_cPoll < 1010) ? a : 0u};
    }

    // together, and which one was used last: a button newly pressed or a stick newly pushed out. (One that lies there
    // with a button held down, seen with a GameCube controller's d-pad for a whole session, is left out while another is
    // used: until something is newly pressed on it.)
    static int s_iUsed = -1;
    static unsigned s_acOld[9] = {};       // (the polls since its last new press)
    static bool s_afOut[9] = {};
    int iUsedNow = s_iUsed;
    auto pushed = [](const PAD& pad, const PAD& prev) {
        auto out = [](const PAD& q) { return std::max({std::fabs(q.lx), std::fabs(q.ly), std::fabs(q.rx), std::fabs(q.ry)}) > 0.5f; };
        return (pad.b & ~prev.b) || (pad.zl && !prev.zl) || (pad.zr && !prev.zr) || (out(pad) && !out(prev));
    };
    for (int i = 0; i < 9; ++i)
        if (g_apad[i].f && pushed(g_apad[i], s_apadPrev[i])) s_acOld[i] = 0, iUsedNow = i;
        else if (s_acOld[i] < 100000) ++s_acOld[i];
    s_iUsed = g_iPadUsed = iUsedNow;
    EndMotor();
    for (int i = 0; i < 9; ++i)
    {
        const PAD& pad = g_apad[i];
        const PAD& prev = s_apadPrev[i];
        if (!pad.f) continue;
        if (pushed(pad, prev))
        {
            if (g_kindUsed != g_akindPad[i]) CaneWiiU::Log("pads: now %s", s_akind[g_akindPad[i]].szName);
            g_kindUsed = g_akindPad[i];
        }
        p.pad.f = true;
        const bool fOut = i != s_iUsed && s_iUsed >= 0 && s_acOld[i] > 120;
        if (fOut != s_afOut[i])
        {
            s_afOut[i] = fOut;
            static unsigned s_cNote = 0;
            if (fOut && (pad.b || pad.zl || pad.zr) && ++s_cNote <= 20) CaneWiiU::Log("pads: %s left out, held %X while another is used", s_akind[g_akindPad[i]].szName, pad.b);
        }
        if (fOut) continue;
        p.pad.b |= pad.b;
        p.pad.zl |= pad.zl;
        p.pad.zr |= pad.zr;
        if (std::fabs(p.pad.lx) + std::fabs(p.pad.ly) < 0.2f) { p.pad.lx = pad.lx; p.pad.ly = pad.ly; }
        if (std::fabs(p.pad.rx) + std::fabs(p.pad.ry) < 0.2f) { p.pad.rx = pad.rx; p.pad.ry = pad.ry; }
    }
    if (s_fStuck && p.pad.b != g_pads.pad.b) CaneWiiU::Log("padstuck: poll %d: %X", s_cPoll, p.pad.b);
    g_pads = p;
    const PAD& a = p.pad;
    const bool fInput = a.b || a.zl || a.zr || p.touch || Dead(a.lx) != 0.0f || Dead(a.ly) != 0.0f || Dead(a.rx) != 0.0f || Dead(a.ry) != 0.0f;
    g_cPollIdle = fInput ? 0 : g_cPollIdle + 1;
}
}  // namespace

namespace CaneWiiU
{
void Rumble(int nBig, bool fSmall, int ms)
{
    // (the big motor's strength, never so weak that it is not felt; the small one is a light buzz. nBig -1: off at once)
    const int n = nBig > 0 ? 130 + nBig * 125 / 255 : 0;
    StepMotor(std::max(n, fSmall ? 140 : 0), ms, nBig < 0);
}
bool PadsIdle() { return g_cPollIdle >= 8; }
static PADKIND KindUsed()
{
    // (test: SLY2N_PADKIND=0..3, the enum above)
    static const char* const s_sz = std::getenv("SLY2N_PADKIND");
    return s_sz ? PADKIND(std::atoi(s_sz)) : g_kindUsed;
}
bool GamePadUsed() { return KindUsed() == PADKIND_GamePad; }
volatile unsigned g_cLook = 0;
int g_nLookFrame = 0;
bool GamePadLook(float* pdradRight, float* pdradUp)
{
    static float s_radTurn = 0.0f, s_radLean = 0.0f;
    static OSTime s_t = 0;
    *pdradRight = *pdradUp = 0.0f;
    if (!GamePadUsed()) return false;
    g_cLook = g_cLook + 1;
    float turn = g_radTurn, lean = g_radLean;
    // (test: SLY2N_PADTURN=radians: turned to the right by that in two seconds, then raised for two)
    static const char* const s_szTest = std::getenv("SLY2N_PADTURN");
    if (s_szTest) { static int s_c = 0; ++s_c; turn = float(std::atof(s_szTest)) / 120.0f * float(std::min(s_c, 120)); lean = 0.002f * float(std::clamp(s_c - 120, 0, 120)); }
    const OSTime t = OSGetSystemTime();
    const bool fNew = t - s_t > OSTime(OSMillisecondsToTicks(250));   // (just raised: from how it is held now on)
    const auto delta = [](float now, float before) {
        float d = now - before;
        if (d > 3.14159265f) d -= 6.2831853f;
        else if (d < -3.14159265f) d += 6.2831853f;
        // (the hand's tremble: less than 0.05 degrees a step counts for less)
        const float a = std::fabs(d);
        return a > 0.5f ? 0.0f : a < 0.0009f ? d * a / 0.0009f : d;
    };
    if (!fNew) *pdradRight = delta(turn, s_radTurn), *pdradUp = delta(lean, s_radLean);
    s_radTurn = turn; s_radLean = lean; s_t = t;
    return !fNew;
}
bool GameCubePadUsed() { return KindUsed() == PADKIND_GameCube; }
}
extern "C" {
int glfwInit(void) { EnsurePads(); return GLFW_TRUE; }
void glfwInitHint(int, int) {}
void glfwGetVersion(int* major, int* minor, int* rev) { if (major) *major = 3; if (minor) *minor = 3; if (rev) *rev = 3; }
const char* glfwGetVersionString(void) { return "3.3.3 Cafe OS"; }
void glfwTerminate(void) {}
void glfwWindowHint(int, int) {}
void glfwWindowHintString(int, const char*) {}
void glfwDefaultWindowHints(void) {}

GLFWwindow* glfwCreateWindow(int, int, const char*, GLFWmonitor*, GLFWwindow*)
{
    EnsurePads();
    if (g_window) { g_window->close = false; return g_window; }
    const CaneWiiU::Graphics& graphics = CaneWiiU::GetGraphics();
    if (!g_graphicsReady && !graphics.initialize(unsigned(g_mode.width), unsigned(g_mode.height)))
    {
        Error(GLFW_PLATFORM_ERROR, "GX2 could not start");
        return nullptr;
    }
    g_graphicsReady = true;
    if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(graphics.procAddress)))
    {
        Error(GLFW_PLATFORM_ERROR, "the GL entry points could not be loaded");
        return nullptr;
    }
    g_window = new GLFWwindow;
    return g_window;
}
void glfwDestroyWindow(GLFWwindow* w)
{
    if (!w || w != g_window) return;
    CaneWiiU::GetGraphics().shutdown();
    g_graphicsReady = false;
    delete g_window;
    g_window = nullptr;
}
void glfwMakeContextCurrent(GLFWwindow*) {}
GLFWwindow* glfwGetCurrentContext(void) { return g_window; }
GLFWglproc glfwGetProcAddress(const char* name) { return reinterpret_cast<GLFWglproc>(CaneWiiU::GetGraphics().procAddress(name)); }
int glfwExtensionSupported(const char*) { return GLFW_FALSE; }
void glfwSwapInterval(int interval) { CaneWiiU::GetGraphics().setSwapInterval(interval); }
void glfwSwapBuffers(GLFWwindow* w) { if (w) CaneWiiU::GetGraphics().present(); }
int glfwWindowShouldClose(GLFWwindow* w) { return !w || w->close; }
void glfwSetWindowShouldClose(GLFWwindow* w, int value)
{
    // (the menu's Quit: on the Wii U to the Wii U Menu, as the HOME menu's exit; the game's own teardown crashed the
    // console)
    if (value) CaneWiiU::QuitToMenu();
    if (w) w->close = value != 0;
}


void glfwPollEvents(void)
{
    if (!CaneWiiU::MainLoop())
    {
        if (g_window) g_window->close = true;
        return;
    }
    {
        // (the pads' read time, every 300 frames: see wiiu_runtime.cpp's procui line)
        static OSTime s_ticks = 0, s_max = 0;
        static unsigned s_calls = 0;
        const OSTime t0 = OSGetTime();
        PollPads();
        const OSTime dt = OSGetTime() - t0;
        s_ticks += dt;
        s_max = std::max(s_max, dt);
        if (++s_calls == 300)
        {
            CaneWiiU::Log("pads: %.2f ms a frame (most %.2f)", double(OSTicksToMicroseconds(s_ticks)) / 300000.0,
                          double(OSTicksToMicroseconds(s_max)) / 1000.0);
            s_ticks = s_max = 0;
            if (g_fHpad) LogGameCube();
            s_calls = 0;
        }
    }
    if (!g_window) return;
    const bool focused = CaneWiiU::Foreground();
    if (focused != g_window->focused)
    {
        g_window->focused = focused;
        if (g_window->focus) g_window->focus(g_window, focused);
    }
    if (static bool s_fOnPad = std::getenv("SLY2N_ONPAD") != nullptr; s_fOnPad) s_fOnPad = false, CaneWiiU::g_fOnGamePad = true;   // (test)
    const bool touching = g_pads.touch;
    // (the finger is no mouse: the game's mouse camera turned with it)
    // (the picture is drawn for one screen only: a tap moves it between the TV and the GamePad, as in the other ports.
    // The touch screen is no mouse button for that reason)
    static double s_tTap = 0.0;
    if (touching && !g_window->touching && glfwGetTime() > s_tTap + 0.5)   // (a finger's flutter is one tap)
    {
        // (the binocucom's view on it: neither the panel nor its corner is there, the two screens take turns)
        if (CaneWiiU::g_nLookFrame && !CaneWiiU::g_fOnGamePad) {}
        else
        // (the gadget panel, or its empty picture: only the top right corner moves the game's picture)
        if ((CaneWiiU::g_uPanelTexture || CaneWiiU::g_uIdleTexture) && !CaneWiiU::g_fOnGamePad && !(g_pads.tx > 0.885f && g_pads.ty < 0.24f))
        {
            // (played with another controller: the panel is not shown, nothing on it to choose)
            if (CaneWiiU::GamePadUsed())
            CaneWiiU::g_xPanelTap = g_pads.tx, CaneWiiU::g_yPanelTap = g_pads.ty, CaneWiiU::g_cPanelTap = CaneWiiU::g_cPanelTap + 1, s_tTap = glfwGetTime() - 0.35;
        }
        else
            CaneWiiU::g_fOnGamePad = !CaneWiiU::g_fOnGamePad, s_tTap = glfwGetTime(), CaneWiiU::SoundToScreen();
    }
    g_window->touching = touching;
}
void glfwWaitEvents(void) { glfwPollEvents(); }
void glfwWaitEventsTimeout(double seconds)
{
    if (std::isfinite(seconds) && seconds > 0) std::this_thread::sleep_for(std::chrono::duration<double>(std::min(seconds, 0.1)));
    glfwPollEvents();
}
void glfwPostEmptyEvent(void) {}

int glfwGetKey(GLFWwindow*, int) { return GLFW_RELEASE; }
const char* glfwGetKeyName(int key, int)
{
    static char name[2];
    if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z) { name[0] = char('a' + key - GLFW_KEY_A); name[1] = 0; return name; }
    if (key >= GLFW_KEY_SPACE && key <= GLFW_KEY_GRAVE_ACCENT) { name[0] = char(key); name[1] = 0; return name; }
    return nullptr;
}
int glfwGetKeyScancode(int key) { return key; }
int glfwGetMouseButton(GLFWwindow*, int) { return GLFW_RELEASE; }   // (a tap changes the screen: PollEvents)
void glfwGetCursorPos(GLFWwindow* w, double* x, double* y) { if (x) *x = w ? w->x : 0; if (y) *y = w ? w->y : 0; }
void glfwSetCursorPos(GLFWwindow* w, double x, double y) { if (w) { w->x = x; w->y = y; } }
int glfwGetInputMode(GLFWwindow* w, int mode) { return w && mode == GLFW_CURSOR ? w->cursorMode : GLFW_FALSE; }
void glfwSetInputMode(GLFWwindow* w, int mode, int value) { if (w && mode == GLFW_CURSOR) w->cursorMode = value; }
int glfwRawMouseMotionSupported(void) { return GLFW_FALSE; }
GLFWcursor* glfwCreateStandardCursor(int) { return new GLFWcursor{}; }
GLFWcursor* glfwCreateCursor(const GLFWimage*, int, int) { return new GLFWcursor{}; }
void glfwDestroyCursor(GLFWcursor* c) { delete c; }
void glfwSetCursor(GLFWwindow*, GLFWcursor*) {}

int glfwJoystickPresent(int jid) { return jid == GLFW_JOYSTICK_1 && g_pads.pad.f ? GLFW_TRUE : GLFW_FALSE; }
int glfwJoystickIsGamepad(int jid) { return glfwJoystickPresent(jid); }
const char* glfwGetJoystickName(int jid) { return glfwJoystickPresent(jid) ? s_akind[g_kindUsed].szName : nullptr; }
const char* glfwGetJoystickGUID(int jid) { return glfwJoystickPresent(jid) ? s_akind[g_kindUsed].szGuid : nullptr; }
const char* glfwGetGamepadName(int jid) { return glfwJoystickPresent(jid) ? s_akind[g_kindUsed].szName : nullptr; }
void glfwSetJoystickUserPointer(int, void*) {}
void* glfwGetJoystickUserPointer(int) { return nullptr; }
GLFWjoystickfun glfwSetJoystickCallback(GLFWjoystickfun callback) { return std::exchange(g_joystickCallback, callback); }
int glfwUpdateGamepadMappings(const char*) { return GLFW_TRUE; }
int glfwGetGamepadState(int jid, GLFWgamepadstate* state)
{
    if (!state || !glfwJoystickPresent(jid)) return GLFW_FALSE;
    std::memset(state, 0, sizeof(*state));
    const bool live = !g_window || g_window->focused;
    const uint32_t buttons = live ? g_pads.pad.b : 0;
    for (int i = 0; i <= GLFW_GAMEPAD_BUTTON_LAST; ++i) state->buttons[i] = (buttons >> i) & 1 ? GLFW_PRESS : GLFW_RELEASE;
    if (live)
    {
        state->axes[GLFW_GAMEPAD_AXIS_LEFT_X] = Dead(g_pads.pad.lx);
        state->axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = Dead(-g_pads.pad.ly);
        state->axes[GLFW_GAMEPAD_AXIS_RIGHT_X] = Dead(g_pads.pad.rx);
        state->axes[GLFW_GAMEPAD_AXIS_RIGHT_Y] = Dead(-g_pads.pad.ry);
    }
    state->axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = live && g_pads.pad.zl ? 1.0f : -1.0f;
    state->axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = live && g_pads.pad.zr ? 1.0f : -1.0f;
    return GLFW_TRUE;
}
const float* glfwGetJoystickAxes(int jid, int* count)
{
    static GLFWgamepadstate state;
    const bool ok = glfwGetGamepadState(jid, &state) == GLFW_TRUE;
    if (count) *count = ok ? GLFW_GAMEPAD_AXIS_LAST + 1 : 0;
    return ok ? state.axes : nullptr;
}
const unsigned char* glfwGetJoystickButtons(int jid, int* count)
{
    static GLFWgamepadstate state;
    const bool ok = glfwGetGamepadState(jid, &state) == GLFW_TRUE;
    if (count) *count = ok ? GLFW_GAMEPAD_BUTTON_LAST + 1 : 0;
    return ok ? state.buttons : nullptr;
}
const unsigned char* glfwGetJoystickHats(int jid, int* count)
{
    static unsigned char hat;
    GLFWgamepadstate state;
    const bool ok = glfwGetGamepadState(jid, &state) == GLFW_TRUE;
    hat = GLFW_HAT_CENTERED;
    if (ok)
    {
        if (state.buttons[GLFW_GAMEPAD_BUTTON_DPAD_UP]) hat |= GLFW_HAT_UP;
        if (state.buttons[GLFW_GAMEPAD_BUTTON_DPAD_RIGHT]) hat |= GLFW_HAT_RIGHT;
        if (state.buttons[GLFW_GAMEPAD_BUTTON_DPAD_DOWN]) hat |= GLFW_HAT_DOWN;
        if (state.buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT]) hat |= GLFW_HAT_LEFT;
    }
    if (count) *count = ok ? 1 : 0;
    return ok ? &hat : nullptr;
}

double glfwGetTime(void) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_epoch).count(); }
void glfwSetTime(double) {}
uint64_t glfwGetTimerValue(void) { return uint64_t(OSGetSystemTime()); }
uint64_t glfwGetTimerFrequency(void) { return uint64_t(OSTimerClockSpeed); }
int glfwGetError(const char** description) { if (description) *description = g_errorDescription.c_str(); return std::exchange(g_errorCode, 0); }
GLFWerrorfun glfwSetErrorCallback(GLFWerrorfun callback) { return std::exchange(g_errorCallback, callback); }

void glfwGetFramebufferSize(GLFWwindow*, int* w, int* h) { if (w) *w = g_mode.width; if (h) *h = g_mode.height; }
void glfwGetWindowSize(GLFWwindow* win, int* w, int* h) { glfwGetFramebufferSize(win, w, h); }
void glfwSetWindowSize(GLFWwindow*, int, int) {}
void glfwGetWindowPos(GLFWwindow*, int* x, int* y) { if (x) *x = 0; if (y) *y = 0; }
void glfwSetWindowPos(GLFWwindow*, int, int) {}
void glfwGetWindowFrameSize(GLFWwindow*, int* l, int* t, int* r, int* b) { if (l) *l = 0; if (t) *t = 0; if (r) *r = 0; if (b) *b = 0; }
void glfwGetWindowContentScale(GLFWwindow*, float* x, float* y) { if (x) *x = 1; if (y) *y = 1; }
void glfwSetWindowTitle(GLFWwindow*, const char*) {}
void glfwSetWindowIcon(GLFWwindow*, int, const GLFWimage*) {}
void glfwSetWindowSizeLimits(GLFWwindow*, int, int, int, int) {}
void glfwSetWindowAspectRatio(GLFWwindow*, int, int) {}
void glfwIconifyWindow(GLFWwindow*) {}
void glfwRestoreWindow(GLFWwindow*) {}
void glfwMaximizeWindow(GLFWwindow*) {}
void glfwShowWindow(GLFWwindow*) {}
void glfwHideWindow(GLFWwindow*) {}
void glfwFocusWindow(GLFWwindow*) {}
void glfwRequestWindowAttention(GLFWwindow*) {}
int glfwGetWindowAttrib(GLFWwindow* w, int attrib)
{
    switch (attrib)
    {
    case GLFW_FOCUSED: return w && w->focused ? GLFW_TRUE : GLFW_FALSE;
    case GLFW_VISIBLE: case GLFW_HOVERED: return GLFW_TRUE;
    default: return GLFW_FALSE;
    }
}
void glfwSetWindowAttrib(GLFWwindow*, int, int) {}
void glfwSetWindowUserPointer(GLFWwindow*, void*) {}
void* glfwGetWindowUserPointer(GLFWwindow*) { return nullptr; }
GLFWmonitor* glfwGetWindowMonitor(GLFWwindow*) { return &g_monitor; }
void glfwSetWindowMonitor(GLFWwindow* w, GLFWmonitor*, int, int, int, int, int)
{
    if (w && w->framebuffer) w->framebuffer(w, g_mode.width, g_mode.height);
}
GLFWmonitor* glfwGetPrimaryMonitor(void) { return &g_monitor; }
GLFWmonitor** glfwGetMonitors(int* count) { if (count) *count = 1; return g_monitors; }
const GLFWvidmode* glfwGetVideoMode(GLFWmonitor*) { return &g_mode; }
const GLFWvidmode* glfwGetVideoModes(GLFWmonitor*, int* count) { if (count) *count = 1; return &g_mode; }
void glfwGetMonitorPos(GLFWmonitor*, int* x, int* y) { if (x) *x = 0; if (y) *y = 0; }
void glfwGetMonitorWorkarea(GLFWmonitor*, int* x, int* y, int* w, int* h) { if (x) *x = 0; if (y) *y = 0; if (w) *w = g_mode.width; if (h) *h = g_mode.height; }
void glfwGetMonitorPhysicalSize(GLFWmonitor*, int* w, int* h) { if (w) *w = 600; if (h) *h = 340; }
void glfwGetMonitorContentScale(GLFWmonitor*, float* x, float* y) { if (x) *x = 1; if (y) *y = 1; }
const char* glfwGetMonitorName(GLFWmonitor*) { return "Wii U"; }
GLFWmonitorfun glfwSetMonitorCallback(GLFWmonitorfun callback) { static GLFWmonitorfun s_cb = nullptr; return std::exchange(s_cb, callback); }
GLFWwindowposfun glfwSetWindowPosCallback(GLFWwindow*, GLFWwindowposfun callback) { static GLFWwindowposfun s_cb = nullptr; return std::exchange(s_cb, callback); }
GLFWwindowiconifyfun glfwSetWindowIconifyCallback(GLFWwindow*, GLFWwindowiconifyfun callback) { static GLFWwindowiconifyfun s_cb = nullptr; return std::exchange(s_cb, callback); }
const char* glfwGetClipboardString(GLFWwindow*) { return g_clipboard.c_str(); }
void glfwSetClipboardString(GLFWwindow*, const char* text) { g_clipboard = text ? text : ""; }

#define CANE_CALLBACK(fn, type, field) type fn(GLFWwindow* w, type cb) { return w ? std::exchange(w->field, cb) : nullptr; }
CANE_CALLBACK(glfwSetFramebufferSizeCallback, GLFWframebuffersizefun, framebuffer)
CANE_CALLBACK(glfwSetWindowSizeCallback, GLFWwindowsizefun, size)
CANE_CALLBACK(glfwSetCursorPosCallback, GLFWcursorposfun, cursor)
CANE_CALLBACK(glfwSetMouseButtonCallback, GLFWmousebuttonfun, mouse)
CANE_CALLBACK(glfwSetScrollCallback, GLFWscrollfun, scroll)
CANE_CALLBACK(glfwSetKeyCallback, GLFWkeyfun, key)
CANE_CALLBACK(glfwSetCharCallback, GLFWcharfun, character)
CANE_CALLBACK(glfwSetCursorEnterCallback, GLFWcursorenterfun, enter)
CANE_CALLBACK(glfwSetWindowFocusCallback, GLFWwindowfocusfun, focus)
CANE_CALLBACK(glfwSetWindowCloseCallback, GLFWwindowclosefun, closeCallback)
#undef CANE_CALLBACK
}
