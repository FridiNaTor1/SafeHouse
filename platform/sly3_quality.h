#pragma once

// A Sly 3 preset is a reversible layer. Only its name goes into Settings.ini.
// The user's display values, the selected shader, the package library and the
// authored scene are independent. Quality limits must never enable a mod.
#include "sly3_settings.h"
#include "sly3_quality_limits.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <utility>
#include <string_view>
#include <optional>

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
    int pomRange = 0, pomFade = 35; // world units, then percentage of the range used for fading
    int scale = 100, mipFilter = 1, mipBias = 0, maxMip = 12; // percent, trilinear, quarters, 12 = full chain
    int lamps = 32, water = 1, v2Limits = 0, ao = 100, ssr = 100;
};

inline constexpr Policy policy(Mode mode) {
    using namespace cane::settings;
    // Material values are upper bounds on the selected pack's percentages.
    // Ultra and Cinematic preserve the whole range of the material sliders.
    switch (mode) {
    case Mode::Low:       return { 720, UpscalePreset_Balanced,     0, .75f, false, true,   1,   0,   0,   0,  50,  25,   0, 0, 0, 35, 100, 1, 0, 12, 8};
    case Mode::Medium:    return {1080, UpscalePreset_UltraQuality, 0, 1.0f, true,  false,  4,  25,  75,  50,  75,  50,  50, 1, 800, 35, 100, 1, 0, 12, 16};
    case Mode::High:      return {   0, -1,                         2, 1.5f, true,  false,  8,  50, 100,  75, 100, 100, 100, 2, 1600, 35, 100, 1, 0, 12, 32};
    case Mode::Ultra:     return {   0, -1,                         4, 2.0f, true,  false, 16, 200, 200, 150, 150, 150, 150, 3, 0, 35, 100, 1, 0, 12, 64};
    case Mode::Cinematic: return {   0, -1,                         4, 2.0f, true,  false, 16, 200, 200, 150, 150, 150, 150, 4, 0, 35, 100, 1, 0, 12, 128};
    default:              return {   0, -1,                         0, 1.0f, true,  false,  8, 200, 200, 150, 150, 150, 150, 2};
    }
}

// Material draw word. Bit 0 selects the local material, bits 1..16 are
// fixed-point height. Range is stored in steps of 50 world units. Zero
// range preserves full detail and leaves existing draws byte-identical.
inline constexpr unsigned materialWord(float depth, const Policy& p) {
    const unsigned height = static_cast<unsigned>(std::clamp(depth, 0.f, .12f) * 65536.f + .5f);
    const unsigned range = p.pomRange > 0 && height ? unsigned(std::clamp(p.pomRange / 50, 4, 160)) : 0u;
    return 1u | (height << 1u) | (range << 17u) |
           (range ? unsigned(std::clamp(p.pomFade, 5, 100)) << 25u : 0u);
}

