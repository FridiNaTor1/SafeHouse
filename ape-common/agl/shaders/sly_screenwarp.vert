#version 430 core
// SlyScreenWarp: rewritten by hand from SlyScreenWarp_V (RENDER.md "SlyScreenWarp"): the clip position goes to the
// fragment stage (TEXCOORD1) to address the copy of the frame. COLOR0 = (vertex rgb, vertex alpha x gvColor.a).
// Registers: c0-3 gModelViewProj, c4 gvColor, c32 fog, c47 clip z.
#ifndef LIT
#define LIT 0
#endif
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec4 aColor;
layout(location = 3) in vec2 aUv0;
struct AglDraw { vec4 vc[48]; vec4 fc[8]; ivec4 info; };
#ifdef CANE_VTXTEX
// (platform/render/gl_vertex_storage.h: a driver with too few vertex-stage storage blocks: the same words as RGBA32UI
// texture buffers on unit 16 + the binding; an AglDraw is 57 texels)
layout(binding = 16) uniform highp usamplerBuffer caneAglDraws;
#else
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
#endif
uniform int uDraw;
#ifdef CANE_VTXTEX
vec4 AGL_VC(int i) { return uintBitsToFloat(texelFetch(caneAglDraws, uDraw * 57 + i)); }
vec4 AGL_FC(int i) { return uintBitsToFloat(texelFetch(caneAglDraws, uDraw * 57 + 48 + i)); }
ivec4 AGL_INFO() { return ivec4(texelFetch(caneAglDraws, uDraw * 57 + 56)); }
#else
vec4 AGL_VC(int i) { return draws[uDraw].vc[i]; }
vec4 AGL_FC(int i) { return draws[uDraw].fc[i]; }
ivec4 AGL_INFO() { return draws[uDraw].info; }
#endif
vec4 VC(int i) { return AGL_VC(i); }
layout(location = 0) out vec4 vColor;
layout(location = 1) out vec3 vUvFog;
layout(location = 2) out vec4 vClip;
void main()
{
    vec4 p = vec4(aPos, 1.0);
    vec4 c = vec4(dot(p, VC(0)), dot(p, VC(1)), dot(p, VC(2)), dot(p, VC(3)));
    gl_Position = vec4(c.xy, c.z * VC(47).x + c.w * VC(47).y, c.w);
    vClip = c;
    vUvFog = vec3(aUv0, clamp((c.z - VC(32).x) * VC(32).y, 0.0, 1.0) * VC(32).w);
    vColor = clamp(vec4(aColor.rgb, aColor.a * VC(4).a), 0.0, 1.0);
}
