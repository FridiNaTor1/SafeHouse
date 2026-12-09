#version 430 core
// SlyWater2: rewritten by hand from SlyWater2_V (RENDER.md "SlyWater2"): reflective water with two scrolling bump
// maps. The vertices are in world space (gvs_ViewProj). COLOR0 = gvs_VertRGB squared and the fresnel alpha;
// TEXCOORD0 = (uv through gvs_mUVXForm, fog, vertex red), TEXCOORD2 / 3 = the bump maps' uvs (gvs_vIndirectMtx1 / 2),
// TEXCOORD6 = (position, vertex alpha).
// Registers (this layer's numbering): c0-3 gvs_ViewProj, c4-5 gvs_mUVXForm, c8 gvs_vObjSpcCamPos, c9 gvs_vObjSpcCamDir,
// c12 gvs_vObjSpcPlaneN, c33 gvs_VertRGB, c36 / c37 gvs_vWaveParams0 / 1, c40 gvs_fresnelIntensity, c41-43 / c44-46
// gvs_vIndirectMtx1 / 2, c32 fog, c47 clip z.
#ifndef LIT
#define LIT 0
#endif
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColor;
layout(location = 3) in vec2 aUv0;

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
layout(location = 1) out vec4 vUvFog;    // uv, fog, vertex red
layout(location = 2) out vec2 vBump0;
layout(location = 3) out vec2 vBump1;
layout(location = 4) out vec4 vPos;      // position, vertex alpha
layout(location = 5) out vec2 vWakeUv;

void main()
{
    vec4 p = vec4(aPos, 1.0);
    vec4 clip = vec4(dot(p, VC(0)), dot(p, VC(1)), dot(p, VC(2)), dot(p, VC(3)));
    vec3 e = aPos - VC(8).xyz;
    bool extendedWater = AGL_FC(5).y != 0.0;
    float depth = dot(e, VC(9).xyz);
    float fade = 1.0 - clamp((depth - VC(36).w) / VC(37).w, 0.0, 1.0);
    if (extendedWater) {
        vec2 wave0 = VC(36).xy;
        vec2 wave1 = VC(37).xy;
        float displacement = wave0.y * sin(dot(p, VC(38)) * wave0.x + VC(36).z)
                           + wave1.y * sin(dot(p, VC(39)) * wave1.x + VC(37).z);
        clip += VC(35) * (displacement * aColor.b * fade);
    }
    gl_Position = vec4(clip.xy, clip.z * VC(47).x + clip.w * VC(47).y, clip.w);
    vec2 uv = aUv0.x * VC(4).xy + aUv0.y * VC(5).xy + VC(4).zw;
    float fog = clamp((clip.z - VC(32).x) * VC(32).y, 0.0, 1.0) * VC(32).w;
    vUvFog = vec4(uv, fog, aColor.r);
    // the fresnel alpha: the vertex green x intensity, raised by the fog and by the grazing angle to the water plane,
    // faded in with the depth along the camera's direction (gvs_vWaveParams0.w, 1 / gvs_vWaveParams1.w)
    float a = aColor.g * VC(40).x;
    a = fog * (1.0 - a) + a;
    if (!extendedWater)
        fade = 1.0 - clamp((-VC(36).w - depth) * (1.0 / VC(37).w), 0.0, 1.0);
    float g = 1.0 - abs(dot(normalize(e), VC(12).xyz));
    a = g * g * (1.0 - a) + a;
    a = fade * (a - 1.0) + 1.0;
    vec3 tint = VC(33).xyz;
    vec3 light = tint;
#if LIT
    if (AGL_FC(5).x != 0.0) {
        float lambert = clamp(dot(aNormal, VC(18).xyz), 0.0, 1.0);
        light = clamp(VC(16).xyz + lambert * VC(18).w * VC(17).xyz, 0.0, 1.0);
    }
#endif
    vColor = vec4(tint * light, a);
    vBump0 = aUv0.x * VC(41).xy + aUv0.y * VC(42).xy + VC(43).xy;
    vBump1 = aUv0.x * VC(44).xy + aUv0.y * VC(45).xy + VC(46).xy;
    vPos = vec4(aPos, aColor.a);
    vWakeUv = uv * VC(34).xy;
}
