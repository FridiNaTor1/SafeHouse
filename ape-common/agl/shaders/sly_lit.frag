#version 430 core
// SlyProp, SlyTerrain, SlyPanorama: the fragment programs SlyProp(_Lit), SlyPropPP_Lit, SlyPropPP_Lit_Spec(_1..3),
// SlyPropPP_Lit_1..3 (normal-mapped with point lights) and the same-shaped SlyTerrain / SlyPanorama programs.
// RENDER.md "SlyProp". Registers: fc0 gvParams (x: normal-map strength, y: specular power, z: specular scale),
// fc1 gObjSpcEyePos, fc2 gfBlendAlpha (x: minimum alpha, y: alpha scale), fc6 the fog colour (gVecFogColor),
// fc7.x the alpha test reference (-1: off; the RSX's fixed-function alpha test, GREATER).
#ifndef LIT
#define LIT 0
#endif
#ifndef SPEC
#define SPEC 0
#endif
#ifndef WARP
#define WARP 0
#endif
// WARP 1: SlyTextureWarp (Sly 4): the diffuse at uv + (warp(buv0).zw - 0.5) x gvBumpParams.x + (warp(buv1).zw - 0.5)
// x gvBumpParams.y (fc1), the warp map in TEXUNIT1

struct AglDraw { vec4 vc[48]; vec4 fc[8]; ivec4 info; };
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
uniform int uDraw;
vec4 VC(int i) { return draws[uDraw].vc[i]; }
vec4 FC(int i) { return draws[uDraw].fc[i]; }

uniform sampler2D uTex0;   // gDiffuseSampler
#if LIT == 2
uniform sampler2D uTex1;   // gNormalSampler (TEXUNIT1)
#endif
#if SPEC
uniform sampler2D uTex2;   // gSpecularSampler (TEXUNIT2)
#endif
#if WARP
uniform sampler2D uTex1;   // txrSampler1 (TEXUNIT1): the warp map
layout(location = 2) in vec4 vWarpUv;
#endif

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec3 vUvFog;
#if LIT == 2
layout(location = 2) in vec3 vNormal;
layout(location = 3) in vec3 vPos;
layout(location = 4) in vec3 vTangent;
layout(location = 5) in vec3 vBinormal;
#endif
layout(location = 0) out vec4 fragColor;

void main()
{
#if WARP
    vec2 uvw = vUvFog.xy + (texture(uTex1, vWarpUv.xy).zw - 0.5) * FC(1).x;
    uvw += (texture(uTex1, vWarpUv.zw).zw - 0.5) * FC(1).y;
    vec4 t = texture(uTex0, uvw);
#else
    vec4 t = texture(uTex0, vUvFog.xy);
#endif
    vec4 c;
#if LIT == 2
    // per pixel (SlyPropPP_Lit*, SlyTerrainPP_Lit*): PP_Lit uses the interpolated normal; the variants with point
    // lights (_1.._3) or specular (_Spec) the normal map: X = 2 (r a) - 1, Y = 2 g - 1, N = normalize(n + (X T + Y B)
    // x gvParams.x). The directional light and the ambient saturated together; each point light (where its fall-off
    // (end - distance) x scale is above 0) adds N.Lp x fall-off x colour; all of it added to the vertex colour. _Spec:
    // Blinn per light, pow(N.H, gvParams.y) x the light's diffuse term x colour x gvParams.z x the specular map.
    int points = draws[uDraw].info.y;
    vec3 n = vNormal;
    if (SPEC == 1 || points > 0)
    {
        vec4 nm = texture(uTex1, vUvFog.xy);
        float nx = nm.r * nm.a * 2.0 - 1.0, ny = nm.g * 2.0 - 1.0;
        n = normalize(vNormal + (nx * vTangent + ny * vBinormal) * FC(0).x);
    }
    float ndl = clamp(dot(n, VC(18).xyz), 0.0, 1.0);
    vec3 light = clamp(ndl * VC(18).w * VC(17).xyz + VC(16).xyz, 0.0, 1.0);
#if SPEC
    vec3 e = normalize(FC(1).xyz - vPos);
    float ndh = clamp(dot(n, normalize(e + VC(18).xyz)), 0.0, 1.0);
    vec3 spec = exp2(log2(abs(ndh) + 0.001) * FC(0).y) * ndl * VC(18).w * VC(17).xyz;
#endif
    for (int i = 0; i < points; ++i)
    {
        vec3 d = VC(19 + 3 * i).xyz - vPos;
        float att = (VC(21 + 3 * i).x - length(d)) * VC(21 + 3 * i).y;
        if (att > 0.0)
        {
            vec3 l = normalize(d);
            float dif = clamp(dot(n, l), 0.0, 1.0) * att;
            light += dif * VC(20 + 3 * i).xyz;
#if SPEC
            float h = clamp(dot(n, normalize(e + l)), 0.0, 1.0);
            spec += exp2(log2(abs(h) + 0.001) * FC(0).y) * dif * VC(20 + 3 * i).xyz;
#endif
        }
    }
    vec3 col = vColor.rgb + light;
#if SPEC
    c = vec4(t.rgb * col + texture(uTex2, vUvFog.xy).rgb * spec * FC(0).z, t.a * vColor.a);
#else
    c = vec4(t.rgb * col, t.a * vColor.a);
#endif
#else
    c = t * vColor;
#endif
    c.a = max(c.a, FC(2).x);
    c.rgb = c.rgb + vUvFog.z * (FC(6).rgb - c.rgb);
    c.a *= FC(2).y;
#ifndef NOKILL
    if (c.a <= FC(7).x) discard;
#endif
    fragColor = c;
}
