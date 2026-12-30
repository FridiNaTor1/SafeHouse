#pragma once

// Host-only atmosphere for the v2 screen technique. Scene positions arrive in
// centimetres. This pass integrates in metres and mixes in linear SDR.
namespace slyforge::packs {
inline constexpr auto studioAir = R"GLSL(
// Uniforms 12..17 and 64 are described in the pipeline schema. The non-artist
// field, 17.y, is set only when the host knows no authored profile owns air.
bool caneAirEnabled() {
    return canePassData[17].x>.5 || canePassData[17].y>.5;
}

// Integrate a uniform haze and an exponential fog along the actual ray.
// Below the base density stays constant. This antiderivative handles rays
// crossing the layer in either direction and near-horizontal camera angles.
float caneAirFog(float eyeZ,float rayZ,float distanceM) {
    vec4 fog=canePassData[12];
    float start=canePassData[13].x;
    if(distanceM<=start || max(fog.x,fog.y)<=0.) return 0.;
    vec2 h=(eyeZ+rayZ*vec2(start,distanceM)-fog.z)/max(fog.w,.01);
    float low=min(h.x,h.y), high=max(h.x,h.y);
    float mean=exp(-max(0.,.5*(low+high)));
    if(high-low>.001) {
        float below=max(0.,min(high,0.)-low);
        mean=(below+exp(-max(low,0.))-exp(-max(high,0.)))/(high-low);
    }
    float tau=(distanceM-start)*.01*(fog.x+fog.y*clamp(mean,0.,1.));
    return 1.-exp(-min(tau,32.));
}

// The same continuous lattice feeds cloud shape, light probes and projected
// shadows. Four adjacent corners per plane, with no external noise texture.
vec4 caneAirCorners(uint index) {
    uvec4 n=index+uvec4(0u,1u,4099u,4100u);
    n=(n^(n>>16u))*2246822519u;
    n=(n^(n>>13u))*3266489917u;
    return vec4(n^(n>>16u))*(1./4294967296.);
}
float caneAirField(vec3 p) {
    uvec3 cell=uvec3(ivec3(floor(p)));
    uint address=cell.x+4099u*cell.y+15485863u*cell.z;
    vec3 f=fract(p);
    f=f*f*(3.-2.*f);
    vec4 corners=mix(caneAirCorners(address),caneAirCorners(address+15485863u),f.z);
    vec2 row=mix(corners.xz,corners.yw,f.x);
    return mix(row.x,row.y,f.y);
}
float caneAirMass(vec3 p,vec2 wind,float span) {
    vec4 layer=canePassData[15];
    float h=(p.z-layer.z)/layer.w;
    if(h<=0. || h>=1.) return 0.;
    vec2 q=(p.xy-wind*(time*canePassData[16].x))/layer.w;
    float vertical=smoothstep(.02,.19,h)*(1.-smoothstep(.59,.99,h));
    if(canePassData[16].z>.5) {
        q=vec2(dot(q,wind),dot(q,vec2(-wind.y,wind.x)))*vec2(.23,2.1);
        q.y+=.42*h+.18*sin(q.x*2.7);
        vertical*=.63*smoothstep(.26,.64,h);
    }
    // At grazing angles a step crosses more than one fine feature. Filter
    // those bands toward their mean rather than leaving parallel stripes.
    float region=caneAirField(vec3(q*.47,5.25));
    float shape=mix(caneAirField(vec3(q*1.42,h*1.75)),.5,smoothstep(.29,.72,span));
    float fringe=.5;
    if(span<.3) fringe=mix(caneAirField(vec3(q*3.47,h*3.2)),.5,smoothstep(.11,.3,span));
    float density=dot(vec3(region,shape,fringe),vec3(.56,.32,.12));
    float edge=.81-.66*layer.x+.13*h*h;
    float rim=(1.-smoothstep(.04,.14,abs(density-edge)))*(1.-smoothstep(.06,.14,span));
    if(rim>0.) density+=.095*rim*(caneAirField(vec3(q*7.2+shape,h*2.7))-.5);
    return vertical*smoothstep(edge-.10,edge+.12,density)*smoothstep(0.,.16,layer.x);
}

// Clip against the first visible surface and the lower and upper cloud
// boundaries. Limit grazing paths and fade out the distant sampling limit.
vec2 caneAirSlab(vec3 eye,vec3 ray,float limit) {
    vec4 layer=canePassData[15];
    float end=min(limit,2000.);
    if(abs(ray.z)<1.e-6) {
        if(eye.z<layer.z || eye.z>layer.z+layer.w) return vec2(0.);
        return vec2(0.,min(end,layer.w*8.));
    }
    vec2 cuts=(layer.z+vec2(0.,layer.w)-eye.z)/ray.z;
    float start=max(0.,min(cuts.x,cuts.y));
    return vec2(start,min(min(end,max(cuts.x,cuts.y)),start+layer.w*8.));
}

// x/y are the two angles in degrees. z selects daylight or moonlight.
vec3 caneAirDirection() {
    vec2 a=radians(canePassData[14].xy);
    return vec3(cos(a.x)*cos(a.y),sin(a.x)*cos(a.y),sin(a.y));
}
struct CaneAirLight {
    vec3 dir, direct, ambient, transmittance, scatter;
};
// The scene is already SDR. Roll off only additional in-scattering, so a
// forward lobe cannot bleach the entire horizon or grade the source twice.
vec3 caneAirSoftPeak(vec3 light) {
    return min(light,vec3(.62))+.38*(1.-exp(-max(vec3(0.),light-.62)/.38));
}
CaneAirLight caneAirSource(vec3 ray) {
    CaneAirLight l;
    l.dir=caneAirDirection();
    float day=1.-canePassData[14].z;
    float up=smoothstep(-.19,.12,l.dir.z);
    float mu=clamp(dot(ray,l.dir),-1.,1.);
    // Approximate RGB optical depths for one vertical column. A finite
    // horizon prevents an infinite slant path in this single-scatter model.
    vec3 r=vec3(.046,.108,.265)*canePassData[13].z;
    vec3 m=vec3(.035)*canePassData[13].w;
    float towardLight=inversesqrt(max(0.,l.dir.z)*max(0.,l.dir.z)+.012);
    l.direct=mix(vec3(.085,.12,.19),vec3(1.,.97,.91),day)*up*exp(-(r+m)*towardLight);
    l.ambient=mix(vec3(.013,.023,.049),vec3(.25,.33,.46),day*up);
    float height=max(0.,ray.z);
    vec3 tau=(r+m)*inversesqrt(height*height+.0025);
    l.transmittance=exp(-tau);
    float rayleigh=.75*(1.+mu*mu);
    const float g=.72;
    float mie=(1.-g*g)/pow(1.+g*g-2.*g*mu,1.5);
    vec3 phase=(r*rayleigh+m*mie)/max(r+m,vec3(.000001));
    l.scatter=caneAirSoftPeak(l.ambient*.48+l.direct*phase*.63);
    return l;
}
vec3 caneAirSky(vec3 c,vec3 ray,CaneAirLight l) {
    float amount=canePassData[13].y;
    float discOnly=canePassData[108].x;
    if(amount<=0. && discOnly<=0.) return c;
    vec3 sky=discOnly>0. ? c : c*l.transmittance+(1.-l.transmittance)*l.scatter;
    float size=canePassData[14].w;
    if(size>0. && l.dir.z>0.) {
        float d=length(ray-l.dir);
        float radius=2.*sin(.5*radians(size));
        float edge=max(1.e-5,pixel.y*length(clipToWorld[1].xyz));
        float disc=1.-smoothstep(max(0.,radius-edge),radius+edge,d);
        float limb=sqrt(max(0.,1.-d*d/max(radius*radius,1.e-9)));
        sky+=disc*(.68+.32*limb)*l.direct*mix(2.4,4.,canePassData[14].z);
    }
    return mix(c,sky,max(amount,discOnly));
}

// Front-to-back radiance and extinction with a short self-shadow probe.
// Keep the opacity-weighted range so foreground haze covers the clouds
// only as far as the illuminated parts of the deck.
vec4 caneAirVolume(vec3 eye,vec3 ray,float limit,vec2 wind,CaneAirLight l,out float rangeM) {
    rangeM=0.;
    vec2 slab=caneAirSlab(eye,ray,limit);
    if(slab.y<=slab.x) return vec4(0.);
    float stepM=(slab.y-slab.x)/14.;
    float thick=canePassData[15].w, extinction=canePassData[15].y;
    float angular=2.*pixel.y*length(clipToWorld[1].xyz);
    vec4 sum=vec4(0.);
    for(int i=0;i<14;i++) {
        float t=slab.x+(float(i)+.5)*stepM;
        vec3 p=eye+ray*t;
        float span=max(stepM,t*angular)/thick;
        float mass=caneAirMass(p,wind,span)*(1.-smoothstep(1450.,2000.,t));
        if(mass<.0005) continue;
        float optical=.36*caneAirMass(p+l.dir*(.31*thick),wind,span)+.1*mass;
        float sun=exp(-extinction*optical);
        float h=clamp((p.z-canePassData[15].z)/thick,0.,1.);
        vec3 radiance=l.ambient*(.53+.52*h)+l.direct*(.08+(.36+.52*h)*sun);
        float rim=canePassData[98].y;
        if(rim>0.) {
            float mu=clamp(dot(ray,l.dir),-1.,1.);
            float lobe=pow(.04/max(.04,1.64-1.6*mu),1.5);
            radiance*=1.-.20*rim*(1.-sun);
            vec3 tint=mix(vec3(1.,.88,.75),vec3(.86,.95,1.),canePassData[14].z);
            radiance+=rim*tint*l.direct*(sun+.35)*lobe*(1.+.7*(1.-clamp(mass,0.,1.)));
        }
        float weight=(1.-sum.a)*(1.-exp(-mass*extinction*stepM/thick));
        sum+=weight*vec4(radiance,1.);
        rangeM+=weight*t;
        if(sum.a>.995) break;
    }
    rangeM/=max(sum.a,1.e-6);
    return sum;
}

// This estimates light loss only on visible surfaces facing the directional
// source. The depth buffer cannot identify roofs above an indoor surface.
// Receiver visibility is independent of the camera's solar aperture. A
// roof in front of the camera must not dim a sunny stretch of open water.
// Integrate the same moving layer along a ray in world metres.
float caneAirOcclusion(vec3 p,vec2 wind,vec3 ray) {
    if(ray.z<=.005 || canePassData[15].x<=0. || canePassData[15].y<=0.) return 0.;
    vec2 slab=caneAirSlab(p,ray,2000.);
    if(slab.y<=slab.x) return 0.;
    float stepM=(slab.y-slab.x)/7., sum=0.;
    for(int i=0;i<7;i++) {
        float t=slab.x+(float(i)+.5)*stepM;
        sum+=caneAirMass(p+ray*t,wind,stepM/canePassData[15].w)*(1.-smoothstep(1450.,2000.,t));
    }
    return 1.-exp(-sum*stepM*canePassData[15].y/canePassData[15].w);
}
float caneAirTransmission(vec3 p,vec3 light) {
    if(canePassData[16].w<=0. || !caneAirEnabled()) return 1.;
    float a=radians(canePassData[16].y);
    float amount=canePassData[16].w*smoothstep(.005,.055,light.z);
    return 1.-amount*caneAirOcclusion(p,vec2(cos(a),sin(a)),light);
}
float caneAirShadow(vec2 uv,vec3 p,vec2 wind,vec3 light) {
    if(light.z<=.01) return 0.;
    float facing=max(0.,dot(sfNormalAt(uv,p*100.),light));
    if(facing<=0.) return 0.;
    return facing*caneAirOcclusion(p,wind,light)*smoothstep(.01,.12,light.z);
}
// Broad cloud radiance for rough reflections. The camera path retains
// its finer 14-step multiple-density integration and separate history.
vec3 caneAirReflection(vec3 origin,vec3 ray) {
    CaneAirLight l=caneAirSource(ray);
    vec3 clearSky=caneAirSky(vec3(0.),ray,l);
    if(canePassData[96].x<0. || canePassData[15].x<=0. || ray.z<=.005) return clearSky;
    float a=radians(canePassData[16].y);
    float opacity=caneAirOcclusion(.01*origin,vec2(cos(a),sin(a)),ray);
    vec3 cloudy=(l.ambient*.79+l.direct*(.68-.52*opacity))*canePassData[13].y;
    return mix(clearSky,cloudy,opacity);
}

// Called only by Operation::Sky. Spatial sampling uses the same resolved
// pixel as sfDepth, with no interpolation across an occluding silhouette.
//  1 = current scene's native coverage, -1 = no verified sky in this view.
//  0 is reserved for standalone screens without a scene draw handoff.
bool caneAirOpening(vec2 uv) {
    if(canePassData[96].x<0.) return false;
    if(canePassData[96].x<.5) return sfDepth(uv)<=1.e-8;
    ivec2 size=textureSize(caneB,0);
    ivec2 cell=clamp(ivec2(uv*vec2(size)),ivec2(0),size-1);
    vec4 sampleMask=texelFetch(caneB,cell,0);
    return canePassData[100].x>.5 ? sampleMask.a>254.5/255. : sampleMask.r>.5;
}

// Screen-space light shafts. Count visible sky openings toward the projected
// light, without sampling out of bounds or adding a second local-light pass.
float caneAirShafts(vec2 uv,vec3 ray,vec3 light) {
    mat4 vp=mat4(canePassData[4],canePassData[5],canePassData[6],canePassData[7]);
    vec4 clip=vp*vec4(light,0.);
    if(clip.w<=.001 || light.z<=0.) return 0.;
    vec2 st=.5+.5*clip.xy/clip.w;
    if(any(lessThan(min(st,1.-st),pixel))) return 0.;
    float facing=smoothstep(.81,.998,dot(ray,light));
    if(facing<=0.) return 0.;
    float openings=0.;
    for(int i=0;i<12;i++) {
        float f=(float(i)+.5)/12.;
        vec2 sampleUV=mix(uv,st,f);
        if(caneAirOpening(sampleUV)) openings+=f/6.;
    }
    return openings*facing;
}

float caneAirY(vec3 c) { return dot(c,vec3(.2126,.7152,.0722)); }

// Approximate single scattering on the finite view segment. At fraction f
// towards the vanishing point, the reverse depth of a directional ray starting
// at distance t is depth * endM * (1-f) / t. A foreground sample thus bounds
// the length of the visible, illuminated segment. Only the sky mask admits
// incident light. A dark unresolved backdrop is not an opening.
vec3 caneAirBeam(vec2 uv,vec3 eye,vec3 ray,float depth,float endM,float fog,CaneAirLight light) {
    float mu=clamp(dot(ray,light.dir),0.,1.);
    if(mu<=.78 || light.dir.z<=.01) return vec3(0.);
    mat4 vp=mat4(canePassData[4],canePassData[5],canePassData[6],canePassData[7]);
    vec4 clip=vp*vec4(light.dir,0.);
    if(clip.w<=.001) return vec3(0.);
    vec2 sun=.5+.5*clip.xy/clip.w;
    if(any(lessThan(min(sun,1.-sun),pixel))) return vec3(0.);
    vec3 incoming=vec3(0.);
    float clearM=max(4.,canePassData[13].x), stopM=endM, openWeight=0.;
    for(int i=0;i<16;++i) {
        float f=(float(i)+.5)/16.;
        vec2 st=mix(uv,sun,f);
        if(caneAirOpening(st)) {
            float w=(6./16.)*f*(1.-f);
            incoming+=w*caneDecode(sfSample(st));
            openWeight+=w;
        } else {
            float z=sfDepth(st);
            if(z<=1.e-8) return vec3(0.);
            stopM=min(stopM,endM*depth*(1.-f)/z);
            if(stopM<=clearM) return vec3(0.);
        }
    }
    float y=caneAirY(incoming);
    if(y<=.00001) return vec3(0.);
    float through=caneAirFog(eye.z,ray.z,stopM)-caneAirFog(eye.z,ray.z,clearM);
    float medium=min(fog,max(0.,through));
    // Forward lobe with g=.65, normalized to one at its peak. Incoming
    // chromaticity comes from the same ungraded sky samples as the aperture.
    float phase=pow(.1225/(.1225+1.3*(1.-mu)),1.5)*smoothstep(.78,.89,mu);
    float visibility=smoothstep(.04,.66,openWeight)*smoothstep(.002,.03,y);
    vec3 tint=mix(vec3(1.),clamp(incoming/y,vec3(.25),vec3(2.)),.24);
    // Sample the illuminated part of the visible beam in metres. Only
    // incident energy changes. Baked lanterns and shadows keep their colour.
    float trans=caneAirTransmission(eye+ray*mix(clearM,stopM,.6),light.dir);
    vec3 energy=light.direct*canePassData[101].rgb*tint*(2.2*phase*medium*visibility*trans*canePassData[17].z);
    return .095*(1.-exp(-energy/.095));
}

)GLSL"
R"GLSL(
// Drift redistributes the existing medium. Neither wind nor a lamp creates
// density. The two bands are advected in metres, not in screen coordinates.
float caneMistVariation(vec3 p,vec2 wind) {
    vec4 mist=canePassData[64];
    if(mist.x<=0.) return 0.;
    vec3 q=(p-vec3(wind*(time*mist.y),0.))/mist.z;
    q.z*=1.6;
    float broad=caneAirField(q);
    float detail=caneAirField(q.yzx*1.83+vec3(3.2,broad,5.7));
    return mist.x*clamp(1.23*(broad-.5)+.46*(detail-.5),-.7,.7);
}
float caneMistOpacity(vec3 eye,vec3 ray,float limit,vec2 wind,float baseFog) {
    vec4 density=canePassData[12];
    float start=canePassData[13].x;
    float stride=canePassData[64].z*.5;
    float correction=0.;
    // Keep near samples fixed when the background moves. Fade to the exact
    // analytical integral beyond five feature widths, including on long rays.
    for(int i=0;i<10;i++) {
        float at=start+float(i)*stride;
        if(at>=limit) break;
        float span=min(stride,limit-at);
        vec3 p=eye+ray*(at+.5*span);
        float height=exp(-max(0.,p.z-density.z)/density.w);
        float allowed=1.-smoothstep(6.,10.,float(i)+.5);
        correction+=span*(density.x+density.y*height)*allowed*caneMistVariation(p,wind);
    }
    return clamp(1.-(1.-baseFog)*exp(-clamp(.01*correction,-.38,.38)),0.,1.);
}

