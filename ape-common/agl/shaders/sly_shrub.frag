#version 430 core
// SlyShrub fragment program: texture x colour, fog; the alpha as is (the material's alpha test cuts the leaves).
#ifndef LIT
#define LIT 0
#endif
struct AglDraw { vec4 vc[48]; vec4 fc[8]; ivec4 info; };
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
uniform int uDraw;
vec4 FC(int i) { return draws[uDraw].fc[i]; }
uniform sampler2D uTex0;   // txrSampler0
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec3 vUvFog;
layout(location = 0) out vec4 fragColor;
void main()
{
    vec4 c = texture(uTex0, vUvFog.xy) * vColor;
    c.rgb = c.rgb + vUvFog.z * (FC(6).rgb - c.rgb);
#ifndef NOKILL
    if (c.a <= FC(7).x) discard;
#endif
    fragColor = c;
}
