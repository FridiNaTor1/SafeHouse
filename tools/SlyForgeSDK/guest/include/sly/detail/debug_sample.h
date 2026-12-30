#pragma once

// Fixed little-endian wire record. Never put pointers or host addresses here.
namespace sly::debug {
inline constexpr unsigned Probe = 0x44424731u;
inline constexpr unsigned MaxDepth = 8, MaxWatches = 8;
enum Scalar : unsigned { I32 = 1, U32, F32, Flag };
struct Watch {
    char name[32];
    Scalar type;
    unsigned bits;
};
struct Location {
    char source[64];
    char function[48];
    unsigned line, depth;
};
struct Sample {
    Location location;
    unsigned count;
    Watch watches[MaxWatches];
};
static_assert(sizeof(Watch) == 40 && sizeof(Location) == 120 && sizeof(Sample) == 444);
}
