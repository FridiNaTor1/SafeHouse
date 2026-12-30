#pragma once

#include <algorithm>
#include <cmath>

namespace slyforge::packs::studioMaterial {

// Set on the render thread only, after the v2 program has been accepted.
// The ordinary pack controls and graphics limits still own PBR and height.
struct Settings {
    float ggx{}, oren{}, relief{}, shadow{}, specular{}, scale{1.f}, wet{};
};
inline Settings active{};
struct Direction { float strength{},azimuth{},elevation{}; bool moon{}; };
inline thread_local Direction key{};
inline void clear() noexcept { active = {}; key = {}; }

inline void set(float strength, float ggx, float oren, float relief, float shadow, float specular,
                float scale=1.f, float wet=0.f) noexcept {
    auto unit = [](float x) { return std::isfinite(x) ? std::clamp(x, 0.f, 1.f) : 0.f; };
    const float s = unit(strength);
    active = {s * unit(ggx), s * unit(oren), s * unit(relief), s * unit(shadow), s * unit(specular),
              1.f - s * (1.f - (std::isfinite(scale)?unit(scale):1.f)), s * unit(wet)};
}

// Two unorm10 controls in one exactly representable binary32 fraction.
// The CPU and glob.frag share this encoding. No draw-state flags are stolen.
inline float pair(float first, float second) noexcept {
    auto code = [](float x) { return static_cast<unsigned>(x * 1023.f + .5f); };
    return float(code(first) + 1024u * code(second)) / 1048576.f;
}

// Only an authored, single-layer resource atlas has an unused white base
// multiplier. The tag lives in [-3,-2] in that record. Its alpha stays 1.
// Never pass guest, palette, luma, untextured or ordinary records here.
template <typename Vec4>
inline bool apply(Vec4& color, int pbr, float heightScale) noexcept {
    const bool lit = pbr > 0;
    const bool raised = heightScale > 0.f;
    const float ggx = lit ? active.ggx : 0.f;
    const float surface = pair(lit ? active.oren : 0.f, raised ? active.relief : 0.f);
    const float light = pair(lit && raised ? active.shadow : 0.f, lit ? active.specular : 0.f);
    if (ggx == 0.f && surface == 0.f && light == 0.f) return false;
    color.x = -2.f - ggx;
    color.y = surface;
    color.z = light;
    return true;
}


// Paired CLUT draws keep their lamp vector and multiplier contract. The
// multiplier is constant 1/128. Its negative replacement is an exact 24-bit
// integer, decoded only on paired atlas draws. An untagged record is unchanged.
// Only these tiles use the fourth surface component for a small edge mask
// instead of emissive intensity. Keep the annotation sign and both axis bits.
template <typename Vec4>
inline bool applyPair(Vec4& layout, Vec4& params, int pbr, float heightScale,
                      bool skyReady=false) noexcept {
    const bool lit=pbr>0, raised=heightScale>0.f;
    auto q=[](float x,unsigned end) {
        return unsigned(std::clamp(x,0.f,1.f)*float(end)+.5f);
    };
    const auto lighting=lit ? (q(active.ggx,255) | q(active.oren,255)<<8u |
                               q(active.specular,255)<<16u) : 0u;
    const auto surface=(raised?q(active.relief,255):0u) |
                       (raised&&lit?q(active.shadow,255)<<8u:0u) |
                       (lit?q(active.wet,63)<<16u:0u);
    if(!(lighting||surface)) return false;
    layout.w=-float(1u+lighting);
    // tileAxes="xy" marks a fully repeating tile with a negative 4.
    // With detail bits present, keep the integer below 4 for binary32
    // precision. Without detail, retain -4 rather than emitting -0.
    const bool annotated=params.w<0.f;
    const auto edge=annotated ? unsigned(-params.w)&(surface ? 3u : 7u) : 0u;
    params.w=(annotated?-1.f:1.f)*(float(edge)+float(surface)/4194304.f);
    if(lit && key.strength>0.f) {
        // Material metal/roughness use 12 bits each. A negative metal flag
        // selects the directional key. Keep the lamp location unmodified.
        const auto az=unsigned(std::clamp(key.azimuth,-180.f,180.f)+180.5f);
        const auto el=unsigned(std::clamp(key.elevation,-12.f,90.f)+12.5f);
        // Bits 0..11 metal, 12..20 azimuth (0..360), 21 moon. The
        // resulting integer including the tag fits exactly in binary32.
        const unsigned moon=(skyReady && key.moon) ? (1u<<21u) : 0u;
        params.x=-float(1u+(q(params.x,4095) | az<<12u | moon));
        params.y=float(q(params.y,4095) | el<<12u | q(key.strength,31)<<19u);
    }
    return true;
}
} // namespace slyforge::packs::studioMaterial
