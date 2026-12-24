#version 430 core
// SlyCharacter / SlyCharacterCollectible fragment programs: SlyCharacter, SlyCharacter_Lit, SlyCharacterPP_Lit,
// SlyCharacterPP_Lit_Spec. RENDER.md "SlyCharacter".
// a = diffuse alpha x vertex alpha is the reflection mask: colour = diffuse (1 - a gvParams.w) + env x a, then x the
// (lit) vertex colour; the output alpha is max(a, gfBlendAlpha.x) x gfBlendAlpha.y. The specular variant perturbs
// N with the normal map and adds each light's Blinn highlight, modulated by the specular map and gvParams.z.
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
#if SPEC
uniform sampler2D uTex2;   // gNormalSampler (TEXUNIT2)
uniform sampler2D uTex3;   // gSpecularSampler (TEXUNIT3)
#endif

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec3 vUvFog;
layout(location = 2) in vec2 vUvEnv;
#if LIT == 2
layout(location = 3) in vec3 vNormal;
layout(location = 4) in vec3 vPos;
#if SPEC
layout(location = 5) in vec3 vTangent;
layout(location = 6) in vec3 vBinormal;
#endif
#endif
layout(location = 0) out vec4 fragColor;

void main()
{
    vec4 t = texture(uTex0, vUvFog.xy);
    float a = t.a * vColor.a;
    float k = a * FC(0).w;   // (MUL_H H1.w, H0, {gvParams}: every SlyCharacter program, .x is the normal map's)
    vec3 env = texture(uTex1, vUvEnv).rgb;
    vec3 c = env * a + (t.rgb - t.rgb * k);
    vec3 col = vColor.rgb;
#if LIT == 2
    vec3 n = vNormal;
#if SPEC
    vec4 normalSample = texture(uTex2, vUvFog.xy);
    vec2 bump = vec2(normalSample.r * normalSample.a, normalSample.g) * 2.0 - 1.0;
    n = normalize(vNormal + FC(0).x * (bump.x * vTangent + bump.y * vBinormal));
    vec3 eye = normalize(FC(1).xyz - vPos);
    float gloss = FC(0).y;
    vec3 specular = vec3(0.0);
#endif
    float ndl = clamp(dot(n, VC(18).xyz), 0.0, 1.0);
    float dl = ndl * VC(18).w;
    col += clamp(dl * VC(17).xyz + VC(16).xyz, 0.0, 1.0);
#if SPEC
    float ndh = clamp(dot(normalize(eye + VC(18).xyz), n), 0.0, 1.0);
    specular += exp2(log2(ndh + 0.001) * gloss) * dl * VC(17).xyz;
    for (int i = 0; i < draws[uDraw].info.y; ++i)
    {
        int light = 19 + 3 * i;
        vec3 offset = VC(light).xyz - vPos;
        float distanceToLight = length(offset);
        vec3 direction = offset / max(distanceToLight, 1e-6);
        float attenuation = max((VC(light + 2).x - distanceToLight) * VC(light + 2).y, 0.0);
        float diffuse = clamp(dot(n, direction), 0.0, 1.0) * attenuation;
        col += clamp(diffuse * VC(light + 1).xyz, 0.0, 1.0);
        float halfDot = clamp(dot(n, normalize(eye + direction)), 0.0, 1.0);
        specular += exp2(log2(halfDot + 0.001) * gloss) * diffuse * VC(light + 1).xyz;
    }
#endif
#endif
    c *= col;
#if LIT == 2 && SPEC
    c += texture(uTex3, vUvFog.xy).rgb * (FC(0).z * specular);
#endif
    vec4 o = vec4(c, max(a, FC(2).x));
    o.rgb = o.rgb + vUvFog.z * (FC(6).rgb - o.rgb);
    o.a *= FC(2).y;
#ifndef NOKILL
    if (o.a <= FC(7).x) discard;
#endif
    fragColor = o;
}
