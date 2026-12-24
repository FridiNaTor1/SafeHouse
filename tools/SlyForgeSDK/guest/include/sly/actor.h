#pragma once
#include "commands.h"

// A key addresses exactly one live level placement. Copy it from the inspector.
// A scene-tree row number, an asset ID or a pointer is never an instance ID.
namespace sly::actor {
struct Key {
    int record, oid;
    int instance = -1; // Positive proxy ID for a shared model, -1 for a direct object.
};
struct State {
    float x, y, z; // world position, centimetres
    int hp, maxHp, active, guard, targetOid, alert;
};
static_assert(sizeof(Key) == 12 && sizeof(State) == 36);

// world.read + entity.read in a reviewed mod for the edited level.
// Wait for SLY_OK before reading state. A streamed-out object has no live state.
inline int inspect(Key key, State& state) {
    return sly_mod_command(355, &key, sizeof key, &state, sizeof state);
}

// Also requires player.read + ai.write. Only a new guard placed by this package
// may receive this request. Poll the returned ticket with command::getResult.
// Use a rising edge or cooldown. The native AI chooses how to respond.
inline int alert(Key key, float radiusCm, command::Ticket& ticket) {
    struct Request { Key key; float radiusCm; };
    const Request request{key, radiusCm};
    return command::request(340, &request, sizeof request, ticket);
}
}
