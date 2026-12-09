// Bentley-Release: named CPU timing zones for BENTLEY_PERF (main.cpp prints them with the frame times). A zone costs two
// clock reads while BENTLEY_PERF is set, nothing else otherwise. RENDER.md "Mobile / tile GPUs".
#pragma once
#include <chrono>
#include <cstdlib>

namespace ape::perf {
enum Zone { WorldDraw, LevelBuild, LevelSubmit, Particles, PostChain, Hud2D, Bones, Sort, Constants, Extra, Count };
inline const char* ZoneName(int z) {
    static const char* const n[Count] = {"world", "build", "submit", "particles", "post", "2d", "bones", "sort", "consts", "volumes"};
    return n[z];
}
inline bool On() {
    static const bool on = [] { const char* e = std::getenv("BENTLEY_PERF"); return e && std::atoi(e) > 0; }();
    return on;
}
inline double* Sums() {
    static double s[Count]{};
    return s;
}
struct Scope {
    Zone zone;
    std::chrono::steady_clock::time_point t;
    explicit Scope(Zone z) : zone(z) { if (On()) t = std::chrono::steady_clock::now(); }
    ~Scope() {
        if (On()) Sums()[zone] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    }
};
}  // namespace ape::perf
