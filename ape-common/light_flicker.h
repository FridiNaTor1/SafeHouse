#pragma once

#include <cstdint>

namespace ape {

struct LightFlicker {
    // 0: saw, 1: cosine ping-pong, 2: interpolated random levels, 3: ramp and hold.
    uint32_t mode = 0;
    bool reverse = false;
    bool randomStart = false;
    float time = 0, period = 0;
    float jitter = 0;
    float u0 = 0, u1 = 0;
    float offset = 0, amp = 0;

    // The initial levels can come from a batched RNG draw. Later draws are taken individually.
    float Reset(float initial0, float initial1, float (*randomUnit)());
    float Advance(float dt, float (*randomUnit)());
};

}  // namespace ape
