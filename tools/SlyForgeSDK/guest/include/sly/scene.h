#pragma once
#include "assets.h"

// command.1. All lengths are in centimetres, +Z up. Rotations use XYZ
// degrees about local axes, composed as Rz * Ry * Rx. Zero pose is identity.
namespace sly::scene {
using Handle = unsigned long long;
#ifdef __wasm32__
using Vector = sly_vec3_t;
#else
struct Vector { float x, y, z; };
#endif
struct Pose { Vector position, degrees; };
struct Placement { Handle object; Pose pose; };
struct Attachment { Handle entity, target; char socket[48]; Pose local; };
struct Binding { Handle entity, asset; };
struct Lod { Handle mesh, distantAsset; float switchCm, hideCm; };
struct PartPose { Handle mesh; unsigned node, reserved; Pose delta; };
struct Box { Vector center, halfExtent; };
struct Collider { Handle entity; Box box; };

enum Operation : unsigned {
    Spawn = 200, Despawn, Attach, Detach, Bind, SetLod, SetPartPose, BindCollider,
    SetPose, GetPose = 215
};
inline constexpr unsigned MaxPerMod = 16, MaxPerWorld = 64;
static_assert(sizeof(Handle) == 8 && sizeof(Pose) == 24 && sizeof(Placement) == 32);
static_assert(sizeof(Attachment) == 88 && sizeof(Binding) == 16 && sizeof(Lod) == 24);
static_assert(sizeof(PartPose) == 40 && sizeof(Collider) == 32);
}

#ifdef __wasm32__
namespace sly::entity {
// The completed spawn ticket is the entity. Supply a loaded GLB for an
// immediately drawable model, or zero to create an empty parent.
inline int spawn(assets::Handle prefab, scene::Pose world, command::Ticket& ticket) {
    const scene::Placement p{prefab, world};
    return command::request(scene::Spawn, &p, sizeof p, ticket);
}
inline int despawn(scene::Handle entity, command::Ticket& ticket) {
    return command::request(scene::Despawn, &entity, sizeof entity, ticket);
}
// The completed ticket is a binding. An empty string targets the root.
// Otherwise use a unique active GLB node name, including empty socket nodes.
inline int attach(scene::Handle entity, scene::Handle target, const char* socket,
                  scene::Pose local, command::Ticket& ticket) {
    if (!socket) return SLY_E_INVALID_ARGUMENT;
    scene::Attachment a{entity, target, {}, local};
    unsigned i = 0;
    for (; i < sizeof a.socket && socket[i]; ++i) a.socket[i] = socket[i];
    if (socket[i]) return SLY_E_INVALID_ARGUMENT;
    return command::request(scene::Attach, &a, sizeof a, ticket);
}
inline int detach(scene::Handle binding, command::Ticket& ticket) {
    return command::request(scene::Detach, &binding, sizeof binding, ticket);
}
inline int setPose(scene::Handle entity, scene::Pose world, command::Ticket& ticket) {
    const scene::Placement p{entity, world};
    return command::request(scene::SetPose, &p, sizeof p, ticket);
}
inline int getPose(scene::Handle entity, scene::Pose& world) {
    return sly_mod_command(scene::GetPose, &entity, sizeof entity, &world, sizeof world);
}
}
namespace sly::mesh {
// The completed bind ticket is the mesh lease. For an initial prefab use
// its spawn ticket until a replacement is bound.
inline int bind(scene::Handle entity, assets::Handle model, command::Ticket& ticket) {
    const scene::Binding b{entity, model};
    return command::request(scene::Bind, &b, sizeof b, ticket);
}
inline int setLod(scene::Handle mesh, assets::Handle distantAsset, float switchCm,
                  float hideCm, command::Ticket& ticket) {
    const scene::Lod lod{mesh, distantAsset, switchCm, hideCm};
    return command::request(scene::SetLod, &lod, sizeof lod, ticket);
}
// A visual delta around the authored GLB node origin. Does not resize collision.
inline int setPartPose(scene::Handle mesh, unsigned node, scene::Pose delta, command::Ticket& ticket) {
    const scene::PartPose p{mesh, node, 0, delta};
    return command::request(scene::SetPartPose, &p, sizeof p, ticket);
}
}
namespace sly::physics {
// A rigid box in entity space. Supply an all-zero box to unbind.
inline int bindCollider(scene::Handle entity, scene::Box box, command::Ticket& ticket) {
    const scene::Collider c{entity, box};
    return command::request(scene::BindCollider, &c, sizeof c, ticket);
}
}
#endif