// Percentages act on the scene resolution. Avoid multiplying a large
// existing target beyond 4K or the equivalent 2x MSAA sample budget.
inline void scaleScene(int& width, int& height, int percent, int samples) {
    if (width <= 0 || height <= 0 || percent == 100) return;
    double factor = std::clamp(percent, 50, 200) / 100.;
    if (factor > 1.) {
        const double maxPixels = 3840. * 2160. / std::max(1., samples / 2.);
        double cap = std::min({7680. / width, 4320. / height, std::sqrt(maxPixels / width / height)});
#if defined(__SWITCH__) && !defined(__SWITCH2__)
        cap = std::min(cap, 1080. / height);
#elif defined(__SWITCH2__)
        cap = std::min(cap, 2160. / height);
#endif
        factor = std::clamp(factor, 1., std::max(1., cap));
    }
    width = std::max(1, int(std::lround(width * factor)));
    height = std::max(1, int(std::lround(height * factor)));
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

using Settings = cane::settings::Sly3Settings;
inline constexpr const char* previous = "Sly 3 Previous Custom";

struct Setting {
    const char* name;
    int Policy::*value;
    int low, high;
};
inline constexpr Setting fields[] = {
    {"Render Scale", &Policy::scale, 50, 200}, {"Anisotropy", &Policy::anisotropy, 1, 16},
    {"Mip Filter", &Policy::mipFilter, 0, 1}, {"Mip Bias", &Policy::mipBias, -4, 4},
    {"Max Mip Level", &Policy::maxMip, 0, 12},
    {"Parallax", &Policy::parallax, 0, 200}, {"PBR", &Policy::pbr, 0, 200},
    {"Parallax Range", &Policy::pomRange, 0, 8000}, {"Parallax Fade", &Policy::pomFade, 5, 100},
    {"Water Reflections", &Policy::reflections, 0, 150}, {"Fog", &Policy::fog, 0, 150},
    {"Clouds", &Policy::clouds, 0, 150}, {"Foam", &Policy::foam, 0, 150}
};

// Invalid or missing fields in older profiles leave just that setting at its
// default. For "restore previous" all fields must have survived the save.
inline bool readLimits(const cane::ini::Document& doc, const char* group, Policy& out) {
    out = policy(Mode::Custom);
    bool complete = true;
    for (const auto& field : fields) {
        const auto* raw = doc.find(group, field.name);
        int n{};
        if (!raw || !cane::settings::names::parseInt(*raw, n) || n < field.low || n > field.high ||
            (field.value == &Policy::pomRange && n != 0 && (n < 200 || n % 50))) {
            complete = false;
            continue;
        }
        out.*field.value = n;
    }
    if (const auto* v=doc.find(group, "Lamp Budget")) {
        int n{};
        if (cane::settings::names::parseInt(*v,n) && n>=8 && n<=128 && !(n&(n-1))) out.lamps=n;
    }
    for (const auto& entry : {std::pair{"Water", &out.water}, {"Studio Limits", &out.v2Limits},
                              {"Ambient Occlusion", &out.ao}, {"Screen Reflections", &out.ssr}}) {
        if (const auto* v=doc.find(group,entry.first)) {
            int n{};
            if (cane::settings::names::parseInt(*v,n) && n>=0 &&
                n<=((entry.second==&out.water || entry.second==&out.v2Limits) ? 1:100)) *entry.second=n;
        }
    }
    return complete;
}

inline void writeLimits(cane::ini::Document& doc, const char* group, const Policy& p) {
    for (const auto& field : fields) doc.set(group, field.name, std::to_string(p.*field.value));
}

struct Profile {
    Mode mode = Mode::Custom;
    Display display{};
    Policy extra = policy(Mode::Custom);
    int sharpness{}, renderer{}, presentation{};

    static Profile capture(const Settings& s) {
        Profile result;
        result.mode = read(s);
        result.display = Display::capture(s.system, s.upscale);
        readLimits(s.unknown, section, result.extra);
        result.sharpness = s.upscale.sharpness;
        result.renderer = s.system.renderer;
        result.presentation = s.game.nativeOpenGLPresentation;
        return result;
    }
    Profile editable(const Availability& caps) const {
        auto result = *this;
        if (mode != Mode::Custom) {
            const auto effective = resolve(mode, caps);
            result.mode = Mode::Custom;
            result.display = display.with(effective);
            result.extra = policy(effective);
        }
        return result;
    }
    void applyNative(Settings& s) const {
        display.apply(s.system, s.upscale);
        s.upscale.sharpness = sharpness;
        s.system.renderer = renderer;
        s.game.nativeOpenGLPresentation = presentation;
    }
    void write(cane::ini::Document& doc, const char* slot) const {
        doc.set(slot, key, names[static_cast<size_t>(mode)]);
        writeLimits(doc, slot, extra);
    }
    void apply(Settings& s) const {
        applyNative(s);
        write(s.unknown, section);
    }
};

// Reuse the canonical names and validators for native display values. This
// section never stores permissions, packs or unrelated controller settings.
inline bool displayKey(const cane::settings::Sly2Key& f) {
    const std::string_view group(f.section), name(f.key);
    if (group == "Display")
        return name == "Upscaling" || name == "Upscaling Preset" || name == "Upscaling Sharpness";
    return group == "Graphics" && (name == "Internal Resolution" || name == "Anti-Aliasing" ||
        name == "Draw Distance" || name == "Long Shadows" || name == "Fast Shadows" ||
        name == "Renderer" || name == "OpenGL Presentation");
}

inline void rememberCustomSettings(Settings& s) {
    auto before = Profile::capture(s);
    before.mode = Mode::Custom;
    before.write(s.unknown, previous);
    for (const auto& f : cane::settings::sly3Schema())
        if (displayKey(f)) s.unknown.set(previous, f.key, f.write(s));
}

inline std::optional<Profile> recall(const cane::ini::Document& doc, const char* slot) {
    const auto* name = doc.find(slot, key);
    if (!name || *name != names[0]) return {};
    Settings native;
    for (const auto& f : cane::settings::sly3Schema()) {
        if (!displayKey(f)) continue;
        const auto* raw = doc.find(slot, f.key);
        if (!raw || !f.read(native, *raw) || f.write(native) != *raw) return {};
    }
    auto result = Profile::capture(native);
    if (!readLimits(doc, slot, result.extra)) return {};
    return result;
}

} // namespace sly3::quality
