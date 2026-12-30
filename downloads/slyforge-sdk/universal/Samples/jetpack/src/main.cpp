#include <sly/sdk.h>
#include "behavior.h"
#ifdef SLY_BEHAVIOR_V2
#include <sly/panel.h>
#include <sly/motion.h>
#include <sly/style.h>
#endif

using namespace slyforge::behavior;

// Edit these values to change flight rules. The model, audio, capacity,
// burn rate, cooling rate and rise limits live in the project's ability.json.
namespace flight {
constexpr float restartHeat = 25.f;       // Wait for this temperature after overheating.
constexpr bool refuelInAir = false;       // Refuel while gliding with the button released.
constexpr bool showTrail = true;
constexpr float nozzleBackCm = 29.f;
constexpr float nozzleHalfSpanCm = 11.f;
constexpr float cameraFloorCm = -45.f;
constexpr float cameraCeilingCm = 130.f;
constexpr float cameraFollowSeconds = .12f;
static_assert(restartHeat >= 0.f && restartHeat < 100.f);
static_assert(nozzleBackCm >= -300.f && nozzleBackCm <= 300.f);
static_assert(nozzleHalfSpanCm >= 0.f && nozzleHalfSpanCm <= 150.f);
}

#ifndef SLY_BEHAVIOR_V2
using AbilityFrame = JetpackFrame;
using AbilityResult = JetpackResult;
constexpr Kind Ability = Jetpack;
#endif

#ifdef SLY_BEHAVIOR_V2
// Edit the gadget grid icon and emitter in this project. The layer
// order is the paint order. Coordinates are relative to the cell centre.
static StyleResult appearance(Header header) {
    StyleResult style{header};
    using P = IconPoint;
    style.polygon(0xff7800ff, P{-27, 12}, P{-12, 14}, P{-10, 25}, P{-26, 34}, P{-21, 22}, P{-30, 26});
    style.polygon(0xff7800ff, P{12, 14}, P{27, 12}, P{30, 26}, P{21, 22}, P{26, 34}, P{10, 25});
    style.polygon(0xffd700ff, P{-25, 16}, P{-14, 18}, P{-21, 29}, P{-21, 22});
    style.polygon(0xffd700ff, P{14, 18}, P{25, 16}, P{21, 22}, P{21, 29});
    style.polygon(0x121335ff, P{-33, -22}, P{-20, -32}, P{-9, -23}, P{-6, 12}, P{-16, 21}, P{-29, 15});
    style.polygon(0x121335ff, P{20, -32}, P{33, -22}, P{29, 15}, P{16, 21}, P{6, 12}, P{9, -23});
    style.polygon(0x9393c9ff, P{-29, -21}, P{-20, -27}, P{-13, -21}, P{-10, 11}, P{-16, 16}, P{-25, 12});
    style.polygon(0x9393c9ff, P{20, -27}, P{29, -21}, P{25, 12}, P{16, 16}, P{10, 11}, P{13, -21});
    style.polygon(0x4d4a85ff, P{-29, -21}, P{-22, -19}, P{-19, 6}, P{-25, 12});
    style.polygon(0x4d4a85ff, P{29, -21}, P{25, 12}, P{19, 6}, P{22, -19});
    style.polygon(0xd6daf1ff, P{-22, -24}, P{-17, -23}, P{-14, 0}, P{-18, -4});
    style.polygon(0xd6daf1ff, P{17, -23}, P{22, -24}, P{18, -4}, P{14, 0});
    style.polygon(0x121335ff, P{0, -26}, P{16, -16}, P{17, 7}, P{10, 22}, P{-10, 22}, P{-17, 7}, P{-16, -16});
    style.polygon(0x1448c4ff, P{0, -21}, P{12, -13}, P{13, 6}, P{8, 17}, P{-8, 17}, P{-13, 6}, P{-12, -13});
    style.polygon(0x3986ffff, P{0, -18}, P{10, -12}, P{5, 0}, P{-5, 0}, P{-10, -12});
    style.polygon(0xd6daf1ff, P{-4, -11}, P{4, -11}, P{0, -4});
    style.trail = {{0xff284a40, 0xff4488c0, 0xb0e9fff0}, .26f, 4.f, 9.f, .22f,
                   -95.f, 16.f, -235.f, -180.f, .2f};
    return style;
}

// A held button reevaluates this rule each frame. Touching down stops the
// current flight, so taking off again requires another press.
static bool canFly(const AbilityFrame& in) {
    if (in.overheated || in.fuel <= 0) return false;
    if (in.context & GadgetJumping) return in.jumpState >= 0 && in.jumpState <= 4;
    return !in.active && in.grounded
        && (in.context & (GadgetStanding | GadgetWalking | GadgetRunning | GadgetSneaking));
}
#endif

int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}

