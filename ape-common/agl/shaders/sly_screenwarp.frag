#version 430 core
// SlyScreenWarp fragment program: the frame copy (unit 0) read at the pixel's own place moved by two bump lookups
// (unit 1; gvBumpOffsets[0] / [1]: xy scroll, z strength, w uv scale), the move x the vertex alpha; where the moved
// sample's alpha is below 1 (outside the warp's mask) the unmoved one; x the vertex colour, alpha 1.
// Registers: fc0 / fc1 gvBumpOffsets[0] / [1].
#ifndef LIT
#define LIT 0
#endif
struct AglDraw { vec4 vc[48]; vec4 fc[8]; ivec4 info; };
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
uniform int uDraw;
vec4 FC(int i) { return draws[uDraw].fc[i]; }
uniform sampler2D uTex0;   // txrSampler0: the frame copy
uniform sampler2D uTex1;   // txrSampler1: the bump map
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec3 vUvFog;
layout(location = 2) in vec4 vClip;
layout(location = 0) out vec4 fragColor;
void main()
{
    vec2 ndc = vClip.xy / vClip.w;
    // (the PS3's frame copy has its first row at the top; this layer's at the bottom: v = (1 + y) / 2 here)
    vec2 screen = vec2(ndc.x + 1.0, ndc.y + 1.0) * 0.5;
    vec2 u1 = vUvFog.xy * FC(1).w + FC(1).xy;
    vec2 u0 = vUvFog.xy * FC(0).w + FC(0).xy;
    vec2 o = (texture(uTex1, u1).zw - 0.5) * FC(1).z + (texture(uTex1, u0).zw - 0.5) * FC(0).z;
    vec3 base = texture(uTex0, screen).rgb;
    vec4 moved = texture(uTex0, o * vColor.a + screen);
    float outside = moved.a < 1.0 ? 1.0 : 0.0;
    vec3 c = outside * (base - moved.rgb) + moved.rgb;
    fragColor = vec4(c * vColor.rgb, 1.0);
}
