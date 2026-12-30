#pragma once
#include "sdk.h"

// Command ABI 1. All handles are opaque and local to a single module.
// A queued operation returns SLY_OK and a ticket. Poll it on a later update.
namespace sly {
namespace command {
using Ticket = sly_handle_t;
inline int getResult(Ticket ticket, int& status) {
    return sly_mod_command(1, &ticket, sizeof ticket, &status, sizeof status);
}
inline int request(unsigned opcode, const void* input, unsigned bytes, Ticket& ticket) {
    return sly_mod_command(opcode, input, bytes, &ticket, sizeof ticket);
}
}
namespace guest {
// Enable the optional SLY_EVENT callback beyond the existing world lifetime
// messages. For these events the last two arguments are scalar values, not offsets.
enum Topic : unsigned { Tick = 3, GadgetChanged = 4, VehicleChanged = 5 };
inline int onEvent(Topic topic, bool subscribe = true) {
    unsigned args[] = {topic, unsigned(subscribe)};
    return sly_mod_command(2, args, sizeof args, nullptr, 0);
}
}
namespace camera {
enum Mode : unsigned { Follow, Free };
// Switch to the normal camera or hold its current pose. Reuse the normal
// camera::release(lease) when done. A queued view is checked again on commit.
inline int acquire(Mode mode, sly_handle_t& lease) {
    return sly_mod_command(50, &mode, sizeof mode, &lease, sizeof lease);
}
inline int setView(sly_handle_t lease, const View& view, command::Ticket& ticket) {
    struct Request { sly_handle_t lease; View view; } request{lease,view};
    static_assert(sizeof(Request)==48);
    return command::request(51, &request, sizeof request, ticket);
}
}
namespace gadget {
// The package owns exactly one authored ability. The engine retrieves its
// character, localized text and icon from the approved definition and style.
// No item number or inventory address crosses the boundary.
enum Slot : int { Unbound = -1, L1 = 0, L2 = 1, R2 = 2 };
struct Inventory { int registered, enabled, available, slot; };
inline int inventory(Inventory& out) {
    return sly_mod_command(10, nullptr, 0, &out, sizeof out);
}
inline int registerItem(command::Ticket& ticket) {
    return command::request(11, nullptr, 0, ticket);
}
inline int equip(Slot slot, command::Ticket& ticket) {
    return command::request(12, &slot, sizeof slot, ticket);
}
inline int setEnabled(bool enabled, command::Ticket& ticket) {
    const unsigned flag = enabled;
    return command::request(13, &flag, sizeof flag, ticket);
}
inline int unregisterItem(command::Ticket& ticket) {
    return command::request(14, nullptr, 0, ticket);
}
}
namespace vehicle {
// The spawn request is asynchronous. Wait for InWorld before requesting entry.
// Boarding still requires an eligible player beside the driver's door.
enum StateFlag : unsigned { Registered=1, Pending=2, InWorld=4, Driving=8, Transition=16 };
struct State { unsigned flags; float speedKmh; };
inline int getState(State& out) {
    return sly_mod_command(40,nullptr,0,&out,sizeof out);
}
inline int spawn(command::Ticket& ticket) { return command::request(41,nullptr,0,ticket); }
inline int despawn(command::Ticket& ticket) { return command::request(42,nullptr,0,ticket); }
inline int enter(command::Ticket& ticket) { return command::request(43,nullptr,0,ticket); }
inline int exit(command::Ticket& ticket) { return command::request(44,nullptr,0,ticket); }
// One step only. Negative throttle reverses. A positive brake takes priority.
// Steer from -1 (left) to 1 (right). Requires the driver and vehicle.write.
inline int drive(float throttle, float brake, float steer, command::Ticket& ticket) {
    const float controls[]={throttle,brake,steer};
    return command::request(45,controls,sizeof controls,ticket);
}
}
namespace input {
// Logical pad actions after mapping. Stick values use the game coordinate range -1..1.
enum Action : unsigned { Select, L3, R3, Start, Up, Right, Down, Left, L2, R2, L1, R1,
                         Triangle, Circle, Cross, Square, LeftX, LeftY, RightX, RightY };
struct Value { float value; unsigned pressed, released; };
struct Glyph { unsigned family; char label[60]; };
inline int getAction(Action action, Value& out) {
    return sly_mod_command(20, &action, sizeof action, &out, sizeof out);
}
inline int getGlyph(Action action, Glyph& out) {
    return sly_mod_command(21, &action, sizeof action, &out, sizeof out);
}
}
namespace language {
struct Locale { char code[32]; };
inline int getCurrent(Locale& locale) {
    return sly_mod_command(22, nullptr, 0, &locale, sizeof locale);
}
}
namespace settings {
// Read one author-declared setting, using the package default until the player
// overrides it. Integer and boolean values are exact (false=0, true=1).
template<unsigned N> inline int get(const char (&key)[N], double& value) {
    static_assert(N>=2 && N<=49);
    return sly_mod_command(23, key, N-1, &value, sizeof value);
}
}
namespace save {
// Separate per-package storage. Keys are lowercase letters, digits, - and _.
// The host commits writes at the end of the simulation step.
struct Key { char text[32]; };
template<unsigned N> inline Key key(const char (&name)[N]) {
    static_assert(N >= 2 && N <= 32);
    Key k{};
    for (unsigned i = 0; i < N; ++i) k.text[i] = name[i];
    return k;
}
inline int read(Key key, void* data, unsigned size) {
    return sly_mod_command(30, &key, sizeof key, data, size);
}
inline int write(Key key, const void* data, unsigned size, command::Ticket& ticket) {
    if (!data || !size || size > 512) return SLY_E_INVALID_ARGUMENT;
    struct Buffer { Key key; unsigned char data[512]; } in;
    in.key = key;
    for (unsigned i = 0; i < size; ++i) in.data[i] = static_cast<const unsigned char*>(data)[i];
    return command::request(31, &in, sizeof key + size, ticket);
}
inline int remove(Key key, command::Ticket& ticket) {
    return command::request(32, &key, sizeof key, ticket);
}
}
}
