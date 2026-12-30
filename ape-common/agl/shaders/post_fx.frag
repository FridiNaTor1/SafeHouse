#version 430 core
// The level's post effects (Levels.xmb <Bloom>, <Blur>, <Dof>, <Desaturation>, <RadialBlur>, <WarpScreen>), from the
// original's PostProc_* programs (RENDER.md "Post"). FX picks the pass:
//   1 PostProc_BloomCopyThreshold + DownSample4x: the 4x4 block's average minus the threshold (uP0.rgb), >= 0
//     (the bloom runs last in the chain, after the depth of field and the desaturation)
//   2 / 3 PostProc_GuassianBlur11H / V: 11 taps, the original's weights, one texel apart (uTexel)
//   4 PostProc_BloomUpSample4x + BloomApply: the picture + the blurred bright part x 4 x alpha (uP0.x)
//   5 PostProc_Monochrome (+ the Desaturation tint): luma (0.2125, 0.7154, 0.0721) x tint (uP0.rgb), mixed in by uP0.w
//   6 radial blur: uP0.x samples towards the centre, uv step uP0.y, each further one x uP0.z
//   7 warp screen: the picture read through a sine grid (uP0: amplitude x, y, frequency x, y; uP1.xy the grid)
//   10 Sly 4's dark screen: the colour x mix(uP0.z, 1, saturate((view depth - uP0.x) / uP0.y)) (uTex2 the depth)
//   8 blur / depth of field mix: the blurred picture (uBloom) over the sharp one by uP0.x, or with DOF 1 by
//     saturate((view depth - start) / range) x intensity (uP0.x intensity, .y start, .z range; uP1.xy holds
//     1/near and 1/far - 1/near from PostProc_DofApply); then with DESAT 1 FX 5's desaturation (uP2 = FX 5's uP0) and with
//     COMP 1 System Cracker's TopLayer (uTex3) laid over the result (ONE, ONE_MINUS_SRC_ALPHA): the passes that follow
//     the depth of field, folded into its pass on the tile GPUs' path (agl_frame.cpp EndFrame)
//   9 bloom threshold for a 2x downsample, using the bilinear sample at the centre of the block
//   The Switch (agl_frame.cpp kMergedPasses): WIDE 1: several passes of FX 2 / 3 in one, uTaps the kernel. TOPFX 1: FX 8
//     first adds the TopLayer's additive particles (uTex4) and their bloom (uTex5 x uP0.w) to it
#ifndef FX
#define FX 1
#endif
#ifndef WIDE
#define WIDE 0
#endif
#ifndef TOPFX
#define TOPFX 0
#endif
#ifndef DOF
#define DOF 0
#endif
#ifndef DESAT
#define DESAT 0
#endif
#ifndef COMP
#define COMP 0
#endif
uniform sampler2D uSource;
uniform sampler2D uBloom;
uniform sampler2D uTex2;
uniform vec4 uTexel;
uniform vec4 uP0;
uniform vec4 uP1;
#if DESAT
uniform vec4 uP2;
#endif
#if COMP || FX == 11
uniform sampler2D uTex3;
#endif
#if FX == 11
uniform vec4 uM0;
uniform vec4 uM1;
uniform vec4 uM2;
uniform vec4 uM3;
#endif
#if TOPFX
uniform sampler2D uTex4;
uniform sampler2D uTex5;
#endif
#if WIDE
uniform vec4 uTaps[4];   // two (distance in texels, weight) each, for both sides of the middle
#endif
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;
void main()
{
#if FX == 1
    vec3 c = vec3(0.0);
    for (int y = -1; y <= 1; y += 2)
        for (int x = -1; x <= 1; x += 2) c += texture(uSource, vUv + vec2(x, y) * uTexel.xy).rgb;
    fragColor = vec4(max(c * 0.25 - uP0.rgb, vec3(0.0)), 1.0);
#elif FX == 10
    // Sly 4's dark screen (agl.h SetDarkScreen): uP0 distance, ramp, min value; uP1.xy the depth's 1/near, 1/far - 1/near
    vec3 c = texture(uSource, vUv).rgb;
    float d = texelFetch(uTex2, ivec2(vUv * vec2(textureSize(uTex2, 0))), 0).r;
    float z = 1.0 / (d * uP1.y + uP1.x);
    fragColor = vec4(c * mix(uP0.z, 1.0, clamp((z - uP0.x) / uP0.y, 0.0, 1.0)), 1.0);
#elif FX == 11
    // a light projector's colour (agl.h ProjectLight; the original's ProjTxr_Deferred / _NF): uTex2 the depth, uTex3
    // the light's texture, uM0..3 camera clip -> light clip, uP0 the colour (gvs_vColorTint), uP1.xy the near / far
    // fade in the light's [0, 1] depth (gps_vParams), uP1.z 1: fade (ProjTxr_Deferred), 0: none (_NF). Zero outside the
    // light's frustum (the original's stencil volume); agl_frame.cpp blends it SRC_ALPHA / ONE_MINUS_SRC_ALPHA.
    float d = texelFetch(uTex2, ivec2(vUv * vec2(textureSize(uTex2, 0))), 0).r;
    vec4 q = vec4(vUv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    vec4 l = vec4(dot(uM0, q), dot(uM1, q), dot(uM2, q), dot(uM3, q));
    vec4 o = vec4(0.0);
    if (l.w > 0.0 && d < 1.0)
    {
        vec3 p = l.xyz / l.w;
        if (all(lessThanEqual(abs(p), vec3(1.0))))
        {
            o = texture(uTex3, p.xy * 0.5 + 0.5) * uP0;
            if (uP1.z > 0.5)
            {
                float z = p.z * 0.5 + 0.5;
                o *= min(clamp(z / uP1.x, 0.0, 1.0), clamp((1.0 - z) / uP1.y, 0.0, 1.0));
            }
        }
    }
    fragColor = o;
#elif FX == 9
    fragColor = vec4(max(texture(uSource, vUv).rgb - uP0.rgb, vec3(0.0)), 1.0);
#elif FX == 2 || FX == 3
    const float w[6] = float[6](0.197413, 0.174666, 0.120978, 0.0655906, 0.0278347, 0.0122245);
#if FX == 2
    vec2 d = vec2(uTexel.x, 0.0);
#else
    vec2 d = vec2(0.0, uTexel.y);
#endif
#if WIDE
    vec3 c = vec3(0.0);
    for (int i = 0; i < int(uP0.x); ++i)
    {
        vec4 t = uTaps[i];
        c += (textureLod(uSource, vUv + d * t.x, 0.0).rgb + textureLod(uSource, vUv - d * t.x, 0.0).rgb) * t.y
           + (textureLod(uSource, vUv + d * t.z, 0.0).rgb + textureLod(uSource, vUv - d * t.z, 0.0).rgb) * t.w;
    }
#else
    vec3 c = texture(uSource, vUv).rgb * w[0];
#ifdef DEKO3D
    // (two taps a read, between the texels, through the bilinear filter)
    for (int i = 1; i < 5; i += 2)
    {
        float both = w[i] + w[i + 1];
        vec2 at = d * (float(i) + w[i + 1] / both);
        c += (texture(uSource, vUv + at).rgb + texture(uSource, vUv - at).rgb) * both;
    }
    c += (texture(uSource, vUv + d * 5.0).rgb + texture(uSource, vUv - d * 5.0).rgb) * w[5];
#else
    for (int i = 1; i < 6; ++i) c += (texture(uSource, vUv + d * float(i)).rgb + texture(uSource, vUv - d * float(i)).rgb) * w[i];
#endif
#endif
    fragColor = vec4(c, 1.0);
#elif FX == 4
    fragColor = vec4(texture(uSource, vUv).rgb + texture(uBloom, vUv).rgb * 4.0 * uP0.x, 1.0);
#elif FX == 5
    vec3 c = texture(uSource, vUv).rgb;
    vec3 m = vec3(dot(c, vec3(0.2125, 0.7154, 0.0721))) * uP0.rgb;
    fragColor = vec4(mix(c, m, uP0.w), 1.0);
#elif FX == 6
    vec3 c = texture(uSource, vUv).rgb;
    vec2 dir = vec2(0.5) - vUv;
    float a = 1.0, total = 1.0;
    for (int i = 1; i <= int(uP0.x); ++i)
    {
        a *= uP0.z;
        c += texture(uSource, vUv + dir * uP0.y * float(i)).rgb * a;
        total += a;
    }
    fragColor = vec4(c / total, 1.0);
#elif FX == 7
    vec2 cell = vUv * uP1.xy;
    vec2 uv = vUv + vec2(sin(cell.y * uP0.z * 6.2831853 + uP1.z), sin(cell.x * uP0.w * 6.2831853 + uP1.z)) * uP0.xy / uP1.xy;
    fragColor = vec4(texture(uSource, uv).rgb, 1.0);
#else
    vec3 c = texture(uSource, vUv).rgb, b = texture(uBloom, vUv).rgb;
#if DOF
    float d = texelFetch(uTex2, ivec2(vUv * vec2(textureSize(uTex2, 0))), 0).r;
    float z = 1.0 / (d * uP1.y + uP1.x);
    float k = clamp((z - uP0.y) / uP0.z, 0.0, 1.0) * uP0.x;
#else
    float k = uP0.x;
#endif
    vec3 o = mix(c, b, k);
#if DESAT
    o = mix(o, vec3(dot(o, vec3(0.2125, 0.7154, 0.0721))) * uP2.rgb, uP2.w);
#endif
#if COMP
    vec4 top = texture(uTex3, vUv);
#if TOPFX
    top.rgb = min(top.rgb + texture(uTex4, vUv).rgb + texture(uTex5, vUv).rgb * uP0.w, vec3(1.0));
#endif
    o = top.rgb + o * (1.0 - top.a);
#endif
    fragColor = vec4(o, 1.0);
#endif
}
