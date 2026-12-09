#version 430 core
// SlyCharacter and SlyCharacterCollectible (the same programs): rewritten by hand from SlyCharacter_V / _SK_V,
// SlyCharacter_Lit_V / _Lit_1.._3_V (+ _SK), SlyCharacterPP_Lit_V (+ _SK). RENDER.md "SlyCharacter".
// A textured, lit surface with a sphere-mapped environment reflection: the reflection of the eye vector about the
// normal, in object space, turned into the camera's x / y (gmObjToCam rows c7, c8) -> uv1 = (1 + Rx, 1 - Ry) / 2.
//   LIT 0 / 1 / 2 (unlit, per vertex, per pixel), SKIN (gmBones: 3 rows per bone, in the bone buffer)
// Registers: c0-3 gModelViewProj, c4-5 gmUVXForm, c7-9 gmObjToCam, c10 gvObjSpcCamPos, c16-27 lights, c32 fog,
// c47 the clip z conversion.
#ifndef LIT
#define LIT 0
#endif
#ifndef SKIN
#define SKIN 0
#endif
#ifndef SPEC
#define SPEC 0
#endif

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColor;
layout(location = 3) in vec2 aUv0;
#if SPEC
layout(location = 5) in vec3 aTangent;
layout(location = 6) in vec3 aBinormal;
#endif
layout(location = 7) in vec4 aBoneIdx;
layout(location = 8) in vec4 aBoneWgt;

struct AglDraw { vec4 vc[48]; vec4 fc[8]; ivec4 info; };
#ifdef CANE_VTXTEX
// (platform/render/gl_vertex_storage.h: a driver with too few vertex-stage storage blocks: the same words as RGBA32UI
// texture buffers on unit 16 + the binding; an AglDraw is 57 texels)
layout(binding = 16) uniform highp usamplerBuffer caneAglDraws;
layout(binding = 17) uniform highp usamplerBuffer caneAglBones;
#else
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
layout(std430, binding = 1) readonly buffer AglBones { vec4 bones[]; };
#endif
uniform int uDraw;
#ifdef CANE_VTXTEX
vec4 AGL_VC(int i) { return uintBitsToFloat(texelFetch(caneAglDraws, uDraw * 57 + i)); }
vec4 AGL_FC(int i) { return uintBitsToFloat(texelFetch(caneAglDraws, uDraw * 57 + 48 + i)); }
ivec4 AGL_INFO() { return ivec4(texelFetch(caneAglDraws, uDraw * 57 + 56)); }
vec4 AGL_BONE(int i) { return uintBitsToFloat(texelFetch(caneAglBones, i)); }
#else
vec4 AGL_VC(int i) { return draws[uDraw].vc[i]; }
vec4 AGL_FC(int i) { return draws[uDraw].fc[i]; }
ivec4 AGL_INFO() { return draws[uDraw].info; }
vec4 AGL_BONE(int i) { return bones[i]; }
#endif
vec4 VC(int i) { return AGL_VC(i); }

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec3 vUvFog;
layout(location = 2) out vec2 vUvEnv;
#if LIT == 2
layout(location = 3) out vec3 vNormal;
layout(location = 4) out vec3 vPos;
#if SPEC
layout(location = 5) out vec3 vTangent;
layout(location = 6) out vec3 vBinormal;
#endif
#endif

void main()
{
    vec3 pos = aPos, nrm = aNormal;
#if SPEC
    vec3 tangent = aTangent, binormal = aBinormal;
#endif
#if SKIN
    // sum of weight x bone (3x4 rows), the weights as given (they sum to 1)
    int base = AGL_INFO().x;
    vec4 r0 = vec4(0.0), r1 = vec4(0.0), r2 = vec4(0.0);
    for (int k = 0; k < 4; ++k)
    {
        int b = base + 3 * int(aBoneIdx[k]);
        r0 += aBoneWgt[k] * AGL_BONE(b);
        r1 += aBoneWgt[k] * AGL_BONE(b + 1);
        r2 += aBoneWgt[k] * AGL_BONE(b + 2);
    }
    vec4 p0 = vec4(aPos, 1.0);
    pos = vec3(dot(p0, r0), dot(p0, r1), dot(p0, r2));
    nrm = vec3(dot(r0.xyz, aNormal), dot(r1.xyz, aNormal), dot(r2.xyz, aNormal));
#if SPEC
    tangent = vec3(dot(r0.xyz, aTangent), dot(r1.xyz, aTangent), dot(r2.xyz, aTangent));
    binormal = vec3(dot(r0.xyz, aBinormal), dot(r1.xyz, aBinormal), dot(r2.xyz, aBinormal));
#endif
#endif
    vec4 p = vec4(pos, 1.0);
    float z = dot(p, VC(2));
    float w = dot(p, VC(3));
    gl_Position = vec4(dot(p, VC(0)), dot(p, VC(1)), z * VC(47).x + w * VC(47).y, w);
    float fog = clamp((z - VC(32).x) * VC(32).y, 0.0, 1.0) * VC(32).w;
    vUvFog = vec3(aUv0.x * VC(4).xy + aUv0.y * VC(5).xy + VC(4).zw, fog);
    // the sphere map: R = 2 (N.V) N - V, V the unit vector to the eye (object space)
    vec3 v = VC(10).xyz - pos;
    v *= inversesqrt(dot(v, v));
    vec3 r = nrm * dot(nrm, v) * 2.0 - v;
    vUvEnv = vec2(1.0 + dot(r, VC(7).xyz), 1.0 - dot(r, VC(8).xyz)) * 0.5;
    vec3 col = aColor.rgb;
#if LIT == 1
    float ndl = clamp(dot(nrm, VC(18).xyz), 0.0, 1.0);
    vec3 light = VC(16).xyz;
    int points = AGL_INFO().y;
    if (points > 0)
    {
        for (int i = 0; i < points; ++i)
        {
            vec3 d = VC(19 + 3 * i).xyz - pos;
            float rs = inversesqrt(dot(d, d));
            float att = max((VC(21 + 3 * i).x - 1.0 / rs) * VC(21 + 3 * i).y, 0.0);
            light += clamp(clamp(dot(nrm, d * rs), 0.0, 1.0) * att * VC(20 + 3 * i).xyz, 0.0, 1.0);
        }
        light += clamp(ndl * max(VC(18).w, 0.0) * VC(17).xyz, 0.0, 1.0);
    }
    else
        light += clamp(ndl * VC(18).w * VC(17).xyz, 0.0, 1.0);
    col += light;
#elif LIT == 2
    vNormal = nrm;
    vPos = pos;
#if SPEC
    vTangent = tangent;
    vBinormal = binormal;
#endif
#endif
    vColor = clamp(vec4(col, aColor.a), 0.0, 1.0);
}
