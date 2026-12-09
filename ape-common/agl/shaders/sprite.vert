#version 430 core
// SprParticle_V: a particle quad's corner (world space, made camera-facing on the CPU like the PS3's SPU particle
// code) through the view-projection; the colour and UV as they are.
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColour;
uniform vec4 uVP0;
uniform vec4 uVP1;
uniform vec4 uVP2;
uniform vec4 uVP3;
layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColour;
void main()
{
    vec4 p = vec4(aPos, 1.0);
    gl_Position = vec4(dot(p, uVP0), dot(p, uVP1), dot(p, uVP2), dot(p, uVP3));
    vUv = aUv;
    vColour = aColour;
}
