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
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
layout(std430, binding = 1) readonly buffer AglBones { vec4 bones[]; };
uniform int uDraw;
vec4 VC(int i) { return draws[uDraw].vc[i]; }
void main()
{
    vec3 pos = aPos, nrm = aNormal;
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
    vec4 p0 = vec4(aPos, 1.0);
    pos = vec3(dot(p0, r0), dot(p0, r1), dot(p0, r2));
    nrm = vec3(dot(r0.xyz, aNormal), dot(r1.xyz, aNormal), dot(r2.xyz, aNormal));
#endif
    vec4 p = vec4(pos + nrm * VC(4).w, 1.0);
    float z = dot(p, VC(2)), w = dot(p, VC(3));
    gl_Position = vec4(dot(p, VC(0)), dot(p, VC(1)), z * VC(47).x + w * VC(47).y, w);
}
