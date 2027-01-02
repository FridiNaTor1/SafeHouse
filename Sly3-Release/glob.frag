#version 430 core
// Sly 2 glob fragments: the GS's texture function (MODULATE, TCC 1) and alpha test, for one pass of a shader.
// The pass's ALPHA blend and depth test are GL state (render.cpp).
// NOKILL: the variant without the alpha test and DATE (no discard), for the draws that use neither, so the GPU tests
// depth and stencil before the fragments (render.cpp picks the program per run). The uniforms stay declared in both.
// SLY_MATERIAL: the variant for the runs with a mod's material (gl.cpp FBuildGlobMaterial), made only when a mod has one.

uniform sampler2D tex;
uniform int  fTextured;
uniform int  ate;            // TEST: alpha test enable
uniform int  atst;           //       0 never 1 always 2 less 3 lequal 4 equal 5 gequal 6 greater 7 notequal
uniform float aref;          //       reference (GS units)
uniform int  afailMode;      // 0: no test, 1: keep fragments that pass, 2: keep fragments that fail
uniform vec4 fogColor;       // RGB fog, W scene brightness (unity by default)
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
in vec4 vSpeech;
#ifdef SLY_MATERIAL
flat in vec4 vSfLayout; // tile half-texel, normal scale, native vertex color scale
flat in vec4 vSfColor;
flat in vec4 vSfParams; // metallic, roughness, pass + height in [0,.12], emission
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
// Ordinary palette pairs carry a conservative lower bound on 1-height.
// Edge flags occupy the low three bits. Studio detail controls stay below 8.
float SfMinDepth() {
    return floor(abs(vSfParams.w)*.125)*(1./255.);
}
vec2 SfReliefUV(vec2 uv,vec3 viewDir,vec2 depthUV,float refinement) {
    vec2 shift=viewDir.xy*depthUV/max(.14,viewDir.z);
    // Cap the height ray at oblique angles. Both palette draws share the
    // undistorted derivatives, source cell and same displaced hit.
    if(refinement>0.) {
        // A continuous knee keeps shallow detail, but a tall edge seen
        // almost side-on cannot displace the entire neighbouring joint.
        float limit=mix(.018,.040,smoothstep(.12,.52,viewDir.z));
        shift*=mix(1.,limit*inversesqrt(limit*limit+dot(shift,shift)),refinement);
    }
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
    // Skip only points strictly above the highest possible surface. Start
    // on the original grid and retain the previous tap for binary refinement.
    int first=max(1,int(SfMinDepth()*steps));
    lo=float(first-1)/steps;
    for(int i=first;i<=46;i++) {
        float t=float(i)/steps;
        if(t>=1. || t>=SfReliefZ(uv-t*shift)) {hi=min(t,1.);break;}
        lo=t;
    }
    for(int j=0;j<5;j++) {
        float t=(lo+hi)*.5;
        if(t>=SfReliefZ(uv-t*shift))hi=t;
        else lo=t;
    }
    float hit=.5*(lo+hi);
    if(refinement>0.) {
        float a=max(0.,SfReliefZ(uv-lo*shift)-lo);
        float b=max(0.,hi-SfReliefZ(uv-hi*shift));
        if(a+b>1.e-6) hit=mix(hit,mix(lo,hi,clamp(a/(a+b),0.,1.)),refinement);
    }
    return uv-shift*hit;
}
float SfReliefHorizon(vec2 uv,vec3 dir,vec2 depthUV,float depth) {
    if(depth<SfMinDepth()+.02 || dir.z<.02 || max(depthUV.x,depthUV.y)<.00015) return 1.;
    if (vSfParams.w<0.) {
        // A lamp grazing a facade can be almost parallel to the tile. Limit
        // its shadow taps to nearby relief, with fine steps near the contact.
        // This leaves the actual eye ray and the legacy ground maps untouched.
        vec2 ray=dir.xy*depthUV/max(.42,dir.z);
        float shade=0.;
        for(int i=1;i<=9;i++) {
            float t=float(i)*.1;
            float rise=depth*(.026+.95*t*t);
            if(depth-rise<=SfMinDepth()+.018+.025*t) break;
            float blocker=depth-rise-SfReliefZ(uv+ray*rise);
            shade=max(shade,smoothstep(.018+.025*t,.135+.21*t,blocker)*(1.-.73*t*t));
        }
        return 1.-.68*shade*smoothstep(.02,.35,dir.z);
    }
    vec2 offset=dir.xy*depthUV/max(.12,dir.z);
    float cover=0.;
    for(int j=1;j<=9;j++) {
        float rise=depth*float(j)/10.;
        if(depth-rise<=SfMinDepth()+.03) break;
        float blocker=depth-rise-SfReliefZ(uv+offset*rise);
        cover=max(cover,smoothstep(.03,.16,blocker)*(1.-.45*rise));
    }
    return 1.-.89*cover;
}
// Untagged pairs retain the title's two exact colour contributions.
// Tagged pairs have a fixed 1/128 multiplier. Paired-only control bits
// never occupy the lamp position, normal, guest flags or base alpha.
vec3 SfEncode(vec3 c) {
    c=max(c,vec3(0));
    return mix(12.92*c,1.055*pow(c,vec3(1./2.4))-.055,greaterThan(c,vec3(.0031308)));
}
vec4 SfPairedSurface() {
    bool enhanced=vSfLayout.w<0.;
    uint lights=enhanced?uint(-vSfLayout.w-1.):0u;
    uint detail=enhanced?uint(fract(abs(vSfParams.w))*4194304.):0u;
    float ggx=float(lights&255u)*(1./255.);
    float oren=float((lights>>8u)&255u)*(1./255.);
    float dielectric=float(lights>>16u)*(1./255.);
    float relief=float(detail&255u)*(1./255.);
    float horizon=float((detail>>8u)&255u)*(1./255.);
    float wet=float(detail>>16u)*(1./63.);
    vec2 factors=vSfParams.xy;
    vec3 sky=normalize(vec3(.48,-.64,.52));
    float keyFactor=0.;
    bool moon=false;
    // Match the linear moon source of caneAirSource, before extinction.
    const vec3 moonlight=vec3(.085,.12,.19);
    if(enhanced && factors.x<0.) {
        uvec2 bits=uvec2(-factors.x-1.,factors.y);
        moon=(bits.x&(1u<<21u))!=0u;
        vec2 a=radians(vec2(float((bits.x>>12u)&511u)-180.,float((bits.y>>12u)&127u)-12.));
        sky=vec3(cos(a.x)*cos(a.y),sin(a.x)*cos(a.y),sin(a.y));
        keyFactor=float(bits.y>>19u)/31.;
        factors=vec2(bits & uvec2(4095u))*(1./4095.);
    }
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
    float distanceFade=SfPomVisibility();
    vec2 depthUV=ratio*fract(vSfParams.z)*fade*distanceFade;
    if (vSfParams.w<0.) {
        // Ease the whole ray (not just one component) into the UV boundary
        // so an oblique view cannot stretch a door frame across the panel.
        int mask=int(-vSfParams.w);
        vec2 room=min(fract(vUv),1.-fract(vUv))-vSfLayout.xy;
        vec2 travel=abs(eye.xy)*depthUV/max(.14,eye.z);
        vec2 taper=smoothstep(vec2(0.),max(vec2(.0001),travel*1.25),room);
        depthUV*=min((mask&1)!=0?taper.x:1., (mask&2)!=0?taper.y:1.);
    }
    vec2 coord=SfReliefUV(vUv,eye,depthUV,relief);
    vec2 uv=SfPaletteTile(coord);
    bool added=vSfParams.z>=.5;
    vec3 pigment=SfSample(uv+(added?vec2(.5):vec2(0.))).rgb;
    vec3 color=clamp(pigment*vColor.rgb*(enhanced ? 1./128.:vSfLayout.w),0.,1.);
    vec3 unlit=color;
    float pbr=SfPbrWeight();
    if(pbr<=0. || fade<=0.) return vec4(color*255.,vColor.a);
    vec4 normalHeight=SfSample(uv+vec2(.5,0.));
    vec4 stored=SfSample(uv+vec2(0.,.5));
    vec3 orm=stored.rgb;
    vec3 bump=normalHeight.xyz*2.-1.;
    bump.y=-bump.y;
    float damp=0.;
    if(wet>0.) {
        // A thinner film adheres to vertical faces. Modulate by the authored
        // height and open area so wood grain and stone joints stay distinct.
        float exposure=smoothstep(-.4,0.,n.z)*mix(.34,1.,smoothstep(.08,.90,n.z));
        damp=wet*exposure*mix(.84,1.,orm.r)*mix(1.,.84,normalHeight.a)*fade;
    }
    float response=1.-(1.-ggx)*(1.-horizon)*(1.-damp);
    vec3 mapped=vec3(bump.xy*SfNormalWeight()*fade,max(.12,bump.z));
    if(response>0.) {
        // Limit slopes, not normal components. Preserve the azimuth and
        // small gradients on both passes, including mirrored UV islands.
        float cap=mapped.z*mix(.87,.52,damp);
        mapped.xy*=mix(1.,cap*inversesqrt(cap*cap+dot(mapped.xy,mapped.xy)),response);
    }
    mapped=SfUnit(mapped);
    vec3 worldN=SfUnit(t*mapped.x+b*mapped.y+n*mapped.z);
    vec3 key=normalize(vec3(.48,-.64,.52));
    if(keyFactor>0.) key=SfUnit(mix(key,sky,keyFactor));
    vec3 lampVector=vSfEye+vSfColor.xyz;
    float radius=max(1.,-vSfColor.w-1.);
    float att=1.-smoothstep(.08,1.,length(lampVector)/radius);
    vec3 lamp=SfUnit(lampVector);
    vec3 l=SfUnit(mix(key,lamp,att));
    vec3 ls=vec3(dot(l,t),dot(l,b),dot(l,n));
    float visibility=SfReliefHorizon(coord,ls,depthUV,1.-normalHeight.a);
    if(horizon>0. && visibility<1.) {
        // Fade the self shadow towards the contact instead of painting the
        // full depth ray black. Smooth shallow creases with two lateral taps.
        vec2 dv=vec2(-ls.y,ls.x)*vSfLayout.xy;
        float a=SfReliefHorizon(coord+dv,ls,depthUV,1.-normalHeight.a);
        float b2=SfReliefHorizon(coord-dv,ls,depthUV,1.-normalHeight.a);
        float penumbra=.5*visibility+.25*(a+b2);
        visibility=mix(visibility,pow(max(.08,penumbra),.72),horizon);
    }
    if(distanceFade<1.) visibility=mix(1.,visibility,distanceFade);
    float nl=max(dot(worldN,l),0.);
    float shade=clamp(visibility*orm.r*(.64+.79*nl),.12,1.45);
    if (vSfParams.w<0.) {
        // Occluding the key light does not remove all sky and bounce light.
        float fill=.72+.074*max(0.,worldN.z);
        shade=clamp(orm.r*(fill*mix(.58,1.,visibility)+.74*nl*visibility),.36,1.45);
    }
    float metal=clamp(orm.b*factors.x,0.,1.);
    float rough=clamp(orm.g*factors.y,.15,.97);
    if(enhanced) {
        rough=mix(rough,max(min(rough,.235),rough*.54),damp);
        float sigma=rough*rough;
        float projected=max(0.,dot(l,v)-nl*max(dot(worldN,v),0.));
        float a=1.-.5*sigma/(sigma+.33);
        float b2=.45*sigma/(sigma+.09);
        float diffuse=mix(1.,a+b2*projected/max(.065,max(nl,dot(worldN,v))),oren*nl);
        // Paired pigment already carries baked contrast. Height occludes the
        // key, not the whole sky. AO modulates the indirect component once.
        // Use the same approximate SDR gain for both additive palette draws.
        float indirect=(.62+.14*max(worldN.z,0.))*mix(.56,1.,orm.r);
        float direct=.85*nl*visibility*diffuse;
        shade=mix(shade*diffuse,sqrt(indirect+direct),response);
        shade*=sqrt(1.-ggx*mix(.045,.22,metal));
        // A damp porous substrate returns less diffuse energy. Preserve more
        // of the dry colour on sealed metal and on vertical trim.
        float porosity=clamp(orm.g*(1.-metal),0.,1.);
        shade*=sqrt(max(0.,1.-damp*mix(.19,.62,porosity)));
    }
    color*=mix(1.,shade,fade);
    if(!added && fade>.001){
        // Cook-Torrance / GGX highlights. The red channel is occlusion,
        // green is the material's relative roughness, blue is its metal mask.
        vec3 h=SfUnit(l+v);
        float nv=clamp(dot(worldN,v),.025,1.),nh=clamp(dot(worldN,h),0.,1.);
        float k=(1.+rough)*(1.+rough)*.125;
        float a2=rough*rough*rough*rough;
        float q=nh*nh*(a2-1.)+1.;
        float d=a2/max(3.14159265*q*q,1e-6);
        float g=.25/max(mix(nv,1.,k)*mix(nl,1.,k),.001);
        vec3 f0=mix(vec3(.046*mix(1.,stored.a,dielectric)),SfLinear(pigment),metal);
        vec3 f=f0+(1.-f0)*pow(1.-clamp(dot(h,v),0.,1.),5.);
        float cavity=visibility*orm.r*fade;
        vec3 directColor=mix(vec3(.57,.76,1.),vec3(1.,.51,.19),att);
        vec3 spec=nl*f*d*g*cavity;
        // A broad cool reflection in upward facing, smoothly worn patches.
        float sheen=pow(1.-nv,3.)*max(worldN.z,0.)*(1.-rough)*cavity;
        vec3 local=nl*att*.3*pigment*cavity;
        vec3 legacy=directColor*(spec/(.40+spec)*.59+local)+vec3(.11,.18,.26)*sheen;
        if(ggx>0.) {
            float gv=nl*sqrt(a2+(1.-a2)*nv*nv);
            float gl=nv*sqrt(a2+(1.-a2)*nl*nl);
            float smith=.5/max(gv+gl,1.e-6);
            vec3 radiance=nl*f*d*smith*cavity;
            vec3 celestial=mix(vec3(.70,.80,.98),moon?moonlight:vec3(1.,.76,.49),keyFactor);
            vec3 incident=mix(celestial,vec3(1.,.48,.16),att);
            vec3 lobe=radiance/(1.+radiance);
            // The liquid coat below supplies its own reflected key. Share
            // the incident energy instead of placing two bright lobes on
            // the same wet paving stone.
            float baseShare=1.-.72*damp;
            vec3 glint=incident*(.78*baseShare*lobe+local*SfLinear(pigment));
            glint+=vec3(.085,.124,.185)*sheen*mix(.21,1.,damp);
            vec3 matte=SfLinear(max(vec3(0.),color));
            vec3 combined=SfEncode(matte+glint*max(vec3(0.),1.-matte));
            color=mix(color+legacy,combined,ggx);
        } else color+=legacy;
        if(damp>0.) {
            // Reflect the sky hemisphere and active light once on the base
            // draw. The thin film is dielectric even over metallic pigment.
            vec3 coat=SfUnit(mix(worldN,n,.38*damp));
            vec3 r=reflect(-v,coat);
            float facing=dot(coat,v);
            float fresnel=.0204+.9796*pow(1.-clamp(facing,0.,1.),5.);
            float skyView=smoothstep(-.40,.56,r.z);
            vec3 field=mix(vec3(.075,.070,.062),vec3(.36,.48,.62),skyView);
            float glimmer=pow(clamp(dot(r,l),0.,1.),mix(88.,16.,rough));
            vec3 source=mix(mix(vec3(.68,.77,.94),moon?moonlight:vec3(1.,.81,.58),keyFactor),
                            vec3(1.,.56,.23),att);
            float filmVisibility=visibility*smoothstep(.0,.25,dot(coat,l));
            field+=source*glimmer*filmVisibility*mix(.80,.45,rough);
            float weight=damp*fresnel*smoothstep(-.18,.06,facing)*
                         mix(.36,1.,orm.r)*(1.-.55*rough);
            color=SfEncode(mix(SfLinear(clamp(color,0.,1.)),field,weight));
        }
    }
    return vec4(clamp(mix(unlit,color,pbr),0.,1.)*255.,vColor.a);
}
// Shader Studio v2, single-layer resource atlases only. A packed float
// carries two unorm10 controls (shader_studio_material.h).
vec2 SfStudioPair(float packedValue)
{
    float code = packedValue * 1048576.0;
    return vec2(mod(code, 1024.0), floor(code / 1024.0)) / 1023.0;
}

