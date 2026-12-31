#pragma once

#include "mod_atmosphere_settings.h"
#include "graphics_quality.h"
#include "../platform/sly2_settings.h"

#include <algorithm>
#include <charconv>
#include <string_view>

namespace slyforge {

// Keep player preferences separate from the authored level and from DISPLAY.
// The launcher and the game both preserve extra INI sections during atomic saves.
struct ShaderOptions {
    int enabled = 1, sky = 1, moon = 1, guardLights = 1, water = 1;
    int clouds = 100, fog = 100, reflections = 100, foam = 100;
    int bloom = 100, grading = 100;
    int pathTracing = 0; // Screen-space effects require an explicit choice and a compatible pack.
    bool operator==(const ShaderOptions&) const = default;
};
inline constexpr int ShaderLevelStep = 25, ShaderLevelMax = 150;
inline constexpr int PathTracingMax = 2;
inline ShaderOptions shaderOptions;
inline bool shaderOptionsAvailable = false;  // A loaded mod or Studio preview supplies at least one effect.

namespace shader_ini {
inline constexpr char section[] = "SlyForge Shaders";
enum class Kind { Toggle, Percent, Quality };
struct Field {
    const char* key;
    int ShaderOptions::*member;
    Kind kind;
};
inline constexpr Field fields[] = {
    {"Enabled", &ShaderOptions::enabled, Kind::Toggle},
    {"Sky", &ShaderOptions::sky, Kind::Toggle},
    {"Moon", &ShaderOptions::moon, Kind::Toggle},
    {"Cloud Density", &ShaderOptions::clouds, Kind::Percent},
    {"Fog Density", &ShaderOptions::fog, Kind::Percent},
    {"Guard Lights in Fog", &ShaderOptions::guardLights, Kind::Toggle},
    {"Water", &ShaderOptions::water, Kind::Toggle},
    {"Water Reflections", &ShaderOptions::reflections, Kind::Percent},
    {"Foam", &ShaderOptions::foam, Kind::Percent},
    {"Bloom", &ShaderOptions::bloom, Kind::Percent},
    {"Color Grading", &ShaderOptions::grading, Kind::Percent},
    {"Path Tracing", &ShaderOptions::pathTracing, Kind::Quality},
};

inline ShaderOptions read(const cane::ini::Document& doc) {
    ShaderOptions result;
    for (const auto& field : fields) {
        const auto* value = doc.find(section, field.key);
        if (!value) continue;
        int& target = result.*field.member;
        if (field.kind == Kind::Toggle) {
            cane::settings::names::parseBool(*value, target);
            continue;
        }
        std::string_view text(*value);
        const int maximum = field.kind == Kind::Quality ? PathTracingMax : ShaderLevelMax;
        if (field.kind == Kind::Percent && text.ends_with('%')) text.remove_suffix(1);
        int n = 0;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), n);
        if (parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && n >= 0 && n <= maximum)
            target = n;
    }
    return result;
}

inline void write(cane::ini::Document& doc, const ShaderOptions& options) {
    for (const auto& field : fields) {
        const int value = options.*field.member;
        doc.set(section, field.key, field.kind == Kind::Toggle ? (value ? "On" : "Off") : std::to_string(value));
    }
}
} // namespace shader_ini

inline bool guardLightFog() {
    return shaderOptions.enabled && shaderOptions.guardLights && shaderOptions.fog > 0;
}

inline PostEffects playerPostEffects(const PostEffects& source) {
    if (!shaderOptions.enabled || !source.enabled()) return {};
    PostEffects result = source;
    const float grade = shaderOptions.grading * .01f;
    result.bloom = std::clamp(source.bloom * (shaderOptions.bloom * .01f), 0.f, 2.f);
    result.exposure = std::clamp(source.exposure * grade, -1.f, 1.f);
    result.contrast = std::clamp(1.f + (source.contrast - 1.f) * grade, .5f, 1.5f);
    result.saturation = std::clamp(1.f + (source.saturation - 1.f) * grade, 0.f, 2.f);
    result.warmth = std::clamp(source.warmth * grade, -1.f, 1.f);
    result.vignette = std::clamp(source.vignette * grade, 0.f, 1.f);
    return result;
}

inline Atmosphere applyShaderOptions(const Atmosphere& source) {
    const auto& options = shaderOptions;
    if (!options.enabled || !source.enabled()) return {};
    Atmosphere result = source;
    // Scale only effects the level actually supplies. Never override native fog, lights or water.
    result.sky &= options.sky != 0;
    result.moon &= options.moon != 0;
    result.water &= options.water != 0;
    result.clouds &= options.clouds > 0;
    result.fog &= options.fog > 0;
    const auto scale = [](float value, int percent, float limit) {
        return std::clamp(value * (float(percent) / 100.f), 0.f, limit);
    };
    const auto& quality = ::sly3::quality::limits;
    result.cloudDensity = scale(source.cloudDensity, std::min(options.clouds, quality.clouds), 1.f);
    result.fogDensity = scale(source.fogDensity, std::min(options.fog, quality.fog), 2.f);
    result.waterReflection = scale(source.waterReflection, std::min(options.reflections, quality.reflections), 1.f);
    result.foam = scale(source.foam, std::min(options.foam, quality.foam), 1.f);
    result.post = playerPostEffects(source.post);
    return result;
}

} // namespace slyforge
