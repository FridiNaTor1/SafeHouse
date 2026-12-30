#pragma once

#include <glm/glm.hpp>
#include <vector>

namespace slyforge {
struct WaterArea {
    glm::vec3 center;
    glm::vec2 halfSize;
    bool operator==(const WaterArea&) const = default;
};
inline constexpr unsigned MaxWaterAreas = 64;

// Fixed operations only. The package can set strengths, never shader source.
struct PostEffects {
    float bloom = 0.f, threshold = .75f, radius = 6.f, knee = .15f;
    float exposure = 0.f, contrast = 1.f, saturation = 1.f, warmth = 0.f, vignette = 0.f;
    float rays = 0.f, occlusion = 0.f, indirect = 0.f;
    int traceQuality = 0;
    bool operator==(const PostEffects&) const = default;
    bool enabled() const {
        return bloom > 0.f || exposure != 0.f || contrast != 1.f || saturation != 1.f ||
               warmth != 0.f || vignette > 0.f || rays > 0.f || occlusion > 0.f || indirect > 0.f;
    }
};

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
    // Empty keeps the original single patch. Native groups can have several
    // disconnected basins at different elevations, with one shared material.
    std::vector<WaterArea> waterAreas;
    bool operator==(const Atmosphere&) const = default;
    float waterOpacity = .8f, waveHeight = 9.f, waveLength = 340.f, waveSpeed = 1.f;
    float foam = .6f, waterReflection = .42f;
    PostEffects post;
    bool enabled() const { return sky || clouds || moon || fog || water || post.enabled(); }
};
}
