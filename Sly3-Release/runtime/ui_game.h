#pragma once

// Host-side input for the guest HUD. Use the same mapped sample as the game,
// never a second poll of a device or an address owned by a guest.
#include "../actioninput.h"
#include "../actor.h"
#include "../aipassword3.h"
#include "../binoc3.h"
#include "../dance.h"
#include "../debugmenu.h"
#include "../frontend.h"
#include "../game/scptgame3.h"
#include "../game/treasuremap3.h"
#include "../gauge3.h"
#include "../hudwidget.h"
#include "../joy.h"
#include "../mod_vehicle_menu.h"
#include "../mod_test_object.h"
#include "../modloader.h"
#include "../pcinput.h"
#include "../po.h"
#include "../skipcut.h"
#include "../sound.h"
#include "../splitscreen3.h"
#include "../sw.h"
#include "../transition.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

extern uint16_t g_grfJoyWindow;

namespace slyforge::game_ui {

inline bool available(SW* world) {
    if (!world || !g_transition.fWorldDataLoaded || g_transition.fPending || g_transition.wipes != WIPES_Idle
        || g_fMoviePlaying || FMoviesQueued() || FDialogPlaying(-1) || FCutsceneActive() || FDanceActive()
        || FSkipCutFastForward() || FPcMenuMode() || FNoticeShown3() || sly3::FModVehicleMenuOpen()
        || split3::FActive() || g_fDebugFreeCam || FDebugHudHidden() || FPlayerSeatPaused3(0)
        || !FPadHasPlayer3(world)) return false;
    LO* player = PloPoCurrent(world);
    if (!player || !player->fInWorld) return false;
    const auto* actor = PactorFromLo(player);
    return !actor || (actor->nSubDF4 < 0 && !PloPasswordGuard3(player) && PloMapHolder3() != player
                      && NBinocMode3(player) < 0);
}

class Controls {
    uint16_t captured{};
    unsigned previous{};
    bool left{}, right{}, chord{}, opening{};

    unsigned actions(uint16_t buttons) {
        // L3 is a modifier. Releasing it first must not send a spurious
        // Previous, and the garage keeps its own L3 + R3 gesture.
        if (!(buttons & BTN_L1)) chord = false;
        if ((g_joy.grfbtnPressed & BTN_L1) && (buttons & (BTN_L3 | BTN_R3)) == BTN_L3) chord = true;
        unsigned held = 0;
        if (chord && (buttons & BTN_L3)) held |= ui::Toggle;
        if (!chord && (buttons & BTN_L1)) held |= ui::Previous;
        if (buttons & BTN_R1) held |= ui::Next;
        if (buttons & BTN_Cross) held |= ui::Confirm;
        if (buttons & BTN_Circle) held |= ui::Back;
        // Hysteresis keeps a stick near the threshold from repeating clicks.
        auto direction = [&](unsigned bit, uint16_t button, float axis) {
            if ((buttons & button) || axis > ((previous & bit) ? .35f : .55f)) held |= bit;
        };
        direction(ui::Up, BTN_Up, g_joy.yLeft);
        direction(ui::Down, BTN_Down, -g_joy.yLeft);
        direction(ui::Left, BTN_Left, -g_joy.xLeft);
        direction(ui::Right, BTN_Right, g_joy.xLeft);
        return held;
    }

    void filter(SW* world, bool capture) {
        // Some callers read JOY directly, others read JOYPS2 or the separate
        // advanced bindings. Mask all three, leaving Start/Escape available.
        auto& pad = g_joyps2;
        const uint16_t mask = capture ? uint16_t(~BTN_Start) : captured;
        captured = g_joy.grfbtn & mask;
        const auto ps2 = GrfbtnPs2FromLibpad(mask);
        if (capture) {
            sly2actions::CaptureGameplayInput();
            if (auto* controller = PpadctlOfSo3(PloPoCurrent(world))) ForgetPadctlPresses(controller, ps2);
        }
        SetJoyPs2BtnHandled(&pad, ps2);
        pad.grfbtn &= ~ps2;
        g_joy.grfbtn &= ~mask;
        g_joy.grfbtnPressed &= ~mask;
        g_joy.grfbtnReleased &= ~mask;
        g_grfJoyWindow &= ~mask;
        if (capture || left || (captured & (BTN_Up | BTN_Down | BTN_Left | BTN_Right))) {
            left = std::abs(g_joy.xLeft) > .3f || std::abs(g_joy.yLeft) > .3f;
            g_joy.xLeft = g_joy.yLeft = 0;
            pad.x = pad.y = pad.uDeflect = pad.dx = pad.dy = 0;
        }
        if (capture || right) {
            right = std::abs(g_joy.xRight) > .3f || std::abs(g_joy.yRight) > .3f;
            g_joy.xRight = g_joy.yRight = 0;
            pad.x2 = pad.y2 = pad.uDeflect2 = pad.dx2 = pad.dy2 = 0;
        }
    }

public:
    // Restore only the previous raw held bits for UpdateJoy's edge detector.
    // They will be hidden again from gameplay until each control is released.
    void beforeRead() const {
        g_joy.grfbtn |= captured;
        g_joyps2.grfbtn |= GrfbtnPs2FromLibpad(captured);
    }

    void sample(SW* world, int frame) {
        bool capture = false;
        if (auto* object = currentTestObject(world)) {
            capture = object->sample(available(world));
        } else if (ModLoader::uiEnabled()) {
            const auto buttons = g_joy.grfbtn;
            const bool modal = opening || ModLoader::uiModal();
            constexpr auto garage = BTN_L3 | BTN_R3;
            const bool gameplay = (modal || (buttons & garage) != garage) && available(world);
            const bool ready = gameplay && !(buttons & BTN_Start);
            const unsigned held = actions(buttons);
            unsigned pressed = held & ~previous;
            if (!(g_joy.grfbtnPressed & BTN_L1)) pressed &= ~ui::Toggle;
            const auto input = ready ? ui::Input{1, pressed, held, 0} : ui::Input{};
            previous = held;
            ModLoader::sampleUi(input);
            capture = gameplay && (modal || (input.pressed & ui::Toggle));
            opening = ready && (opening || (input.pressed & ui::Toggle));
            if (capture && !modal) {
                // Discard any delayed solo L3 tap from the garage chord window.
                sly3::ResetModVehicleMenu();
            }
            if (input.pressed && std::getenv("SLY3_UI_TRACE"))
                std::printf("guest ui: frame=%d modal=%d pressed=%u held=%u\n", frame, int(modal), input.pressed, input.held);
        } else {
            previous = 0;
            chord = opening = false;
        }
        if (capture || captured || left || right) filter(world, capture);
    }

    // Several simulation steps can precede one guest update. Keep the
    // opening gesture exclusive until the guest can accept or decline it.
    void afterUpdate() { opening = false; }
};

} // namespace slyforge::game_ui
