#pragma once
#ifdef __wasm32__
#include "commands.h"
#endif

// Opaque, module-local asset handles. Names refer to the approved package,
// never a filesystem location. Geometry is in glTF coordinates (metres, Y up).
namespace sly::assets {
using Handle = unsigned long long;
enum Role : unsigned { Model = 1, Image = 2, Audio = 3 };
enum Command : unsigned { Resolve = 110, GetInfo = 111, Request = 112, Release = 113 };
inline constexpr unsigned MaxId = 48;
struct Lookup { unsigned role; char id[MaxId]; };
struct Info {
    unsigned role, bytes, ready;
    unsigned width, height;              // Image pixels
    unsigned parts, vertices, triangles; // Model, active scene at rest
    float min[3], max[3];               // Measured model bounds, not file hints
};
static_assert(sizeof(Handle) == 8 && sizeof(Lookup) == 52 && sizeof(Info) == 56);

#ifdef __wasm32__
// assets.read. Repeated lookups share a single handle until release.
inline int resolve(const char* id, Role role, Handle& out) {
    if (!id || !*id) return SLY_E_INVALID_ARGUMENT;
    Lookup key{role, {}};
    unsigned n = 0;
    while (n < MaxId && id[n]) { key.id[n] = id[n]; ++n; }
    if (id[n]) return SLY_E_INVALID_ARGUMENT;
    return sly_mod_command(Resolve, &key, sizeof key, &out, sizeof out);
}
// Only role and bytes are populated before the first successful request.
inline int getInfo(Handle handle, Info& out) {
    return sly_mod_command(GetInfo, &handle, sizeof handle, &out, sizeof out);
}
// assets.write. Poll command::getResult on a later update. A successful load
// keeps the decoded data resident in the host until release or module teardown.
inline int request(Handle handle, command::Ticket& ticket) {
    return command::request(Request, &handle, sizeof handle, ticket);
}
inline int release(Handle handle) {
    return sly_mod_command(Release, &handle, sizeof handle, nullptr, 0);
}
#endif
}
