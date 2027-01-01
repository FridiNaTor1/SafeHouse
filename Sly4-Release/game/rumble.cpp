#include "rumble.h"

#include "input.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdint>

#include "pad_rumble.h"   // (platform/)

namespace cane::sly4::rumble {
namespace {

struct Motor {
    float strength = 0;   // +0x84
    float rate = 0;       // +0x8c (per second)
    uint16_t written = 0;
    int jid = -1;         // the pad last written (a change of pad stops the old one)
    double lastWrite = -1;
};
std::array<Motor, cane::coop::kMaxPlayers> g_motors;

#if defined(CANE_SDL_RUMBLE)
cane::rumble::SdlRumble g_sdl;
#endif

#if defined(CANE_SDL_RUMBLE)
void write(int jid, int instance, uint16_t high) {
    if (!g_sdl.ready() || jid < 0) return;
    const char* guid = glfwGetJoystickGUID(jid);
    g_sdl.set(guid, cane::rumble::Motors{0, high}, glfwGetTime(), cane::rumble::kHoldMs, instance);
}
#endif

}  // namespace

void Startup(bool headless) {
#if defined(CANE_SDL_RUMBLE)
    if (!headless) g_sdl.startup();
#else
    (void)headless;
#endif
}

void Shutdown() {
#if defined(CANE_SDL_RUMBLE)
    g_sdl.stopAll();
    g_sdl.shutdown();
#endif
    g_motors = {};
}

void Request(int port, float strength, float duration) {
    if (port < 0 || port >= int(g_motors.size()) || !std::isfinite(strength) || !std::isfinite(duration)) return;
    Motor& m = g_motors[size_t(port)];
    // FUN_00563080: 1 - strength < 0 -> 1; < 0 -> 0
    m.strength = std::clamp(strength, 0.0f, 1.0f);
    if (duration <= 0) m.rate = m.strength * -60.0f;
    else if (duration < FLT_MAX) m.rate = -m.strength / duration;
    else m.rate = 0;
}

void Update(float dt, const GameInput& input, bool enabled) {
    for (size_t port = 0; port < g_motors.size(); ++port) {
        Motor& m = g_motors[port];
        if (m.strength > 0) m.strength = std::max(0.0f, m.strength + m.rate * dt);
        // the port's pad: player 1's, a seat's (not a scripted one, not the keyboard)
        const int jid = port == 0 ? input.Player1Jid() : input.SeatJid(int(port));
        const uint16_t want = enabled && jid >= 0 ? uint16_t(std::lround(m.strength * 65535.0f)) : 0;
#if defined(CANE_SDL_RUMBLE)
        const double now = glfwGetTime();
        if (m.jid != jid && m.jid >= 0 && m.written) write(m.jid, -1, 0), m.written = 0;
        m.jid = jid;
        // (a write when the strength changes, at most every 16 ms, and every 0.25 s while it runs: the pad's hold
        // window, kHoldMs, never ends a held rumble early and a stalled game goes quiet)
        const bool changed = want != m.written && (want == 0 || now - m.lastWrite >= 0.016);
        if (jid >= 0 && (changed || (want && now - m.lastWrite >= 0.25))) {
            write(jid, input.SeatInstance(int(port)), want);
            m.written = want, m.lastWrite = now;
        }
#else
        (void)want;
#endif
    }
}

int PressedInstance(int jid) {
#if defined(CANE_SDL_RUMBLE)
    if (jid < 0 || !g_sdl.ready()) return -1;
    const char* guid = glfwGetJoystickGUID(jid);
    if (!guid || g_sdl.countWithGuid(guid) < 2) return -1;
    return g_sdl.pressedInstance(guid, glfwGetTime());
#else
    (void)jid;
    return -1;
#endif
}

bool Accel(int jid, int instance, float out[3]) {
#if defined(CANE_SDL_RUMBLE)
    if (jid < 0 || !g_sdl.ready()) return false;
    const char* guid = glfwGetJoystickGUID(jid);
    if (!guid) return false;
    // (the controllers SdlRumble opened: by SDL instance, else the first with the GUID)
    static double s_pumped = -1;
    const double now = glfwGetTime();
    if (now != s_pumped) SDL_GameControllerUpdate(), s_pumped = now;
    SDL_GameController* gc = instance >= 0 ? SDL_GameControllerFromInstanceID(SDL_JoystickID(instance)) : nullptr;
    if (!gc) {
        g_sdl.prepare(guid, now);
        for (int i = 0; i < SDL_NumJoysticks() && !gc; ++i) {
            char g[33] = {};
            SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(i), g, sizeof g);
            if (SDL_strcasecmp(g, guid) == 0) gc = SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i));
        }
    }
    if (!gc || !SDL_GameControllerHasSensor(gc, SDL_SENSOR_ACCEL)) return false;
    if (!SDL_GameControllerIsSensorEnabled(gc, SDL_SENSOR_ACCEL)) SDL_GameControllerSetSensorEnabled(gc, SDL_SENSOR_ACCEL, SDL_TRUE);
    return SDL_GameControllerGetSensorData(gc, SDL_SENSOR_ACCEL, out, 3) == 0;
#else
    (void)jid, (void)instance, (void)out;
    return false;
#endif
}

}  // namespace cane::sly4::rumble
