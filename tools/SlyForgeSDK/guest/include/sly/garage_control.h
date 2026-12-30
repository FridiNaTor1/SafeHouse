#pragma once
#ifdef __wasm32__
#include "commands.h"
#endif

// Each behavior.2 vehicle owns its approved model, its current placement
// and the on-foot player or seated driver who can use that placement.
namespace sly::vehicle {
using Handle = unsigned long long;
struct Garage { Handle model, vehicle, actor; };
enum class Seat : unsigned { Driver = 0 };

// Local to the player at commit. Distances are centimetres from the floor
// under the player. Positive yaw turns left relative to the player's heading.
struct Pose { float forwardCm, leftCm, upCm, yawRadians; };
struct Setup {
    float maxSnapCm = 125.f; // Max vertical correction to the centre support.
    float maxStepCm = 35.f;  // Max height difference across all five supports.
};
namespace wire {
struct Spawn { Handle model; Pose pose; Setup setup; };
struct Enter { Handle vehicle, actor; Seat seat; unsigned reserved; };
struct Exit { Handle vehicle, actor; };
static_assert(sizeof(Garage) == 24 && sizeof(Spawn) == 32 && sizeof(Enter) == 24 && sizeof(Exit) == 16);
}

#ifdef __wasm32__
// vehicle.read. Zero means no placement or eligible actor. Re-read after
// spawning, leaving the car, changing characters or reloading a module.
inline int getGarage(Garage& out) {
    return sly_mod_command(70, nullptr, 0, &out, sizeof out);
}

// vehicle.write. No fallback site. A NotReady ticket can be retried after
// the prototype loads. Door tickets accept an interaction, not its completion.
inline int spawn(Handle model, Pose pose, Setup setup, command::Ticket& ticket) {
    const wire::Spawn request{model, pose, setup};
    return command::request(71, &request, sizeof request, ticket);
}
inline int enter(Handle vehicle, Handle actor, Seat seat, command::Ticket& ticket) {
    const wire::Enter request{vehicle, actor, seat, 0};
    return command::request(72, &request, sizeof request, ticket);
}
inline int exit(Handle vehicle, Handle actor, command::Ticket& ticket) {
    const wire::Exit request{vehicle, actor};
    return command::request(73, &request, sizeof request, ticket);
}
#endif
}
