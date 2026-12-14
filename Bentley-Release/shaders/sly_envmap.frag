#version 430 core
// SlyEnvMap fragment programs: SlyEnvMap, SlyEnvMap_Lit, SlyEnvMapPP_Lit(_1.._3), SlyEnvMapPP_Lit_Spec(_1.._3)
// (RENDER.md "SlyEnvMap"). The vertex alpha a selects the reflection by gfBlendAlpha.z (z = 1: a masks it, 0: the
// diffuse alpha alone):
//   mask = diffuse alpha x (a + (1 - a) z); colour = diffuse (1 - mask gvParams.w) + env x mask, x the lit vertex colour;
//   alpha = gfBlendAlpha.y (1 + z (a - 1)). Registers (this family's own numbering): fc0 gvParams, fc1 gfBlendAlpha,
// fc6 the fog colour, fc7.x the alpha test reference.
// Per pixel (LIT 2, hp-glass from the RSX programs): the reflection per pixel, R = 2 (V.N) N - V; the variants with
// point lights (_1.._3, with or without _Spec) read the normal map (X = 2 (r a) - 1, Y = 2 g - 1, N = normalize(n + (X T +
// Y B) gvParams.x)), PP_Lit / PP_Lit_Spec keep the interpolated normal (unnormalised, as the RSX reads TEXCOORD2).
// The directional light: saturate(N.L x intensity x colour + ambient) (PP_Lit_1.._3: with the interpolated normal);
// the point lights saturate(sum of saturate(N.Lp) x max(fall-off, 0) x colour); _Spec adds Blinn terms pow(saturate(N.H),
// gvParams.y) x the light's diffuse factor x colour x gvParams.z (where the fall-off is above 0), x the specular map,
// to the colour BEFORE it is multiplied by the lit colour (SlyEnvMapPP_Lit_Spec*.fpo: MAD H1, spec, H4, H3; MUL H0, H1, H0).
#ifndef LIT
#define LIT 0
#endif
#ifndef SPEC
#define SPEC 0
#endif

struct AglDraw { vec4 vc[48]; vec4 fc[8]; ivec4 info; };
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
uniform int uDraw;
vec4 VC(int i) { return draws[uDraw].vc[i]; }
vec4 FC(int i) { return draws[uDraw].fc[i]; }

uniform sampler2D uTex0;   // gDiffuseSampler
uniform sampler2D uTex1;   // gEnvMapSampler
#if LIT == 2
uniform sampler2D uTex2;   // gNormalSampler
#endif
#if SPEC
uniform sampler2D uTex3;   // gSpecularSampler
#endif

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec3 vUvFog;
layout(location = 2) in vec2 vUvEnv;
#if LIT == 2
layout(location = 3) in vec3 vNormal;
layout(location = 4) in vec3 vPos;
layout(location = 5) in vec3 vTangent;
layout(location = 6) in vec3 vBinormal;
#endif
layout(location = 0) out vec4 fragColor;

void main()
{
    float a = vColor.a;
    float z = FC(1).z;
    float mask0 = a + (z - a * z);
    vec4 t = texture(uTex0, vUvFog.xy);
    float mask = t.a * mask0;
    float k = mask * FC(0).w;   // (SlyEnvMap*.fpo: MUL_H H2.w, H0, {gvParams}: the w component, 1 for the materials
                                // with envMapBlendMode 2 (C8e6c70::vf08): the reflection replaces the diffuse there;
                                // x was the diffuse weight 1.0 that blanked Mat_SlyEnvTankBarrier's pink)
    vec3 col = vColor.rgb;
#if LIT == 2
    int points = draws[uDraw].info.y;
    vec3 n = vNormal;
    vec3 v = normalize(VC(10).xyz - vPos);   // gObjSpcEyePos (= gvObjSpcCamPos)
    bool nrm = points > 0;   // (PP_Lit_Spec without point lights reads no normal map either)
    if (nrm)
    {
        vec4 nm = texture(uTex2, vUvFog.xy);
        float nx = nm.r * nm.a * 2.0 - 1.0, ny = nm.g * 2.0 - 1.0;
        n = normalize(vNormal + (nx * vTangent + ny * vBinormal) * FC(0).x);
    }
    vec3 r = n * (2.0 * dot(v, n)) - v;
    vec2 uvEnv = vec2(0.5 + 0.5 * dot(r, VC(7).xyz), 0.5 - 0.5 * dot(r, VC(8).xyz));
    vec3 env = texture(uTex1, uvEnv).rgb;
    // (PP_Lit_1.._3 light the directional term with the interpolated normal, the _Spec ones with N)
    vec3 nd = SPEC == 1 ? n : vNormal;
    float ndl = clamp(dot(nd, VC(18).xyz), 0.0, 1.0);
    vec3 light = clamp(ndl * VC(18).w * VC(17).xyz + VC(16).xyz, 0.0, 1.0);
#if SPEC
    float ndh = clamp(dot(n, normalize(v + VC(18).xyz)), 0.0, 1.0);
    vec3 spec = exp2(log2(abs(ndh) + 0.001) * FC(0).y) * ndl * VC(18).w * VC(17).xyz;
#endif
    vec3 pts = vec3(0.0);   // (the point lights' diffuse terms are saturated together: SlyEnvMapPP_Lit_2.fpo MAD_H_SAT)
    for (int i = 0; i < points; ++i)
    {
        vec3 d = VC(19 + 3 * i).xyz - vPos;
        float att = (VC(21 + 3 * i).x - length(d)) * VC(21 + 3 * i).y;
        vec3 l = normalize(d);
        float dif = clamp(dot(n, l), 0.0, 1.0) * max(att, 0.0);
        pts += dif * VC(20 + 3 * i).xyz;
#if SPEC
        if (att > 0.0)
        {
            float h = clamp(dot(n, normalize(v + l)), 0.0, 1.0);
            spec += exp2(log2(abs(h) + 0.001) * FC(0).y) * dif * VC(20 + 3 * i).xyz;
        }
#endif
    }
    col += light + clamp(pts, 0.0, 1.0);
#else
    vec3 env = texture(uTex1, vUvEnv).rgb;
#endif
    vec3 c = env * mask + (t.rgb - t.rgb * k);
#if SPEC
    c += texture(uTex3, vUvFog.xy).rgb * spec * FC(0).z;
#endif
    c *= col;
    float oa = (a * z - z) * FC(1).y + FC(1).y;
    vec4 o = vec4(c + vUvFog.z * (FC(6).rgb - c), oa);
#ifndef NOKILL
    if (o.a <= FC(7).x) discard;
#endif
    fragColor = o;
}
