#version 430 core
uniform sampler2D uSource;
layout(location = 0) in vec2 vUv;
void main()
{
    ivec2 pixel = ivec2(vUv * vec2(textureSize(uSource, 0)));
    gl_FragDepth = texelFetch(uSource, pixel, 0).r;
}
