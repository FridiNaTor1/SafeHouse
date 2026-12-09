#version 430 core
// The shadow mask over the scene (the original's ShadowMap_DeferredShadow quads: gps_vShadowColor's colour, the
// mask's alpha, blended SRC_ALPHA / ONE_MINUS_SRC_ALPHA under the stencil test agl_frame.cpp sets): uChannel picks the
// mask's r (the scene's other pixels) or g (the characters').
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;
uniform sampler2D uSource;
uniform vec4 uColour;
uniform vec4 uChannel;
void main()
{
    fragColor = vec4(uColour.rgb, dot(texture(uSource, vUv), uChannel));
}
