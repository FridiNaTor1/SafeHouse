#pragma once
// An entity's <ColPart> bodies (the Sanzaru engine's rule, shared by Bentley's Hackpack and Sly 4).
//
// The Hackpack's FUN_000a0f70 (Sly 4: the same set-up; its ColPart parser FUN_000c85a8) clones one body for every
// <ColPart> of an entity's definition (the colObjName's COL_ body, renamed after the entity), places it at the entity or
// at its PartName's node (FUN_000a0bb8), and adds them all with the entity's own system group: filter info = group << 16
// | layer. IsKeyframed parts (record +0x7c bit 31) are keyframed and follow their node every frame (layer 3), parts with
// Mass are dynamic (layer 26, Sly 4's poles), the others fixed (layer 2). RPCS3: the Hackpack's System Cracker
// (hp-audit2 scC_bodies / scT_bodies), Sly 4's Paris (re/layers_paris.txt).
//
// Header-only: the hosts link the physics library themselves (systemcracker.cpp with BENTLEY_PHYSICS, Sly 4's player).
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "agl/agl_internal.h"
#include "bphys.h"
#include "world/world.h"

namespace world {

// one <ColPart> body of an entity (the Hackpack's FUN_000a0f70 record, entity +0x184: 0x30 bytes, the body at +0x1c)
struct ColPartBody {
    bphys::BodyId body = bphys::kNoBody;
    uint32_t partName = 0;            // its PartName (a skeleton bone or a prefab node): the frame it follows
    bphys::Transform local;           // the COL_ body's own place in that frame
    bool keyframed = false;           // IsKeyframed: moved with its node every frame
};

// the collision layers a ColPart's body takes (the templates FUN_000a0f70 clones carry them; the COL_ file's own body is
// layer 1): keyframed 3, with Mass 26 (Sly 4's antennas' / spires' poles: RPCS3 layers_paris), else 2
inline constexpr int kColPartFixedLayer = 2, kColPartKeyframedLayer = 3, kColPartMassLayer = 26;

// a rigid transform's rotation (the instance's basis, normalised: the pieces are placed unscaled)
inline bphys::Quat RigidQuat(const Mat4& m) {
    float c[3][3];
    for (int col = 0; col < 3; ++col) {
        const float x = m.at(0, col), y = m.at(1, col), z = m.at(2, col);
        const float l = std::sqrt(x * x + y * y + z * z);
        const float k = l > 1e-6f ? 1.0f / l : 0.0f;
        c[col][0] = l > 1e-6f ? x * k : 0.0f, c[col][1] = l > 1e-6f ? y * k : 0.0f, c[col][2] = l > 1e-6f ? z * k : 0.0f;
    }
    const float* x = c[0];
    const float* y = c[1];
    const float* z = c[2];
    const float tr = x[0] + y[1] + z[2];
    bphys::Quat q;
    if (tr > 0) {
        const float s = std::sqrt(tr + 1.0f) * 2;
        q.w = 0.25f * s, q.x = (y[2] - z[1]) / s, q.y = (z[0] - x[2]) / s, q.z = (x[1] - y[0]) / s;
    } else if (x[0] > y[1] && x[0] > z[2]) {
        const float s = std::sqrt(1.0f + x[0] - y[1] - z[2]) * 2;
        q.w = (y[2] - z[1]) / s, q.x = 0.25f * s, q.y = (y[0] + x[1]) / s, q.z = (z[0] + x[2]) / s;
    } else if (y[1] > z[2]) {
        const float s = std::sqrt(1.0f + y[1] - x[0] - z[2]) * 2;
        q.w = (z[0] - x[2]) / s, q.x = (y[0] + x[1]) / s, q.y = 0.25f * s, q.z = (z[1] + y[2]) / s;
    } else {
        const float s = std::sqrt(1.0f + z[2] - x[0] - y[1]) * 2;
        q.w = (x[1] - y[0]) / s, q.x = (z[0] + x[2]) / s, q.y = (z[1] + y[2]) / s, q.z = 0.25f * s;
    }
    return q;
}

// a COL_ body placed in a frame: the frame x the body's own pose in its file
inline bphys::Transform ColliderPose(const bphys::BodyCinfo& collider, const Mat4& frame) {
    return bphys::Transform{RigidQuat(frame), {frame.at(0, 3), frame.at(1, 3), frame.at(2, 3)}} *
           bphys::Transform{collider.rotation, collider.position};
}

// the frame a ColPart's body is placed in (FUN_000a0bb8): the entity, or the node its PartName names -- a skeleton
// bone (SCSwitchA's COL_SCSwitchAScreen, Sly 4's PARsecurityGate doors) or a prefab node (SCSwitchB's
// STATIC_SCSwitchBScreen, the propellers' spinners) -- moved as that node is now (the node's world x its rest place
// inverted)
inline Mat4 ColPartFrame(const Entity& e, uint32_t partName, const agl::Level* render) {
    if (!partName) return e.world;
    if (e.skeleton) {
        const size_t bones = std::min({e.skeleton->bones.size(), e.model.size(), e.invBind.size()});
        for (size_t bone = 0; bone < bones; ++bone)
            if (ape::HashName(e.skeleton->bones[bone]) == partName) return e.world * e.model[bone] * e.invBind[bone];
        // (an unqualified node name: Sly 4's c:m:STATIC_PARsecurityGateDoorL for PartName STATIC_PARsecurityGateDoorL)
        for (size_t bone = 0; bone < bones; ++bone)
            if (ape::HashName(UnqualifiedBoneName(e.skeleton->bones[bone])) == partName) return e.world * e.model[bone] * e.invBind[bone];
    }
    if (render)
        for (const Part& part : e.parts) {
            if (part.instance < 0 || size_t(part.instance) >= render->instances.size()) continue;
            const int index = part.templ >= 0 ? part.templ : part.instance;
            if (size_t(index) >= render->instances.size() || render->instances[size_t(index)].nameHash != partName) continue;
            return render->instances[size_t(part.instance)].world * part.local.inverseAffine();
        }
    return e.world;
}

// the frame FUN_000a0bb8 gives a ColPart's body: the entity (+0x50), or its PartName's node as it is now -- for
// a skeleton bone the bone's own frame, entity x the pose entry's model matrix (not the skinning delta, which drops the
// bone's rest turn). Sly 4's PARsecurityGate (RPCS3 heap dump ref/gate): both doors share COL_PARsecurityGateDoor
// (its box at local x -4.78..0); with the gate open the left door's body is at its bone (115.41 0.40 80.23) unturned,
// the right one at (124.61 0.40 80.24) turned 180 degrees about Y, the opening between them free. (Used by Sly 4; the
// Hackpack's System Cracker keeps ColPartFrame, verified against its own RPCS3 runs.)
inline Mat4 ColPartNodeFrame(const Entity& e, uint32_t partName, const agl::Level* render) {
    if (partName && e.skeleton) {
        const size_t bones = std::min(e.skeleton->bones.size(), e.model.size());
        for (size_t bone = 0; bone < bones; ++bone)
            if (ape::HashName(e.skeleton->bones[bone]) == partName) return e.world * e.model[bone];
        for (size_t bone = 0; bone < bones; ++bone)
            if (ape::HashName(UnqualifiedBoneName(e.skeleton->bones[bone])) == partName) return e.world * e.model[bone];
    }
    return ColPartFrame(e, partName, render);
}

// a keyframed ColPart's body driven to its node's frame for the next step (left alone while the node is at rest)
inline void ColPartFollow(bphys::World& phys, const ColPartBody& part, const Mat4& frame, float dt) {
    const bphys::Body* body = phys.body(part.body);
    if (!body || dt <= 0) return;
    const bphys::Transform pose = bphys::Transform{RigidQuat(frame), {frame.at(0, 3), frame.at(1, 3), frame.at(2, 3)}} * part.local;
    const bphys::Vec3 dp = pose.t - body->xf.t;
    const float turn = pose.r.x * body->xf.r.x + pose.r.y * body->xf.r.y + pose.r.z * body->xf.r.z + pose.r.w * body->xf.r.w;
    if (bphys::dot(dp, dp) < 1e-10f && std::fabs(turn) > 1 - 1e-7f) return;
    phys.applyHardKeyFrame(part.body, pose.t, pose.r, 1.0f / dt);
}

}  // namespace world
