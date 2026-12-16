#pragma once
#ifdef __wasm32__
#include "commands.h"
#endif

namespace sly::animation {
using Handle = unsigned long long;
enum Command : unsigned {
    BindRig = 240, Play = 241, SetState = 242, Stop = 243,
    ListClips = 255, GetJoint = 256, GetPose = 257
};
inline constexpr unsigned PageSize = 10, NameSize = 48;
inline constexpr float MaxBlendSeconds = 5.f;
struct Clip {
    Handle handle;
    float seconds;
    unsigned loop;
    char name[NameSize], category[24];
};
struct Page {
    unsigned count, next; // zero next ends the list
    Clip clips[PageSize];
};
struct Pose {
    float world[16]; // Column-major transform in native centimetres, +Z up
    Handle instance, clip;
    float seconds, blend; // Normalized transition progress, 1 when settled
};
struct Cursor { Handle rig; unsigned first, reserved; };
struct ByName { Handle subject; char name[NameSize]; };
struct Binding { Handle entity, model; };
struct Playback { Handle entity, clip; float blendSeconds; unsigned reserved; };
struct Fade { Handle instance; float blendSeconds; unsigned reserved; };
static_assert(sizeof(Clip)==88 && sizeof(Page)==888 && sizeof(Pose)==88);
static_assert(sizeof(Cursor)==16 && sizeof(ByName)==56 && sizeof(Binding)==16 &&
              sizeof(Playback)==24 && sizeof(Fade)==16);

#ifdef __wasm32__
namespace detail {
inline bool name(ByName& key, const char* text) {
    if (!text || !*text) return false;
    unsigned i = 0;
    while (i+1 < NameSize && text[i]) { key.name[i] = text[i]; ++i; }
    return !text[i];
}
}
// animation.read. Use an active loaded model or a committed binding to
// enumerate clips. Joint handles always refer to one particular binding.
inline int listClips(Handle rig, unsigned cursor, Page& out) {
    Cursor in{rig, cursor, 0};
    return sly_mod_command(ListClips, &in, sizeof in, &out, sizeof out);
}
inline int getJoint(Handle binding, const char* name, Handle& out) {
    ByName in{binding, {}};
    if (!detail::name(in, name)) return SLY_E_INVALID_ARGUMENT;
    return sly_mod_command(GetJoint, &in, sizeof in, &out, sizeof out);
}
inline int getPose(Handle joint, Pose& out) {
    return sly_mod_command(GetPose, &joint, sizeof joint, &out, sizeof out);
}
// animation.write. Poll command::getResult before using a returned ticket.
// On success the bind ticket is the binding, and the play or state ticket
// identifies the active instance until the next transition or stop.
inline int bindRig(Handle entity, Handle model, command::Ticket& binding) {
    Binding in{entity, model};
    return command::request(BindRig, &in, sizeof in, binding);
}
inline int play(Handle entity, Handle clip, float blendSeconds, command::Ticket& instance) {
    Playback in{entity, clip, blendSeconds, 0};
    return command::request(Play, &in, sizeof in, instance);
}
inline int setState(Handle entity, const char* state, command::Ticket& ticket) {
    ByName in{entity, {}};
    if (!detail::name(in, state)) return SLY_E_INVALID_ARGUMENT;
    return command::request(SetState, &in, sizeof in, ticket);
}
inline int stop(Handle instance, float blendSeconds, command::Ticket& ticket) {
    Fade in{instance, blendSeconds, 0};
    return command::request(Stop, &in, sizeof in, ticket);
}
#endif
} // namespace sly::animation