// Only submitted per-tile lights. Integrate their intersections with the
// unoccluded part of the view ray, from the clear foreground to resolved
// scene depth. Use the existing scatter pass exclusively if it is enabled.
vec3 caneMistLamps(vec2 uv,vec3 eye,vec3 ray,float limit,vec2 wind) {
    if(canePassData[2].z>0. || canePassData[3].x>.5 ||
       caneLightData[0].w!=2. || sfLightCount()<=0) return vec3(0.);
    uvec4 tile=caneLightTiles[caneTile(uv)];
    vec3 energy=vec3(0.);
    for(int word=0;word<4;word++) {
        uint bits=tile[word];
        for(int bit=0;bit<32 && bits!=0u;bit++) {
            uint enabled=bits&1u;
            bits>>=1;
            if(enabled==0u) continue;
            int i=word*32+bit;
            if(i>=sfLightCount()) break;
            vec4 source=caneLightData[1+2*i];
            vec3 relative=(source.xyz-camera.xyz)*.01;
            float radius=source.w*.01;
            float along=dot(relative,ray);
            vec3 side=relative-along*ray;
            float disc=radius*radius-dot(side,side);
            if(!(radius>0. && disc>0.)) continue;
            float reach=sqrt(disc);
            float lo=max(canePassData[13].x,along-reach), hi=min(limit,along+reach);
            if(hi<=lo) continue;
            float medium=caneAirFog(eye.z,ray.z,hi)-caneAirFog(eye.z,ray.z,lo);
            if(medium<=0.) continue;
            float mid=.5*(lo+hi);
            // Two Gauss samples of the same squared radial falloff used on
            // surfaces. Light colour and power come directly from the grid.
            vec2 t=mid-along+vec2(-.28867513,.28867513)*(hi-lo);
            vec2 a=clamp((disc-t*t)/(radius*radius),0.,1.);
            float mass=medium*(1.+caneMistVariation(eye+ray*mid,wind));
            vec4 radiance=caneLightData[2+2*i];
            energy+=radiance.rgb*radiance.a*min(1.,mass*.5*dot(a,a));
        }
    }
    return .18*(1.-exp(-min(energy,vec3(4.))*canePassData[64].w/.18));
}

