#pragma once
#include "../mod_test_world.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/spatial.h"
#include <cmath>

namespace slyforge::commands::gameplayApi::testFloor {
using sly::spatial::Path;
using sly::spatial::Point;

inline bool inside(Point p) {
    return std::abs(p.x) <= sly3::kModTestFloorHalfSize && std::abs(p.y) <= sly3::kModTestFloorHalfSize;
}

// Only the isolated land floor is a convex square. A segment stays on it
// iff both endpoints do. Recheck after any external change to the pose.
inline bool segment(Point a, Point b) {
    return inside(a) && inside(b) && std::abs(a.z) <= 1.f && std::abs(b.z) <= 1.f;
}

inline bool prepare(Point from, Path& path, const Point* goal) {
    if (!inside(from) || !(from.z >= 0.f && from.z <= 300.f)) return false;
    if (goal) path = {2, {{from.x, from.y, goal->z}, *goal}};
    if (path.count < 2 || path.count > sly::spatial::MaxWaypoints) return false;

    const auto start = path.points[0];
    const float dx = start.x - from.x, dy = start.y - from.y;
    if (!(dx * dx + dy * dy <= 1.f)) return false;
    // A guest may specify the ground plane or the actor origin. Accept only
    // one plane for the entire route. Preserve the actor's original lift.
    bool ground = true, actorHeight = true;
    for (unsigned i = 0; i < path.count; ++i) {
        const auto p = path.points[i];
        ground = ground && std::abs(p.z) <= 1.f;
        actorHeight = actorHeight && std::abs(p.z - from.z) <= 1.f;
        if (!inside(p) || (!ground && !actorHeight)) return false;
    }
    for (unsigned i = 0; i < path.count; ++i) path.points[i].z = 0.f;
    return true;
}
} // namespace slyforge::commands::gameplayApi::testFloor
