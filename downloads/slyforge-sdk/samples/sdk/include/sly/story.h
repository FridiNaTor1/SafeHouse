#pragma once
#ifdef __wasm32__
#include "commands.h"
#endif

// Authored command packets. Zero-initialize before setting fields. All time
// values are in seconds. A handle becomes valid when its ticket succeeds.
namespace sly::audio {
using Voice = unsigned long long;
enum Bus : unsigned { Effects, Music, Speech };
struct Position { float x, y, z; };
struct Clip { unsigned long long asset; unsigned bus, loop; };
struct Emitter { Voice voice; Position position; float radius; };
struct Gain { unsigned bus; float value; };
struct Fade { Voice voice; float seconds; unsigned reserved; };
struct State { unsigned bus, looping; float seconds, left, right, fadeRemaining; };
static_assert(sizeof(Clip)==16 && sizeof(Emitter)==24 && sizeof(Gain)==8 &&
              sizeof(Fade)==16 && sizeof(State)==24);
#ifdef __wasm32__
inline int play(sly_handle_t clip, Bus bus, bool loop, Voice& voice) {
    Clip in{clip, bus, unsigned(loop)};
    return command::request(300, &in, sizeof in, voice);
}
inline int setEmitter(Voice voice, Position position, float radius, command::Ticket& ticket) {
    Emitter in{voice, position, radius};
    return command::request(301, &in, sizeof in, ticket);
}
inline int setGain(Bus bus, float gain, command::Ticket& ticket) {
    Gain in{bus, gain};
    return command::request(302, &in, sizeof in, ticket);
}
inline int stop(Voice voice, float seconds, command::Ticket& ticket) {
    Fade in{voice, seconds, 0};
    return command::request(303, &in, sizeof in, ticket);
}
inline int getState(Voice voice, State& out) {
    return sly_mod_command(315, &voice, sizeof voice, &out, sizeof out);
}
#endif
} // namespace sly::audio

namespace sly::dialogue {
using Session = unsigned long long;
inline constexpr unsigned End = ~0u;
struct Choice { char text[24]; unsigned next; };
struct Node {
    unsigned long long speech; // Optional loaded WAV
    char speaker[24], line[48], continuation[48];
    unsigned count; // 0..2, zero ends the conversation on Confirm
    Choice options[2]; // next is a later node index or End
};
struct Script { unsigned id, count; Node nodes[5]; };
struct Selection { Session session; unsigned option, reserved; };
struct State { unsigned id, node, highlight, chosen, active; };
static_assert(sizeof(Node)==192 && sizeof(Script)==968 && sizeof(Selection)==16 && sizeof(State)==20);
#ifdef __wasm32__
inline int start(const Script& script, Session& session) {
    return command::request(304, &script, sizeof script, session);
}
inline int choose(Session session, unsigned option, command::Ticket& ticket) {
    Selection in{session, option, 0};
    return command::request(305, &in, sizeof in, ticket);
}
inline int close(Session session, command::Ticket& ticket) {
    return command::request(306, &session, sizeof session, ticket);
}
inline int getState(Session session, State& out) {
    return sly_mod_command(316, &session, sizeof session, &out, sizeof out);
}
#endif
} // namespace sly::dialogue

namespace sly::timeline {
using Sequence = unsigned long long;
enum Interpolation : unsigned { Linear, Cut, Ease };
enum Outcome : unsigned { Playing, Finished, Skipped, Stopped, Interrupted };
struct Key {
    float at;
    audio::Position position;
    float yaw, pitch, fovY; // degrees from +X towards +Y, elevation, vertical FOV
    unsigned interpolation; // from this key to the next
    char subtitle[48];
    unsigned event; // one bit or zero, distinct within the sequence
};
struct Bindings {
    unsigned long long music, animation; // optional loaded WAV and active animation instance
    audio::Position origin;
    unsigned reserved;
};
struct Track {
    unsigned id, count;
    float duration;
    unsigned onSkip; // subset of authored event bits
    Key keys[10];
    Bindings bindings;
};
struct Scrub { Sequence sequence; float seconds; unsigned reserved; };
struct State { unsigned id, key, events, outcome; float seconds; };
static_assert(sizeof(Key)==84 && sizeof(Bindings)==32 && sizeof(Track)==888 &&
              sizeof(Scrub)==16 && sizeof(State)==20);
#ifdef __wasm32__
inline int play(const Track& track, Sequence& sequence) {
    return command::request(307, &track, sizeof track, sequence);
}
inline int seek(Sequence sequence, float seconds, command::Ticket& ticket) {
    Scrub in{sequence, seconds, 0};
    return command::request(308, &in, sizeof in, ticket);
}
inline int skip(Sequence sequence, command::Ticket& ticket) {
    return command::request(309, &sequence, sizeof sequence, ticket);
}
inline int stop(Sequence sequence, command::Ticket& ticket) {
    return command::request(310, &sequence, sizeof sequence, ticket);
}
inline int getState(Sequence sequence, State& out) {
    return sly_mod_command(317, &sequence, sizeof sequence, &out, sizeof out);
}
#endif
} // namespace sly::timeline
