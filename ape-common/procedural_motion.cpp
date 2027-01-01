#include "procedural_motion.h"

#include "fast_trig.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace ape {
namespace {
// Reduce to a quadrant using two terms for pi/2, then evaluate a sine or cosine polynomial.
float MinimaxCos(float a) {
    const float q = a * std::bit_cast<float>(0x3f22f983u);
    const int n = int(q + std::copysign(0.5f, q));
    const float x = (a - float(n) * std::bit_cast<float>(0x3fc90fd9u)) - float(n) * std::bit_cast<float>(0x33a22168u), x2 = x * x;
    const float c = ((x2 * std::bit_cast<float>(0xbab24992u) + std::bit_cast<float>(0x3d2aa035u)) * x2 + std::bit_cast<float>(0xbeffffdfu)) * x2 + 1.0f;
    const float s = ((x2 * std::bit_cast<float>(0xb94c8c6du) + std::bit_cast<float>(0x3c088342u)) * x2 + std::bit_cast<float>(0xbe2aaaa1u)) * (x2 * x) + x;
    const int r = (n & 3) + 1;
    const float v = (r & 1) ? c : s;
    return (r & 2) ? -v : v;
}
}  // namespace

void MotionChannel::Restart(float (*randomUnit)()) {
    time = randomStart ? randomUnit() * (delay + period) : startTime;
    reverse = false;
}

// Each cycle waits for its delay before evaluating the motion.
void MotionChannel::Advance(float dt) {
    if (!active || period == 0) return;
    const float total = period + delay;
    if (!pingPong) {
        time += dt;
        while (time > total) time -= total;
    } else if (!reverse) {
        time += dt;
        if (time > total) {
            while (time > total) time -= total;
            time = total - time;
            reverse = true;
        }
    } else {
        time -= dt;
        if (time < 0) time = -time, reverse = false;
    }
}

float MotionChannel::Value(bool rotation) const {
    if (!active) return 0;
    if (!(period > 0)) return offset;
    const float t = std::max(time - delay, 0.0f);
    if (!pingPong) return offset + amplitude * (t / period);
    const float a = 2 * kPi * t / period;
    return offset + amplitude * (rotation ? FastCos(a) : MinimaxCos(a));
}

std::array<std::array<float, 3>, 3> MotionRotation(const std::array<MotionChannel, 3>& channels) {
    std::array<float, 4> q{0, 0, 0, 1};
    for (int axis = 0; axis < 3; ++axis) {
        const float halfAngle = channels[axis].Value(true) * (kPi / 180) * 0.5f;
        const float s = FastSin(halfAngle), c = FastCos(halfAngle);
        const float b[4] = {axis == 0 ? s : 0, axis == 1 ? s : 0, axis == 2 ? s : 0, c};
        q = {q[3] * b[0] + q[0] * b[3] + q[1] * b[2] - q[2] * b[1],
             q[3] * b[1] - q[0] * b[2] + q[1] * b[3] + q[2] * b[0],
             q[3] * b[2] + q[0] * b[1] - q[1] * b[0] + q[2] * b[3],
             q[3] * b[3] - q[0] * b[0] - q[1] * b[1] - q[2] * b[2]};
    }
    const auto [x, y, z, w] = q;
    return {{{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
             {2 * (x * y + z * w), 1 - 2 * (z * z + x * x), 2 * (y * z - x * w)},
             {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)}}};
}

}  // namespace ape
