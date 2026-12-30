#pragma once

// Host-only, opt-in measurement on a pinned view, following studioLighting.
// Render to linear UNORM8 with no blend, dither, MSAA, scaling or colour
// conversion. Keep the resolved depth, light block and UVs fixed for all
// batches. Slot first + i is bit (i % 8) of RGB channel (i / 8).
namespace slyforge::packs {
inline constexpr auto studioCoverage = R"GLSL(
vec3 caneCoverage(vec2 uv) {
    int first=int(canePassData[3].w);
    if(first<0 || first>=sfLightCount() || first%24!=0) return vec3(0.);
#ifdef CANE_LAMP_MASK
    // Same tile filtering, surface normal and visibility computation as
    // Local. The shadow probe counts blocked lights even at zero visibility.
    if(int(canePassData[0].x)==97) first=-2;
#endif
    vec3 p,n;
    if(canePassData[3].x>.5) {
        p=caneFixtureSurface(uv);
        n=vec3(0,0,1);
    } else {
        if(sfDepth(uv)<=.000001) return vec3(0.);
        p=sfWorld(uv);
        n=sfNormalAt(uv,p);
        if(dot(n,n)<.95) return vec3(0.);
    }
    vec3 spec,fog;
    uint hits;
    // Operation 18 measures positive irradiance after shadow attenuation.
    // Fog, view-dependent highlights and display transfer are excluded.
    caneLocalMasked(uv,p,n,spec,fog,first,hits);
    return vec3(uvec3(hits,hits>>8u,hits>>16u)&uvec3(255u))/255.;
}
)GLSL";
} // namespace slyforge::packs
