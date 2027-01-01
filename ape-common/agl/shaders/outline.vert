#version 430 core
// Outline_V / Outline_SK_V: the character's shell, its vertices pushed out along their normals by gvScale.w (c4),
// through gModelViewProj (c0-3). The game draws it for the damage / poison / ice flashes (Entity.Character.Outline.*
// tuning: colours, width, time); RENDER.md "Outlines".
#ifndef SKIN
#define SKIN 0
#endif
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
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
    vec4 p = vec4(pos + nrm * VC(4).w, 1.0);
    float z = dot(p, VC(2)), w = dot(p, VC(3));
    gl_Position = vec4(dot(p, VC(0)), dot(p, VC(1)), z * VC(47).x + w * VC(47).y, w);
}
