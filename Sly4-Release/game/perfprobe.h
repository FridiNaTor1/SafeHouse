// Sly4-Release (developers): the frame's CPU time per game system and the level's counts over time.
// SLY4_PERF=N traces one "perf" line every N frames (needs --trace): each zone's average and maximum ms per frame over
// those frames, then the counts (entities, directors, bodies, particles, voices, RSS). A zone costs two clock reads
// while SLY4_PERF is set, nothing otherwise. Zones are named where they are timed (SLY4_PERF_SCOPE, or a Lap that
// gives the time since its last mark to the named zone). The render zones are the shared engine's
// (ape-common/perfzones.h), switched on with it. Notes: PROGRESS.md "".
#pragma once
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>

namespace cane::sly4::perf {
constexpr int kMaxZones = 64;
inline int Every() {
    static const int n = [] { const char* e = std::getenv("SLY4_PERF"); return e ? std::max(0, std::atoi(e)) : 0; }();
    return n;
}
inline bool On() { return Every() > 0; }
struct Window {
    const char* names[kMaxZones]{};
    int count = 0;
    double sum[kMaxZones]{}, max[kMaxZones]{}, frame[kMaxZones]{};
};
inline Window& Stats() {
    static Window w;
    return w;
}
// a zone's index by its name (registered on first use; the trace lists them in that order)
inline int Id(const char* name) {
    Window& w = Stats();
    for (int i = 0; i < w.count; ++i)
        if (!std::strcmp(w.names[i], name)) return i;
    if (w.count == kMaxZones) return kMaxZones - 1;
    w.names[w.count] = name;
    return w.count++;
}
inline void Add(int z, double ms) { Stats().frame[z] += ms; }
// (the frame's end: the frame's zone times into the window's sums and maxima)
inline void EndFrame() {
    Window& w = Stats();
    for (int z = 0; z < w.count; ++z) {
        w.sum[z] += w.frame[z];
        if (w.frame[z] > w.max[z]) w.max[z] = w.frame[z];
        w.frame[z] = 0;
    }
}
inline double Since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}
struct Scope {
    int zone;
    std::chrono::steady_clock::time_point t;
    explicit Scope(int z) : zone(z) {
        if (On()) t = std::chrono::steady_clock::now();
    }
    ~Scope() {
        if (On()) Add(zone, Since(t));
    }
};
// sequential marks: Mark(id) gives the time since the previous mark (or the Lap's start) to that zone
struct Lap {
    std::chrono::steady_clock::time_point t;
    Lap() {
        if (On()) t = std::chrono::steady_clock::now();
    }
    void Mark(int z) {
        if (!On()) return;
        const auto now = std::chrono::steady_clock::now();
        Add(z, std::chrono::duration<double, std::milli>(now - t).count());
        t = now;
    }
};
// the level's counts, filled by the job's frame while SLY4_PERF is set
struct Counts {
    long entities = 0, directors = 0, bodies = 0, dynamic = 0, awake = 0, emitters = 0, particles = 0;
};
inline Counts& Current() {
    static Counts c;
    return c;
}
}  // namespace cane::sly4::perf

#define SLY4_PERF_CAT2(a, b) a##b
#define SLY4_PERF_CAT(a, b) SLY4_PERF_CAT2(a, b)
// a zone over the rest of the enclosing block
#define SLY4_PERF_SCOPE(name)                                                                   \
    static const int SLY4_PERF_CAT(perfZoneId_, __LINE__) = ::cane::sly4::perf::Id(name);      \
    const ::cane::sly4::perf::Scope SLY4_PERF_CAT(perfZone_, __LINE__)(SLY4_PERF_CAT(perfZoneId_, __LINE__))
// a Lap's mark into the named zone
#define SLY4_PERF_MARK(lap, name)                                                               \
    do {                                                                                        \
        static const int perfMarkId_ = ::cane::sly4::perf::Id(name);                            \
        (lap).Mark(perfMarkId_);                                                                \
    } while (0)
