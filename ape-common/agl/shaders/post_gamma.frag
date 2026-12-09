#version 430 core
// The game's Brightness (Options > Game; Settings.ini [Graphics] Brightness): the original sets the video output's gamma,
// cellVideoOutSetGamma((1 - brightness) x 0.4 + 0.8) (0.8 .. 1.2, 1 at the default 50 %), which the PS3 applies to the
// whole picture it sends out, the 2D menus too: out = in ^ gamma (agl_frame.cpp applyOutputGamma, before the present).
uniform sampler2D uSource;
uniform vec4 uP0;   // x: the gamma
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;
void main()
{
    vec4 c = texture(uSource, vUv);
    fragColor = vec4(pow(max(c.rgb, vec3(0.0)), vec3(uP0.x)), 1.0);
}
