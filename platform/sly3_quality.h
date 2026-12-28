#pragma once

// A Sly 3 preset is a reversible layer. Only its name goes into Settings.ini.
// The user's display values, the selected shader, the package library and the
// authored scene are independent. Quality limits must never enable a mod.
#include "sly3_settings.h"
#include "sly3_quality_limits.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace sly3::quality {

enum class Mode : int { Custom, Low, Medium, High, Ultra, Cinematic };
inline constexpr const char* section = "Sly 3 Quality";
inline constexpr const char* key = "Preset";
inline constexpr std::array<const char*, 6> names{"Custom", "Low", "Medium", "High", "Ultra", "Cinematic"};

inline Mode read(const cane::settings::Sly3Settings& file) {
    if (const auto* value = file.unknown.find(section, key))
        for (size_t i = 0; i < names.size(); ++i)
            if (*value == names[i]) return Mode(i);
    return Mode::Custom;
}

inline Mode resolve(Mode requested, const Availability& available) {
    return requested == Mode::Cinematic && !available.cinematic() ? Mode::Ultra : requested;
}

inline Mode cycle(Mode current, const Availability& available) {
    const auto last = available.cinematic() ? Mode::Cinematic : Mode::Ultra;
    return current >= last ? Mode::Custom : Mode(int(current) + 1);
}

struct Policy {
    // When FSR 1 is unavailable, the height is a ceiling. 0 means native.
    int height, fsr, samples;
    float distance;
    bool longShadows, fastShadows;
    int anisotropy, parallax, pbr, reflections, fog, clouds, foam, mesh;
};

inline constexpr Policy policy(Mode mode) {
    using namespace cane::settings;
    // Material values are upper bounds on the selected pack's percentages.
    // Ultra and Cinematic preserve the whole range of the material sliders.
    switch (mode) {
    case Mode::Low:       return { 720, UpscalePreset_Balanced,     0, .75f, false, true,   1,   0,   0,   0,  50,  25,   0, 0};
    case Mode::Medium:    return {1080, UpscalePreset_UltraQuality, 0, 1.0f, true,  false,  4,   0,  75,  50,  75,  50,  50, 1};
    case Mode::High:      return {   0, -1,                         2, 1.5f, true,  false,  8,  50, 100,  75, 100, 100, 100, 2};
    case Mode::Ultra:     return {   0, -1,                         4, 2.0f, true,  false, 16, 200, 200, 150, 150, 150, 150, 3};
    case Mode::Cinematic: return {   0, -1,                         4, 2.0f, true,  false, 16, 200, 200, 150, 150, 150, 150, 4};
    default:              return {   0, -1,                         0, 1.0f, true,  false,  8, 200, 200, 150, 150, 150, 150, 2};
    }
}

// These are the only native controls a preset owns. The underlying INI remains
// the source for Custom. An unrelated save must not bake the layer into it.
struct Display {
    int height, aaEnabled, samples, longShadows, fastShadows;
    float distance;
    int upscale, fsr;

    static Display capture(const cane::settings::SystemSettings& s, const cane::settings::Sly2UpscaleOptions& u) {
        return {s.internalResolutionHeight, s.msaaEnabled, s.msaaSamples, s.longShadows,
                s.fastShadows, s.drawDistance, u.enabled, u.preset};
    }
    void apply(cane::settings::SystemSettings& s, cane::settings::Sly2UpscaleOptions& u) const {
        s.internalResolutionHeight = height;
        s.msaaEnabled = aaEnabled;
        s.msaaSamples = samples;
        s.longShadows = longShadows;
        s.fastShadows = fastShadows;
        s.drawDistance = distance;
        u.enabled = upscale;
        u.preset = fsr;
    }
    Display with(Mode mode, int maxSamples = 0) const {
        if (mode == Mode::Custom) return *this;
        const auto p = policy(mode);
        int aa = p.samples;
#ifdef __SWITCH__
        (void)maxSamples;
        aa = 0;
#else
        if (maxSamples > 0) while (aa > maxSamples) aa /= 2;
#endif
        return {p.height, aa > 1, std::max(1, aa), p.longShadows, p.fastShadows, p.distance,
                p.fsr >= 0, p.fsr >= 0 ? p.fsr : fsr};
    }
};

} // namespace sly3::quality
