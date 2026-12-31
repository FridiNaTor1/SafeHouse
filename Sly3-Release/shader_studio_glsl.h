#pragma once
// Inputs 0 and 1 retain the v1 scene/depth pair. Units 2..7 are assigned by
// the host only. UVs, unlike integer framebuffer coordinates, are shared by
// the full, half and quarter grids. No dispatch or write is exposed to packs.
namespace slyforge::packs {
inline constexpr auto studioBlockVk = R"GLSL(
    layout(offset=400) vec4 caneLightData[257];
    layout(offset=4512) uvec4 caneLightTiles[144];
    layout(offset=6816) vec4 canePassData[112];
    layout(offset=8608) uvec4 caneInputPairs[3];
)GLSL";
inline constexpr auto studioBlockGl = R"GLSL(
layout(std140) uniform CaneStudio {
    vec4 caneLightData[257];
    uvec4 caneLightTiles[144];
    vec4 canePassData[112];
};
)GLSL";

inline constexpr auto extraInputsVk = R"GLSL(
#define caneA sampler2D(caneImages[caneInputPairs[0].x],caneSamplers[caneInputPairs[0].y])
#define caneB sampler2D(caneImages[caneInputPairs[0].z],caneSamplers[caneInputPairs[0].w])
)GLSL";
inline constexpr auto extraInputsGl = R"GLSL(
uniform sampler2D caneA, caneB;
)GLSL";

