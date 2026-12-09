#version 430 core
// ShadowMap_Depth_V / ShadowMap_Depth_SK_V: a caster's position through gModelViewProj (VC 0-3: the cascade's light
// view-projection x the instance's world matrix; agl_frame.cpp renderShadowMaps), skinned casters (SKIN 1) through the
// instance's bones like the families. VC(47): the clip z for OpenGL / the Vulkan layer (uploadViewProj).
#ifndef SKIN
#define SKIN 0
#endif
layout(location = 0) in vec3 aPos;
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
    vec4 p = vec4(aPos, 1.0);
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
    p = vec4(dot(p, r0), dot(p, r1), dot(p, r2), 1.0);
#endif
    float z = dot(p, VC(2)), w = dot(p, VC(3));
    gl_Position = vec4(dot(p, VC(0)), dot(p, VC(1)), z * VC(47).x + w * VC(47).y, w);
}
