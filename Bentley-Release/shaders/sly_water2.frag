#version 430 core
// SlyWater2 fragment program: the bump normal from the two maps' z / w channels ((value - 0.5) x gps_vBumpParams.x /
// .y), a sphere-mapped reflection of the eye vector about it (x gps_vIntensities.x), the diffuse map distorted by the
// bumps, x the vertex colour; fogged by the vertex stage's amount. Registers: fc0 gps_vBumpParams, fc2 gObjSpcEyePos,
// fc4 gps_vIntensities, fc6 the fog colour. Textures: 0 diffuse, 1 bump, 3 reflection.
#ifndef LIT
#define LIT 0
#endif
struct AglDraw { vec4 vc[48]; vec4 fc[8]; ivec4 info; };
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
uniform int uDraw;
vec4 FC(int i) { return draws[uDraw].fc[i]; }
uniform sampler2D uTex0;   // gDiffuseSampler
uniform sampler2D uTex1;   // gBumpSampler
uniform sampler2D uTex3;   // gReflectionSampler
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec4 vUvFog;
layout(location = 2) in vec2 vBump0;
layout(location = 3) in vec2 vBump1;
layout(location = 4) in vec4 vPos;
layout(location = 0) out vec4 fragColor;
void main()
{
    vec2 b0 = texture(uTex1, vBump0).zw - 0.5;
    vec2 b1 = texture(uTex1, vBump1).wz - 0.5;
    vec2 s0 = b0 * FC(0).x, s1 = b1 * FC(0).y;
    vec2 h = (s0 + s1) * 0.5;
    vec2 sum = s0 + s1;
    vec3 v = normalize(vPos.xyz - FC(2).xyz);
    float q = 1.0 - dot(h, h);
    vec3 n = vec3(h.x, abs(q) * inversesqrt(abs(q)), h.y);
    vec3 r = v - n * (2.0 * dot(n, v));
    vec4 d = texture(uTex0, vUvFog.xy + sum);
    vec2 ruv = vec2(0.5) - r.xz / (r.y * 2.0 + 2.0);
    vec3 refl = texture(uTex3, ruv).rgb * FC(4).x;
    vec3 c = d.rgb * refl * vColor.rgb;
    c = c + vUvFog.z * (FC(6).rgb - c);
    fragColor = vec4(c, d.a * vPos.w);
}