vec2 SfStudioRelief(vec2 uv, vec3 eye, vec2 depthUV)
{
    vec2 shift = eye.xy * depthUV * (smoothstep(0.07, 0.25, eye.z) / max(eye.z, 0.20));
    // Keep an isolated panel in its original cell. Taper both components
    // together so a glancing ray never bends along a tile boundary.
    vec2 room = min(fract(uv), 1.0 - fract(uv)) - vSfLayout.xy;
    vec2 reach = room / max(abs(shift), vec2(1e-8));
    shift *= smoothstep(0.0, 2.0, min(reach.x, reach.y));
    // A flat or absent map intersects at zero. Returning the first finite
    // bisection midpoint here would move even an unraised surface.
    if (dot(shift, shift) < 1e-10 || SfLayerDepth(uv) <= 1e-6) return uv;
    float count = ceil(mix(24.0, 8.0, clamp(eye.z, 0.0, 1.0)));
    float lo = 0.0, hi = 1.0;
    for (int i = 1; i <= 24; ++i)
    {
        float z = float(i) / count;
        if (z >= 1.0 || z >= SfLayerDepth(uv - shift * z)) { hi = min(z, 1.0); break; }
        lo = z;
    }
    for (int i = 0; i < 5; ++i)
    {
        float z = (lo + hi) * 0.5;
        if (z >= SfLayerDepth(uv - shift * z)) hi = z;
        else lo = z;
    }
    return uv - shift * (0.5 * (lo + hi));
}

