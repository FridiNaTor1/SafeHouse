#pragma once

#include <cmath>
#include <cstdint>

namespace ape {

inline constexpr float kPi = 3.14159265358979f;

// Parabolic sine approximation used by UV animation, procedural motion, and particles.
inline float FastSin(float angle) {
    const float twoPi = 2 * kPi;
    const float offset = angle < 0 ? -kPi : kPi;
    float x = offset + angle;
    x = -(float(int64_t(x / twoPi)) * twoPi - x) - offset;
    const float y = x * 1.2732395f + x * -0.4052847f * std::fabs(x);
    return (y * std::fabs(y) - y) * 0.225f + y;
}

// The same parabola with the phase shifted after range reduction.
inline float FastCos(float a) {
    const float pi = kPi, twoPi = 2 * kPi;
    const float off = a < 0 ? -pi : pi;
    float x = off + a;
    x = -(float(int64_t(x / twoPi)) * twoPi - x) - off;
    x += 1.5707964f;
    if (x > pi) x -= twoPi;
    const float y = x * 1.2732395f + x * -0.4052847f * std::fabs(x);
    return (y * std::fabs(y) - y) * 0.225f + y;
}

}  // namespace ape
