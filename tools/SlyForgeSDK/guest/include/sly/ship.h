#pragma once
#ifdef __wasm32__
#include <sly/commands.h>
#endif

namespace sly::ship {
// The live helm is scoped to the calling module's world map and sea trial.
// Units are centimetres and cm/s. A helm change also requires player.write.
enum Command : unsigned { Control = 331, Inspect = 337 };
struct Request { unsigned long long map; unsigned deck, reserved; };
// Free sailing only. Speeds are in m/s. Other fields scale the vessel's
// response, with 1 preserving the standard response. The map owns this setup.
struct Handling {
    float speed = 20.f, reverse = 6.2f; // 4..30, 0..10
    float acceleration = 1.f, brake = 1.f, drag = 1.f; // 0.25..2
    float helm = 1.f, roll = 1.f; // 0.5..1.5, 0..1.5
    float reaction = 1.f; // patrol reaction time, 0.5..3
};
struct Tune { Request request; Handling handling; };
static_assert(sizeof(Tune) == 48);
struct State {
    unsigned mode, nearHelm; // 2 = sailing, 4 = walking, 5 = ship safehouse (phase 1 while a menu is open)
    float center[3], velocity[3], helm[3], forward[3], player[3];
    // Version 2 ports. slot is 1-based, or zero outside a clear approach.
    unsigned phase, slot; // 0 sailing, 1 approach, 2 crossing, 3 on the quay
    float distance, progress, dock[3], out[2]; // distance to berth in metres
    unsigned skipper; // Native crew OID. Added in v3.
    // v4. Docking is available everywhere. Bits mark chapters with mission
    // access, the next story port is 1-based, crew bits start at OID 24.
    unsigned openPorts, storyPort, crewMask;
    // v5. Remaining and maximum hull points, port then starboard.
    int hull[2], maxHull[2];
};
static_assert(sizeof(Request) == 16 && sizeof(State) == 136);
#ifdef __wasm32__
// Submit once after mounting the map. A new map gets its own settings.
inline int setHandling(unsigned long long map, Handling handling, command::Ticket& ticket) {
    const Tune input{{map,9,0},handling};
    return command::request(Control,&input,sizeof input,ticket);
}
inline int inspect(unsigned long long map, State& out) {
    int result = sly_mod_command(Inspect,&map,sizeof map,&out,sizeof out);
    if (result != SLY_E_INVALID_ARGUMENT) return result;
    out = {};
    return sly_mod_command(Inspect,&map,sizeof map,&out,120);
}
// Request one native salvo from the ready guns on the chosen side.
enum Side : unsigned { Port = 0, Starboard = 1 };
inline int broadside(unsigned long long map, Side side, command::Ticket& ticket) {
    const Request input{map,8,unsigned(side)};
    return command::request(Control,&input,sizeof input,ticket);
}
// Restore up to 20% of the weaker side once a second on an anchored deck.
inline int repair(unsigned long long map, command::Ticket& ticket) {
    const Request input{map,7,0};
    return command::request(Control,&input,sizeof input,ticket);
}
// Use false on trial entry to place the owner at the helm. Walking away
// requires returning to the wheel before the host accepts another takeover.
inline int walk(unsigned long long map, bool enabled, command::Ticket& ticket) {
    const Request input{map,enabled ? 1u : 0u,0};
    return command::request(Control,&input,sizeof input,ticket);
}
// Lower the anchor and release the helm anywhere, including in overhead view.
// A dock approach can be cancelled until the character starts crossing.
// Use walk(map,false,ticket) at the wheel to raise anchor and resume sailing.
// Opt in to reserve Triangle on a damaged deck for the repair action.
inline int anchorAndWalk(unsigned long long map, command::Ticket& ticket, bool reserveRepair=false) {
    const Request input{map,5,reserveRepair ? 1u : 0u};
    return command::request(Control,&input,sizeof input,ticket);
}
// Open the current vessel's own safehouse near the wheel. The original
// room handles crew selection and the computer. Back returns to the deck.
inline int enterSafehouse(unsigned long long map, command::Ticket& ticket) {
    const Request input{map,6,0};
    return command::request(Control,&input,sizeof input,ticket);
}
// Crew use the native player and movement rig in the destination world.
// Only allowed at the wheel, outside approaches and departures.
enum Captain : unsigned { Sly=24, Bentley=25, Murray=26 };
inline int chooseCaptain(unsigned long long map, unsigned oid, command::Ticket& ticket) {
    const Request input{map,4,oid};
    return command::request(Control,&input,sizeof input,ticket);
}
// Approach the nearest loaded port. Cancel before stepping off the deck.
inline int dock(unsigned long long map, bool cancel, command::Ticket& ticket) {
    const Request input{map,cancel ? 3u : 2u,0};
    return command::request(Control,&input,sizeof input,ticket);
}
#endif
}
