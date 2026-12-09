#version 430 core
// SlyCaustics: rewritten by hand from SlyCaustics_V / _Lit_V (RENDER.md "SlyCaustics"): the SlyTerrain vertex stage
// (unlit: the vertex colour; lit: + ambient + directional) with the uv passed a second time for the caustics layer.
#ifndef LIT
#define LIT 0
#endif
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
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
layout(location = 2) out vec4 vUv1;

void main()
{
    vec4 p = vec4(aPos, 1.0);
    float z = dot(p, VC(2));
    float w = dot(p, VC(3));
    gl_Position = vec4(dot(p, VC(0)), dot(p, VC(1)), z * VC(47).x + w * VC(47).y, w);
    // (SlyCaustics_UVX_V: the diffuse uv as it is; TEXCOORD1 = the uv through gmUVXForm's linear part, its offset
    // in zw: the caustics frame the material's animation steps through)
    vUvFog = vec3(aUv0, clamp((z - VC(32).x) * VC(32).y, 0.0, 1.0) * VC(32).w);
    vUv1 = vec4(aUv0.x * VC(4).xy + aUv0.y * VC(5).xy, VC(4).zw);
    vec3 col = aColor.rgb;
#if LIT
    col += VC(16).xyz + clamp(clamp(dot(aNormal, VC(18).xyz), 0.0, 1.0) * VC(18).w * VC(17).xyz, 0.0, 1.0);
#endif
    vColor = clamp(vec4(col, aColor.a), 0.0, 1.0);
}
