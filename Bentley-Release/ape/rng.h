#pragma once
// The game's random numbers (one global generator: the state at 0xf95690, its last 16 bits at 0xf95688). Zero at
// start (the static initialiser 0x435c84), never seeded from the clock: the same draws in the same order give the same
// choices as the original (notes/WORLD.md "The game's RNG"). Every random choice of the scripts and the FrontEnd
// mechanic goes through it: CallRandom (C8e31b0::vf0c), AnimClipRandom (FUN_00381640), the exterior shots
// (FUN_002e9628), the vignettes' shuffle (FUN_002e5e38), Dimitri's counter clips (FUN_002e9858).
#include <cstdint>

namespace ape {

struct Rng {
    uint32_t state = 0;    // 0xf95690
    uint32_t last16 = 0;   // 0xf95688: the low 16 bits of the last step
    static uint32_t rotl(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }
    // one step (the inlined sequence: rotl 4 + rotl 16, xor 0x87654321, the halves swapped)
    void Step() {
        const uint32_t lo = (rotl(state, 4) + rotl(state, 16)) ^ 0x87654321u;
        last16 = lo & 0xffff;
        state = rotl(lo, 16);
    }
    // state % n, then a step (the callers take the remainder of the state before stepping)
    uint32_t Mod(uint32_t n) {
        const uint32_t r = n ? state % n : 0;
        Step();
        return r;
    }
    // [0, 1]: the previous step's low 16 bits / 65535, then a step (CallRandom / AnimClipRandom's weighted picks)
    float Unit() {
        const float r = float(int32_t(last16)) * 1.5259022e-05f;
        Step();
        return r;
    }
};

Rng& GameRng();

} // namespace ape
