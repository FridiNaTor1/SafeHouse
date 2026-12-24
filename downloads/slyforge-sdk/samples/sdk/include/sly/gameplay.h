#pragma once
#include "scene.h"
#include "spatial.h"
#include "ui.h"

// Command ABI 1. Only a spawn ticket from this module's current world is an
// entity. Use getResult before using a queued operation's ticket as a lease.
namespace sly::gameplay {
using scene::Handle;
using spatial::Point;
enum Command : unsigned {
    Register = 280, Remove, Apply, SetGoal, FollowPath, Start, SetTask, Complete, Abort,
    ReadPrompt = 295, ReadHealth, ReadRoute, ReadMission
};
#ifdef __wasm32__
template<class T> inline int read(Command op, Handle handle, T& out) {
    return sly_mod_command(op, &handle, sizeof handle, &out, sizeof out);
}
#endif
}
namespace sly::interaction {
using gameplay::Handle;
using gameplay::Point;
using Action = slyforge::ui::Action;
struct Anchor { Point local; float radius; char label[32]; };
struct Prompt { Handle entity; Anchor anchor; unsigned action, reserved; };
struct State { unsigned focused, activations; };
static_assert(sizeof(Prompt) == 64 && sizeof(State) == 8);
#ifdef __wasm32__
// Observe a mapped edge only while the prompt is in focus. No input capture.
inline int registerPrompt(Handle entity, Anchor anchor, Action action, command::Ticket& prompt) {
    const Prompt p{entity, anchor, action, 0};
    return command::request(gameplay::Register, &p, sizeof p, prompt);
}
inline int remove(Handle prompt, command::Ticket& ticket) {
    return command::request(gameplay::Remove, &prompt, sizeof prompt, ticket);
}
inline int getState(Handle prompt, State& out) { return gameplay::read(gameplay::ReadPrompt, prompt, out); }
#endif
}

namespace sly::damage {
using gameplay::Handle;
enum Category : unsigned { Impact = 1, Hazard };
struct Hit { Handle target; unsigned amount, category; };
struct Health { unsigned remaining, lastCategory; };
static_assert(sizeof(Hit) == 16 && sizeof(Health) == 8);
#ifdef __wasm32__
inline int apply(Handle target, unsigned amount, Category category, command::Ticket& ticket) {
    const Hit h{target, amount, category};
    return command::request(gameplay::Apply, &h, sizeof h, ticket);
}
inline int getHealth(Handle target, Health& out) { return gameplay::read(gameplay::ReadHealth, target, out); }
#endif
}

namespace sly::ai {
using gameplay::Handle;
using gameplay::Point;
enum State : unsigned { Idle, Moving, Arrived, Blocked };
struct Goal { Handle actor; Point destination; float speed; };
struct Route { Handle actor; spatial::Path path; float speed; };
struct Progress { unsigned state, next, count; int status; };
static_assert(sizeof(Goal) == 24 && sizeof(Route) == 784 && sizeof(Progress) == 16);
#ifdef __wasm32__
// Speeds in cm/s. A new accepted order replaces the previous route.
inline int setGoal(Handle actor, Point destination, float speed, command::Ticket& ticket) {
    const Goal g{actor, destination, speed};
    return command::request(gameplay::SetGoal, &g, sizeof g, ticket);
}
inline int followPath(Handle actor, const spatial::Path& path, float speed, command::Ticket& ticket) {
    const Route r{actor, path, speed};
    return command::request(gameplay::FollowPath, &r, sizeof r, ticket);
}
inline int getProgress(Handle actor, Progress& out) { return gameplay::read(gameplay::ReadRoute, actor, out); }
#endif
}

namespace sly::mission {
using gameplay::Handle;
inline constexpr unsigned MaxTasks = 8, NoTask = ~0u;
enum Objective : unsigned { Custom, Interact, Defeat, Arrive };
enum TaskState : unsigned { Active = 1, Succeeded, Failed };
enum Outcome : unsigned { Running, Success, Failure, Aborted };
// 'after' and 'required' are bit masks. Each dependency must have a lower
// index. A task subject is zero, a prompt, a damage target or an AI actor.
struct Task { Handle subject; unsigned objective, after; char label[32]; };
struct Definition {
    unsigned id, count, required, restored;
    char title[32];
    Task tasks[MaxTasks];
};
struct Change { Handle mission; unsigned task, state; };
struct Result { Handle mission; unsigned outcome, reserved; };
struct State { unsigned id, current, completed, failed, outcome, required; };
static_assert(sizeof(Definition) == 432 && sizeof(Change) == 16 && sizeof(Result) == 16 && sizeof(State) == 24);
#ifdef __wasm32__
inline int start(const Definition& definition, command::Ticket& mission) {
    return command::request(gameplay::Start, &definition, sizeof definition, mission);
}
inline int setTask(Handle mission, unsigned task, TaskState state, command::Ticket& ticket) {
    const Change c{mission, task, state};
    return command::request(gameplay::SetTask, &c, sizeof c, ticket);
}
inline int complete(Handle mission, Outcome outcome, command::Ticket& ticket) {
    const Result r{mission, outcome, 0};
    return command::request(gameplay::Complete, &r, sizeof r, ticket);
}
inline int abort(Handle mission, command::Ticket& ticket) {
    return command::request(gameplay::Abort, &mission, sizeof mission, ticket);
}
inline int getState(Handle mission, State& out) { return gameplay::read(gameplay::ReadMission, mission, out); }
#endif
}
