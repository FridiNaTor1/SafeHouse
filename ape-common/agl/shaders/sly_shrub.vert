#version 430 core
// SlyShrub: rewritten by hand from SlyShrub_V (RENDER.md "SlyShrub"). Foliage swaying in the wind: the vertex moves
// along x by sin((gvs_Pos.x + x + gvs_Params1.w) x gvs_Params1.z) x y x gvs_Params1.x (the higher, the more).
// Registers: c0-3 gvs_ModelViewProj, c4 gvs_Color, c5 gvs_Pos, c6 gvs_Params1, c32 fog, c47 clip z.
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

void main()
{
    float s = sin((VC(5).x + aPos.x + VC(6).w) * VC(6).z);
    vec4 p = vec4(s * aPos.y * VC(6).x + aPos.x, aPos.y, aPos.z, 1.0);
    float z = dot(p, VC(2));
    float w = dot(p, VC(3));
    gl_Position = vec4(dot(p, VC(0)), dot(p, VC(1)), z * VC(47).x + w * VC(47).y, w);
    vUvFog = vec3(aUv0, clamp((z - VC(32).x) * VC(32).y, 0.0, 1.0) * VC(32).w);
    vColor = clamp(aColor * VC(4), 0.0, 1.0);
}
