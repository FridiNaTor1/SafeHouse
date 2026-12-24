#version 430 core
// The god rays (the post effect C8e5078 of the level's STATIC_LightRays, RENDER.md "God rays"). GR picks the pass:
//   1 the light mask at a quarter of the size: the 4x4 block's average of the sky drawn where the scene's depth lets
//     it through (the original draws the sky queue into a 320x180 target against the scene's depth downsampled)
//   2 PostProc_GodRaysScatter: the texel + 8 samples towards the light (uP0.xy, uv), each (uv - light) x density / 8
//     apart, the k-th x weight x decay^(k-1); the sum x exposure x the tint's rgb (uP2), alpha = the tint's alpha
//     (uP1 = density, weight, decay, exposure)
//   3 PostProc_CopyScale: the rays x uP0 (blended SRC_ALPHA, ONE into the picture)
//   4 (the Switch, agl_frame.cpp godRaysMask) the light mask of 1 read from the scene just after its sky is drawn: the
//     colours where the depth (uBloom) is still at its far end
#ifndef GR
#define GR 2
#endif
uniform sampler2D uSource;
#if GR == 4
uniform sampler2D uBloom;
#endif
uniform vec4 uTexel;
uniform vec4 uP0;
uniform vec4 uP1;
uniform vec4 uP2;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;
void main()
{
#if GR == 1
    vec3 c = vec3(0.0);
    for (int y = -1; y <= 1; y += 2)
        for (int x = -1; x <= 1; x += 2) c += texture(uSource, vUv + vec2(x, y) * uTexel.xy).rgb;
    fragColor = vec4(c * 0.25, 1.0);
#elif GR == 4
    vec3 c = vec3(0.0);
    ivec2 size = textureSize(uSource, 0), at = ivec2(floor(vUv * vec2(size))) - 2;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
        {
            ivec2 p = clamp(at + ivec2(x, y), ivec2(0), size - 1);
            if (texelFetch(uBloom, p, 0).r >= 1.0) c += texelFetch(uSource, p, 0).rgb;
        }
    fragColor = vec4(c / 16.0, 1.0);
#elif GR == 2
    vec2 delta = (vUv - uP0.xy) * (uP1.x / 8.0);
    vec2 uv = vUv;
    vec3 c = texture(uSource, uv).rgb;
    float w = uP1.y;
    for (int k = 0; k < 8; ++k) {
        uv -= delta;
        c += texture(uSource, uv).rgb * w;
        w *= uP1.z;
    }
    fragColor = vec4(c * uP1.w * uP2.rgb, uP2.a);
#else
    fragColor = texture(uSource, vUv) * uP0;
#endif
}
