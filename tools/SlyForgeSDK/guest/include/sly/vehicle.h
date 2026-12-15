#pragma once
#ifndef SLY_BEHAVIOR_V2
#include "behavior.h"
#endif

// Guest policy for behavior.2 vehicles. Include after your project behavior.h.
// Helpers return false on invalid requests without changing out. A valid veto
// (no parking sites, too far from the door, shallow water) returns true with
// the corresponding action disabled. Submit the result once per request.
namespace slyforge::behavior::vehicle {
// Road vehicles, behavior.2. These are additional values in existing frames.
// Control provides Driving, signed velocityX (cm/s) and the previous steering goal.
// Traction provides the signed velocity, maxSpeed and reverseSpeed (cm/s), the
// actual steering angle in steerGoal (radians), steerMax, and the gear request
// (Forward or Reverse). Driving with neither pedal means lift-off. Parked
// means controls disconnected, including a moving exit. Reduce correctionX
// gradually to coast. The host still applies the suspension and grip limits.
// Older hosts set neither Driving nor Parked on these two phases.
// Interaction also supplies the signed velocity, useful for a boarding limit.
namespace detail {
// This freestanding kit has no <limits>. Keep comparisons portable to
// native tools and wasm32 without compiler-specific math intrinsics.
inline constexpr float maxFloat = 0x1.fffffep127f;
}

// GuardImpact only. The runtime sets this bit on ordinary patrol guards.
// Older runtimes and scripted characters retain the proportional damage rule.
#define SLY_VEHICLE_GUARD_CONTACT 1
inline constexpr unsigned CanKnockOut = 1u << 7;

// Return true when this contact should exhaust the guard's current HP.
// minKmh can raise the limit in vehicles.json. Leave it at zero to use that
// limit. Returning false leaves the reply untouched for a custom fallback.
inline bool knockOutGuard(const VehicleFrame& in, VehicleResult& out, float minKmh = 0.f) {
    if (in.header.kind != Vehicle || in.header.phase != GuardImpact ||
        !(in.flags & CanKnockOut) || !(in.flags & Driving) || (in.flags & Parked) ||
        in.health <= 0 || !(in.damagePerKmh > 0 && in.damagePerKmh <= detail::maxFloat) ||
        !(minKmh >= 0 && in.thresholdKmh >= 0 && in.impactKmh > in.thresholdKmh &&
          in.impactKmh >= minKmh && in.impactKmh <= detail::maxFloat)) return false;
    out = {};
    out.header = in.header;
    out.damage = in.health;
    return true;
}

enum class Sites : unsigned {
    None = 0, Front = Ahead, Left = LeftSide, Right = RightSide,
    FrontLeft = Ahead | LeftSide, FrontRight = Ahead | RightSide,
    Sides = LeftSide | RightSide, All = Ahead | LeftSide | RightSide
};

// Placement selects allowed sites. The game checks the ground and tries
// enabled sites in order (front, left, right). Clearance is measured from
// the player to the nearest body edge along the corresponding axis.
inline bool placement(const VehicleFrame& in, VehicleResult& out, Sites sites, float clearanceCm) {
    if (in.header.kind != Vehicle || in.header.phase != Placement ||
        unsigned(sites) > unsigned(Sites::All) ||
        (sites != Sites::None && !(clearanceCm >= 75.f && clearanceCm <= 600.f))) return false;
    out = {};
    out.header = in.header;
    out.action = int(sites);
    if (sites != Sites::None) out.clearanceCm = clearanceCm;
    return true;
}

struct Access {
    bool menuOnFoot = true;
    bool enter = true;
    bool exit = true;
    float doorDistanceCm = 145.f;
    float doorHeightCm = 155.f;
};

// Interaction controls availability. Change the button or text in MenuLayout
// using <sly/menu.h> with ui.menu. World state and input focus stay with the game.
inline bool interaction(const VehicleFrame& in, VehicleResult& out, Access access = {}) {
    if (in.header.kind != Vehicle || in.header.phase != Interaction ||
        ((in.flags & Parked) && ((in.flags & Driving) ||
         !(in.doorDistanceCm >= 0.f && in.doorDistanceCm <= detail::maxFloat &&
           in.doorHeightCm >= 0.f && in.doorHeightCm <= detail::maxFloat))) ||
        !(access.doorDistanceCm >= 0.f && access.doorDistanceCm <= 300.f &&
          access.doorHeightCm >= 0.f && access.doorHeightCm <= 300.f)) return false;
    out = {};
    out.header = in.header;
    if (in.flags & Driving) {
        if (access.exit) out.action = AllowDoor;
    } else {
        if (access.menuOnFoot) out.action = AllowMenu;
        if (access.enter && (in.flags & Parked) && in.health > 0 &&
            in.doorDistanceCm >= 0.f && in.doorDistanceCm <= access.doorDistanceCm &&
            in.doorHeightCm >= 0.f && in.doorHeightCm <= access.doorHeightCm)
            out.action |= AllowDoor;
    }
    return true;
}

struct Approach {
    float reachCm;
    float walkFraction;
    float timeoutSeconds;
};

// Call after interaction. An unsupported runtime keeps its original walk to
// the handle. Unsupported or out-of-range tuning leaves the door usable.
inline bool approach(const VehicleFrame& in, VehicleResult& out, Approach settings) {
#ifdef SLY_VEHICLE_APPROACH
    if (in.header.kind != Vehicle || out.header.kind != Vehicle || out.header.phase != Interaction ||
        !(in.doorDistanceCm >= 0.f && in.doorDistanceCm <= 300.f &&
          in.doorHeightCm >= 0.f && in.doorHeightCm <= 300.f)) return false;
    return setApproach(in, out, settings.reachCm, settings.walkFraction, settings.timeoutSeconds);
#else
    (void)in; (void)out; (void)settings;
    return false;
#endif
}

enum class Water { KeepGoing, Sink, SinkIfFatalAllowed };

// WaterContact is sent for enabled water checks. KeepGoing declines sinking,
// without adding buoyancy or changing driving physics. Both sink modes need
// SinkEnabled and sufficient depth. SinkIfFatalAllowed requests driver death
// only while Driving with FatalEnabled, otherwise it performs a normal sink.
inline bool water(const VehicleFrame& in, VehicleResult& out, Water mode,
                  float seconds = 1.6f, float speedCmPerSecond = 130.f) {
    if (in.header.kind != Vehicle || in.header.phase != WaterContact ||
        (mode != Water::KeepGoing && mode != Water::Sink && mode != Water::SinkIfFatalAllowed) ||
        (mode != Water::KeepGoing &&
         !(seconds >= .1f && seconds <= 5.f && speedCmPerSecond >= 1.f && speedCmPerSecond <= 500.f)) ||
        (mode != Water::KeepGoing && (in.flags & SinkEnabled) &&
         !(in.depthCm >= -detail::maxFloat && in.depthCm <= detail::maxFloat &&
           in.thresholdCm >= 0.f && in.thresholdCm <= detail::maxFloat)))
        return false;
    out = {};
    out.header = in.header;
    if (mode == Water::KeepGoing || !(in.flags & SinkEnabled) || in.depthCm < in.thresholdCm) return true;
    out.action = mode == Water::SinkIfFatalAllowed && (in.flags & Driving) && (in.flags & FatalEnabled) ? 2 : 1;
    out.sinkSeconds = seconds;
    out.sinkSpeedCm = speedCmPerSecond;
    return true;
}
} // namespace slyforge::behavior::vehicle
