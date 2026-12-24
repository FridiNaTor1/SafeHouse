#version 430 core
#ifdef VULKAN
#define SLY_MATERIAL 1
#endif
#ifdef NOKILL
#undef SLY_MATERIAL  // (a material's cutout discards: its runs draw with the program that may)
#endif
// Sly 2 glob fragments: the GS's texture function (MODULATE, TCC 1) and alpha test, for one pass of a shader.
// The pass's ALPHA blend and depth test are GL state (render.cpp).
// NOKILL: the variant without the alpha test and DATE (no discard), for the draws that use neither, so the GPU tests
// depth and stencil before the fragments (render.cpp picks the program per run). The uniforms stay declared in both.

uniform sampler2D tex;
uniform int  fTextured;
uniform int  ate;            // TEST: alpha test enable
uniform int  atst;           //       0 never 1 always 2 less 3 lequal 4 equal 5 gequal 6 greater 7 notequal
uniform float aref;          //       reference (GS units)
uniform int  afailMode;      // 0: no test, 1: keep fragments that pass, 2: keep fragments that fail
uniform vec4 fogColor;       // 0..1
uniform int  fFogBlack;      // the pass's FOGCOL is 0 (0x1EB960: kinds 1 / 7's additive passes), not fogColor
uniform int  fDate;          // TEST DATE, DATM 0 (the shadow hulls): only where the frame's alpha before the marking
uniform sampler2D texDate;   //   (texDate, 0x16DA48's copy) is below 0x80

#ifdef BINDLESS
flat in uvec2 vTexh;
#endif
#if defined(CANE_BLEND1) && defined(BINDLESS)
// (glob.vert CANE_DRAWSTATE: the pass draw's state word; bit 31 clear: the uniforms)
#define CANE_DRAWSTATE 1
flat in uint vDrawState;
#endif
#ifdef TEXARRAY
uniform sampler2DArray texArr;   // (perf-5: the run's page of layers, unit 2; vLayer 0: the bound tex)
flat in uint vLayer;
#endif
noperspective in vec4 vColor;
in vec2 vUv;
noperspective in float vFog;
#ifdef SLY_MATERIAL
flat in vec4 vSfLayout; // tile half-texel, normal scale, native vertex color scale
flat in vec4 vSfColor;
flat in vec4 vSfParams; // metallic, roughness, pass, emission
in vec3 vSfNormal;
in vec3 vSfEye;

vec4 SfSample(vec2 uv)
{
#ifdef BINDLESS
    if (vTexh != uvec2(0u)) return textureLod(sampler2D(vTexh), uv, 0.0);
#elif defined(TEXARRAY)
    if (vLayer != 0u) return textureLod(texArr, vec3(uv, float(vLayer - 1u)), 0.0);
#endif
    return textureLod(tex, uv, 0.0);
}
vec3 SfLinear(vec3 rgb)
{
    return mix(rgb / 12.92, pow((rgb + 0.055) / 1.055, vec3(2.4)), greaterThan(rgb, vec3(0.04045)));
}
vec3 SfUnit(vec3 v)
{
    return v * inversesqrt(max(dot(v, v), 1e-12));
}
vec4 SfSurface()
{
    vec4 albedo = vec4(1.0);
    vec3 orm = vec3(1.0), emission = vec3(0.0);
    vec3 n = SfUnit(vSfNormal);
    if (!gl_FrontFacing) n = -n;
    if (vSfLayout.x > 0.0)
    {
        // A single level, repeat inside each tile, clamped to texel centres.
        vec2 uv = clamp(fract(vUv), vSfLayout.xy, 1.0 - vSfLayout.xy) * 0.5;
        albedo = SfSample(uv);
        vec3 delta = SfSample(uv + vec2(0.5, 0.0)).xyz * 2.0 - 1.0;
        orm = SfSample(uv + vec2(0.0, 0.5)).rgb;
        emission = SfLinear(SfSample(uv + vec2(0.5, 0.5)).rgb) * vSfParams.w;
        // Reconstruct tangent space from the actual projected rigid mesh.
        vec3 dx = -dFdx(vSfEye), dy = -dFdy(vSfEye);
        vec2 stx = dFdx(vUv), sty = dFdy(vUv);
        float det = stx.x * sty.y - stx.y * sty.x;
        vec3 t = (dx * sty.y - dy * stx.y) * sign(det);
        t -= n * dot(t, n);
        if (abs(det) > 1e-12 && dot(t, t) > 1e-12)
        {
            t = SfUnit(t);
            vec3 b = cross(n, t) * sign(det);
            n = SfUnit(n * delta.z + (t * delta.x + b * delta.y) * vSfLayout.z);
        }
    }
    else if (fTextured != 0)
    {
        albedo = SfSample(vUv);
        albedo.a = min(1.0, albedo.a * (255.0 / 128.0));
    }
    // Rigid GLB parts have opaque depth state. Apply the same alpha cutout
    // to both passes, including emissive highlights on transparent texels.
    if (albedo.a * vSfColor.a < 0.5) discard;
    // Preserve native forward lighting and its additive pass. A fixed sky
    // direction contributes a GGX highlight once, alongside the first pass.
    vec3 base = SfLinear(albedo.rgb) * vSfColor.rgb;
    float metal = orm.b * vSfParams.x;
    vec3 light = SfLinear(clamp(vColor.rgb * vSfLayout.w, 0.0, 1.0));
    vec3 rgb = base * light * orm.r * (1.0 - 0.8 * metal);
    if (vSfParams.z == 0.0)
    {
        vec3 v = SfUnit(vSfEye), l = normalize(vec3(0.45, -0.5, 1.0)), h = SfUnit(v + l);
        float nl = max(dot(n,l), 0.0), nv = max(dot(n,v), 0.001), nh = max(dot(n,h), 0.0);
        float r = max(0.07, orm.g * vSfParams.y);
        float a2 = r*r*r*r;
        float q = nh*nh * (a2 - 1.0) + 1.0;
        float d = a2 / max(3.14159265 * q*q, 1e-8);
        float k = (r+1.0)*(r+1.0) * 0.125;
        float visibility = 0.25 / (mix(nv, 1.0, k) * mix(nl, 1.0, k));
        vec3 f0 = mix(vec3(0.04), base, metal);
        vec3 fresnel = mix(f0, vec3(1.0), pow(1.0 - clamp(dot(v,h), 0.0, 1.0), 5.0));
        rgb += emission + nl * (0.12 * base * (1.0-metal) + fresnel * d * visibility);
    }
    rgb = clamp(rgb, 0.0, 1.0);
    rgb = mix(rgb * 12.92, 1.055 * pow(rgb, vec3(1.0/2.4)) - 0.055, greaterThan(rgb, vec3(0.0031308)));
    return vec4(rgb * 255.0, vColor.a * albedo.a * vSfColor.a);
}
#endif

