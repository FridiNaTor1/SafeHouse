// The motor side of controller vibration (platform/pad_rumble.h, used by Sly 1, 2 and 3) against a virtual pad that
// exists only inside this process (SDL's virtual joystick: nothing in the system sees it). ctest "pad-rumble".
//
// A pad must be still from the moment it is found until a game asks for vibration, must take a game's strengths as
// they are, and must fall still again after a stop and when a game that stopped updating never sends one.
#include "pad_rumble.h"
#include <cstdio>

#if SDL_VERSION_ATLEAST(2, 24, 0)
namespace {
struct Motor {
    uint16_t low = 0, high = 0;
    int writes = 0;
    // What the callback answers for "done": 0 in SDL 2, but SDL 2's layer over SDL 3 takes it as SDL 3's true / false.
    int done = 0;
} g_motor;

int SDLCALL Rumble(void* user, Uint16 low, Uint16 high) {
    auto* motor = static_cast<Motor*>(user);
    motor->low = low;
    motor->high = high;
    ++motor->writes;
    return motor->done;
}

int g_failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s (low %u, high %u, %d writes)\n", ok ? "ok  " : "FAIL", what, g_motor.low, g_motor.high, g_motor.writes);
    if (!ok) ++g_failures;
}
bool still() { return g_motor.low == 0 && g_motor.high == 0; }
}

int main() {
    // No real pad, no driver of one: the test must not move anybody's controller.
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, "0x1209/0x5afe");
    SDL_SetMainReady();
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK) != 0) {
        std::printf("skipped: %s\n", SDL_GetError());
        return 77;
    }
    SDL_VirtualJoystickDesc desc;
    SDL_zero(desc);
    desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    desc.naxes = SDL_CONTROLLER_AXIS_MAX;
    desc.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
    desc.vendor_id = 0x1209;
    desc.product_id = 0x5afe;
    desc.name = "SafeHouse test pad";
    desc.userdata = &g_motor;
    desc.Rumble = Rumble;
    const int index = SDL_JoystickAttachVirtualEx(&desc);
    if (index < 0 || !SDL_IsGameController(index)) {
        std::printf("skipped: no virtual joystick in this SDL (%s)\n", SDL_GetError());
        return 77;
    }
    char guid[33] = {};
    SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(index), guid, sizeof(guid));

    if (SDL_GameController* pad = SDL_GameControllerOpen(index)) {
        if (SDL_GameControllerRumble(pad, 1, 1, 1000) != 0) g_motor.done = 1;
        SDL_GameControllerRumble(pad, 1, 1, 1000);   // (left running, as by a program before the game)
        SDL_GameControllerRumble(pad, 2, 2, 1000);
    }

    cane::rumble::SdlRumble rumble;
    check(rumble.startup(), "starts");
    check(rumble.countWithGuid(guid) == 1, "finds the pad");
    check(g_motor.writes > 0 && still(), "a pad found running at the start is stopped");

    const int idle = g_motor.writes;
    for (int frame = 0; frame < 30; ++frame) SDL_GameControllerUpdate();
    check(g_motor.writes == idle && still(), "nothing vibrates until the game asks");

    // Sly 1's hard throb; the small motor is on or off.
    check(rumble.set(guid, cane::rumble::MotorsFromDualShock(1, 200), 1.0) && g_motor.low == 200 * 257 && g_motor.high == 0xffff,
          "a pattern's step reaches the motors");
    check(rumble.set(guid, {}, 1.1) && still(), "the pattern's end stops them");

    rumble.set(guid, cane::rumble::MotorsFromDualShock(0, 255), 1.2, 60);
    check(g_motor.low == 0xffff, "a step with a short hold");
    for (int i = 0; i < 40 && !still(); ++i) {   // (no further write from the game)
        SDL_Delay(20);
        SDL_GameControllerUpdate();
    }
    check(still(), "a game that stopped updating leaves the pad still");

    rumble.set(guid, cane::rumble::MotorsFromDualShock(1, 255), 1.3);
    rumble.stopAll();
    check(still(), "a pad switch or the game's end stops them");
    rumble.shutdown();
    SDL_JoystickDetachVirtual(index);
    SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK);
    std::printf("pad-rumble: %s\n", g_failures ? "FAILED" : "passed");
    return g_failures ? 1 : 0;
}
#else
int main() { std::printf("skipped: SDL 2.24 or newer needed\n"); return 77; }
#endif
