#pragma once
#ifdef __wasm32__
#include <sly/commands.h>
#endif

// Local scenery references, not paths. All distances are integer metres,
// Z is up. xyz translates the source origin. The streaming centre and
// player are in the active world's coordinate system.
namespace sly::atlas {
inline constexpr unsigned Capacity = 8;
enum Command : unsigned { Mount = 328, Unmount = 329, Inspect = 336 };
// Optional SLY_EVENT for a single approved sea project with a loading movie.
// The host asks for up to 64 setup steps before the first rendered frame.
// Queue one asset load, atlas mount, helm setup or initial grip per step.
// Stop by submitting nothing. Normal updates must also support a cold start.
inline constexpr unsigned Preload = 0x10000u;
using Handle = unsigned long long;
// Version 3. Submit one harbour per slot after Mount. A slot stays
// unloaded until its design has been checked and copied by the host.
enum PieceKind : unsigned short { Rock, Bank, Quay, Wall, Pile, Mooring, Crate, Beam, Roof, Beacon };
// Optional v4 package art. Resolve and load each GLB with sly::assets before
// binding, after the map mount succeeds and before the first harbour.
// Each slot takes an opaque static model. Zero keeps the default for that slot.
// Unit coordinates are X along, Y up (0..1), Z toward shore (-.5..+.5).
// The gangway's top is Y=1, with +Z toward the quay. Metre-sized parts are
// fitted to the harbour dimensions without changing the walking surfaces.
struct HarbourModels {
    Handle owner;
    Handle piece[Beacon+1];
    Handle gangway;
};
static_assert(sizeof(HarbourModels)==96);
// Optional v4 surface settings. Repeating the entire ramp module preserves
// the artist's UVs, even for an atlas with clamped edges. A zero length
// keeps a single fitted mesh on each span. Other lengths are 100..2000 cm.
// The wet band fades over 0..500 cm above sea level. Tints are 0xRRGGBB
// in region order. Zero leaves a region's original colours unchanged.
struct HarbourSurfaces {
    HarbourModels models;
    unsigned rampSectionCm, wetBandCm;
    unsigned tint[Capacity];
};
static_assert(sizeof(HarbourSurfaces)==136);
struct Piece {
    short x,y,base; // centimetres, +X along the ship, +Y towards the sea
    unsigned short width,depth,height;
    short degrees;
    PieceKind kind;
    unsigned material; // local repeating shader ID, or zero for automatic
};
struct Harbour {
    Handle owner;
    unsigned slot, count;
    Piece pieces[40];
    unsigned windows, paving, groundFloor; // optional local material references
    // Optional approach in cm. Set offshoreX/Y (shore to ship) and groundZ
    // (40..1200 above the ship origin). Leave halfWidth zero to keep all
    // terrain intact. An opening requires explicit background materials.
    short offshoreX, offshoreY, groundZ, start;
    unsigned short halfWidth, length;
    unsigned landscape[16];
    // Optional rectangle in local cm, for submerged collision proxies
    // left in a new lock opening. Does not change the original level.
    short proxyMinX, proxyMinY, proxyMaxX, proxyMaxY;
    // Rotate the streamed island about its local origin before translation.
    // Positive degrees turn east toward north. The source level stays local.
    int yawDegrees;
    // Both zero preserve the original approach. Landing turn is relative
    // to the inland direction (-180..180). Dock radius is in centimetres
    // (1000..15500) and enables reduced speed on the inbound fairway.
    short landingTurnDegrees;
    unsigned short dockRadiusCm;
};
static_assert(sizeof(Piece)==20 && sizeof(Harbour)==920);
// Optional second berth inside a connected mission level, in local cm.
// Forward follows the tunnel axis. Right is (axisY, -axisX). The opening
// only touches the two listed static terrain materials within its bounds.
struct Passage {
    char level[16];
    int mouthX, mouthY, quayZ, waterZ;
    short axisX, axisY;
    short cutStart, cutEnd, halfWidth, height;
    short quayDistance, shipDistance, shipRight;
    short floorRise; // height at the mouth above the quay
    unsigned seal, cliff, stone;
    // Optional return path up from the playable ground to the tunnel apron.
    // Forward/right are relative to the mouth. Z values are absolute.
    short pathStart, pathRight, pathZ, pathEnd, endRight, endZ;
    unsigned short pathHalfWidth, apron;
};
struct LinkedHarbour { Harbour harbour; Passage passage; };
static_assert(sizeof(Passage)==80 && sizeof(LinkedHarbour)==1000);
struct Region {
    char source[16];
    int x, y, z, centerX, centerY, radius;
};
struct Map {
    unsigned version, count;
    char base[16];
    Region regions[Capacity];
};
// An explicit request for the base world's ambient ship spawner. Only on
// a v4 voyage with ai.write. The regular mount keeps traffic disabled.
struct PatrolMap {
    Map map;
    unsigned patrols;
};
// Closed loops in world metres. Do not duplicate the first point at the
// end. Register the announced number of loops after mounting the map.
inline constexpr unsigned MaxPatrols=16, MaxWaypoints=32;
struct Patrol {
    Handle owner;
    unsigned slot, count;
    struct Point { int x,y; } points[MaxWaypoints];
};
static_assert(sizeof(Patrol)==272);
static_assert(sizeof(PatrolMap)==348);
// Local asset numbers can differ across editions, independently of language.
enum class Edition : unsigned { Unknown, Europe, Usa };
static_assert(sizeof(Edition)==4);
// Bit i corresponds to regions[i]. Each region's static geometry and
// collision enter and leave together. Actors and missions stay local.
struct State {
    unsigned loading, ready, failed;
    unsigned meshes[Capacity], colliders[Capacity];
};
static_assert(sizeof(Region) == 40 && sizeof(Map) == 344 && sizeof(State) == 76);
#ifdef __wasm32__
// Needs world.read, player.read, entity.read, level.write, physics.write.
// One active map per current world. Poll getResult before using its handle.
inline int mount(const Map& data, command::Ticket& ticket) {
    return command::request(Mount, &data, sizeof data, ticket);
}
inline int mountWithPatrols(const Map& data, unsigned loops, command::Ticket& ticket) {
    const PatrolMap request{data,loops};
    return command::request(Mount, &request, sizeof request, ticket);
}
inline int mount(const Patrol& route, command::Ticket& ticket) {
    return command::request(Mount, &route, sizeof route, ticket);
}
inline int mount(const HarbourModels& models, command::Ticket& ticket) {
    return command::request(Mount, &models, sizeof models, ticket);
}
inline int mount(const HarbourSurfaces& surfaces, command::Ticket& ticket) {
    return command::request(Mount, &surfaces, sizeof surfaces, ticket);
}
inline int mount(const LinkedHarbour& port, command::Ticket& ticket) {
    return command::request(Mount, &port, sizeof port, ticket);
}
inline int mount(const Harbour& port, command::Ticket& ticket) {
    return command::request(Mount, &port, sizeof port, ticket);
}
inline int inspect(Handle map, State& out) {
    return sly_mod_command(Inspect, &map, sizeof map, &out, sizeof out);
}
// Query on a mounted map before submitting harbour material references.
// Older hosts reject this output size. Keep your original table in that case.
inline int edition(Handle map, Edition& out) {
    return sly_mod_command(Inspect, &map, sizeof map, &out, sizeof out);
}
inline int unmount(Handle map, command::Ticket& ticket) {
    return command::request(Unmount, &map, sizeof map, ticket);
}
#endif
}