out vec4 FragColor;
#ifdef CANE_BLEND1
// (the Vulkan renderer on Android, render.cpp g_fBlend1: the GS's two common blends, (Cs - Cd) x As + Cd and Cs x As + Cd,
// as one fixed blend, ONE / ONE_MINUS_SRC1_ALPHA: the colour premultiplied here, the second output's alpha As or 0.
// 0: the blend is GL state as usual. (Without dynamic blend state each blend change is a pipeline bind.))
uniform int caneBlend1;
layout(location = 0, index = 1) out vec4 FragColor1;
#endif

bool AlphaPasses(float a)
{
    switch (atst)
    {
    case 0: return false;
    case 1: return true;
    case 2: return a < aref;
    case 3: return a <= aref;
    case 4: return a == aref;
    case 5: return a >= aref;
    case 6: return a > aref;
    default: return a != aref;
    }
}

void main()
{
#ifdef CANE_DRAWSTATE
    bool fDs = (vDrawState & 0x80000000u) != 0u;
    int fFogBlackDraw = fDs ? int((vDrawState >> 2) & 1u) : fFogBlack;
    int caneBlend1Draw = fDs ? int((vDrawState >> 3) & 3u) : caneBlend1;
#define fFogBlack fFogBlackDraw
#define caneBlend1 caneBlend1Draw
#endif
#ifndef NOKILL
    if (fDate != 0 && texelFetch(texDate, ivec2(gl_FragCoord.xy), 0).a > 254.0 / 255.0) discard;
#endif
    vec4 c = vColor;
#ifdef SLY_MATERIAL
    if (vSfLayout.w != 0.0)
    {
        c = SfSurface();
    }
    else
#endif
    if (fTextured != 0)
    {
#ifdef BINDLESS
        // (the same texture and sampler as a bound one: handle 0 is the special draws', which bind tex)
        vec4 t = (vTexh != uvec2(0u) ? texture(sampler2D(vTexh), vUv) : texture(tex, vUv)) * 255.0;
#elif defined(TEXARRAY)
        // (the same texels and sampler as the bound 2D texture: the layer is its copy)
        vec4 t = (vLayer != 0u ? texture(texArr, vec3(vUv, float(vLayer - 1u))) : texture(tex, vUv)) * 255.0;
#else
        vec4 t = texture(tex, vUv) * 255.0;
#endif
#if defined(CANE_FP16) && CANE_FP16 >= 2
        // (throwaway experiment, SLY2N_VKFP16=2: the texture function's product in float16 too; not exact)
        c = vec4(floor(f16vec4(t) * f16vec4(vColor) / float16_t(128.0)));
#else
        c = floor(t * vColor / 128.0);
#endif
    }
    c = clamp(c, 0.0, 255.0);
#ifndef NOKILL
    if (afailMode != 0 && ate != 0)
    {
        bool fPass = AlphaPasses(c.a);
        if ((afailMode == 1) != fPass) discard;
    }
#endif
#ifdef CANE_FP16
    // (throwaway experiment, SLY2N_VKFP16=1: the fog mix and the alpha in float16; the fog mix is not exact)
    f16vec3 rgbh = f16vec3(c.rgb) / float16_t(255.0);
    rgbh = mix(rgbh, fFogBlack != 0 ? f16vec3(0.0) : f16vec3(fogColor.rgb), float16_t(vFog));
    FragColor = vec4(vec3(rgbh), float(min(float16_t(c.a) / float16_t(128.0), float16_t(1.0))));
#else
    vec3 rgb = c.rgb / 255.0;
    rgb = mix(rgb, fFogBlack != 0 ? vec3(0.0) : fogColor.rgb, vFog);
    // The GS blends with As / 128 (0x80 = 1.0).
    FragColor = vec4(rgb, min(c.a / 128.0, 1.0));
#endif
#ifdef CANE_BLEND1
    if (caneBlend1 != 0) FragColor.rgb *= FragColor.a;
    FragColor1 = vec4(0.0, 0.0, 0.0, caneBlend1 == 1 ? FragColor.a : 0.0);
#endif
}
