#version 430 core
// ShadowMap_DeferredShadow_5 / _3 / _ONF (the hub's shadow-map light, RENDER.md "Shadows"), both cascades in one pass
// into a mask the apply pass lays over the scene: r = the darkening of the scene's other pixels (stencil & 0x50 == 0:
// the 5-tap filter in cascade 0, the 3-tap one in cascade 1, x the colour's alpha x the distance fade), g = the
// characters' (stencil == 0x40: ONF, one lookup x the characters' alpha, faded in over uP2.z of light depth between the
// caster and the pixel: no self-shadowing). Two cascades laid over each other as the
// original blends them one after the other: 1 - (1 - a0)(1 - a1).
// uTex0: the scene's depth; uTex1 / uTex2: the cascades' depth maps (1024 x 1024; light z 0..1 as stored).
// uCam0[4] / uCam1[4]: each cascade's light view-projection x the scene's inverse view-projection (NDC -> light clip,
// as the original's gvs_camToLightClipMtx); uP0: x the texel (1 / 1024), y the fade start, z the fade range,
// w the depth bias; uP1: x near, y far, z / w the alphas (others, characters); uP2: x, y cascade 0 / 1 drawn, z the
// characters' fade-in depth (gps_vShadowParams1.x).
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;
uniform sampler2D uTex0;
uniform sampler2D uTex1;
uniform sampler2D uTex2;
uniform vec4 uCam0[4];
uniform vec4 uCam1[4];
uniform vec4 uP0;
uniform vec4 uP1;
uniform vec4 uP2;
// the RSX's depth-compare lookup with linear filtering: the four texels around uv, each 1 where the pixel is behind
// the caster (in shadow), weighted bilinearly; ONF: one lookup, faded in over uP2.z of light depth between the caster
// (the map's depth at the pixel) and the pixel.
float pcfOf(vec4 d, vec2 uv, float z)
{
    vec2 f = fract(uv / uP0.x - 0.5);
    vec4 s = vec4(greaterThan(vec4(z - uP0.w), d));   // (gather order x: (0, 1), y: (1, 1), z: (1, 0), w: (0, 0))
    return mix(mix(s.w, s.z, f.x), mix(s.x, s.y, f.x), f.y);
}
// (one set per map: Vulkan's GLSL takes no sampler arguments)
float pcf0(vec2 uv, float z) { return pcfOf(textureGather(uTex1, uv, 0), uv, z); }
float pcf1(vec2 uv, float z) { return pcfOf(textureGather(uTex2, uv, 0), uv, z); }
float onf0(vec3 l)
{
    float occ = texelFetch(uTex1, clamp(ivec2(l.xy / uP0.x), ivec2(0), ivec2(textureSize(uTex1, 0) - 1)), 0).r;
    return pcf0(l.xy, l.z) * uP1.w * clamp((l.z - occ) / uP2.z, 0.0, 1.0);
}
float onf1(vec3 l)
{
    float occ = texelFetch(uTex2, clamp(ivec2(l.xy / uP0.x), ivec2(0), ivec2(textureSize(uTex2, 0) - 1)), 0).r;
    return pcf1(l.xy, l.z) * uP1.w * clamp((l.z - occ) / uP2.z, 0.0, 1.0);
}
vec3 lightPos(vec4 m[4], vec4 ndc)
{
    vec4 c = vec4(dot(m[0], ndc), dot(m[1], ndc), dot(m[2], ndc), dot(m[3], ndc));
    c.xyz /= c.w;
    return vec3(c.xy * 0.5 + 0.5, c.z);
}
bool inside(vec3 l)
{
    return all(greaterThanEqual(l, vec3(0.0))) && all(lessThanEqual(l, vec3(1.0)));
}
void main()
{
    float d = texture(uTex0, vUv).r;
    vec4 ndc = vec4(vUv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    // the view distance's fade (gps_vCamDepthParams, gps_vShadowParams.zw)
    float zv = 2.0 * uP1.x * uP1.y / (uP1.y + uP1.x - ndc.z * (uP1.y - uP1.x));
    float keep = 1.0 - clamp((zv - uP0.y) / uP0.z, 0.0, 1.0);
    vec2 left = vec2(1.0);   // what the cascades leave of the picture: (others, characters)
    float h = uP0.x;
    if (uP2.x > 0.5)
    {
        vec3 l = lightPos(uCam0, ndc);
        if (inside(l))
        {
            float s = pcf0(l.xy, l.z) + pcf0(l.xy + vec2(h, h), l.z) + pcf0(l.xy - vec2(h, h), l.z) + pcf0(l.xy + vec2(h, -h), l.z)
                    + pcf0(l.xy + vec2(-h, h), l.z);
            left *= 1.0 - vec2(s * 0.2 * uP1.z, onf0(l)) * keep;
        }
    }
    if (uP2.y > 0.5)
    {
        vec3 l = lightPos(uCam1, ndc);
        if (inside(l))
        {
            float s = pcf1(l.xy + vec2(0.0, 0.5 * h), l.z) + pcf1(l.xy - vec2(0.5 * h), l.z) + pcf1(l.xy + vec2(0.5 * h, -0.5 * h), l.z);
            left *= 1.0 - vec2(s * (1.0 / 3.0) * uP1.z, onf1(l)) * keep;
        }
    }
    vec2 a = 1.0 - left;
    fragColor = vec4(a, 0.0, 1.0);
}
