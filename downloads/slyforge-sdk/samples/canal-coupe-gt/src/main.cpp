#include <sly/sdk.h>
#include "behavior.h"
#ifdef SLY_BEHAVIOR_V2
#include <sly/panel.h>
#include <sly/motion.h>
#include <sly/menu.h>
#include "gt_cockpit.h"
#if __has_include(<sly/vehicle.h>)
#include <sly/vehicle.h>
#define CANAL_COUPE_VEHICLE 1
#endif
#if __has_include(<sly/garage.h>)
#include <sly/garage.h>
#define CANAL_COUPE_GARAGE 1
#endif
#endif

using namespace slyforge::behavior;
#ifndef SLY_BEHAVIOR_V2
using VehicleFrame = CoupeFrame;
using VehicleResult = CoupeResult;
constexpr Kind Vehicle = Coupe;
#endif

#ifdef SLY_BEHAVIOR_V2
// Tuning lives in the mod. Rebuild the .sly3mod after changing these values.
// The vehicle settings file supplies the engine, brake and steering limits.
namespace handling {
constexpr float engineBrake = 2.3f;   // m/s² when the driver lifts off
constexpr float rollingBrake = 1.7f;  // m/s² while stepping out and coasting
constexpr float highSpeedDrag = 1.1f; // m/s² at the speed limit
constexpr float turnSeconds = .16f;   // steering from centre to full lock
constexpr float boardingSpeed = 110.f; // cm/s, safe to approach on foot
constexpr float parkingSpeed = 15.f;   // cm/s, apply the parking brake near rest
bool coastOnRelease = false;
bool holdBrake = false;

using gt::magnitude;
using gt::clamp;
void reset() {
    coastOnRelease = holdBrake = false;
    gt::gauges = {};
}

float speedFraction(const VehicleFrame& in) {
    const float limit = in.velocityX < 0.f ? in.reverseSpeed : in.maxSpeed;
    return limit > 0.f ? clamp(magnitude(in.velocityX) / limit, 0.f, 1.f) : 0.f;
}

float steer(const VehicleFrame& in, float dt) {
    // Rescale past the stick dead zone, then limit how fast the wheels
    // can turn. Ease off the steering lock at speed on keyboard or pad.
    const float amount = clamp((magnitude(in.axis) - .055f) / .945f, 0.f, 1.f);
    // Fine corrections near centre, full steering range at the stops.
    const float axis = (in.axis < 0.f ? -amount : amount) * (.72f + .28f * amount);
    const float speed = speedFraction(in);
    const float lock = clamp(in.steerScale, 0.f, 1.f) * (1.f - .34f * speed * speed);
    const float target = -axis * in.steerMax * lock;
    const bool unwinding = magnitude(target) < magnitude(in.steerGoal) || target * in.steerGoal < 0.f;
    const float step = in.steerMax * dt / turnSeconds * (unwinding ? 1.6f : 1.f);
    return clamp(target, in.steerGoal - step, in.steerGoal + step);
}

float traction(const VehicleFrame& in, float dt, float rate) {
    const float speed = speedFraction(in);
    const bool parked = in.flags & Parked;
    // Wheel contacts introduce a tiny signed residual at rest. Counting that
    // as a gear reversal would cancel every attempt to pull away on a slope.
    const bool braking = magnitude(in.velocityX) > gt::rollTolerance && in.correctionX * in.velocityX < 0.f;
    // A car freshly placed through the garage must stay put when the
    // character bumps into it. Only a moving driver can release it to roll.
    if (magnitude(in.velocityX) <= parkingSpeed) coastOnRelease = false;
    else if (!parked) coastOnRelease = true;
    if (parked ? !coastOnRelease : holdBrake) {
        rate = in.brakeMps2;
    } else if (parked || !(in.flags & (Forward | Reverse))) {
        // A released pedal is not a full brake request. Use rolling resistance
        // and quadratic drag until the suspension can settle at rest.
        rate = (parked ? rollingBrake : engineBrake) + highSpeedDrag * speed * speed;
    } else if (!braking) {
        // Less acceleration near the speed limit and at high steering lock.
        const float turn = in.steerMax > 0.f ? clamp(magnitude(in.steerGoal) / in.steerMax, 0.f, 1.f) : 0.f;
        rate = in.accelerationMps2 * (1.f - .40f * speed * speed) * (1.f - .25f * turn * turn);
    }
    float low = rate > 0.f ? -100.f * rate : in.minimum;
    float high = rate > 0.f ? 100.f * rate : in.maximum;
    // Direction changes pass through zero before the opposite gear engages.
    if (dt > 0.f && braking) {
        const float stop = -in.velocityX / dt;
        if (stop < 0.f && low < stop) low = stop;
        if (stop > 0.f && high > stop) high = stop;
    }
    return clamp(in.correctionX, low, high);
}
}
#endif

