#pragma once

// A motion mod owns a few relative keys. The local actor and segment are
// authenticated independently when the world loads. Addresses below are only
// compared to live records in the same world, never dereferenced.
#include "../platform/sha256.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace sly3::motion {
enum class Kind { translation, rotation, scale };
struct Key {
    float tick;
    std::array<float, 4> value;
};
struct Track {
    int slot, parent;
    Kind kind;
    bool step;
    std::vector<Key> keys;
};
struct Target {
    int world, group, oid, cid;
    std::string owner;
};
struct Binding {
    uint32_t serial = 0;
    const void* actor = nullptr;
    const void* segment = nullptr;
    bool rejected = false, reported = false, seen = false;
};
struct Overlay {
    Target target;
    int aseg, ticks, slots;
    std::string hash;
    std::vector<Track> tracks;
    Binding binding;
};

// ResolveModFiles resets the registry. A later enabled package for the same
// exact target wins, just like file overrides. No paths are consulted per frame.
inline std::vector<Overlay> active;
inline bool tracing()
{
    static const bool enabled = std::getenv("SLY3_MOTION_TRACE") != nullptr;
    return enabled;
}
inline void trace(const char* event, const Overlay& o, float tick = 0, unsigned matrices = 0)
{
    if (tracing()) std::fprintf(stderr,
        "motion-overlay %s world=%d group=%d oid=%d cid=%d aseg=%d tick=%.3f matrices=%u\n",
        event, o.target.world, o.target.group, o.target.oid, o.target.cid, o.aseg, tick, matrices);
}

inline void observe(uint32_t serial, int world, int group, int oid, int cid,
                    const void* record, const void* parent, const void* data, size_t count)
{
    if (!data || !count || !record) return;
    for (Overlay& o : active) {
        const auto& t = o.target;
        if (world != t.world || group != t.group) continue;
        Binding& b = o.binding;
        if (b.serial != serial) b = Binding{serial};
        if (b.rejected) continue;
        if (cid == t.cid && oid == t.oid && !parent) {
            if (b.actor || cane::sha256Hex(data, count) != t.owner) {
                b.rejected = true;
                trace("reject-actor", o);
            } else {
                b.actor = record;
                trace("actor", o);
            }
        } else if (cid == 0x82 && oid == o.aseg && b.actor && b.actor == parent) {
            if (b.segment || cane::sha256Hex(data, count) != o.hash) {
                b.rejected = true;
                trace("reject-clip", o);
            } else {
                b.segment = record;
                trace("bound", o);
            }
        }
    }
}
} // namespace sly3::motion
