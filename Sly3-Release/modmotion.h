#pragma once

// A motion mod owns a few relative keys. The local actor and segment are
// authenticated independently when the world loads. Addresses below are only
// compared to live records in the same world, never dereferenced.
#include "../platform/sha256.h"

#include <algorithm>
#include <array>
#include <cmath>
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
    const void* stream = nullptr; // identity only, never dereferenced
    size_t begin = 0, bytes = 0;
    bool durationChecked = false;
};
struct Overlay {
    Target target;
    int aseg, ticks, slots;
    std::string hash;
    std::vector<Track> tracks;
    Binding binding;
    uint64_t setId = 0; // zero denotes an independent legacy clip
    size_t bodyOffset = 0; // v3 only, relative to the verified actor payload
};

// ResolveModFiles resets the registry. A later enabled package for the same
// exact target wins, just like file overrides. No paths are consulted per frame.
inline std::vector<Overlay> active;
// In a set, a missing or rejected native record leaves every sibling alone.
// Check only active entries: a later mod can still replace an exact clip.
inline bool fullyBound(const Overlay& o)
{
    const auto& b = o.binding;
    if (!b.actor || !b.segment || b.rejected) return false;
    return !o.setId || std::all_of(active.begin(), active.end(), [&](const Overlay& other) {
        const auto& match = other.binding;
        return other.setId != o.setId || (match.serial == b.serial && match.actor == b.actor &&
                                         match.segment && !match.rejected && match.durationChecked);
    });
}
// Check every active sibling against this actor's actual skeleton before
// the first sample. Never dereference a stored segment or actor address.
template<class ParentOf>
inline bool compatibleSet(const Overlay& o, size_t slots, ParentOf parentOf)
{
    if (!fullyBound(o)) return false;
    if (!o.setId) return true;
    for (const Overlay& other : active) {
        if (other.setId != o.setId) continue;
        if (size_t(other.slots) != slots) return false;
        for (const auto& track : other.tracks)
            if (size_t(track.slot) >= slots || parentOf(track.slot) != track.parent) return false;
    }
    return true;
}
inline bool tracing()
{
    static const bool enabled = std::getenv("SLY3_MOTION_TRACE") != nullptr;
    return enabled;
}
inline void trace(const char* event, const Overlay& o, float tick = 0, unsigned matrices = 0)
{
    if (tracing()) std::fprintf(stderr,
        "motion-overlay %s world=%d group=%d oid=%d cid=%d aseg=%d tick=%.3f matrices=%u bodyOffset=%zu\n",
        event, o.target.world, o.target.group, o.target.oid, o.target.cid, o.aseg, tick, matrices, o.bodyOffset);
}

inline void loadedSegment(uint32_t serial, const void* segment, float seconds)
{
    if (!segment) return;
    for (auto& o : active) {
        auto& b = o.binding;
        if (!o.setId || b.serial != serial || b.segment != segment || b.rejected) continue;
        if (!std::isfinite(seconds) || std::abs(seconds * 60.f - o.ticks) > .02f) {
            b.rejected = true;
            trace("reject-duration", o);
        } else b.durationChecked = true;
    }
}

inline void observe(uint32_t serial, int world, int group, int oid, int cid,
                    const void* record, const void* parent, const void* data, size_t count,
                    const void* stream = nullptr, size_t begin = 0)
{
    if (!data || !count || !record) return;
    // Many clips share one (potentially large) actor body. Authenticate it once.
    std::string digest;
    const auto matches = [&](const std::string& expected) {
        if (digest.empty()) digest = cane::sha256Hex(data, count);
        return digest == expected;
    };
    for (Overlay& o : active) {
        const auto& t = o.target;
        if (world != t.world || group != t.group) continue;
        Binding& b = o.binding;
        if (b.serial != serial) b = Binding{serial};
        if (b.rejected) continue;
        if (cid == t.cid && oid == t.oid && !parent) {
            if (b.actor || (o.bodyOffset && (!stream || o.bodyOffset >= count)) || !matches(t.owner)) {
                b.rejected = true;
                trace("reject-actor", o);
            } else {
                b.actor = record;
                b.stream = stream;
                b.begin = begin;
                b.bytes = count;
                trace("actor", o);
            }
        } else if (cid == 0x82 && b.actor && b.actor == parent) {
            // Same-number siblings may even have identical payloads. A v3
            // binding also needs the exact position in this actor's stream.
            if (o.bodyOffset) {
                if (b.stream != stream || begin < b.begin || begin - b.begin != o.bodyOffset) continue;
            } else if (oid != o.aseg) continue;
            if (b.segment || oid != o.aseg || (o.bodyOffset && count > b.bytes - o.bodyOffset) || !matches(o.hash)) {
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
