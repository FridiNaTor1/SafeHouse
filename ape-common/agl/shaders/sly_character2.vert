#version 430 core
// SlyCharacter2 and SlyCharacterFakeFur (FUR 1): rewritten by hand from SlyCharacter2_V / _Lit_V / _Lit_Nrm_V (+ _SK)
// and SlyCharacterFakeFur_V / _Lit_V / _Lit_Nrm_V (+ _SK). RENDER.md "SlyCharacter2", "SlyCharacterFakeFur".
// The vertex stage lights nothing but the ambient cube: the world-space normal's squared components weight the six
// faces (-x +x -y +y -z +z) of gvs_ambientCube; the rest (directional, point lights, rim) is per pixel.
// Registers (this layer's numbering for both families; the originals put FakeFur's one register later):
// c0-3 gModelViewProj, c4-5 gmUVXForm, c6-9 gvs_worldMatrix (rows), c10-15 gvs_ambientCube, c32 fog, c47 clip z.
#ifndef LIT
#define LIT 0
#endif
#ifndef SKIN
#define SKIN 0
#endif
#ifndef NRM
#define NRM 0
#endif

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColor;
layout(location = 3) in vec2 aUv0;
layout(location = 5) in vec3 aTangent;
layout(location = 6) in vec3 aBinormal;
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
layout(location = 2) out vec3 vNormal;    // TEXCOORD1 (object space)
layout(location = 3) out vec3 vPos;       // TEXCOORD4 (object space)
#if NRM
layout(location = 4) out vec3 vTangent;   // TEXCOORD2
layout(location = 5) out vec3 vBinormal;  // TEXCOORD3
#endif

void main()
{
    vec3 pos = aPos, nrm = aNormal;
#if NRM
    vec3 tan = aTangent, bin = aBinormal;
#endif
#if SKIN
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
#if NRM
    tan = vec3(dot(r0.xyz, aTangent), dot(r1.xyz, aTangent), dot(r2.xyz, aTangent));
    bin = vec3(dot(r0.xyz, aBinormal), dot(r1.xyz, aBinormal), dot(r2.xyz, aBinormal));
#endif
#endif
    vec4 p = vec4(pos, 1.0);
    float z = dot(p, VC(2));
    float w = dot(p, VC(3));
    gl_Position = vec4(dot(p, VC(0)), dot(p, VC(1)), z * VC(47).x + w * VC(47).y, w);
    float fog = clamp((z - VC(32).x) * VC(32).y, 0.0, 1.0) * VC(32).w;
    vUvFog = vec3(aUv0.x * VC(4).xy + aUv0.y * VC(5).xy + VC(4).zw, fog);
    vNormal = nrm;
    vPos = pos;
#if NRM
    vTangent = tan;
    vBinormal = bin;
#endif
#if LIT
    // the ambient cube: negative components weight faces 0 / 2 / 4, positive ones 1 / 3 / 5 (squared)
    vec3 n = vec3(dot(nrm, VC(6).xyz), dot(nrm, VC(7).xyz), dot(nrm, VC(8).xyz));
    vec3 neg = vec3(lessThan(n, vec3(0.0)));
    vec3 sq = n * n;
    vec3 a = neg * sq, b = (vec3(1.0) - neg) * sq;
    vec3 cube = a.y * VC(12).xyz + a.x * VC(10).xyz + a.z * VC(14).xyz + b.x * VC(11).xyz + b.y * VC(13).xyz + b.z * VC(15).xyz;
    vColor = vec4(clamp(cube, 0.0, 1.0), clamp(aColor.a, 0.0, 1.0));
#else
    vColor = clamp(aColor, 0.0, 1.0);
#endif
}
