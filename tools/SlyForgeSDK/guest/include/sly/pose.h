#pragma once
#ifndef SLY_BEHAVIOR_V2
#include "behavior.h"
#endif

// Optional behavior.2 extension for the owner's rigid GLB. The runtime
// never calls a mod from the render thread. Old hosts skip both requests.
namespace slyforge::behavior {
inline constexpr unsigned SupportsParts = 2048, DefineParts = 2048;
inline constexpr unsigned MaxPosedParts = 32;
inline constexpr auto ModelLayout = static_cast<Phase>(21);
inline constexpr auto ModelPose = static_cast<Phase>(22);

inline bool supportsParts(const AbilityFrame& in) {
    return in.header.phase == Register && in.header.kind == Ability && (in.context & SupportsParts);
}
inline bool supportsParts(const VehicleFrame& in) {
    return in.header.phase == Register && in.header.kind == Vehicle && (in.health & SupportsParts);
}

// Register with DefineParts, then answer ModelLayout once with unique
// zero-based glTF node indices. Every node must own a drawable mesh.
// Changing the set during hot reload requires a new world.
struct PartLayout {
    Header header;
    unsigned count;
    unsigned nodes[MaxPosedParts];

    constexpr bool add(unsigned node) {
        if (count >= MaxPosedParts || node > 0x7fffffffu) return false;
        for (unsigned i = 0; i < count; ++i) if (nodes[i] == node) return false;
        nodes[count++] = node;
        return true;
    }
};

// Model space, metres, +Y up, +Z forward. Positive angles follow the
// right-hand rule about the given axis. Apply the offset after rotating.
struct PoseVector { float x, y, z; };
struct PartTransform {
    unsigned node;
    PoseVector pivot, axis;
    float degrees;
    PoseVector offset;
};

// Answer ModelPose once per simulation tick. Start from the regular model
// pose every time. Omit a node to reset its visual delta. Collision, physics
// and skin weights are unaffected. Multiple nodes can share a hinge.
struct PoseResult {
    Header header;
    unsigned count;
    PartTransform parts[MaxPosedParts];

    constexpr bool add(unsigned node, PoseVector pivot, PoseVector axis, float degrees, PoseVector offset = {}) {
        if (count >= MaxPosedParts || node > 0x7fffffffu) return false;
        for (unsigned i = 0; i < count; ++i) if (parts[i].node == node) return false;
        parts[count++] = {node, pivot, axis, degrees, offset};
        return true;
    }
    template<class Node, class Point>
    constexpr bool hinge(const Node& mesh, const Point& pivot, PoseVector axis, float degrees, PoseVector offset = {}) {
        return add(mesh.index, {pivot.x, pivot.y, pivot.z}, axis, degrees, offset);
    }
    constexpr bool move(unsigned node, PoseVector offset) {
        return add(node, {}, {}, 0.f, offset);
    }
};
static_assert(sizeof(PartTransform) == 44 && sizeof(PartLayout) == 140 && sizeof(PoseResult) == 1420);
}
