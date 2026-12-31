#version 430 core
// PostProc_Copy: the picture as it is.
uniform sampler2D uSource;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;
void main() { fragColor = texture(uSource, vUv); }
