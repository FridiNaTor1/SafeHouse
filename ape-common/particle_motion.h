#pragma once

#include <array>
#include <cstdint>

namespace ape {

class ParticleRandom;

struct Particle {
    std::array<float, 3> p0{}, v0{};
    float birth = 0;
    uint8_t lifeByte = 127;
    uint8_t scaleByte = 255;
    int8_t spinByte = 127;
    int8_t angleByte = 0;
    uint32_t rnd = 0;
};

enum class ParticleVolume { Sphere, SphereSurface, BoxSurface, Box };

struct ParticleSpawn {
    ParticleVolume volume = ParticleVolume::Sphere;
    float radius = 0;
    std::array<float, 3> halfExtents{};
    float speed = 0, speedVariance = 0;
    bool hasSpread = false;
    float angleX = 0, spreadX = 0, angleZ = 0, spreadZ = 0;
};

// Sample position and velocity in the emitter's local space.
void SampleParticleSpawn(const ParticleSpawn& spawn, ParticleRandom& random,
                         std::array<float, 3>& position, std::array<float, 3>& velocity);

// The delay holds the particle at its starting position before motion begins.
std::array<float, 3> ParticlePositionAt(const Particle& particle, const std::array<float, 3>& acceleration,
                                        float age, float delay);

}  // namespace ape
