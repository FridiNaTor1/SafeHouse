#pragma once
#ifdef __wasm32__
#include "commands.h"
#endif

namespace sly::material {
using Handle = unsigned long long;
enum Role : unsigned { BaseColor, Normal, ORM, Emissive, RoleCount };
inline constexpr unsigned MaxMaterials = 8, MaxBindings = 16, MaxDimension = 1024;
// Linear channels and glTF metallic/roughness in [0,1]. The base color tints
// native vertex lighting. Emission is the gain of the optional emissive map.
struct Factors {
    float red = 1, green = 1, blue = 1, alpha = 1;
    float metallic = 0, roughness = .6f, emission = 1, normalScale = 1;
};
struct Parameters {
    Factors factors;
    Handle images[RoleCount]; // Effective asset handles, including temporary overrides
    unsigned bindings, overriddenMask;
};
struct Change { Handle material; Factors factors; };
struct Finish { Handle material; float roughness; unsigned reserved; };
struct Texture { Handle material, image; unsigned role, reserved; };
struct Binding { Handle material, mesh; unsigned part, reserved; };
static_assert(sizeof(Handle) == 8 && sizeof(Factors) == 32 && sizeof(Parameters) == 72);
static_assert(sizeof(Change) == 40 && sizeof(Finish) == 16 && sizeof(Texture) == 24 && sizeof(Binding) == 24);

#ifdef __wasm32__
// Check command::getResult after each request. Successful creation and
// binding tickets become the material handle and the part lease respectively.
inline int get(Handle material, Parameters& out) {
    return sly_mod_command(235, &material, sizeof material, &out, sizeof out);
}
inline int create(const Factors& factors, command::Ticket& ticket) {
    return command::request(220, &factors, sizeof factors, ticket);
}
inline int setFactors(Handle material, const Factors& factors, command::Ticket& ticket) {
    Change in{material, factors};
    return command::request(221, &in, sizeof in, ticket);
}
inline int setRoughness(Handle material, float factor, command::Ticket& ticket) {
    Finish in{material, factor, 0};
    return command::request(222, &in, sizeof in, ticket);
}
// Zero removes a base image. All active maps must share dimensions.
inline int setTexture(Handle material, Role role, Handle image, command::Ticket& ticket) {
    Texture in{material, image, role, 0};
    return command::request(223, &in, sizeof in, ticket);
}
// The mesh is a live scene entity owned by this guest. Part indices start at zero.
inline int bindToMesh(Handle material, Handle mesh, unsigned part, command::Ticket& ticket) {
    Binding in{material, mesh, part, 0};
    return command::request(224, &in, sizeof in, ticket);
}
// Release a single binding lease, or the material with all associated leases.
inline int release(Handle materialOrLease, command::Ticket& ticket) {
    return command::request(225, &materialOrLease, sizeof materialOrLease, ticket);
}
#endif
}

#ifdef __wasm32__
namespace sly::texture {
// One temporary override per material role. The confirmed ticket is its lease.
inline int override(material::Handle target, material::Handle image, material::Role role, command::Ticket& ticket) {
    material::Texture in{target, image, role, 0};
    return command::request(226, &in, sizeof in, ticket);
}
inline int release(material::Handle lease, command::Ticket& ticket) {
    return command::request(227, &lease, sizeof lease, ticket);
}
}
#endif