// Horizon of the authored height field in the existing sky-key direction.
// Neither the baked colour nor the emissive tile receives this shadow.
float SfStudioHorizon(vec2 uv, vec3 dir, vec2 depthUV, float depth)
{
    if (depth <= 0.01 || dir.z <= 0.02 || max(depthUV.x, depthUV.y) <= 1e-5) return 1.0;
    vec2 ray = dir.xy * depthUV / max(dir.z, 0.20);
    float cover = 0.0;
    for (int i = 1; i <= 8; ++i)
    {
        float t = float(i) / 9.0;
        float rise = depth * t;
        vec2 tap = uv + ray * rise;
        vec2 cell = tap - floor(uv);
        if (any(lessThan(cell, vSfLayout.xy)) || any(greaterThan(cell, 1.0 - vSfLayout.xy))) break;
        float blocker = depth - rise - SfLayerDepth(tap);
        cover = max(cover, smoothstep(0.02, 0.13, blocker) * (1.0 - 0.55 * t));
    }
    return 1.0 - cover * smoothstep(0.02, 0.25, dir.z);
}

// Share the existing GGX distribution and Schlick Fresnel. At full GGX
// the sky key supplies one irradiance to both lobes, with height-correlated
// Smith visibility. Split diffuse energy by (1 - F) and (1 - metal).
vec3 SfStudioKey(vec3 diffuse, vec3 f, float d, float legacyVisibility,
                 float nv, float nl, float lv, float r, float a2, float ggx, float oren)
{
    // Oren-Nayar rough diffuse. The projected azimuth term cancels the
    // sine denominators, including at a perpendicular view.
    float sigma2 = r * r;
    float a = 1.0 - 0.5 * sigma2 / (sigma2 + 0.33);
    float b = 0.45 * sigma2 / (sigma2 + 0.09);
    float projected = max(0.0, lv - nl * nv) / max(nl, nv);
    vec3 matte = 0.12 * diffuse * mix(1.0, a + b * projected, oren);
    float gv = nl * sqrt(a2 + (1.0 - a2) * nv * nv);
    float gl = nv * sqrt(a2 + (1.0 - a2) * nl * nl);
    float smith = 0.5 / max(gv + gl, 1e-6);
    vec3 legacy = matte + f * d * legacyVisibility;
    vec3 corrected = matte * (1.0 - f) + (0.12 * 3.14159265) * f * d * smith;
    return nl * mix(legacy, corrected, ggx);
}

