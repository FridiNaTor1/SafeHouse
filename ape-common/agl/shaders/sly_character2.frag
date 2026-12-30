#version 430 core
// SlyCharacter2 and SlyCharacterFakeFur (FUR 1) fragment programs: SlyCharacter2 (unlit), SlyCharacter2PP_Lit(_1..3),
// SlyCharacter2PP_Lit_Nrm(_1..3) and the FakeFur programs of the same names. RENDER.md "SlyCharacter2".
// The game's character look: linear lighting with a falloff ramp (toon-like) and a rim, then a filmic tone curve.
//   diffuse (and fur) linearised: exp2(log2(|c| + 0.001) x 2.2)
//   N = normalize(n + (nx T + ny B) gvParams.x), normal map X = 2 (r a) - 1, Y = 2 g - 1 (NRM)
//   directional: ramp(N.L x 0.5 + 0.5, row 0) x intensity x colour x gps_vLightMultParams.y
//   point i: ramp(N.Lp x 0.5 + 0.5, row 1) x colour x (end - distance) / range, where that is above 0
//   ambient: (vertex colour (the ambient cube) + gvLightData[0]) x gps_vLightMultParams.x
//   rim: pow(|1 - saturate(n.V)| + 0.001, rim.w) x rim.rgb (n: the interpolated normal, V to the eye)
//   FUR: the fur map blended in by pow(|1 - saturate(n.V)| + 0.001, gps_vFurParams.x): c = d (1 + f (fur - 1))
//   colour = tone(c x light): x = max(c - 0.004, 0); x (6.2 x + 0.5) / (x (6.2 x + 1.7) + 0.06)
// Registers: fc0 gvParams, fc1 gObjSpcEyePos, fc2 gfBlendAlpha, fc3 gps_vRimParams, fc4 gps_vLightMultParams,
// fc5 gps_vFurParams, fc6 the fog colour, fc7.x the alpha test reference; lights c16-27 as every family.
// Textures: SlyCharacter2 0 diffuse, 1 falloff, 2 normal; FakeFur 0 diffuse, 1 fur, 2 falloff, 3 normal.
#ifndef LIT
#define LIT 0
#endif
#ifndef NRM
#define NRM 0
#endif
#ifndef FUR
#define FUR 0
#endif

struct AglDraw { vec4 vc[48]; vec4 fc[8]; ivec4 info; };
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
uniform int uDraw;
vec4 VC(int i) { return draws[uDraw].vc[i]; }
vec4 FC(int i) { return draws[uDraw].fc[i]; }

uniform sampler2D uTex0;   // gDiffuseSampler
uniform sampler2D uTex1;   // gFalloffSampler (SlyCharacter2) / gFurSampler (FakeFur)
uniform sampler2D uTex2;   // gNormalSampler (SlyCharacter2) / gFalloffSampler (FakeFur)
uniform sampler2D uTex3;   // gNormalSampler (FakeFur)

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec3 vUvFog;
layout(location = 2) in vec3 vNormal;
layout(location = 3) in vec3 vPos;
#if NRM
layout(location = 4) in vec3 vTangent;
layout(location = 5) in vec3 vBinormal;
#endif
layout(location = 0) out vec4 fragColor;

vec3 linear3(vec3 c) { return exp2(log2(abs(c) + vec3(0.001)) * 2.2); }
vec3 ramp(float u, float row)
{
#if FUR
    return texture(uTex2, vec2(u, row)).rgb;
#else
    return texture(uTex1, vec2(u, row)).rgb;
#endif
}

void main()
{
    vec4 t = texture(uTex0, vUvFog.xy);
    vec3 d = linear3(t.rgb);
    float da = t.a;
    vec3 n0 = vNormal;
    vec3 v = normalize(FC(1).xyz - vPos);
    float nv = clamp(dot(n0, v), 0.0, 1.0);
    float rimBase = log2(abs(1.0 - nv) + 0.001);
#if FUR
    vec4 f = texture(uTex1, vUvFog.xy);
    vec4 fl = vec4(linear3(f.rgb), f.a);
    float furAmount = exp2(rimBase * FC(5).x);
    vec4 dd = vec4(d, da);
    dd = furAmount * (fl * dd - dd) + dd;
    d = dd.rgb;
    da = dd.a;
#endif
#if LIT
#if NRM
#if FUR
    vec3 nm = texture(uTex3, vUvFog.xy).rgb;
    float nma = texture(uTex3, vUvFog.xy).a;
#else
    vec3 nm = texture(uTex2, vUvFog.xy).rgb;
    float nma = texture(uTex2, vUvFog.xy).a;
#endif
    float nx = nm.r * nma * 2.0 - 1.0, ny = nm.g * 2.0 - 1.0;
    vec3 n = normalize((nx * vTangent + ny * vBinormal) * FC(0).x + n0);
#else
    vec3 n = n0;
#endif
    vec3 light = ramp(clamp(dot(n, VC(18).xyz), 0.0, 1.0) * 0.5 + 0.5, 0.0) * VC(18).w * VC(17).xyz * FC(4).y;
    int points = draws[uDraw].info.y;
    for (int i = 0; i < points; ++i)
    {
        vec3 dp = VC(19 + 3 * i).xyz - vPos;
        float dist = length(dp);
        float att = (VC(21 + 3 * i).x - dist) * VC(21 + 3 * i).y;
        if (att > 0.0)
            light += att * ramp(clamp(dot(n, normalize(dp)), 0.0, 1.0) * 0.5 + 0.5, 1.0) * VC(20 + 3 * i).xyz;
    }
    light += (vColor.rgb + VC(16).xyz) * FC(4).x;
    light += exp2(rimBase * FC(3).w) * FC(3).rgb;
#else
    vec3 light = (vColor.rgb + VC(16).xyz) * FC(4).x;
#endif
    vec3 x = max(d * light - vec3(0.004), vec3(0.0));
    vec3 c = x * (6.2 * x + 0.5) / (x * (6.2 * x + 1.7) + 0.06);
    vec4 o = vec4(c, max(da * vColor.a, FC(2).x));
    o.rgb = o.rgb + vUvFog.z * (FC(6).rgb - o.rgb);
    o.a *= FC(2).y;
#ifndef NOKILL
    if (o.a <= FC(7).x) discard;
#endif
    fragColor = o;
}
