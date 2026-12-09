#include "particle_motion.h"

#include "fast_trig.h"
#include "particle_random.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace ape {

void SampleParticleSpawn(const ParticleSpawn& spawn, ParticleRandom& random,
                         std::array<float, 3>& position, std::array<float, 3>& velocity) {
    {
        ParticleRandom::Batch draws(random);
        std::array<float, 3> direction{};
        if (spawn.volume != ParticleVolume::Box) {
            for (float& component : direction) component = draws.Unit() * 2 - 1;
            const float length = std::sqrt(direction[0] * direction[0] + direction[1] * direction[1] +
                                           direction[2] * direction[2]);
            const float inverse = length > 0 ? 1 / length : 0;
            for (float& component : direction) component *= inverse;
        }
        switch (spawn.volume) {
        case ParticleVolume::Sphere: {
            const float radius = spawn.radius * draws.Unit();
            for (std::size_t axis = 0; axis < 3; ++axis) position[axis] = direction[axis] * radius;
            break;
        }
        case ParticleVolume::SphereSurface:
            for (std::size_t axis = 0; axis < 3; ++axis) position[axis] = direction[axis] * spawn.radius;
            break;
        case ParticleVolume::BoxSurface: {
            // Select the dominant axis, with ties resolved in X, Y, Z order.
            const float x = std::fabs(direction[0]), y = std::fabs(direction[1]), z = std::fabs(direction[2]);
            std::size_t face = 0;
            if (y > x && y >= z) face = 1;
            if (z > x && z > y) face = 2;
            const float component = std::fabs(direction[face]);
            const float factor = component > 0 ? spawn.halfExtents[face] / component : 0;
            for (std::size_t axis = 0; axis < 3; ++axis) position[axis] = direction[axis] * factor;
            break;
        }
        case ParticleVolume::Box:
            for (std::size_t axis = 0; axis < 3; ++axis) position[axis] = (draws.Unit() * 2 - 1) * spawn.halfExtents[axis];
            break;
        }
        const float speed = spawn.speed - spawn.speedVariance * draws.Unit();
        if (spawn.volume == ParticleVolume::SphereSurface)
            velocity = {direction[0] * speed, direction[1] * speed, direction[2] * speed};
        else
            velocity = {0, speed, 0};
    }

    if (!spawn.hasSpread) return;
    // Spread uses the next batch and rotates about X before Z.
    ParticleRandom::Batch draws(random);
    if (const float angle = spawn.spreadX * draws.Unit() + spawn.angleX; angle != 0) {
        const float c = FastCos(angle), s = FastSin(angle), y = velocity[1], z = velocity[2];
        velocity[1] = c * y - s * z;
        velocity[2] = s * y + c * z;
    }
    if (const float angle = spawn.spreadZ * draws.Unit() + spawn.angleZ; angle != 0) {
        const float c = FastCos(angle), s = FastSin(angle), x = velocity[0], y = velocity[1];
        velocity[0] = c * x - s * y;
        velocity[1] = s * x + c * y;
    }
}

std::array<float, 3> ParticlePositionAt(const Particle& particle, const std::array<float, 3>& acceleration,
                                        float age, float delay) {
    const float time = std::max(age - delay, 0.0f);
    const float halfTimeSquared = time * time * 0.5f;
    std::array<float, 3> position{};
    for (std::size_t axis = 0; axis < 3; ++axis)
        position[axis] = particle.p0[axis] + particle.v0[axis] * time + acceleration[axis] * halfTimeSquared;
    return position;
}

}  // namespace ape
