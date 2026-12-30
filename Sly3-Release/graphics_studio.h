#pragma once

#include "graphics_quality.h"
#include "../platform/shader_pipeline_generated.h"

namespace sly3::quality {

// Host passes only. Never edit the authored Pipeline, the saved preferences,
// guest GLSL, v1 helpers, the LUT or the underlying level atmosphere.
struct StudioLimits {
    bool enabled{}, water{true};
    int ao{100}, ssr{100}, reflections{150}, foam{150}, fog{150}, clouds{150};
    bool operator==(const StudioLimits&) const = default;

    constexpr float apply(std::string_view id, float value) const noexcept {
        if (!enabled) return value;
        if (!water && id.starts_with("water")) return 0.f;
        int level = 150, full = 150;
        if (id == "aoStrength") { level = ao; full = 100; }
        else if (id == "ssrStrength") { level = ssr; full = 100; }
        else if (id == "waterReflection") level = reflections;
        else if (id == "waterFoam") level = foam;
        else if (id == "airFog" || id == "airHaze") level = fog;
        else if (id == "cloudDensity") level = clouds;
        else return value;
        if (level >= full) return value;
        if (level <= 0) return 0.f;
        // The studio schema owns the units. 75/150 caps haze at 1.5,
        // dense fog at 3 and cloud optical depth at 4. Never boost a look.
        for (const auto& p : slyforge::packs::contract::parameters) {
            if (p.id == id) return std::min(value, float(p.high * level / full));
        }
        return value;
    }
};

inline constexpr StudioLimits studioLimits(Mode mode, const Policy& p) noexcept {
    if (mode != Mode::Custom || p.v2Limits != 1) return {};
    return {true, p.water != 0, p.ao, p.ssr, p.reflections, p.foam, p.fog, p.clouds};
}

inline StudioLimits studioLimits() noexcept {
    return studioLimits(active, limits);
}

} // namespace sly3::quality
