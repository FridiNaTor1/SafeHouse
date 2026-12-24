#pragma once

#include <glm/glm.hpp>

namespace slyforge {
// World units are centimetres, +Z is up. Angles in degrees, colours in display RGB.
// An untouched profile must preserve the native scene, including its fog and sky.
struct Atmosphere {
    bool sky = false, clouds = false, moon = false, fog = false, water = false;
    glm::vec3 horizon{.34f,.45f,.68f}, zenith{.055f,.095f,.24f};
    float skyMix = 1.f;
    float cloudCover = .42f, cloudDensity = .55f, cloudSpeed = 1.f, cloudHeight = 15000.f;
    glm::vec3 moonColor{.75f,.85f,1.f};
    float moonYaw = 35.f, moonElevation = 25.f, moonSize = 3.f, moonLight = .35f;
    glm::vec3 fogColor{.45f,.56f,.68f};
    float fogNear = 300.f, fogFar = 16000.f, fogDensity = .45f, fogOpacity = .7f;
    float fogBase = 0.f, fogHeight = 4500.f, fogNoise = .45f;

    // A native surface anchors the effect when waterOid is set. Zero is a standalone patch.
    int waterOid = 0, waterGroup = -1;
    glm::vec3 waterCenter{0.f}, waterColor{.02f,.35f,.48f};
    glm::vec2 waterHalfSize{2400.f,2400.f}, waterFlow{22.f,0.f};
    float waterOpacity = .8f, waveHeight = 9.f, waveLength = 340.f, waveSpeed = 1.f;
    float foam = .6f, waterReflection = .42f;
    bool enabled() const { return sky || clouds || moon || fog || water; }
};
}
