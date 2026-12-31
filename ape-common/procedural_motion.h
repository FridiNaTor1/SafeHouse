#pragma once

#include <array>

namespace ape {

struct MotionChannel {
    bool active = false, pingPong = false;
    bool reverse = false;
    bool randomStart = false;
    float startTime = 0;
    float time = 0, period = 0, delay = 0, offset = 0, amplitude = 0;

    void Restart(float (*randomUnit)());
    void Advance(float dt);
    float Value(bool rotation) const;
};

// Rotation in rows, with channels evaluated in X, Y, Z order.
std::array<std::array<float, 3>, 3> MotionRotation(const std::array<MotionChannel, 3>& channels);

}  // namespace ape