vec4 SfSurface()
{
    if(vSfLayout.x>0. && vSfColor.a<0.)return SfPairedSurface();
    bool studio = vSfLayout.x > 0.0 && vSfLayout.z < 0.0 && vSfColor.x >= -3.0 && vSfColor.x <= -2.0;
    vec2 mode = studio ? SfStudioPair(vSfColor.y) : vec2(0.0); // rough diffuse, refined relief
    vec2 maps = studio ? SfStudioPair(vSfColor.z) : vec2(0.0); // horizon, dielectric mask
    float dielectric = 1.0, contact = 1.0;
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
        float scale = fract(vSfParams.z);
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
        vec2 depthUV = vec2(0.0);
        float horizonFade = 0.0;
        if (validBasis)
        {
            t = SfUnit(t);
            b = cross(n, t) * sign(det);
            if (relief)
            {
                // Account for mirrored UVs and the two viewport Y conventions.
                if (dot(b, (dy * stx.x - dx * sty.x) * sign(det)) < 0.0) b = -b;
                vec3 v = SfUnit(vSfEye);
                vec3 eye = vec3(dot(t,v),dot(b,v),dot(n,v));
                float distanceFade = SfPomVisibility();
                scale *= distanceFade;
                if (mode.y < 1.0) coord = SfParallax(vUv, eye, scale * fade);
                if (mode.y > 0.0 || maps.x > 0.0)
                {
                    vec2 axes = max(vec2(length(dx * sty.y - dy * stx.y),
                                         length(dy * stx.x - dx * sty.x)), vec2(1e-8));
                    depthUV = min(axes.x, axes.y) / axes * (scale * fade);
                    horizonFade = fade * smoothstep(0.07, 0.25, eye.z) * distanceFade;
                    if (mode.y > 0.0)
                        coord = mix(coord, SfStudioRelief(vUv, eye, depthUV), mode.y);
                }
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
            vec4 normalHeight = SfSample(uv + vec2(0.5, 0.0));
            delta = normalHeight.xyz * 2.0 - 1.0;
            vec4 ormMask = SfSample(uv + vec2(0.0, 0.5));
            orm = ormMask.rgb;
            dielectric = mix(1.0, ormMask.a, maps.y);
            if (maps.x > 0.0 && horizonFade > 0.0 && vSfParams.z < 0.5)
            {
                vec3 key = normalize(vec3(0.45, -0.5, 1.0));
                vec3 direction = vec3(dot(t,key), dot(b,key), dot(n,key));
                contact = mix(1.0, SfStudioHorizon(coord, direction, depthUV, 1.0 - normalHeight.a), maps.x * horizonFade);
            }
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
    vec3 base = SfLinear(albedo.rgb) * (vSfLayout.x < 0.0 || studio ? vec3(1.0) : vSfColor.rgb);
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
        vec3 f0 = mix(vec3(0.04 * dielectric), base, metal);
        vec3 fresnel = mix(f0, vec3(1.0), pow(1.0 - clamp(dot(v,h), 0.0, 1.0), 5.0));
        if (studio)
            rgb += emission + contact * SfStudioKey(base * (1.0 - metal), fresnel, d, visibility,
                nv, nl, dot(l,v), r, a2, -vSfColor.x - 2.0, mode.x);
        else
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
    if (abs(vSpeech.z)>.06 && fTextured!=0) {
        // Restore the seam after interpolation, even on broad jaw triangles.
        float h=vSpeech.y+5.8*vSpeech.x*vSpeech.x;
        float t=vSpeech.x;
        float a=abs(t);
        if (a<1.16 && h>-9.55 && h<10.75) {
            float opening=clamp((abs(vSpeech.z)-.125)/.58,0.,1.);
            bool lightness=vSpeech.z<0. && fFogBlack==0;

            // Soften the painted crease as the lips part. Follow the exact
            // two corner lifts and stay just inside the original feather.
            float y=h+.78*smoothstep(.68,1.05,t)+.17*smoothstep(.77,1.04,-t);
            float fillet=.67+1.22*pow(max(0.,1.-t*t),.7);
            float crease=(1.-smoothstep(fillet-.61,fillet+.49,abs(y)))
                       * (1.-smoothstep(.93,1.09,a))*smoothstep(.05,.46,opening);
            float outer=smoothstep(.69,1.035,a);
            vec3 rose=mix(vec3(135.,45.,59.),vec3(192.,141.,129.),outer);
            rose+=vec3(24.,14.,14.)*smoothstep(-.30,1.55,y)*(1.-outer);
            if (lightness) rose=vec3(.5*(rose.r+min(rose.g,rose.b)));
            c.rgb=mix(c.rgb,floor(rose*vColor.rgb/128.),crease*(.83+.14*outer));

            // Matte transition at the upper bow. Keep the lower lip sheen.
            float archY = -5.08-1.42*exp(-38.*(a-.22)*(a-.22))+4.55*smoothstep(.22,.91,a);
            float satin = (1.-smoothstep(.75,2.52,abs(y-archY)))*(1.-smoothstep(.58,.86,a));
            vec3 wine = mix(vec3(233.,213.,193.),vec3(144.,41.,56.),smoothstep(-1.40,1.30,y-archY));
            if (lightness) wine=vec3(.5*(wine.r+wine.b));
            c.rgb=mix(c.rgb,floor(wine*vColor.rgb/128.),.93*satin);

            // The closed crease is darkest at the centre. Taper its outer
            // third into the local warm cheek shade, favouring the upper edge
            // so that no upturned line remains past the round commissure.
            if (a>.68) {
                float side=smoothstep(.68,.994,a-.018*y)*smoothstep(.68,.74,a);
                float edge=1.-smoothstep(fillet+.38,fillet+2.52,abs(y));
                float shoulder=1.-smoothstep(1.055,1.16,a);
                float blend=side*edge*shoulder*smoothstep(.06,.12,abs(vSpeech.z));
                vec3 cheek=mix(vec3(197.,142.,125.),vec3(219.,195.,176.),smoothstep(.74,1.02,a));
                if (lightness) cheek=vec3(.5*(cheek.r+cheek.b));
                c.rgb=mix(c.rgb,floor(cheek*vColor.rgb/128.),blend);
            }

            // Feather the pale bevel into the cheek below each mouth corner.
            // Cap the highlight locally without brightening the lip's interior.
            float lowerEdge = y - 9.6*(1.-a*sqrt(a));
            float feather = smoothstep(.20,.52,a)*(1.-smoothstep(.77,.94,a))
                          * (1.-smoothstep(.39,1.91,abs(lowerEdge)));
            vec3 blush = mix(vec3(195.,117.,106.),vec3(215.,180.,158.),smoothstep(-1.07,1.15,lowerEdge));
            if (lightness) blush=vec3(.5*(blush.r+blush.b));
            c.rgb=mix(c.rgb,min(c.rgb,floor(blush*vColor.rgb/128.)),.82*feather);

            // Keep the ends closed. Only the centre opens, with rounded
            // sides and a small change of curvature below the upper bow.
            // Track vowel shaping in the painted lining as well as the lips.
            float roundLip=max(0.,-vSpeech.w);
            float stretchLip=max(0.,vSpeech.w);
            float x=a/(mix(.645,.59,smoothstep(.33,1.,opening))+.109*stretchLip-.145*roundLip);
            if (x<1.) {
                float x2=x*x;
                float arch=sqrt(max(0.,1.-x2))*(1.+(.16*stretchLip-.19*roundLip)*x2);
                float bow=smoothstep(.02,.42,x)*(1.-smoothstep(.42,.91,x));
                float top=-opening*arch*(1.93+.26*bow);
                float bottom=opening*arch*(4.16+.30*x2+.5*roundLip-.39*stretchLip);
                float cover=smoothstep(-.56,.50,h-top)*smoothstep(-.60,.66,bottom-h)
                           *(1.-smoothstep(.85,1.,x))*smoothstep(.05,.31,opening);
                float depth=clamp((h-top)/max(bottom-top,.12),0.,1.);
                float tongue=smoothstep(.55,.78,depth-.47*x2)*(1.-smoothstep(.83,1.05,depth));
                vec3 tint=mix(vec3(35.,12.,24.),vec3(77.,25.,39.),depth*arch);
                tint=mix(tint,vec3(129.,52.,66.),tongue*arch*smoothstep(.36,.87,opening));
                // The aperture edge masks the teeth once, avoiding a detached highlight.
                float enamel=1.-smoothstep(.42,.82,h-top+.25*x2);
                enamel*=1.-smoothstep(.34,.70,x);
                tint=mix(tint,vec3(182.,157.,135.),enamel*smoothstep(.45,.94,opening));
                if (lightness)
                    tint=vec3(.5*(max(tint.r,max(tint.g,tint.b))+min(tint.r,min(tint.g,tint.b))));
                c.rgb=mix(c.rgb,floor(tint*vColor.rgb/128.),cover);
            }
        }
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
    // Apply to world RGB only, after fog. Keep HUD and PS2 alpha tests unchanged.
    FragColor.rgb *= fogColor.w;
#ifdef CANE_BLEND1
    if (caneBlend1 != 0) FragColor.rgb *= FragColor.a;
    FragColor1 = vec4(0.0, 0.0, 0.0, caneBlend1 == 1 ? FragColor.a : 0.0);
#endif
}
