#pragma once

#ifdef __wasm32__
#include "sdk.h"
#endif

// Fixed-width records shared by the engine and wasm32. World units are cm, Z up.
// The host copies a reply only on SLY_OK. Object and class IDs describe the
// authored geometry and cannot be passed to any handle-based API.
namespace sly::spatial {
#ifdef __wasm32__
using Point = sly_vec3_t;
#else
struct Point { float x, y, z; };
#endif
enum Command : unsigned {
    Raycast = 101, Overlap = 102, Sweep = 103, GetDepth = 104, GetZone = 105, FindPath = 106
};
inline constexpr unsigned MaxContacts = 24, MaxWaypoints = 64;
inline constexpr float MaxCoordinate = 1000000.f, MaxDistance = 100000.f, MaxRadius = 1000.f;

struct Ray { Point origin, direction; float distance; };
struct Sphere { Point center; float radius; };
struct SweepRequest { Point from, to; float radius; };
struct ZoneRequest { unsigned long long world; Point position; unsigned reserved; };
struct PathRequest { Point start, goal; unsigned agent; };

// position is the traveling point or sphere center at first impact.
// An initial overlap has distance zero and may have no unique normal.
struct Hit { unsigned hit; float distance; Point position, normal; int oid, cid; };
struct Contact { Point position, normal; int oid, cid; };
struct Contacts { unsigned count, truncated; Contact items[MaxContacts]; };
struct Depth { unsigned submerged; float depth; };
struct Zone { unsigned found; int oid, cid; };
struct Path { unsigned count; Point points[MaxWaypoints]; };

static_assert(sizeof(Point) == 12 && sizeof(Ray) == 28 && sizeof(Sphere) == 16);
static_assert(sizeof(SweepRequest) == 28 && sizeof(ZoneRequest) == 24 && sizeof(PathRequest) == 28);
static_assert(sizeof(Hit) == 40 && sizeof(Contacts) == 776 && sizeof(Path) == 772);
static_assert(sizeof(Depth) == 8 && sizeof(Zone) == 12);

#ifdef __wasm32__
template<class Request, class Reply>
inline int query(Command code, const Request& request, Reply& out) {
    return sly_mod_command(code, &request, sizeof(request), &out, sizeof(out));
}
#endif
}

#ifdef __wasm32__
namespace sly::physics {
// physics.read. Solid collision geometry only. Direction need not be normalized.
using spatial::Hit;
using spatial::Contacts;
inline int raycast(sly_vec3_t origin, sly_vec3_t direction, float distance, Hit& out) {
    return spatial::query(spatial::Raycast, spatial::Ray{origin, direction, distance}, out);
}
// One contact per overlapping collision entry, in engine order.
inline int overlap(float radius, sly_vec3_t center, Contacts& out) {
    return spatial::query(spatial::Overlap, spatial::Sphere{center, radius}, out);
}
inline int sweep(float radius, sly_vec3_t from, sly_vec3_t to, Hit& out) {
    return spatial::query(spatial::Sweep, spatial::SweepRequest{from, to, radius}, out);
}
}
namespace sly::water {
// world.read. Vertical distance to the surface from a submerged point. Dry is zero.
using spatial::Depth;
inline int getDepth(sly_vec3_t position, Depth& out) {
    return spatial::query(spatial::GetDepth, position, out);
}
}
namespace sly::world {
// world.read. The first resident ZONE volume containing position.
using spatial::Zone;
inline int getZone(sly_handle_t world, sly_vec3_t position, Zone& out) {
    return spatial::query(spatial::GetZone, spatial::ZoneRequest{world, position, 0}, out);
}
}
namespace sly::navigation {
// navigation.read. A point agent on one resident navigation mesh.
// The engine projects endpoints onto the walkable surface. Zero points means
// no verified route. A path that exceeds the reply limit fails with SLY_E_LIMIT.
using spatial::Path;
inline constexpr unsigned PointAgent = 0;
inline int findPath(sly_vec3_t start, sly_vec3_t goal, unsigned agent, Path& out) {
    return spatial::query(spatial::FindPath, spatial::PathRequest{start, goal, agent}, out);
}
}
#endif
