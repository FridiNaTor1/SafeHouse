#pragma once

#include "../../Sly3-Release/graphics_material.h"
#include "../../Sly3-Release/graphics_studio.h"

namespace sly3::quality::test {

// The same low bits reach both palette passes, camera distances inclusive.
constexpr bool materialRecordChecks() {
    for (const float height : {0.f, .001f, .05f, .12f}) {
        const auto legacy = 1u | (static_cast<unsigned>(height * 65536.f + .5f) << 1u);
        if (materialWord(height, 0, 100) != legacy) return false;
        for (const int cm : {200, 250, 1000, 7950, 8000}) {
            for (const int fade : {5, 25, 50, 64, 99, 100}) {
                const auto word = materialWord(height, cm, fade);
                if ((word & 0x1ffffu) != legacy || materialHeight(word) != legacy >> 1u) return false;
                if (!height) {
                    if (word != 1u) return false;
                } else if (((word >> 17u) & 255u) * 50u != unsigned(cm) || word >> 25u != unsigned(fade)) {
                    return false;
                }
            }
        }
    }
    return materialWord(-1.f, 1000, 25) == 1u &&
           materialWord(.12f, 1, 0) == materialWord(.12f, 200, 5) &&
           materialWord(1.f, 9000, 101) == materialWord(.12f, 8000, 100);
}
static_assert(materialRecordChecks());

constexpr bool studioLimitChecks() {
    auto p = policy(Mode::Custom);
    p.ao = 25;
    p.ssr = 50;
    p.fog = p.clouds = p.foam = p.reflections = 75;
    if (studioLimits(Mode::Custom, p).enabled) return false;
    p.v2Limits = 1;
    for (const auto mode : {Mode::Low, Mode::Medium, Mode::High, Mode::Ultra, Mode::Cinematic}) {
        if (studioLimits(mode, p).enabled) return false;
    }
    const auto c = studioLimits(Mode::Custom, p);
    if (!c.enabled || !c.water ||
        c.apply("aoStrength", .9f) != .25f || c.apply("ssrStrength", 1.f) != .5f ||
        c.apply("airHaze", 3.f) != 1.5f || c.apply("airFog", 6.f) != 3.f ||
        c.apply("cloudDensity", 8.f) != 4.f || c.apply("waterReflection", .8f) != .5f ||
        c.apply("waterFoam", .9f) != .5f || c.apply("waterFoam", .1f) != .1f) return false;
    p.water = p.ao = p.ssr = p.fog = p.clouds = 0;
    const auto off = studioLimits(Mode::Custom, p);
    if (off.water || off.apply("waterWorld", 1.f) || off.apply("waterFoam", .2f) ||
        off.apply("airHaze", 1.f) || off.apply("airFog", 1.f) || off.apply("cloudDensity", 2.f) ||
        off.apply("aoStrength", 1.f) || off.apply("ssrStrength", 1.f)) return false;
    if (off.apply("ssrIndirect", .75f) != .75f || off.apply("worldSpecular", .8f) != .8f ||
        off.apply("contact", .5f) != .5f || off.apply("gradeExposure", -1.f) != -1.f) return false;
    // Neither the default policy nor unbounded explicit controls modify
    // a valid value. Exercise the generated contract, including future keys.
    auto all = policy(Mode::Custom);
    all.v2Limits = 1;
    const auto open = studioLimits(Mode::Custom, all);
    for (const auto& entry : slyforge::packs::contract::parameters) {
        for (const float v : {float(entry.low), float(entry.initial), float(entry.high)}) {
            if (open.apply(entry.id, v) != v || StudioLimits{}.apply(entry.id, v) != v) return false;
        }
    }
    return true;
}
static_assert(studioLimitChecks());

} // namespace sly3::quality::test
