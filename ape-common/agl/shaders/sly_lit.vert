#version 430 core
// SlyProp, SlyTerrain, SlyPanorama (Bentley's Hackpack, rewritten by hand from the RSX programs SlyProp_V,
// SlyProp_Lit_V, SlyProp_Lit_1..3_V, SlyPropPP_Lit_V and the SlyTerrain / SlyPanorama programs of the same shape;
// Bentley-Release/notes/RENDER.md "SlyProp").
//   LIT 0: unlit           colour = vertex colour (x gvs_Color for SlyProp)
//   LIT 1: lit per vertex  colour = (vertex colour + ambient + directional + point lights) [x gvs_Color]
//   LIT 2: lit per pixel   the normal goes to the fragment program (PP)
//   PROP 1: SlyProp (gvs_Color c7 scales the colour); 0: SlyTerrain / SlyPanorama
// The UV transform (the _UVX programs) is always applied: with the identity form it is exact.
// Registers as the original numbers them (agl_internal.h DrawConstants): c0-3 gModelViewProj (rows), c4-5 gmUVXForm,
// c7 gvs_Color, c16 ambient, c17 directional colour, c18 direction (object space) + intensity, c19-27 three point
// lights (position, colour, attenuation end + 1 / range), c32 gVecFogParams, c47 the clip z conversion (RENDER.md).
#ifndef LIT
#define LIT 0
#endif
#ifndef PROP
#define PROP 0
#endif
#ifndef WARP
#define WARP 0
#endif
// WARP 1: SlyTextureWarp(_Lit)_V (Sly 4): two warp coordinates, the UV through gvIndirectMtx1 (c6-8) and 2 (c9-11)

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColor;
layout(location = 3) in vec2 aUv0;
layout(location = 5) in vec3 aTangent;
layout(location = 6) in vec3 aBinormal;

struct AglDraw { vec4 vc[48]; vec4 fc[8]; ivec4 info; };
#ifdef CANE_VTXTEX
// (platform/render/gl_vertex_storage.h: a driver with too few vertex-stage storage blocks: the same words as RGBA32UI
// texture buffers on unit 16 + the binding; an AglDraw is 57 texels)
layout(binding = 16) uniform highp usamplerBuffer caneAglDraws;
#else
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
#endif
uniform int uDraw;
#ifdef CANE_VTXTEX
vec4 AGL_VC(int i) { return uintBitsToFloat(texelFetch(caneAglDraws, uDraw * 57 + i)); }
vec4 AGL_FC(int i) { return uintBitsToFloat(texelFetch(caneAglDraws, uDraw * 57 + 48 + i)); }
ivec4 AGL_INFO() { return ivec4(texelFetch(caneAglDraws, uDraw * 57 + 56)); }
#else
vec4 AGL_VC(int i) { return draws[uDraw].vc[i]; }
vec4 AGL_FC(int i) { return draws[uDraw].fc[i]; }
ivec4 AGL_INFO() { return draws[uDraw].info; }
#endif
vec4 VC(int i) { return AGL_VC(i); }

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec3 vUvFog;   // TEXCOORD0: uv, fog amount
#if WARP
layout(location = 2) out vec4 vWarpUv;  // TEXCOORD1 / 2: buv0, buv1
#endif
#if LIT == 2
layout(location = 2) out vec3 vNormal;  // TEXCOORD1
layout(location = 3) out vec3 vPos;     // TEXCOORD4 (object space)
layout(location = 4) out vec3 vTangent;   // TEXCOORD2
layout(location = 5) out vec3 vBinormal;  // TEXCOORD3
#endif

void main()
{
    vec4 p = vec4(aPos, 1.0);
    float z = dot(p, VC(2));
    float w = dot(p, VC(3));
    gl_Position = vec4(dot(p, VC(0)), dot(p, VC(1)), z * VC(47).x + w * VC(47).y, w);
    // fog: saturate((clip z - start) * scale) * maximum
    float fog = clamp((z - VC(32).x) * VC(32).y, 0.0, 1.0) * VC(32).w;
    vec2 uv = aUv0.x * VC(4).xy + aUv0.y * VC(5).xy + VC(4).zw;
    vUvFog = vec3(uv, fog);
#if WARP
    vWarpUv = vec4(uv.x * VC(6).xy + uv.y * VC(7).xy + VC(8).xy, uv.x * VC(9).xy + uv.y * VC(10).xy + VC(11).xy);
#endif
    vec3 col = aColor.rgb;
#if LIT == 1
    // the directional light: saturate(saturate(N.L) * intensity * colour)
    float ndl = clamp(dot(aNormal, VC(18).xyz), 0.0, 1.0);
    vec3 light = VC(16).xyz;
    int points = AGL_INFO().y;
    if (points > 0)
    {
        for (int i = 0; i < points; ++i)
        {
            vec3 d = VC(19 + 3 * i).xyz - aPos;
            float rs = inversesqrt(dot(d, d));
            float att = max((VC(21 + 3 * i).x - 1.0 / rs) * VC(21 + 3 * i).y, 0.0);
            light += clamp(clamp(dot(aNormal, d * rs), 0.0, 1.0) * att * VC(20 + 3 * i).xyz, 0.0, 1.0);
        }
        light += clamp(ndl * max(VC(18).w, 0.0) * VC(17).xyz, 0.0, 1.0);
    }
    else
        light += clamp(ndl * VC(18).w * VC(17).xyz, 0.0, 1.0);
    col += light;
#elif LIT == 2
    vNormal = aNormal;
    vPos = aPos;
    vTangent = aTangent;
    vBinormal = aBinormal;
#endif
#if PROP
    col *= VC(7).xyz;
#endif
    // (COLOR0 is clamped to 0..1 by the RSX's colour interpolator)
    vColor = clamp(vec4(col, aColor.a), 0.0, 1.0);
}
