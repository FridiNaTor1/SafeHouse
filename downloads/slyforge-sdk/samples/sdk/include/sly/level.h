#pragma once
#ifdef __wasm32__
#include "commands.h"
#endif

namespace sly::level {
using Handle = unsigned long long;
inline constexpr unsigned MaxZones = 4, MaxSpawns = 8, MaxPortals = 8;
inline constexpr unsigned Side = 6, Cells = Side * Side;
enum Command : unsigned {
    Register = 320, Enter, LoadZone, UnloadZone, UsePortal, SetCheckpoint,
    Exit, ApplyPatch, Inspect = 335
};
// Coordinates are world centimeters, Z up. Zone origin is its lower left
// corner. Spawn and portal references use zero-based descriptor indices.
struct Zone { float x, y, z, cellSize; unsigned rgb; };
struct Spawn { unsigned zone; float x, y, yaw; };
struct Portal { unsigned from, to; float radius; };
struct Descriptor {
    unsigned version, id, zones, spawns, portals;
    Zone zone[MaxZones];
    Spawn spawn[MaxSpawns];
    Portal portal[MaxPortals];
};
struct Request { Handle level; unsigned index, value; };
struct State {
    unsigned loadedMask, inside, spawn, checkpoint, savedValue;
    unsigned revision[MaxZones];
};
inline constexpr unsigned NoSpawn = ~0u;
static_assert(sizeof(Descriptor)==324 && sizeof(Request)==16 && sizeof(State)==36);

#ifdef __wasm32__
inline int registerLevel(const Descriptor& map, command::Ticket& ticket) {
    return command::request(Register, &map, sizeof map, ticket);
}
inline int inspect(Handle level, State& out) {
    return sly_mod_command(Inspect, &level, sizeof level, &out, sizeof out);
}
inline int request(unsigned op, Handle level, unsigned index, unsigned value, command::Ticket& ticket) {
    Request req{level,index,value};
    return command::request(op, &req, sizeof req, ticket);
}
inline int enter(Handle level, unsigned spawn, command::Ticket& ticket) {
    return request(Enter, level, spawn, 0, ticket);
}
inline int loadZone(Handle level, unsigned zone, command::Ticket& ticket) {
    return request(LoadZone, level, zone, 0, ticket);
}
inline int unloadZone(Handle level, unsigned zone, command::Ticket& ticket) {
    return request(UnloadZone, level, zone, 0, ticket);
}
inline int usePortal(Handle level, unsigned portal, command::Ticket& ticket) {
    return request(UsePortal, level, portal, 0, ticket);
}
inline int setCheckpoint(Handle level, unsigned spawn, unsigned value, command::Ticket& ticket) {
    return request(SetCheckpoint, level, spawn, value, ticket);
}
inline int exit(Handle level, command::Ticket& ticket) {
    return request(Exit, level, 0, 0, ticket);
}
#endif
}
namespace sly::terrain {
// Each cell is a solid column. Offsets in centimeters relative to zone Z.
// An RGB value of zero inherits the zone color. X changes fastest.
struct Patch {
    level::Handle level;
    unsigned zone, revision;
    int heights[level::Cells];
    unsigned rgb[level::Cells];
};
static_assert(sizeof(Patch)==304);
#ifdef __wasm32__
inline int applyPatch(const Patch& patch, command::Ticket& ticket) {
    return command::request(level::ApplyPatch, &patch, sizeof patch, ticket);
}
#endif
}
