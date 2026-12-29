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
flat in vec4 vSfParams; // metallic, roughness, pass + height in [0,.05], emission
in vec3 vSfNormal;
in vec3 vSfEye;
flat in uint vSfDistance;

// The two colour passes use the same camera-space distance. Stop marching
// past the configured range without fading the albedo or changing the UV seam.
float SfPomVisibility() {
    if (vSfDistance == 0u) return 1.;
    float limit = float(vSfDistance & 255u) * 50.;
    float fade = float(vSfDistance >> 8u) * .01;
    return 1. - smoothstep(limit * (1. - fade), limit, length(vSfEye));
}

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
// Z is nonnegative for runtime/guest materials. Negative Z is a pack-local
// normal multiplier and PBR weight, both constant across the whole triangle.
float SfNormalWeight() {
    return vSfLayout.z < 0.0 ? mod(-vSfLayout.z,4.0) : vSfLayout.z;
}
float SfPbrWeight() {
    return vSfLayout.z < 0.0 ? (floor(-vSfLayout.z*.25)-1.0)*.01 : 1.0;
}
vec2 SfTile(vec2 uv)
{
    return clamp(fract(uv), vSfLayout.xy, 1.0 - vSfLayout.xy) * 0.5;
}
float SfLayerDepth(vec2 uv)
{
    if (vSfLayout.x < 0.0)
    {
        float luma = dot(SfSample(uv).rgb, vec3(0.2126, 0.7152, 0.0722));
        return 1.0 - smoothstep(0.05, 0.47, luma);
    }
    return 1.0 - SfSample(SfTile(uv) + vec2(0.5, 0.0)).a;
}
// Smooth periodic grain on native surfaces. Keep the pattern anchored to the
// texture and remove frequencies the current footprint cannot resolve.
float SfGrain(vec2 uv, float cells, float footprint)
{
    float weight = 1.0 - smoothstep(0.25, 0.65, cells * footprint);
    if (weight <= 0.0) return 0.0;
    vec2 p = fract(uv + vec2(vSfColor.y, vSfColor.y * 1.713)) * cells;
    vec2 f = fract(p);
    f = f*f*(3.0 - 2.0*f);
    uvec2 lo = uvec2(floor(p));
    uvec2 hi = (lo + 1u) & uvec2(uint(cells) - 1u);
    uvec4 h = uvec4(lo.x,hi.x,lo.x,hi.x)*1664525u + uvec4(lo.y,lo.y,hi.y,hi.y)*1013904223u;
    h ^= h >> 16u;
    h *= 2246822519u;
    vec4 values = vec4(h >> 8u) * (1.0 / 16777216.0);
    return (mix(mix(values.x,values.y,f.x),mix(values.z,values.w,f.x),f.y)-0.5)*weight;
}
// Parallax occlusion mapping. March from the surface into the tile, then
// interpolate across the crossing. Every tap wraps within its own quadrant.
vec2 SfParallax(vec2 uv, vec3 eye, float scale)
{
    float z = max(eye.z, 0.0);
    vec2 shift = eye.xy * (scale * smoothstep(0.06, 0.22, z) / max(z, 0.24));
    if (dot(shift, shift) < 1e-10) return uv;
    float samples = ceil(mix(20.0, 8.0, min(z, 1.0)));
    if (vSfDistance != 0u && scale <= .025) samples = min(samples, 12.);
    float stepZ = 1.0 / samples;
    float previous = SfLayerDepth(uv);
    for (int i = 1; i <= 20; ++i)
    {
        float depth = min(1.0, float(i) * stepZ);
        float gap = SfLayerDepth(uv - shift * depth) - depth;
        if (gap <= 0.0)
        {
            float t = previous / max(previous - gap, 1e-6);
            return uv - shift * (depth - stepZ * (1.0 - t));
        }
        previous = gap;
    }
    return uv - shift;
}
// The original CLUT lighting is a pair of aligned passes. This optional
// four-tile atlas stores ambient / normal+height / AO-roughness / lit colour.
// Both passes use the *same* ray, tangent frame and intersection point.
// Texture replacements are flipped at upload. Palette atlases instead keep
// PNG row order, so mirror within each quadrant, including all ray samples.
vec2 SfPaletteTile(vec2 uv) {
    vec2 p=SfTile(uv);
    // Doors and facades may repeat on one axis only. Anchor every depth,
    // shadow and colour tap to the initial UV cell on the other axes.
    // An unannotated tile retains the original wrap in both directions.
    if (vSfParams.w<0.) {
        int mask=int(-vSfParams.w);
        vec2 local=clamp(uv-floor(vUv),vSfLayout.xy,1.-vSfLayout.xy)*.5;
        if ((mask&1)!=0) p.x=local.x;
        if ((mask&2)!=0) p.y=local.y;
    }
    return vec2(p.x,.5-p.y);
}
float SfReliefZ(vec2 uv) {
    return 1.0-SfSample(SfPaletteTile(uv)+vec2(.5,0.)).a;
}
vec2 SfReliefUV(vec2 uv,vec3 viewDir,vec2 depthUV) {
    vec2 shift=viewDir.xy*depthUV/max(.14,viewDir.z);
    if(dot(shift,shift)<1e-10)return uv;
    float steps=ceil(mix(46.,17.,clamp(viewDir.z,0.,1.)));
    if (vSfDistance != 0u && fract(vSfParams.z) <= .03) steps = min(steps, 20.);
    if (vSfParams.w<0. || vSfDistance!=0u) {
        // On shallow details many steps revisit the same bilinear footprint.
        // Keep two samples per crossed texel up to the original ray budget.
        // All rays still receive five rounds of binary refinement.
        vec2 travel=abs(shift)/vSfLayout.xy;
        steps=min(steps,ceil(4.+max(travel.x,travel.y)));
    }
    float lo=0., hi=1.;
    // Intersect the actual upper surface. A binary refinement suppresses
    // step bands on deep grout and at an oblique camera angle.
    for(int i=1;i<=46;i++) {
        float t=float(i)/steps;
        if(t>=1. || t>=SfReliefZ(uv-t*shift)) {hi=min(t,1.);break;}
        lo=t;
    }
    for(int j=0;j<5;j++) {
        float t=(lo+hi)*.5;
        if(t>=SfReliefZ(uv-t*shift))hi=t;
        else lo=t;
    }
    return uv-shift*(.5*(lo+hi));
}
float SfReliefHorizon(vec2 uv,vec3 dir,vec2 depthUV,float depth) {
    if(depth<.02 || dir.z<.02 || max(depthUV.x,depthUV.y)<.00015) return 1.;
    if (vSfParams.w<0.) {
        // A lamp grazing a facade can be almost parallel to the tile. Limit
        // its shadow taps to nearby relief, with fine steps near the contact.
        // This leaves the actual eye ray and the legacy ground maps untouched.
        vec2 ray=dir.xy*depthUV/max(.42,dir.z);
        float shade=0.;
        for(int i=1;i<=9;i++) {
            float t=float(i)*.1;
            float rise=depth*(.026+.95*t*t);
            float blocker=depth-rise-SfReliefZ(uv+ray*rise);
            shade=max(shade,smoothstep(.018+.025*t,.135+.21*t,blocker)*(1.-.73*t*t));
        }
        return 1.-.68*shade*smoothstep(.02,.35,dir.z);
    }
    vec2 offset=dir.xy*depthUV/max(.12,dir.z);
    float cover=0.;
    for(int j=1;j<=9;j++) {
        float rise=depth*float(j)/10.;
        float blocker=depth-rise-SfReliefZ(uv+offset*rise);
        cover=max(cover,smoothstep(.03,.16,blocker)*(1.-.45*rise));
    }
    return 1.-.89*cover;
}
vec4 SfPairedSurface() {
    vec3 dpdx=-dFdx(vSfEye),dpdy=-dFdy(vSfEye);
    vec2 ux=dFdx(vUv),uy=dFdy(vUv);
    float det=ux.x*uy.y-ux.y*uy.x;
    vec3 v=SfUnit(vSfEye);
    vec3 n=SfUnit(cross(dpdx,dpdy));
    if(dot(n,v)<0.)n=-n;
    vec3 ta=(dpdx*uy.y-dpdy*ux.y)*sign(det);
    vec3 ba=(dpdy*ux.x-dpdx*uy.x)*sign(det);
    vec3 t=SfUnit(ta);
    vec3 b=cross(n,t);
    if(dot(b,ba)<0.)b=-b;
    bool valid=abs(det)>1e-12 && dot(t,t)>.9 && dot(b,b)>.9;
    vec3 eye=vec3(dot(t,v),dot(b,v),dot(n,v));
    // Height is specified as a fraction of the SHORTER real-world tile edge.
    vec2 ratio=max(vec2(length(ta),length(ba)),vec2(1e-8));
    ratio=min(ratio.x,ratio.y)/ratio;
    float texel=max(length(ux),length(uy));
    float fade=valid ? (1.-smoothstep(.006,.025,texel))*smoothstep(.035,.145,eye.z) : 0.;
    vec2 depthUV=ratio*fract(vSfParams.z)*(fade*SfPomVisibility());
    if (vSfParams.w<0.) {
        // Ease the whole ray (not just one component) into the UV boundary
        // so an oblique view cannot stretch a door frame across the panel.
        int mask=int(-vSfParams.w);
        vec2 room=min(fract(vUv),1.-fract(vUv))-vSfLayout.xy;
        vec2 travel=abs(eye.xy)*depthUV/max(.14,eye.z);
        vec2 taper=smoothstep(vec2(0.),max(vec2(.0001),travel*1.25),room);
        depthUV*=min((mask&1)!=0?taper.x:1., (mask&2)!=0?taper.y:1.);
    }
    vec2 coord=SfReliefUV(vUv,eye,depthUV);
    vec2 uv=SfPaletteTile(coord);
    bool added=vSfParams.z>=.5;
    vec3 pigment=SfSample(uv+(added?vec2(.5):vec2(0.))).rgb;
    vec3 color=clamp(pigment*vColor.rgb*vSfLayout.w,0.,1.);
    vec3 unlit=color;
    float pbr=SfPbrWeight();
    if(pbr<=0. || fade<=0.) return vec4(color*255.,vColor.a);
    vec4 normalHeight=SfSample(uv+vec2(.5,0.));
    vec3 orm=SfSample(uv+vec2(0.,.5)).rgb;
    vec3 bump=normalHeight.xyz*2.-1.;
    bump.y=-bump.y;
    vec3 mapped=SfUnit(vec3(bump.xy*SfNormalWeight()*fade,max(.12,bump.z)));
    vec3 worldN=SfUnit(t*mapped.x+b*mapped.y+n*mapped.z);
    vec3 key=normalize(vec3(.48,-.64,.52));
    vec3 lampVector=vSfEye+vSfColor.xyz;
    float radius=max(1.,-vSfColor.w-1.);
    float att=1.-smoothstep(.08,1.,length(lampVector)/radius);
    vec3 lamp=SfUnit(lampVector);
    vec3 l=SfUnit(mix(key,lamp,att));
    vec3 ls=vec3(dot(l,t),dot(l,b),dot(l,n));
    float visibility=SfReliefHorizon(coord,ls,depthUV,1.-normalHeight.a);
    float nl=max(dot(worldN,l),0.);
    float shade=clamp(visibility*orm.r*(.64+.79*nl),.12,1.45);
    if (vSfParams.w<0.) {
        // Occluding the key light does not remove all sky and bounce light.
        float fill=.72+.074*max(0.,worldN.z);
        shade=clamp(orm.r*(fill*mix(.58,1.,visibility)+.74*nl*visibility),.36,1.45);
    }
    color*=mix(1.,shade,fade);
    if(!added && fade>.001){
        // Cook-Torrance / GGX highlights. The red channel is occlusion,
        // green is the material's relative roughness, blue is its metal mask.
        vec3 h=SfUnit(l+v);
        float nv=clamp(dot(worldN,v),.025,1.),nh=clamp(dot(worldN,h),0.,1.);
        float rough=clamp(orm.g*vSfParams.y,.15,.97);
        float k=(1.+rough)*(1.+rough)*.125;
        float a2=rough*rough*rough*rough;
        float q=nh*nh*(a2-1.)+1.;
        float d=a2/max(3.14159265*q*q,1e-6);
        float g=.25/max(mix(nv,1.,k)*mix(nl,1.,k),.001);
        vec3 f0=mix(vec3(.046),SfLinear(pigment),orm.b*vSfParams.x);
        vec3 f=f0+(1.-f0)*pow(1.-clamp(dot(h,v),0.,1.),5.);
        float cavity=visibility*orm.r*fade;
        vec3 directColor=mix(vec3(.57,.76,1.),vec3(1.,.51,.19),att);
        vec3 spec=nl*f*d*g*cavity;
        // A broad cool reflection in upward facing, smoothly worn patches.
        float sheen=pow(1.-nv,3.)*max(worldN.z,0.)*(1.-rough)*cavity;
        color+=directColor*(spec/(.40+spec)*.59+nl*att*.3*pigment*cavity)
             +vec3(.11,.18,.26)*sheen;
    }
    return vec4(clamp(mix(unlit,color,pbr),0.,1.)*255.,vColor.a);
}
vec4 SfSurface()
{
    if(vSfLayout.x>0. && vSfColor.a<0.)return SfPairedSurface();
    vec4 albedo = vec4(1.0);
    vec3 orm = vec3(1.0), emission = vec3(0.0);
    vec3 n = SfUnit(vSfNormal);
    if (!gl_FrontFacing) n = -n;
    if (vSfLayout.x != 0.0)
    {
        // Derivatives must be taken before traversing the height field.
        vec3 dx = -dFdx(vSfEye), dy = -dFdy(vSfEye);
        vec2 stx = dFdx(vUv), sty = dFdy(vUv);
        float det = stx.x * sty.y - stx.y * sty.x;
        float scale = fract(vSfParams.z) * SfPomVisibility();
        vec2 coord = vUv;
        bool relief = scale > 0.0 || vSfLayout.x < 0.0;
        if (relief && dot(n,n) < 0.5) n = SfUnit(cross(dx,dy));
        if (relief && dot(n,vSfEye) < 0.0) n = -n;
        vec3 t = (dx * sty.y - dy * stx.y) * sign(det);
        t -= n * dot(t, n);
        bool validBasis = abs(det) > 1e-12 && dot(t,t) > 1e-12;
        vec3 b = vec3(0.0);
        float footprint = max(length(stx),length(sty));
        float fade = 1.0 - smoothstep(0.012, 0.045, footprint);
        if (validBasis)
        {
            t = SfUnit(t);
            b = cross(n, t) * sign(det);
            if (relief)
            {
                // Account for mirrored UVs and the two viewport Y conventions.
                if (dot(b, (dy * stx.x - dx * sty.x) * sign(det)) < 0.0) b = -b;
                vec3 v = SfUnit(vSfEye);
                coord = SfParallax(vUv, vec3(dot(t,v),dot(b,v),dot(n,v)), scale * fade);
            }
        }
        vec3 delta = vec3(0.0, 0.0, 1.0);
        if (vSfLayout.x < 0.0)
        {
            // Only for explicitly identified stone and wood. Keep the native
            // texture, use its existing sampler and never store a derived copy.
            albedo = SfSample(coord);
            albedo.a = min(1.0, albedo.a * (255.0 / 128.0));
            if (fade > 0.0 && validBasis)
            {
                vec2 halfStep = abs(vSfLayout.xy);
                vec2 u = vec2(halfStep.x, 0.0), v = vec2(0.0, halfStep.y);
                vec2 slope = vec2(SfLayerDepth(coord+u) - SfLayerDepth(coord-u),
                                  SfLayerDepth(coord+v) - SfLayerDepth(coord-v));
                delta.xy = slope * (0.004 * fade) / halfStep;
                if (vSfColor.x > 0.0)
                {
                    float a = SfGrain(coord, 64.0, footprint);
                    float b0 = SfGrain(coord, 256.0, footprint);
                    float c = SfGrain(coord, 1024.0, footprint);
                    float grain = (a + 0.65*b0 + 0.35*c) * vSfColor.x;
                    albedo.rgb *= 1.0 + grain;
                    orm.g = clamp(1.0 - grain, 0.8, 1.2);
                    delta.xy += vec2(a+b0, b0+c) * vSfColor.x;
                }
            }
        }
        else
        {
            vec2 uv = SfTile(coord);
            albedo = SfSample(uv);
            delta = SfSample(uv + vec2(0.5, 0.0)).xyz * 2.0 - 1.0;
            orm = SfSample(uv + vec2(0.0, 0.5)).rgb;
            emission = SfLinear(SfSample(uv + vec2(0.5, 0.5)).rgb) * vSfParams.w;
        }
        if (validBasis)
        {
            n = SfUnit(n * delta.z + (t * delta.x + b * delta.y) * SfNormalWeight());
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
    vec3 base = SfLinear(albedo.rgb) * (vSfLayout.x < 0.0 ? vec3(1.0) : vSfColor.rgb);
    float metal = orm.b * vSfParams.x;
    vec3 light = SfLinear(clamp(vColor.rgb * vSfLayout.w, 0.0, 1.0));
    vec3 rgb = base * light * orm.r * (1.0 - 0.8 * metal);
    if (vSfParams.z < 0.5)
    {
        vec3 v = SfUnit(vSfEye), l = normalize(vec3(0.45, -0.5, 1.0)), h = SfUnit(v + l);
        float nl = max(dot(n,l), 0.0), nv = max(dot(n,v), 0.001), nh = max(dot(n,h), 0.0);
        float r = clamp(orm.g * vSfParams.y, 0.07, 1.0);
        float a2 = r*r*r*r;
        float q = nh*nh * (a2 - 1.0) + 1.0;
        float d = a2 / max(3.14159265 * q*q, 1e-8);
        float k = (r+1.0)*(r+1.0) * 0.125;
        float visibility = 0.25 / (mix(nv, 1.0, k) * mix(nl, 1.0, k));
        vec3 f0 = mix(vec3(0.04), base, metal);
        vec3 fresnel = mix(f0, vec3(1.0), pow(1.0 - clamp(dot(v,h), 0.0, 1.0), 5.0));
        rgb += emission + nl * (0.12 * base * (1.0-metal) + fresnel * d * visibility);
    }
    rgb = clamp(mix(base*light,rgb,SfPbrWeight()), 0.0, 1.0);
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
