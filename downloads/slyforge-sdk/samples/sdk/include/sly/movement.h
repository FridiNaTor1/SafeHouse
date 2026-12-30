#pragma once
#include "commands.h"

// A controlled on-foot character uses a rigid upright transform. Position is
// the same world centre as entity::position, in cm. Z is up. Angles are radians.
// Check the ticket on a later update. A queued move may still be obstructed.
namespace sly::entity {
struct Transform { sly_vec3_t position; float yaw; };
namespace detail {
struct Motion { sly_handle_t actor; sly_vec3_t vector; float yaw; };
static_assert(sizeof(Motion) == 24);
inline int move(unsigned op, sly_handle_t actor, sly_vec3_t vector, float yaw, command::Ticket& ticket) {
    const Motion request{actor, vector, yaw};
    return command::request(op, &request, sizeof request, ticket);
}
}
// entity.write. Both moves sweep for obstacles and preserve current velocity.
inline int setPosition(sly_handle_t actor, sly_vec3_t center, command::Ticket& ticket) {
    return detail::move(60, actor, center, 0.f, ticket);
}
inline int setTransform(sly_handle_t actor, Transform pose, command::Ticket& ticket) {
    return detail::move(61, actor, pose.position, pose.yaw, ticket);
}
}
namespace sly::player {
// player.write. Supply a point on the desired floor, not the actor centre.
// The host finds nearby support, checks clearance and stops previous motion.
struct Spawn { sly_vec3_t ground; float yaw; };
inline int teleport(Spawn spawn, command::Ticket& ticket) {
    return entity::detail::move(62, 0, spawn.ground, spawn.yaw, ticket);
}
}
namespace sly::physics {
// physics.write. Mass-normalized impulse (velocity change) in cm/s, up to 900.
inline int applyImpulse(sly_handle_t actor, sly_vec3_t deltaVelocity, command::Ticket& ticket) {
    return entity::detail::move(63, actor, deltaVelocity, 0.f, ticket);
}
}
