#version 430 core
// The engine's 2D (game/render2d.h through agl: the loading screen, the GUI pass): a position in the PS3's 1280x720
// GUI space, a UV and a colour per vertex.
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColour;
layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColour;
// the 2D space's scale (agl::Set2DScale): the viewport covers 1280 x uScale.x by 720 x uScale.y GUI pixels, the
// 1280x720 area in its centre
uniform vec2 uScale;
void main()
{
    vUv = aUv;
    vColour = aColour;
    vec2 k = max(uScale, vec2(1.0));
    gl_Position = vec4((aPos.x / 640.0 - 1.0) / k.x, (1.0 - aPos.y / 360.0) / k.y, 0.0, 1.0);
}
