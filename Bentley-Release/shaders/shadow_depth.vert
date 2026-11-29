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
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
layout(std430, binding = 1) readonly buffer AglBones { vec4 bones[]; };
uniform int uDraw;
vec4 VC(int i) { return draws[uDraw].vc[i]; }
void main()
{
    vec4 p = vec4(aPos, 1.0);
#if SKIN
    int base = draws[uDraw].info.x;
    vec4 r0 = vec4(0.0), r1 = vec4(0.0), r2 = vec4(0.0);
    for (int k = 0; k < 4; ++k)
    {
        int b = base + 3 * int(aBoneIdx[k]);
        r0 += aBoneWgt[k] * bones[b];
        r1 += aBoneWgt[k] * bones[b + 1];
        r2 += aBoneWgt[k] * bones[b + 2];
    }
    p = vec4(dot(p, r0), dot(p, r1), dot(p, r2), 1.0);
#endif
    float z = dot(p, VC(2)), w = dot(p, VC(3));
    gl_Position = vec4(dot(p, VC(0)), dot(p, VC(1)), z * VC(47).x + w * VC(47).y, w);
}
