#version 430 core
// SlyCharacterEye: rewritten by hand from SlyCharacterEye_V / _Lit_V (+ _SK) (RENDER.md "SlyCharacterEye").
// A projected iris: gmUVProjMtx (c4-7) projects the object position into the iris texture (TEXCOORD0, 4D); the upper
// and lower eyelids are projected by gmUVEyelidProjMtx (c9-12), offset by gfEyelidParams.x / .y (c13), rotated about
// gfEyelidPivots (c14) by gfEyelidUpperRot / LowerRot (c33-35 / c36-38): the blink. The colour: vertex colour x
// max(N . gUVProjDir (c8), 0) (unlit), + ambient + directional (LIT).
#ifndef LIT
#define LIT 0
#endif
#ifndef SKIN
#define SKIN 0
#endif
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColor;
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
layout(location = 1) out vec4 vUvProj;
layout(location = 2) out vec4 vUvUpper;
layout(location = 3) out vec4 vUvLower;
layout(location = 4) out vec3 vPos;

void main()
{
    vec3 pos = aPos, nrm = aNormal;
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
#endif
    vec4 p = vec4(pos, 1.0);
    float z = dot(p, VC(2));
    float w = dot(p, VC(3));
    gl_Position = vec4(dot(p, VC(0)), dot(p, VC(1)), z * VC(47).x + w * VC(47).y, w);
    vPos = pos;
    vUvProj = vec4(dot(p, VC(4)), dot(p, VC(5)), dot(p, VC(6)), dot(p, VC(7)));
    float lu = dot(p, VC(9)), lv = dot(p, VC(10));
    float lz = dot(p, VC(11)), lw = dot(p, VC(12));
    vec2 up = vec2(lu, lv - VC(13).x + 0.5) - VC(14).xy;
    vec2 lo = vec2(lu, lv + VC(13).y - 0.5) - VC(14).zw;
    vUvUpper = vec4(VC(14).xy + vec2(up.x * VC(33).x + up.y * VC(33).y, up.x * VC(34).x + up.y * VC(34).y), lz, lw);
    vUvLower = vec4(VC(14).zw + vec2(lo.x * VC(36).x + lo.y * VC(36).y, lo.x * VC(37).x + lo.y * VC(37).y), lz, lw);
#if LIT
    vec3 col = aColor.rgb + VC(16).xyz + clamp(clamp(dot(nrm, VC(18).xyz), 0.0, 1.0) * VC(18).w * VC(17).xyz, 0.0, 1.0);
    vColor = clamp(vec4(col * max(dot(nrm, VC(8).xyz), 0.0), aColor.a), 0.0, 1.0);
#else
    vColor = clamp(vec4(aColor.rgb * max(dot(nrm, VC(8).xyz), 0.0), aColor.a), 0.0, 1.0);
#endif
}
