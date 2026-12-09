#version 430 core
// SlyCaustics fragment programs (SlyCaustics, SlyCaustics_Lit): the caustics map, addressed by the swapped fractions
// of the uv scaled by gps_params.xy, added to the diffuse map in proportion to the vertex alpha, then x the colour;
// the output alpha is 1 (the map read at TEXCOORD1.zw + fract(TEXCOORD1.yx) x gps_params.xy: the animation's frame).
// Registers: fc0 gps_params, fc6 the fog colour.
#ifndef LIT
#define LIT 0
#endif
struct AglDraw { vec4 vc[48]; vec4 fc[8]; ivec4 info; };
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
uniform int uDraw;
vec4 FC(int i) { return draws[uDraw].fc[i]; }
uniform sampler2D uTex0;   // txrSampler0: the diffuse map
uniform sampler2D uTex1;   // txrSampler1: the caustics
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec3 vUvFog;
layout(location = 2) in vec4 vUv1;
layout(location = 0) out vec4 fragColor;
void main()
{
    vec2 f = vUv1.zw + fract(vUv1.yx) * FC(0).xy;
    vec3 c = texture(uTex0, vUvFog.xy).rgb;
    c = texture(uTex1, f).rgb * vColor.a + c;
    c *= vColor.rgb;
    c = c + vUvFog.z * (FC(6).rgb - c);
    fragColor = vec4(c, 1.0);
}
