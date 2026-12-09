#version 430 core
// Outline: gvColor (fragment c0), flat.
struct AglDraw { vec4 vc[48]; vec4 fc[8]; ivec4 info; };
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
uniform int uDraw;
layout(location = 0) out vec4 fragColor;
void main() { fragColor = draws[uDraw].fc[0]; }