inline constexpr auto studioLighting = R"GLSL(
vec3 caneDecode(vec3 c){
    c=max(c,vec3(0));
    return mix(c/12.92,pow((c+0.055)/1.055,vec3(2.4)),step(vec3(.04045001),c));
}
vec3 caneEncode(vec3 c){
    c=max(c,vec3(0));
    return mix(c*12.92,1.055*pow(c,vec3(1./2.4))-.055,step(vec3(.00313081),c));
}
int sfLightCount(){return int(caneLightData[0].x);}
int sfLightCapacity(){return int(caneLightData[0].y);}
// The flat diagnostic is defined at exact pixel centres. Reconstruct them
// before measuring a radius, independent of raster interpolation precision.
vec3 caneFixtureSurface(vec2 uv) {
    vec2 resolution=round(1./pixel);
    vec2 cell=floor(uv*resolution)+.5-.5*resolution;
    return vec3(cell*(vec2(1600.,900.)/resolution),0.);
}
int caneTile(vec2 uv) {
    ivec2 tile=clamp(ivec2(uv*vec2(16,9)),ivec2(0),ivec2(15,8));
    return tile.y*16+tile.x;
}
vec3 caneHeatmap(vec2 uv){
    uvec4 mask=caneLightTiles[caneTile(uv)];
    int count=0;
    for(int w=0;w<4;++w) {
        uint bits=mask[w];
        for(int i=0;i<32 && bits!=0u;++i){ count++; bits&=bits-1u; }
    }
    vec2 cell=fract(uv*vec2(16,9));
    if(cell.x<.012 || cell.y<.017) return vec3(.16,.27,.39);
    float t=float(count)/max(float(sfLightCapacity()),1.);
    return mix(vec3(0.018,0.038,0.088),mix(vec3(.04,.96,.78),vec3(1.,.32,.08),t),
               sqrt(t));
}
// Short-range occlusion along a lamp ray. No visibility claim for geometry
// behind the camera or hidden by the nearest depth sample. Units are cm.
float caneContact(vec3 p,vec3 n,vec3 ray,float distanceToLight) {
    mat4 vp=mat4(canePassData[4],canePassData[5],canePassData[6],canePassData[7]);
    float reach=min(180.,distanceToLight);
    float bias=max(1.,length(camera.xyz-p)*max(pixel.x,pixel.y)*1.25);
    float hit=0.;
    for(int s=1;s<=6;++s){
        float t=reach*(float(s)/7.);
        vec3 q=p+bias*n+ray*t;
        vec4 clip=vp*vec4(q,1.);
        if(clip.w<=0.) break;
        vec2 st=clip.xy/clip.w*.5+.5;
        if(any(lessThan(st,pixel)) || any(greaterThan(st,1.-pixel))) break;
        if(sfDepth(st)<=.000001) continue;
        vec3 h=sfWorld(st);
        float gap=dot(q-h,normalize(q-camera.xyz));
        float thickness=2.*bias+t*.14;
        hit=max(hit,smoothstep(.35*bias,1.5*bias,gap)*
                    (1.-smoothstep(thickness,thickness*2.,gap))*(1.-.4*float(s)/7.));
    }
    return 1.-hit*canePassData[2].w;
}
#ifdef CANE_LAMP_BVH
float caneLampVisibility(vec3 p,vec3 n,vec4 source);
#endif
// Only the tile's set bits can reach a radial test. No eight-light loop
// unrolling here; the eight legacy queries remain available independently.
vec3 caneLocalMasked(vec2 uv,vec3 p,vec3 n,out vec3 shine,out vec3 scatter,int first,out uint coverage) {
    coverage=0u;
    vec3 incoming=vec3(0.);
    shine=vec3(0.); scatter=vec3(0.);
    uvec4 mask=caneLightTiles[caneTile(uv)];
    float eyeDist=length(camera.xyz-p);
    vec3 view=(camera.xyz-p)/max(eyeDist,.0001);
    bool fixture=canePassData[3].x>.5;
    for(int w=0;w<4;++w){
        uint bits=mask[w];
        for(int b=0;b<32 && bits!=0u;++b){
            uint test=bits&1u;
            bits>>=1;
            if(test==0u) continue;
            int idx=32*w+b;
            if(idx>=sfLightCount()) break;
            if(first>=0 && (idx<first || idx>=first+24)) continue;
            vec4 source=caneLightData[1+2*idx];
            vec4 col=caneLightData[2+2*idx];
            vec3 diff=source.xyz-p;
            float d2=dot(diff,diff), r2=source.w*source.w;
            vec3 peak=col.rgb*col.a;
            if(!fixture && canePassData[2].z>0.) {
                // Finite ray segment through the lamp's sphere of influence.
                vec3 rel=source.xyz-camera.xyz;
                float proj=-dot(view,rel);
                float disc=r2-(dot(rel,rel)-proj*proj);
                if(disc>0.) {
                    float halfChord=sqrt(disc);
                    float chord=max(0.,min(eyeDist,proj+halfChord)-max(0.,proj-halfChord));
                    scatter+=peak*chord/(2.*source.w)*clamp(disc/r2,0.,1.);
                }
            }
            if(d2>=r2 || d2<=1e-8) continue;
            vec3 ray=diff*inversesqrt(d2);
            float nl=max(dot(n,ray),0.);
            if(nl<=0.) continue;
            float a=1.-d2/r2;
            vec3 irradiance=peak*(a*a*nl);
#ifdef CANE_LAMP_MASK
            bvec4 ranked=equal(vec4(float(idx)),canePassData[8]);
            if(!fixture && any(ranked)) {
                float visibility=-1.;
#ifdef CANE_LAMP_BVH
                if(canePassData[99].x>0.) visibility=caneLampVisibility(p,n,source);
#endif
                bool geometry=visibility>=0.;
                if(!geometry && canePassData[2].w>0.)
                    visibility=caneContact(p,n,ray,sqrt(d2));
                if(visibility>=0.) {
                    if(first==-2 && any(greaterThan(irradiance,vec3(0.)))) {
                        // R and G: actual attenuation. B: completed tests,
                        // geometry in the low nibble, contact in the high.
                        uint lane=ranked.x?1u:ranked.y?2u:ranked.z?4u:8u;
                        coverage|=lane<<(geometry?16u:20u);
                        if(visibility<1.) coverage|=lane<<(geometry?0u:8u);
                    }
                    irradiance*=visibility;
                }
            }
#else
            if(!fixture && canePassData[2].w>0. && any(equal(vec4(float(idx)),canePassData[8])))
                irradiance*=caneContact(p,n,ray,sqrt(d2));
#endif
            if(first>=0 && any(greaterThan(irradiance,vec3(0.))))
                coverage|=1u<<uint(idx-first);
            incoming+=irradiance;
            if(!fixture && canePassData[2].y>0.) {
                vec3 h=ray+view;
                float nh=clamp(dot(n,h)*inversesqrt(max(1.e-8,dot(h,h))),0.,1.);
                float exponent=mix(96.,6.,clamp(camera.w,0.,1.));
                shine+=irradiance*pow(nh,exponent);
            }
        }
    }
    return incoming;
}
vec3 caneLocal(vec2 uv,vec3 p,vec3 n,out vec3 shine,out vec3 scatter) {
    uint unused;
    return caneLocalMasked(uv,p,n,shine,scatter,-1,unused);
}
vec3 sfIrradiance(vec2 uv){
    if(sfDepth(uv)<=.000001) return vec3(0.);
    vec3 p=sfWorld(uv),spec,fog;
    return caneLocal(uv,p,sfNormalAt(uv,p),spec,fog);
}
)GLSL";

