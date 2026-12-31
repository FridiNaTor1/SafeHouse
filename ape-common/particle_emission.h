#pragma once

namespace ape {

class ParticleRandom;

struct ParticleEmissionTiming {
    float rateVariance = 0;
    float burstDelay = 0, burstDelayVariance = 0;
    float burstDuration = 0, burstDurationVariance = 0;
};

class ParticleEmission {
public:
    void Reset(const ParticleEmissionTiming& timing);
    void Advance(const ParticleEmissionTiming& timing, float rate, float dt, ParticleRandom& random);

    // Consume whole spawns and carry the fraction into the next step.
    // Offsets are spaced using the amount due before the first spawn.
    void SpawnPending(float dt, auto&& spawn) {
        if (pending_ >= 1) {
            const float spacing = dt / pending_;
            float offset = 0;
            while (pending_ >= 1) {
                spawn(offset);
                offset += spacing;
                pending_ -= 1;
            }
        }
    }

private:
    enum class Phase { Continuous, Emitting, Waiting };

    Phase phase_ = Phase::Continuous;
    float pending_ = 0, remaining_ = 0;
    bool justEntered_ = false;
};

}  // namespace ape