void sly_mod_update(float dt) {
    AbilityFrame in;
    if (sly_mod_read_frame(&in, sizeof in) != SLY_OK || in.header.kind != Ability
        || !__builtin_isfinite(dt) || dt < 0) return;

#ifdef SLY_BEHAVIOR_V2
    if (in.header.phase == MotionProfile) {
        MotionResult motion{in.header};
        // Vertical camera dead zone and follow time during flight.
        motion.lowerCm = flight::cameraFloorCm;
        motion.upperCm = flight::cameraCeilingCm;
        motion.followSeconds = flight::cameraFollowSeconds;
        sly_mod_submit_frame(&motion, sizeof motion);
        return;
    }
    if (in.header.phase == Appearance) {
        auto style = appearance(in.header);
        sly_mod_submit_frame(&style, sizeof style);
        return;
    }
    // This zero-time HUD request runs only while equipped. Remove any item
    // to hide it, or submit an empty list to hide the whole instrument.
    if (in.header.phase == Presentation) {
        PanelResult panel{in.header};
        const bool number = in.context & ShowPrimaryPercent;
        const bool secondary = in.context & ShowSecondaryMeter;
        const int percent = int(100.f * in.fuel / in.capacity + .5f);
        const int width = number ? 72 : 115;
        const int y = secondary ? 411 : 413;
        panel.button(475, y - 8);
        panel.rect(497, y - 5, width + 4, 10, 0x0c101cff);
        panel.rect(498, y - 4, width + 2, 8, 0x6e7ca4f8);
        panel.rect(499, y - 3, width, 6, 0x16203aff);
        panel.bar(499, y - 3, width, 6, percent, in.active ? 0x7ad6ffff : 0x609aeaff);
        panel.bar(499, y - 3, width, 1, percent, 0xbaecffff);
        if (secondary) {
            panel.rect(498, y + 7, width + 2, 3, 0x0c101cff);
            panel.bar(499, y + 8, width, 2, int(in.heat + .5f),
                      in.overheated ? 0xff6028ff : 0xffaa40ff);
        }
        if (number) {
            Readout fuel;
            panel.label(576, y - 8, 13, fuel.number(percent).append("%").text, 0xe0e7f4ff);
        }
        sly_mod_submit_frame(&panel, sizeof panel);
        return;
    }
#endif
    AbilityResult out{in.header, in.overheated, in.fuel, in.heat, in.velocityZ};
#ifdef SLY_BEHAVIOR_V2
    if (in.header.phase == Register) {
        // Use AddToMenu here to leave the slot empty even in Test World.
        out.actions = in.testWorld ? EquipL1 : AddToMenu;
        if (out.actions && (in.context & SupportsStyle)) out.actions |= DefineStyle;
        if (out.actions && supportsMotion(in)) out.actions |= DefineMotion;
    } else
#endif
    if (in.header.phase == Reservoir) {
        if (in.active) {
            out.fuel -= in.burnRate * dt;
            if (out.fuel < 0) out.fuel = 0;
            out.heat += in.heatRate * dt;
            if (out.heat > 100) out.heat = 100;
            out.overheated = out.heat >= 100;
        } else {
            if (in.grounded || flight::refuelInAir) {
                out.fuel += in.refuelRate * dt;
                if (out.fuel > in.capacity) out.fuel = in.capacity;
            }
            out.heat -= in.coolRate * dt;
            if (out.heat < 0) out.heat = 0;
            if (out.heat <= flight::restartHeat) out.overheated = 0;
        }
#ifdef SLY_BEHAVIOR_V2
    } else if (in.header.phase == Eligibility || in.header.phase == Activate) {
        out.actions = canFly(in) ? GadgetAllow : 0u;
        if (in.header.phase == Activate && out.actions) {
            out.actions |= GadgetStartSound | GadgetFollowCamera;
            if (!(in.context & GadgetJumping)) out.actions |= GadgetBeginJump;
        }
    } else if (in.header.phase == Deactivate) {
        out.actions = in.overheated && (in.context & GadgetHasOverheatSound)
            ? GadgetOverheatSound : GadgetStopSound;
#endif
    } else if (in.header.phase == Thrust
#ifdef SLY_BEHAVIOR_V2
               || in.header.phase == Propulsion
#endif
    ) {
#ifdef SLY_BEHAVIOR_V2
        if (in.header.phase == Propulsion) {
            out.actions = flight::showTrail ? GadgetExhaust : 0u;
            out.emitterBackCm = flight::nozzleBackCm;
            out.emitterHalfSpanCm = flight::nozzleHalfSpanCm;
        }
#endif
        // Native movement supplies signed gravity and handles collision contacts.
        const float compensation = in.gravityZ < 0 ? -in.gravityZ : 0;
        out.velocityZ += (compensation + in.liftAcceleration) * dt;
        if (out.velocityZ > in.maxRiseSpeed) out.velocityZ = in.maxRiseSpeed;
    } else return;
    if (sly_mod_submit_frame(&out, sizeof out) != SLY_OK) return;
#ifdef SLY_DASHBOARD_TELEMETRY
    // A zero-time preflight may still be vetoed. Publish committed ticks only.
    if (in.header.phase == Reservoir && dt > 0)
        recordFuel(out.fuel, in.capacity, in.active != 0);
#ifdef SLY_BEHAVIOR_V2
    if (in.header.phase == Deactivate) recordFuel(in.fuel, in.capacity, false);
#endif
#endif
}