inline constexpr auto studioLookMain = R"GLSL(
void main(){
    vec4 initial=texture(sceneTexture,vertexUV);
    vec3 rgb=sfPathLighting(vertexUV,sfShade(initial.rgb,vertexUV));
    if(any(isnan(rgb))||any(isinf(rgb)))rgb=initial.rgb;
    fragOutput=vec4(clamp(rgb,0.,1.),initial.a);
}
)GLSL";

// One host-only operation program per backend. Parameters and operation
// selection are per draw, never built from identifiers supplied by a pack.
enum class Operation : int {
    Final=0, DisplayLinear=1, Local=2, Threshold=3, Box=4, BlurX=5, BlurY=6,
    Combine=7, Composite=8, Tiles=9, Depth=10, Normals=11, Light=12,
    Diffuse=13, Specular=14, Fixture=15, Scene=16, Copy=17, Coverage=18, DepthBytes=19, Grade=20, Lens=21, AOField=22, Ambient=23,
    Hierarchy=24, Reflection=25, Sky=26, Water=27, World=28,
    Adapt=29, Meter=30, Focus=31, Edges=32, Reproject=33,
    SkyTransmission=106, SkySamples=107, SkyStars=108, SurfaceMasks=109,
    SkyMask=91, KeyVisibility=92, DirectKey=93,
    Aperture=94, SolarGlare=95, Rain=96, LampShadowMask=97, RainFinal=101,
    Indirect=34, Smooth=35, WorldSum=36
};
inline constexpr auto studioOperations = R"GLSL(
#ifdef CANE_STUDIO_IMAGES
vec4 caneSurfaceData(vec2 uv) {
    // Accept only native sky samples that survived scene drawing. Test
    // water once per screen pixel, even for complex user functions.
    float sky=0.,water=0.;
    vec3 point=vec3(0.);
    bool stream=false;
    if(canePassData[102].z>.5)
        sky=texelFetch(caneA,ivec2(gl_FragCoord.xy),0).r;
#ifdef CANE_STUDIO_WATER_LAYERS
    if(canePassData[102].w>.5 && sky<.5) {
        if(canePassData[103].x>.5) water=caneDrawnPoint(uv,point,stream);
        else {
            water=caneLayerMask(uv,-1);
            if(water>0.) point=sfWorld(uv);
        }
    }
#endif
    // RG coverage, B projection selector. A holds the level for planar
    // water or camera distance for streams (a height is ambiguous there).
    if(!(water>0.) || any(isnan(point)) || any(isinf(point))) return vec4(sky,0.,0.,0.);
    float value=stream ? length(point-camera.xyz) : point.z;
    return vec4(sky,water,stream?1.:0.,clamp(value,-65000.,65000.));
}
#endif
vec3 caneProcess(int op,vec2 uv,vec3 initial){
    vec4 tuning=canePassData[1];
    if(op==0) return mix(initial,clamp(texture(caneA,uv).rgb,0.,1.),frameData.w);
    if(op==1) return caneEncode(texture(caneA,uv).rgb);
    if(op==16) return initial;
    if(op==18) return caneCoverage(uv);
#ifdef CANE_LAMP_MASK
    if(op==97) return caneCoverage(uv);
#endif
    if(op==17) return texture(caneA,uv).rgb;
    if(op==19) {
        uint z=uint(round(clamp(sfDepth(uv),0.,1.)*16777215.));
        return vec3(uvec3(z,z>>8u,z>>16u)&uvec3(255u))/255.;
    }
#ifdef CANE_STUDIO_COLOUR
    if(op==20) return caneGrade(uv,texture(caneA,uv).rgb);
    if(op==21) return caneLens(uv,texture(caneA,uv).rgb);
#endif
#ifdef CANE_STUDIO_SCREEN
    if(op==22) return caneOcclusionRaw(uv);
    if(op==23) return caneOcclusion(uv,int(canePassData[19].x));
    if(op==24) return caneScreenHiZ(uv);
    if(op==25) return caneReflection(uv,int(canePassData[19].x));
#endif
#ifdef CANE_STUDIO_WEATHER
    if(op==94) return caneAperture();
    if(op==95) return mix(initial,clamp(caneSolarGlare(uv),0.,1.),frameData.w);
#ifdef CANE_STUDIO_WORLD
    if(op==96) return caneRain(uv);
    if(op==101) return mix(initial,clamp(caneRain(uv),0.,1.),frameData.w);
#endif
#endif
#ifdef CANE_STUDIO_AIR
    if(op==107) {
        // The fixed-function EQUAL test rejects each nonzero native sample.
        // Also require the unmodified final resolved depth to be exactly zero.
        return vec3(texelFetch(depthTexture,ivec2(gl_FragCoord.xy),0).r==0.?1.:0.);
    }
    if(op==91) {
        // Actual native sky pixels at the same sample position, before and
        // after world drawing. RGB byte identity catches masked objects
        // that change colour without writing Z. Never classify by hue.
        ivec2 c=ivec2(gl_FragCoord.xy);
        vec3 pre=round(texelFetch(caneA,c,0).rgb*255.);
        vec3 post=round(texelFetch(sceneTexture,c,0).rgb*255.);
        float a=texelFetch(caneB,c,0).r, b=texelFetch(depthTexture,c,0).r;
        bool covered=a>0. || any(notEqual(pre,round(canePassData[96].yzw*255.)));
        // In the private 4x test b is a normalized visibility count.
        // Only clear sky that passed on all four samples may transmit.
        bool same=canePassData[100].y>.5 ? a==0. && b==1. : a==b;
        bool seen=covered && same && all(equal(pre,post));
        return vec3(seen?1.:0.,covered?1.:0.,same?1.:0.);
    }
    if(op==26){
        int mode=int(canePassData[19].x);
        return mode==0?caneAtmosphere(uv,texture(caneA,uv).rgb):caneAtmosphereDebug(uv,mode);
    }
#endif
#ifdef CANE_STUDIO_WATER
    if(op==27) return canePassData[19].x>0.?vec3(caneLayerMask(uv,-1)):caneWater(uv,texture(caneA,uv).rgb);
#endif
#ifdef CANE_STUDIO_WORLD
    if(op==28) return caneWorld(uv);
#ifdef CANE_STUDIO_AIR
    if(op==92) return caneKeyVisibility(uv);
    if(op==93) return caneKeyComposite(uv);
#endif
#endif
#ifdef CANE_STUDIO_TEMPORAL
    if(op==29) return caneAdaptation();
    if(op==30) return caneMeter(uv,canePassData[19].x>0.);
    if(op==31) return caneDefocus(uv,canePassData[19].x>0.);
    if(op==32) return caneEdgeAA(uv,int(canePassData[57].x),canePassData[19].x>0.);
#endif
    if(op==34) {
        vec3 base=caneDecode(texture(caneA,uv).rgb);
        float z=sfDepth(uv);
        if(z<=.000001) return texture(caneA,uv).rgb;
        vec3 inc=texture(caneB,uv).rgb;
        if(canePassData[39].z>0. || canePassData[38].w>0.) {
            // Resolve lighting samples on the same side of each silhouette.
            vec2 stride=canePassData[39].xy;
            vec2 grid=uv/stride-.5, f=fract(grid);
            vec3 weighted=vec3(0.);
            float sum=0.;
            for(int y=0;y<2;++y) for(int x=0;x<2;++x) {
                vec2 st=(floor(grid)+vec2(x,y)+.5)*stride;
                st=clamp(st,stride*.5,1.-stride*.5);
                float diff=abs(sfDepth(st)-z)/z;
                float k=(x==0?1.-f.x:f.x)*(y==0?1.-f.y:f.y)*exp2(-52.*diff);
                weighted+=k*texture(caneB,st).rgb;
                sum+=k;
            }
            inc=weighted/max(.025,sum);
        }
        return caneEncode(clamp(base+inc*(1.-base),0.,1.));
    }
    if(op==35) {
        // Small separable à-trous kernel, guided by matched depth and luma.
        vec2 delta=canePassData[19].yz*canePassData[0].yz;
        float z=sfDepth(uv);
        vec3 c=texture(caneA,uv).rgb;
        vec3 sum=6.*c;
        float weight=6.;
        for(int i=-2;i<=2;++i){
            if(i==0) continue;
            vec2 st=uv+float(i)*delta;
            float dz=abs(sfDepth(st)-z)/max(z,.000001);
            vec3 neighbour=texture(caneA,st).rgb;
            float diff=abs(dot(neighbour-c,vec3(.2126,.7152,.0722)));
            float k=(abs(i)==1?4.:1.)*exp2(-80.*dz-9.*diff);
            sum+=neighbour*k; weight+=k;
        }
        return sum/weight;
    }
    if(op==36) return texture(caneA,uv).rgb+texture(caneB,uv).rgb;
    if(op==3){
        vec3 c=caneDecode(texture(caneA,uv).rgb);
        float y=dot(c,vec3(.2126,.7152,.0722));
        float k=max(tuning.y,.0001), q=clamp((y-tuning.x+k)/(2.*k),0.,1.);
        return c*(max(y-tuning.x,k*q*q)/max(y,.0001));
    }
    if(op==4){
        vec2 d=canePassData[0].yz*.5;
        return .25*(texture(caneA,uv+d).rgb+texture(caneA,uv-d).rgb+
                    texture(caneA,uv+vec2(-d.x,d.y)).rgb+texture(caneA,uv+vec2(d.x,-d.y)).rgb);
    }
    if(op==5 || op==6){
        vec2 d=canePassData[0].yz*(tuning.z*.25)*(op==5?vec2(1,0):vec2(0,1));
        vec3 c=texture(caneA,uv).rgb*6.;
        c+=4.*(texture(caneA,uv-d).rgb+texture(caneA,uv+d).rgb);
        return (c+texture(caneA,uv-2.*d).rgb+texture(caneA,uv+2.*d).rgb)/16.;
    }
    if(op==7) return mix(texture(caneA,uv).rgb,texture(caneB,uv).rgb,.25);
    if(op==8){
        vec3 a=texture(caneA,uv).rgb;
        if(tuning.w<=0.) return a;
        vec3 base=caneDecode(a);
        return caneEncode(clamp(base+tuning.w*texture(caneB,uv).rgb*(1.-base),0.,1.));
    }
    if(op==9) return caneHeatmap(uv);
    if(op==15){
        vec3 sp,fog;
        vec3 test=caneLocal(uv,caneFixtureSurface(uv),vec3(0,0,1),sp,fog);
        // Two deterministic QA frames expose pre-transfer irradiance at
        // 16-bit precision without requiring float download on either API.
        if(canePassData[9].x>0.) {
            vec3 code=floor(clamp(test,0.,1.)*65535.+.5);
            return (canePassData[9].x<1.5?floor(code/256.):mod(code,256.))/255.;
        }
        return caneEncode(test+vec3(.012));
    }
    vec3 inputRgb=texture(caneA,uv).rgb;
    if(sfDepth(uv)<=.000001) return op==2?inputRgb:vec3(0.);
    vec3 p=sfWorld(uv);
    if(op==10) return vec3(1./(1.+length(p-camera.xyz)/1500.));
    vec3 n=sfNormalAt(uv,p);
    if(dot(n,n)<.95) return op==2?inputRgb:vec3(0.);
    if(op==11) return .5+.5*n;
    vec3 spec,fog;
    vec3 incident=caneLocal(uv,p,n,spec,fog);
    vec3 linear=caneDecode(inputRgb);
    // The resolved image already includes the original forward lighting.
    // These are optional additional terms, never replacement albedo.
    vec3 diffuse=incident*linear*canePassData[2].x;
    spec*=canePassData[2].y;
    if(op==12) return caneEncode(incident);
    if(op==13) return caneEncode(diffuse);
    if(op==14) return caneEncode(spec);
    vec3 extra=diffuse+spec+fog*canePassData[2].z;
    return caneEncode(clamp(linear+extra*(1.-linear),0.,1.));
}
void main(){
    vec4 original=texture(sceneTexture,vertexUV);
#ifdef CANE_STUDIO_WATER
    if(caneDrawnLayer()) original=texture(caneA,vertexUV);
#endif
#ifdef CANE_STUDIO_AIR
    if(int(canePassData[0].x)==108) {
        ivec2 c=ivec2(gl_FragCoord.xy);
        vec3 pre=texelFetch(caneA,c,0).rgb;
        vec4 stars=texelFetch(caneB,c,0);
        vec3 post=texelFetch(sceneTexture,c,0).rgb;
        // A separate replay of late native SKY geometry. Its measured
        // transparency must independently explain the original scene RGB.
        vec3 predicted=round(255.*(stars.rgb+(1.-stars.a)*pre));
        bool accepted=stars.a>0. && stars.a<1. &&
            all(lessThanEqual(abs(predicted-round(post*255.)),vec3(1.)));
        // For additive particles the replay includes the original sky so
        // each blend sees the same destination rounding as the native one.
        // Only accept exact, non-saturated RGB bytes with a positive change.
        if(canePassData[100].w>.5) {
            vec3 before=round(pre*255.), after=round(post*255.);
            accepted=all(equal(round(stars.rgb*255.),after)) &&
                     all(lessThan(after,vec3(255.))) &&
                     all(greaterThanEqual(after,before)) && any(greaterThan(after,before));
        }
        // Forward identical prefix RGB into operation 91. Its original
        // coverage, depth and strict colour tests remain mandatory.
        fragOutput=vec4(pre,accepted?1.:0.);
        return;
    }
    if(int(canePassData[0].x)==106) {
        ivec2 c=ivec2(gl_FragCoord.xy);
        vec4 sky=texelFetch(caneA,c,0);
        if(canePassData[100].x< -1.5) { // final late SKY selection, QA only
            fragOutput=vec4(vec3(sky.a==0. && any(greaterThan(sky.rgb,vec3(0.)))?1.:0.),1.);
            return;
        }
        if(canePassData[100].x<0.) { // explicit QA only
            fragOutput=vec4(vec3(sky.a),1.);
            return;
        }
        vec4 mask=texelFetch(depthTexture,c,0);
        vec3 flags=mask.rgb;
        vec4 layer=texelFetch(caneB,c,0);
        vec3 post=texelFetch(sceneTexture,c,0).rgb;
        float t=1.-layer.a;
        vec3 predicted=round(255.*(layer.rgb+t*sky.rgb));
        // Reject foreign draws even if their Z is unchanged. The two
        // RGBA8 roundings may disagree by a single native code.
        bool verified=flags.g>.5 && flags.b>.5 && layer.a>0. && layer.a<1. &&
            all(lessThanEqual(abs(predicted-round(post*255.)),vec3(1.)));
        // Alpha 255 is reserved for the original strict opening test.
        // 1..254 are measured partial transmission, 0 stays protected.
        float code=verified?t:flags.r>.5 && layer.a==0.?1.:0.;
        // A late SKY draw cannot open the solar aperture. At code 0
        // only, the otherwise unused RGB identifies a proven SKY prefix.
        // Leave even an additive lamp's footprint to the original path.
        bool late=mask.a>.5 && flags.r<.5 && flags.g>.5 && flags.b>.5 &&
            all(equal(layer,vec4(0.)));
        vec3 rgb=canePassData[100].z>.5 && code==0. && !late ? vec3(0.) : sky.rgb;
        fragOutput=vec4(rgb,code);
        return;
    }
#endif
#ifdef CANE_STUDIO_TEMPORAL
    if(int(canePassData[0].x)==33){
        fragOutput=caneTemporal(vertexUV);
        return;
    }
#endif
#ifdef CANE_STUDIO_IMAGES
    if(int(canePassData[0].x)==109) {
        fragOutput=caneSurfaceData(vertexUV);
        return;
    }
#endif
    vec3 result=caneProcess(int(canePassData[0].x),vertexUV,original.rgb);
#ifdef CANE_STUDIO_WEATHER
    int finalOp=int(canePassData[0].x);
    if((finalOp==0 || finalOp==95 || finalOp==101) && caneLampData[2].w!=0.)
        result=caneReconGlass(vertexUV,result);
#endif
    if(any(isnan(result)) || any(isinf(result))) result=original.rgb;
    fragOutput=vec4(result,original.a);
#ifdef CANE_STUDIO_AIR
    if(int(canePassData[0].x)==91 && canePassData[100].z>.5)
        fragOutput.a=texelFetch(caneA,ivec2(gl_FragCoord.xy),0).a;
#endif
}
)GLSL";
} // namespace slyforge::packs
