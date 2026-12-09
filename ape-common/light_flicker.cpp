#include "light_flicker.h"
#include "fast_trig.h"

#include <algorithm>
#include <cmath>

namespace ape {

float LightFlicker::Reset(float initial0, float initial1, float (*randomUnit)()) {
    u0 = initial0;
    u1 = initial1;
    time = 0;
    reverse = false;
    if (randomStart) time = randomUnit() * period;
    return Advance(0, randomUnit);
}

float LightFlicker::Advance(float dt, float (*randomUnit)()) {
    switch (mode) {
    case 3:  // Ramp up to the period, then hold.
        time += dt;
        if (period > 0 && period < time) time = period;
        break;
    case 0:
        time += dt;
        if (period > 0)
            while (period < time) time -= period;
        break;
    case 1:
        if (!(period > 0)) break;
        if (!reverse) {
            time += dt;
            if (period < time) {
                while (period < time) time -= period;
                reverse = true;
                time = period - time;
            }
        } else {
            time -= dt;
            if (time < 0) {
                reverse = false;
                time = -time;
            }
        }
        break;
    case 2:
        time += dt;
        if (period > 0 && period < time) {
            u0 = u1;
            u1 = randomUnit();
            do time -= period;
            while (period < time);
        }
        break;
    default:
        break;
    }

    // All evaluations consume one draw, even if the waveform discards the noise.
    const float u = randomUnit();
    float noise = (u * u - 0.5f) * 2.0f * jitter;
    float value = offset;
    if (period > 0) {
        const float t = std::min(std::max(time, 0.0f), period);
        if (mode == 1) {
            value += amp * (FastCos(t * 6.2831855f / period) + 1.0f) * 0.5f;
        } else if (mode == 2) {
            // The interpolated level replaces the jitter.
            noise = (t / period * u1 + (1.0f - t / period) * u0) * amp;
        } else {
            value += amp * t / period;
        }
        value = std::max(value + noise, 0.0f);
    }
    return std::sqrt(value);
}

}  // namespace ape
