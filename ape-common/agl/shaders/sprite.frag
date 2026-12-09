#version 430 core
// SprParticle: texture x colour.
uniform sampler2D uTex0;
layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColour;
layout(location = 0) out vec4 fragColor;
void main() { fragColor = texture(uTex0, vUv) * vColour; }
