#include "particle_emission.h"
#include "particle_random.h"

namespace ape {

void ParticleEmission::Reset(const ParticleEmissionTiming& timing) {
    *this = {};
    if (timing.burstDuration != 0 && timing.burstDelay != 0) {
        phase_ = Phase::Waiting;
        pending_ = 1;
    }
}

void ParticleEmission::Advance(const ParticleEmissionTiming& timing, float rate, float dt, ParticleRandom& random) {
    const auto vary = [&](float amount, float variance) {
        ParticleRandom::Batch draw(random);
        return amount * (1 - variance * draw.Unit());
    };
    float add = 0;
    switch (phase_) {
    case Phase::Continuous:
        add = vary(dt * rate, timing.rateVariance);
        break;
    case Phase::Emitting: {
        const float left = remaining_ - dt;
        if (left <= 0) {
            const float before = remaining_;
            phase_ = Phase::Waiting;
            remaining_ = vary(timing.burstDelay, timing.burstDelayVariance);
            // A burst that ends on its first emitting step contributes its duration.
            if (justEntered_) add = vary(before * rate, timing.rateVariance);
        } else {
            remaining_ = left;
            add = vary(dt * rate, timing.rateVariance);
        }
        justEntered_ = false;
        break;
    }
    case Phase::Waiting:
        remaining_ -= dt;
        if (remaining_ <= 0) {
            phase_ = Phase::Emitting;
            justEntered_ = true;
            remaining_ = vary(timing.burstDuration, timing.burstDurationVariance);
        }
        break;
    }
    pending_ += add;
}

}  // namespace ape
