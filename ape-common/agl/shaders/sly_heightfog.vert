#version 430 core
// SlyHeightFog (Sly 4: the height fog sheets, Mat_Roof_SlyHeightFog), rewritten by hand from the RSX programs
// SlyHeightFog(_W)(_R)_UVX_V: the vertex moved up and down by two travelling waves in world space, the clip position
// handed to the fragment program for its depth fade. Registers (this layer's; agl_families.cpp): c0-3 gvs_ViewProj
// (rows), c4-5 gvs_mUVXForm, c6-9 gvs_World (rows), c11-12 gvs_vWaveParams (wave number, amplitude, phase), c13-14
// gvs_vWaveDir, c32 gVecFogParams, c47 the clip z conversion.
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
layout(location = 1) out vec3 vUvFog;   // TEXCOORD1: the diffuse's uv (through the UV transform), fog amount
layout(location = 2) out vec2 vUv0;     // TEXCOORD0: the raw uv (the warps' matrices take it)
layout(location = 3) out vec4 vClip;    // TEXCOORD2: the clip position

void main()
{
    vec4 p = vec4(aPos, 1.0);
    vec3 w = vec3(dot(p, VC(6)), dot(p, VC(7)), dot(p, VC(8)));
    float h = sin(dot(w, VC(13).xyz) * VC(11).x + VC(11).z) * VC(11).y + sin(dot(w, VC(14).xyz) * VC(12).x + VC(12).z) * VC(12).y;
    vec4 wp = vec4(w.x, w.y + h, w.z, dot(p, VC(9)));
    float z = dot(wp, VC(2));
    float cw = dot(wp, VC(3));
    vec4 clip = vec4(dot(wp, VC(0)), dot(wp, VC(1)), z, cw);
    vClip = clip;
    gl_Position = vec4(clip.xy, z * VC(47).x + cw * VC(47).y, cw);
    float fog = clamp((z - VC(32).x) * VC(32).y, 0.0, 1.0) * VC(32).w;
    vUvFog = vec3(aUv0.x * VC(4).xy + aUv0.y * VC(5).xy + VC(4).zw, fog);
    vUv0 = aUv0;
    vColor = clamp(aColor, 0.0, 1.0);
}
