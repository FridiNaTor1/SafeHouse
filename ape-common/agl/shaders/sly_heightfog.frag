#version 430 core
// SlyHeightFog, SlyHeightFog_W, SlyHeightFog_W_R (Sly 4), from the RSX programs: the sheet fades out where the scene
// behind it is near (the scene's depth, gDepthMapSampler): the distance between them / gps_vFogParams.x (at least
// .w); W: two warp lookups (gWarpSampler .w at the raw uv through gps_vIndirectMtx2, .z through gps_vIndirectMtx1,
// blended by gps_vFogParams.y) scale the alpha; R: the faded distance through the ramp (gRampSampler, lod .z).
// Registers (agl_families.cpp): fc0 (1 / near, 1 / far - 1 / near) for the depth texel, fc1 gps_vFogParams, fc6 the fog
// colour; c20-22 gps_vIndirectMtx1, c23-25 gps_vIndirectMtx2 (rows).
#ifndef W
#define W 0
#endif
#ifndef R
#define R 0
#endif
struct AglDraw { vec4 vc[48]; vec4 fc[8]; ivec4 info; };
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
uniform int uDraw;
vec4 VC(int i) { return draws[uDraw].vc[i]; }
vec4 FC(int i) { return draws[uDraw].fc[i]; }

uniform sampler2D uTex0;   // gDiffuseSampler
#if W
uniform sampler2D uTex1;   // gWarpSampler
#endif
#if R
uniform sampler2D uTex2;   // gRampSampler
#endif
uniform sampler2D uTex4;   // gDepthMapSampler: the scene's depth so far

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec3 vUvFog;
layout(location = 2) in vec2 vUv0;
layout(location = 3) in vec4 vClip;
layout(location = 0) out vec4 fragColor;

void main()
{
    float d = texelFetch(uTex4, ivec2(gl_FragCoord.xy), 0).r;
    float scene = 1.0 / (d * FC(0).y + FC(0).x);
    float t = max((scene - vClip.w) / FC(1).x, FC(1).w);
    vec4 c = texture(uTex0, vUvFog.xy) * vColor;
#if W
    float w2 = texture(uTex1, vUv0.x * VC(23).xy + vUv0.y * VC(24).xy + VC(25).xy).w;
    float w1 = texture(uTex1, vUv0.x * VC(20).xy + vUv0.y * VC(21).xy + VC(22).xy).z;
    float warp = w1 * FC(1).y + (w2 - w2 * FC(1).y);
#if R
    float a = textureLod(uTex2, vec2(clamp(t, 0.0, 1.0)), FC(1).z).x * warp;
#else
    float a = clamp(t * t, 0.0, 1.0) * warp;
#endif
#else
    float a = clamp(t * t, 0.0, 1.0);
#endif
    c.rgb = c.rgb + vUvFog.z * (FC(6).rgb - c.rgb);
    fragColor = vec4(c.rgb, c.a * a);
}
