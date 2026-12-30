#pragma once

// Visual feedback belongs to this car only. The host still owns suspension,
// wheel transforms, doors, seat contacts, collision and the driver's controls.
#include "behavior.h"
#if __has_include(<sly/pose.h>)
#include <sly/pose.h>
// In Studio, generate the header named "body" again after editing the GLB.
// The small export below supplies the same six bindings in the starter kit.
#if __has_include("model_body.hpp")
#include "model_body.hpp"
#else
#include "gt_nodes.h"
#endif
#define GT_COCKPIT_POSE 1
#endif

namespace gt {
using namespace slyforge::behavior;

constexpr unsigned paint = 0x136bb5ff;
constexpr unsigned gold = 0xf3ac47ff;
constexpr float openSeconds = .72f, closeSeconds = .58f;
constexpr float rollTolerance = 5.f; // cm/s
constexpr float magnitude(float v) { return v < 0.f ? -v : v; }
constexpr float clamp(float v, float low, float high) { return v < low ? low : v > high ? high : v; }

// Control provides the driver's intention. Traction supplies the actual
// road-wheel angle and signed longitudinal speed in cm/s. Neither advances
// animation time since the host can evaluate traction several times per tick.
struct Instruments {
    float velocity, roadTurn, forwardLimit, reverseLimit;
    int direction; // D = +1, R = -1, N = 0
    bool connected, gas, brake;

    void sample(const VehicleFrame& in, bool holdBrake) {
        if (!(in.flags & (Driving | Parked))) return;
        connected = (in.flags & Driving) && !(in.flags & Parked);
        velocity = in.velocityX;
        if (in.maxSpeed > 0.f) forwardLimit = in.maxSpeed;
        if (in.reverseSpeed > 0.f) reverseLimit = in.reverseSpeed;
        if (in.header.phase == Traction && in.steerMax > 0.f)
            roadTurn = clamp(in.steerGoal / in.steerMax, -1.f, 1.f);
        if (!connected) {
            direction = 0;
            gas = brake = false;
            return;
        }
        const int request = in.flags & Forward ? 1 : in.flags & Reverse ? -1 : 0;
        // Keep the current gear during lift-off and the braking half of a
        // reversal. Ignore the same small contact residual as the drivetrain.
        brake = holdBrake || request * velocity < -rollTolerance;
        gas = request && !brake;
        if (gas) direction = request;
    }

    const char* gear() const { return direction > 0 ? "D" : direction < 0 ? "R" : "N"; }

#ifdef GT_COCKPIT_POSE
    float wheel, speed, revs, accelerator, serviceBrake, selector;

    // Approximate exponential decay without libc. Unlike an unbounded
    // Euler step this stays between the old and new angle after a long tick.
    static float follow(float value, float target, float dt, float seconds) {
        const float u = clamp(dt / seconds, 0.f, 10.f);
        const float divisor = 1.f + u * (1.f + u * (.5f + u * (1.f / 6.f + u / 24.f)));
        const float remaining = (value - target) / divisor;
        return magnitude(remaining) < .00005f ? target : target + remaining;
    }

    static float stroke(float value, float target, float step) {
        return clamp(target, value - step, value + step);
    }

    static float ease(float v) { return v * v * (3.f - 2.f * v); }

    void advance(const VehicleFrame& in, float dt) {
        // During an exit the panel can still belong to the driver while
        // Traction already reports Parked. Never reconnect on panel data.
        const bool driving = connected && (in.flags & Driving);
        const float kmh = (in.flags & Driving) && in.maxHealth > 0
            ? in.speedKmh : magnitude(velocity) * .036f;
        const float ratio = forwardLimit > 0.f
            ? clamp(kmh / (.036f * forwardLimit), 0.f, 1.f) : 0.f;
        const float gearLimit = direction < 0 ? reverseLimit : forwardLimit;
        const float load = gearLimit > 0.f
            ? clamp(magnitude(velocity) / gearLimit, 0.f, 1.f) : 0.f;
        // The host exposes no engine rpm. Estimate dial travel from road
        // speed in the selected gear, plus idle and a short throttle lift.
        const float engine = driving ? .115f + .66f * load + (gas ? .19f : 0.f) : 0.f;
        speed = follow(speed, ratio, dt, .085f);
        revs = follow(revs, engine, dt, engine > revs ? .075f : .155f);
        // A right turn has negative native yaw. Seen looking towards +Z,
        // a positive angle around the steering shaft is clockwise.
        wheel = follow(wheel, driving ? -roadTurn : 0.f, dt, .035f);
        accelerator = stroke(accelerator, driving && gas ? 1.f : 0.f, dt / .13f);
        serviceBrake = stroke(serviceBrake, driving && brake ? 1.f : 0.f, dt / .10f);
        selector = stroke(selector, driving ? float(direction) : 0.f, dt / .145f);
    }
#endif
};
inline Instruments gauges{};

#ifdef GT_COCKPIT_POSE
// Axes in GLB model space. The wheel's circular rim stays under the fixed
// palm mounts. Only its spokes and trim visibly rotate under the hands.
constexpr PoseVector shaft{0.f, -.28f, .96f};
constexpr PoseVector pedal{-1.f, 0.f, 0.f};
constexpr PoseVector lever{1.f, 0.f, 0.f};
using namespace model_body;

constexpr PartLayout layout() {
    PartLayout result{};
    result.header = {Vehicle, ModelLayout};
    result.add(node_gt_steering.index);
    result.add(node_gt_speed_needle.index);
    result.add(node_gt_rpm_needle.index);
    result.add(node_gt_accelerator.index);
    result.add(node_gt_brake.index);
    result.add(node_gt_selector.index);
    return result;
}
static_assert(layout().count == 6, "Six distinct drawable GT nodes required");

inline void pose(const VehicleFrame& in, float dt) {
    gauges.advance(in, dt);
    PoseResult result{};
    result.header = in.header;
    // All six angles are absolute deltas from the authored rest pose.
    result.hinge(node_gt_steering, node_gt_steering.model_pivot, shaft, 34.f * gauges.wheel);
    result.hinge(node_gt_speed_needle, node_gt_speed_needle.model_pivot, shaft, 240.f * gauges.speed);
    result.hinge(node_gt_rpm_needle, node_gt_rpm_needle.model_pivot, shaft, 240.f * gauges.revs);
    result.hinge(node_gt_accelerator, node_gt_accelerator.model_pivot, pedal, 12.f * Instruments::ease(gauges.accelerator));
    result.hinge(node_gt_brake, node_gt_brake.model_pivot, pedal, 8.f * Instruments::ease(gauges.serviceBrake));
    const float gear = Instruments::ease(magnitude(gauges.selector));
    result.hinge(node_gt_selector, node_gt_selector.model_pivot, lever, (gauges.selector < 0.f ? 8.f : -10.f) * gear);
    sly_mod_submit_frame(&result, sizeof result);
}
#endif
}
