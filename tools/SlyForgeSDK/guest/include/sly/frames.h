#pragma once

// C++ behavior.1 and behavior.2 helpers for wasm32. In a project with its
// own behavior.2 header, include that header before this one.
#include "sdk.h"
#include "panel.h"
#include "motion.h"
#include "garage.h"
#include "pose.h"
#include "object.h"

namespace slyforge::behavior {
// One successful read per behavior update. A size mismatch does not
// consume the request. In object tests try ObjectFrame first, then
// VehicleFrame for registration and model callbacks.
inline int readFrame(AbilityFrame& in) { return sly_mod_read_frame(&in, sizeof in); }
inline int readFrame(VehicleFrame& in) { return sly_mod_read_frame(&in, sizeof in); }
inline int readFrame(ObjectFrame& in) { return sly_mod_read_frame(&in, sizeof in); }

// Start the reply with the received header. Reject a mismatched reply type
// locally so the caller can still send the right one in this update.
// The host checks the original header, permissions and all value limits.
inline int submitFrame(const AbilityResult& out) {
    const auto phase = out.header.phase;
    if (out.header.kind != Ability || !(phase == Register || phase == Reservoir || phase == Thrust
        || phase == Eligibility || phase == Activate || phase == Deactivate || phase == Propulsion))
        return SLY_E_INVALID_ARGUMENT;
    return sly_mod_submit_frame(&out, sizeof out);
}
inline int submitFrame(const VehicleResult& out) {
    const auto phase = out.header.phase;
    if (out.header.kind != Vehicle || !(phase == Register || phase == Control || phase == Traction
        || phase == Impact || phase == GuardImpact || phase == WaterContact
        || phase == Interaction || phase == Placement)) return SLY_E_INVALID_ARGUMENT;
    return sly_mod_submit_frame(&out, sizeof out);
}
// ObjectControl uses the vehicle role. Only negotiated walkable water
// objects can return the longer deck reply. The host checks that contract.
inline int submitFrame(const ObjectResult& out) {
    if (out.header.kind != Vehicle || out.header.phase != ObjectControl) return SLY_E_INVALID_ARGUMENT;
    return sly_mod_submit_frame(&out, sizeof out);
}
inline int submitFrame(const DeckResult& out) {
    const auto& header = out.motion.header;
    if (header.kind != Vehicle || header.phase != ObjectControl) return SLY_E_INVALID_ARGUMENT;
    return sly_mod_submit_frame(&out, sizeof out);
}
inline int submitFrame(const PanelResult& out) {
    if (out.header.phase != Presentation || (out.header.kind != Ability && out.header.kind != Vehicle))
        return SLY_E_INVALID_ARGUMENT;
    return sly_mod_submit_frame(&out, sizeof out);
}
inline int submitFrame(const MotionResult& out) {
    if (out.header.phase != MotionProfile || (out.header.kind != Ability && out.header.kind != Vehicle))
        return SLY_E_INVALID_ARGUMENT;
    return sly_mod_submit_frame(&out, sizeof out);
}
inline int submitFrame(const StyleResult& out) {
    if (out.header.kind != Ability || out.header.phase != Appearance) return SLY_E_INVALID_ARGUMENT;
    return sly_mod_submit_frame(&out, sizeof out);
}
inline int submitFrame(const MenuResult& out) {
    if (out.header.kind != Vehicle || out.header.phase != MenuLayout) return SLY_E_INVALID_ARGUMENT;
    return sly_mod_submit_frame(&out, sizeof out);
}
inline int submitFrame(const GarageResult& out) {
    if (out.header.kind != Vehicle || out.header.phase != GarageProfile) return SLY_E_INVALID_ARGUMENT;
    return sly_mod_submit_frame(&out, sizeof out);
}
inline int submitFrame(const PartLayout& out) {
    if (out.header.phase != ModelLayout || (out.header.kind != Ability && out.header.kind != Vehicle))
        return SLY_E_INVALID_ARGUMENT;
    return sly_mod_submit_frame(&out, sizeof out);
}
inline int submitFrame(const PoseResult& out) {
    if (out.header.phase != ModelPose || (out.header.kind != Ability && out.header.kind != Vehicle))
        return SLY_E_INVALID_ARGUMENT;
    return sly_mod_submit_frame(&out, sizeof out);
}
} // namespace slyforge::behavior