int sly_mod_init() {
#ifdef SLY_BEHAVIOR_V2
    handling::reset();
#endif
    return SLY_OK;
}
void sly_mod_shutdown() {}

void sly_mod_update(float dt) {
    VehicleFrame in;
    if (sly_mod_read_frame(&in, sizeof in) != SLY_OK || in.header.kind != Vehicle
        || !__builtin_isfinite(dt) || dt < 0) return;
#ifdef SLY_BEHAVIOR_V2
#ifdef GT_COCKPIT_POSE
    if (in.header.phase == ModelLayout) {
        constexpr auto parts = gt::layout();
        sly_mod_submit_frame(&parts, sizeof parts);
        return;
    }
    if (in.header.phase == ModelPose) {
        gt::pose(in, dt);
        return;
    }
#endif
#ifdef CANAL_COUPE_GARAGE
    if (in.header.phase == GarageProfile) {
        auto card = garage::car(in.header, "Cars", "Canal Coupe GT", gt::gold, gt::paint);
        sly_mod_submit_frame(&card, sizeof card);
        return;
    }
#endif
    if (in.header.phase == MotionProfile) {
        MotionResult motion{in.header};
        // Relative to vehicles.json. Look a little farther down the road
        // while keeping the rear bumper clear of the driving prompt.
        motion.pitchDeltaDegrees = -4.f;
        motion.distanceMultiplier = 1.f;
        // The native door timeline also drives hand contact and the wait
        // before boarding. Play the entire hinge arc with a quicker close.
        motion.openSeconds = gt::openSeconds;
        motion.closeSeconds = gt::closeSeconds;
        motion.swing = 1.f;
        sly_mod_submit_frame(&motion, sizeof motion);
        return;
    }
    if (in.header.phase == MenuLayout) {
        MenuResult menu{in.header};
        const bool en = in.language == 0, nl = in.language == 5;
        const bool parked = (in.flags & Parked) != 0;
        const bool driving = (in.flags & Driving) != 0;
        menu.doorButton = InteractTriangle;
        menu.text(menu.title, nl ? "Garage" : en ? "My garage" : "");
        menu.text(menu.prompt, nl ? (driving ? "Uitstappen" : "Instappen")
                                  : en ? (driving ? "Get out" : "Get in") : "");
        menu.text(menu.notice, nl ? "Geen ruimte voor de auto" : en ? "No room for the car" : "");
        if (!driving) {
            menu.add(Place, nl ? (parked ? "Verplaatsen" : "Voor me plaatsen")
                               : en ? (parked ? "Move here" : "Spawn in front") : "");
            if (parked) menu.add(Remove, nl ? "Terug naar garage" : en ? "Return to garage" : "");
        }
        sly_mod_submit_frame(&menu, sizeof menu);
        return;
    }
    // The sample owns the layout, units and damage colour. A parked
    // vehicle receives no driver panel request.
    if (in.header.phase == Presentation) {
        PanelResult panel{in.header};
        const int percent = in.maxHealth > 0
            ? int(handling::clamp(100.f * in.health / in.maxHealth, 0.f, 100.f) + .5f) : 0;
        Readout speed, hp;
        // The speed label fits 9999 km/h. The HP row fits 5000/5000 HP.
        // Reserve a separate column for the direction, even at full width.
        panel.rect(415, 385, 173, 45, 0x0b1628ed);
        panel.rect(415, 385, 3, 45, gt::gold);
        panel.rect(558, 387, 22, 18, gt::paint);
        panel.rect(426, 420, 154, 4, 0x304462ff);
        panel.bar(426, 420, 154, 4, percent, percent > 25 ? 0x7ac899ff : 0xeb765eff);
        panel.label(426, 387, 14, speed.number(unsigned(in.speedKmh + .5f)).append(" km/h").text, 0xffffffff);
        panel.label(564, 388, 13, gt::gauges.gear(), 0xffffffff);
        panel.label(426, 405, 11, hp.number(in.health).append("/").number(in.maxHealth).append(" HP").text);
        sly_mod_submit_frame(&panel, sizeof panel);
        return;
    }
#endif
    VehicleResult out{};
    out.header = in.header;
    switch (in.header.phase) {
    case Control:
        out.steerGoal = in.steerGoal;
        if (in.flags & FrontContact) out.steerGoal = -in.axis * in.steerMax * in.steerScale;
#ifdef SLY_BEHAVIOR_V2
        if ((in.flags & Driving) && (in.flags & FrontContact)) out.steerGoal = handling::steer(in, dt);
#endif
#ifdef SLY_BEHAVIOR_V2
        // Both pedals together request a full stop. Remember the request
        // for Traction, where a zero drive target usually means coasting.
        handling::holdBrake = (in.flags & (Driving | Forward | Reverse)) == (Driving | Forward | Reverse);
        gt::gauges.sample(in, handling::holdBrake);
        if (handling::holdBrake) break;
#endif
        if (in.flags & Forward) out.drive = in.maxSpeed;
        else if (in.flags & Reverse) out.drive = -in.reverseSpeed;
        break;
    case Traction: {
        // Inputs are in centimetres, except the optional mod tuning in m/s^2.
        const float rate = in.correctionX * in.velocityX < 0 ? in.brakeMps2 : in.accelerationMps2;
#ifdef SLY_BEHAVIOR_V2
        // Old hosts leave these flags unset. Retain the original curve there.
        if (in.flags & (Driving | Parked)) {
            gt::gauges.sample(in, handling::holdBrake);
            out.correctionX = handling::traction(in, dt, rate);
            break;
        }
#endif
        const float low = rate > 0 ? -100 * rate : in.minimum;
        const float high = rate > 0 ? 100 * rate : in.maximum;
        out.correctionX = in.correctionX < low ? low : in.correctionX > high ? high : in.correctionX;
        break;
    }
#ifdef SLY_BEHAVIOR_V2
    case Register:
        out.action = AddToMenu;
        if (out.action && supportsMotion(in)) out.action |= DefineMotion;
#ifdef GT_COCKPIT_POSE
        if (supportsParts(in)) out.action |= DefineParts;
#endif
#ifdef CANAL_COUPE_GARAGE
        if (out.action && supportsGarage(in)) out.action |= DefineGarage;
#endif
        break;
    case Placement:
        handling::reset();
        // Try in front first. Only the enabled alternatives may be tried.
        out.clearanceCm = 115.f;
#ifdef CANAL_COUPE_VEHICLE
        vehicle::placement(in, out, vehicle::Sites::All, out.clearanceCm);
#else
        out.action = Ahead | LeftSide | RightSide;
#endif
        break;
    case Interaction:
        // The game supplies the active driver's door mount and owns input focus.
        // Choose when to offer the menu, approach a parked car or let the driver exit.
        out.action = AllowMenu;
#ifdef CANAL_COUPE_VEHICLE
        // The menu is available on foot. Entry and exit are independent.
        if (!vehicle::interaction(in, out, {out.action == AllowMenu,
                handling::magnitude(in.velocityX) <= handling::boardingSpeed, true, 145.f, 155.f}))
            out.action = 0;
#else
        if (in.flags & Driving) out.action = AllowDoor;
        else if ((in.flags & Parked) && in.health > 0 && handling::magnitude(in.velocityX) <= handling::boardingSpeed &&
                 in.doorDistanceCm <= 145.f && in.doorHeightCm <= 155.f)
            out.action |= AllowDoor;
#endif
#ifdef SLY_VEHICLE_APPROACH
        // Reach in cm, walking speed fraction and maximum time to the handle.
        setApproach(in, out, 35.f, .48f, 2.5f);
#endif
        break;
    case WaterContact:
#ifdef CANAL_COUPE_VEHICLE
        // Use Water::Sink for a safe exit, or Water::KeepGoing to decline sinking.
        vehicle::water(in, out, vehicle::Water::SinkIfFatalAllowed, 1.6f, 130.f);
#else
        if ((in.flags & SinkEnabled) && in.depthCm >= in.thresholdCm) {
            out.action = (in.flags & Driving) && (in.flags & FatalEnabled) ? 2 : 1;
            out.sinkSeconds = 1.6f;
            out.sinkSpeedCm = 130.f;
        }
#endif
        break;
    // Patrolling guards are deflected by the host's pushOnly contact policy.
    // Never request a hit, even on older hosts or with edited damage factors.
    case GuardImpact:
        break;
#endif
    case Impact:
        if (in.health > 0 && in.impactKmh > in.thresholdKmh && in.damagePerKmh > 0) {
            const float amount = (in.impactKmh - in.thresholdKmh) * in.damagePerKmh;
            if (amount >= in.health) out.damage = in.health;
            else {
                // Round nonnegative values as lround, including half-integers.
                const int whole = static_cast<int>(amount);
                out.damage = whole + (amount - whole >= .5f);
            }
            if (out.damage > 0 && in.header.phase == Impact) out.recovery = .30f;
        }
        break;
    default: return;
    }
    sly_mod_submit_frame(&out, sizeof out);
}
