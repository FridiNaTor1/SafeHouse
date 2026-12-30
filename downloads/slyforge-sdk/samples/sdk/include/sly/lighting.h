#pragma once
#ifdef __wasm32__
#include "commands.h"
#endif

namespace sly::render {
enum Backend : unsigned { OpenGL = 1, Vulkan = 2 };
enum Feature : unsigned { SceneRGBA8 = 1, ForwardPointLights = 2 };
struct Capabilities {
    unsigned backend, width, height, samples, features;
    unsigned lightsPerMod, lightsPerWorld, lightsPerObject, shadowLightsPerMod;
};
static_assert(sizeof(Capabilities) == 36);
#ifdef __wasm32__
// render.read. The active renderer and current scene target, in pixels.
inline int getCapabilities(Capabilities& out) {
    return sly_mod_command(120, nullptr, 0, &out, sizeof out);
}
#endif
}

namespace sly::light {
using Handle = unsigned long long;
#ifdef __wasm32__
using Position = sly_vec3_t;
#else
struct Position { float x, y, z; };
#endif
inline constexpr unsigned MaxPerMod = 2, MaxPerWorld = 8;
inline constexpr float MaxCoordinate = 1000000.f, MinRadius = 10.f, MaxRadius = 1200.f, MaxIntensity = 2.f;
// World coordinates and radius in centimetres, Z up. RGB in [0,1].
// The game selects up to four lights per dynamically lit object.
struct Point {
    Position position;
    float radius;
    float red, green, blue, intensity;
};
struct Change { Handle handle; Point point; };
static_assert(sizeof(Handle) == 8 && sizeof(Point) == 32 && sizeof(Change) == 40);

#ifdef __wasm32__
// render.write. Poll command::getResult for each mutation. A successful
// create ticket doubles as the handle. Use separate tickets for later edits.
inline int create(const Point& point, command::Ticket& ticket) {
    return command::request(121, &point, sizeof point, ticket);
}
inline int update(Handle handle, const Point& point, command::Ticket& ticket) {
    Change change{handle, point};
    return command::request(122, &change, sizeof change, ticket);
}
inline int release(Handle handle, command::Ticket& ticket) {
    return command::request(123, &handle, sizeof handle, ticket);
}
#endif
}