vec3 caneAirEvaluateAt(vec2 uv,vec3 current,int debugMode,bool sky) {
    float depth=sfDepth(uv);
    if(!sky && depth<=1.e-8) return current;
    bool clouds=canePassData[15].x>0. && canePassData[15].y>0.;
    if(sky && !clouds && canePassData[13].y<=0. && canePassData[108].x<=0.) return current;
    vec3 eye=camera.xyz*.01;
    vec4 infinity=clipToWorld*vec4(uv*2.-1.,0.,1.);
    vec3 delta=sky ? infinity.xyz-camera.xyz*infinity.w : (sfWorld(uv)-camera.xyz)*.01;
    float magnitude=length(delta);
    if(!(magnitude>1.e-7)) return current;
    vec3 ray=delta/magnitude;
    float end=sky ? 2000. : magnitude;
    float fog=sky ? 0. : caneAirFog(eye.z,ray.z,end);
    if(!sky && fog<=0. && !clouds) return current;
    CaneAirLight light=caneAirSource(ray);
    float angle=radians(canePassData[16].y);
    vec2 wind=vec2(cos(angle),sin(angle));
    bool mist=fog>0. && depth>.000001;
    if(mist && canePassData[64].x>0.) fog=caneMistOpacity(eye,ray,end,wind,fog);
    bool local=canePassData[17].w>.5 && !sky;
    float lit=1.;
    vec3 incident=vec3(0.);
    vec3 scene=vec3(0.);
    if(local) {
        scene=caneDecode(sfSample(uv));
        float clearM=max(4.,canePassData[13].x);
        vec3 inputRgb=debugMode==0 ? current : texture(caneA,uv).rgb;
        float y=min(caneAirY(scene),caneAirY(caneDecode(inputRgb)));
        lit=smoothstep(clearM,clearM+6.,end)*smoothstep(.022,.086,y);
        if(mist && lit>0. && canePassData[17].z>0.)
            incident=caneAirBeam(uv,eye,ray,depth,end,fog,light);
        fog*=lit;
    }
    float rangeM=0.;
    vec4 cloud=vec4(0.);
    if(clouds) cloud=caneAirVolume(eye,ray,end,wind,light,rangeM);
    float cloudFog=cloud.a>0. ? caneAirFog(eye.z,ray.z,rangeM) : 0.;
    if(debugMode==1) return vec3(mix(fog,cloudFog,cloud.a));
    if(debugMode==2) return vec3(cloud.a);
    vec3 base=caneDecode(current), result=base;
    if(sky) result=caneAirSky(base,ray,light);
    else if(clouds && canePassData[16].w>0. && canePassData[97].x<=0.) {
        float shade=caneAirShadow(uv,eye+delta,wind,light.dir);
        result*=1.-mix(.72,.22,canePassData[14].z)*shade*canePassData[16].w;
    }
    vec3 air=light.ambient*.74+light.scatter*.51;
    if(!local && canePassData[17].z>0. && max(fog,cloudFog)>0.)
        air+=.68*light.direct*canePassData[101].rgb*canePassData[17].z*caneAirShafts(uv,ray,light.dir);
    air=caneAirSoftPeak(air);
    if(local) {
        // Keep the unlit medium below the receiver's luminance. Only a
        // registered emitter or a verified opening may add local radiance.
        float y=caneAirY(scene);
        air*=mix(vec3(1.),clamp(scene/max(.001,y),vec3(.25),vec3(2.)),.5);
        air*=min(1.,.80*caneAirY(result)/max(.00001,caneAirY(air)));
    }
    result=mix(result,air,fog)*(1.-cloud.a)+mix(cloud.rgb,air*cloud.a,cloudFog);
    if(mist && lit>0. && cloud.a<1.) {
        if(canePassData[64].w>0.) incident+=caneMistLamps(uv,eye,ray,end,wind);
        result+=(1.-cloud.a)*max(vec3(0.),1.-result)*incident*lit;
    }
    if(all(equal(base,result))) return current;
    return caneEncode(clamp(result,0.,1.));
}
vec3 caneAirEvaluate(vec2 uv,vec3 current,int debugMode) {
    if(!caneAirEnabled()) return current;
    bool sky=false,throughLayer=false,additive=false;
    vec4 sampleLayer=vec4(0.);
    if(canePassData[100].x>.5 && debugMode==0) {
        ivec2 size=textureSize(caneB,0);
        ivec2 cell=clamp(ivec2(uv*vec2(size)),ivec2(0),size-1);
        sampleLayer=texelFetch(caneB,cell,0);
        sky=sampleLayer.a>254.5/255.;
        throughLayer=sampleLayer.a>0. && !sky;
        if(canePassData[100].z>.5 && sampleLayer.a==0. && any(greaterThan(sampleLayer.rgb,vec3(0.)))) {
            if(canePassData[100].w>.5) {
                // Additive drops keep their native brightness on top of
                // the new background, independent of the daylight setting.
                additive=true;
                throughLayer=true;
            } else {
                // Recover only the measured late-SKY difference. Preserve the
                // native stars under moonlight, and fade them with the same
                // daylight curve as the sky. Never widen caneAirOpening().
                float day=(1.-canePassData[14].z)*smoothstep(-.19,.12,caneAirDirection().z);
                day*=smoothstep(0.,1.,canePassData[13].y);
                vec3 delta=texelFetch(sceneTexture,cell,0).rgb-sampleLayer.rgb;
                current=clamp(current-day*delta,0.,1.);
                sky=true;
            }
        }
    } else sky=caneAirOpening(uv);
    vec3 inputColour=throughLayer ? sampleLayer.rgb : current;
    vec3 result=caneAirEvaluateAt(uv,inputColour,debugMode,sky||throughLayer);
    // Keep the measured native foreground, including its rounding and
    // earlier screen adjustments. Apply only the transmitted sky delta.
    return throughLayer?clamp(current+(additive?1.:sampleLayer.a)*(result-inputColour),0.,1.):result;
}
vec3 caneAtmosphere(vec2 uv,vec3 current) {
    return caneAirEvaluate(uv,current,0);
}
vec3 caneAtmosphereDebug(vec2 uv,int mode) {
    return caneAirEvaluate(uv,vec3(0.),mode);
}
)GLSL";
} // namespace slyforge::packs
