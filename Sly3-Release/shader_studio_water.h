#pragma once

// Host-only v2 pass. Requires the native canal probe, caneA at scene size,
// the original colour/depth pair and the same camera as the depth resolve.
namespace slyforge::packs {
inline constexpr auto studioWater = R"GLSL(
#ifndef CANE_STUDIO_WATER_LAYERS
// Standalone Venice-mask fixtures use only the original v_canal helpers.
bool caneDrawnLayer() { return false; }
vec4 caneWaterPixel(vec2 uv) { return vec4(0.); }
bool caneWaterAvailable() { return surface.w>0.; }
float caneLayerMask(vec2 uv,int layer) { return sfCanalMask(uv); }
float caneSurfaceCoverage(vec2 uv,vec3 p,out float z,out int layer) {
    z=camera.z-surface.w;
    layer=-1;
    return sfCanalCoverage(uv,p);
}
#endif
vec2 caneWaterAxis(int i) {
    return i==0 ? vec2(1,0) : i==1 ? vec2(-1,0) : i==2 ? vec2(0,1) : vec2(0,-1);
}
bool caneWaterInside(vec2 st) {
    return all(greaterThanEqual(min(st,1.-st),pixel));
}

// World-anchored drops. Only the four nearest cells can reach the point.
// The envelope vanishes before a drop gets a new centre or leaves the grid.
vec3 caneDropSeed(vec2 cell) {
    vec3 q=fract(cell.xyx*vec3(.1031,.11369,.13787));
    q+=dot(q,q.yzx+19.19);
    return fract((q.xxy+q.yzz)*q.zyx);
}
vec3 caneDropSlope(vec2 p,float t,float footprint) {
    float visible=1.-smoothstep(1.3,5.,footprint);
    if(visible<=0.) return vec3(0.);
    vec2 grid=p/58., base=floor(grid-.5);
    vec3 drop=vec3(0.);
    for(int i=0;i<4;i++) {
        vec2 cell=base+vec2(i&1,i>>1);
        vec3 seed=caneDropSeed(cell);
        float clock=t*(.84+.43*seed.y)+seed.x;
        float age=fract(clock);
        vec2 jitter=caneDropSeed(cell+floor(clock)*vec2(.71,1.31)).xy-.5;
        vec2 d=(grid-cell-.5-.52*jitter)*58.;
        float r=length(d);
        float x=r-32.*sqrt(age);
        float envelope=smoothstep(0.,.07,age)*(1.-smoothstep(.15,.95,age));
        float band=exp(-.039*x*x)*envelope;
        drop.xy+=d/max(r,.5)*(.105*band*sin(.69*x));
        drop.z=max(drop.z,band*max(0.,cos(.69*x)));
    }
    return visible*drop;
}

// Derivatives of four surface waves in cm, filtered by their projected
// phase change across a pixel. No deformation of the level or its collision.
vec3 caneWaveSlope(vec2 p,vec2 du,vec2 dv,float t,vec3 amounts) {
    const vec4 k=6.2831853/vec4(161.,93.,39.,19.);
    const vec4 dx=vec4(.8,-.28,.6,-.96);
    const vec4 dy=vec4(.6,.96,-.8,-.28);
    vec4 cycle=k*(p.x*dx+p.y*dy)-sqrt(981.*k)*t;
    vec4 rate=k*max(abs(du.x*dx+du.y*dy),abs(dv.x*dx+dv.y*dy));
    vec4 band=1.-smoothstep(vec4(.85),vec4(3.1),rate);
    vec4 a=k*vec4(.64,.31,.12,.061)*amounts.xxyy*band*cos(cycle);
    vec3 surfaceWave=vec3(dot(a,dx),dot(a,dy),0.);
    if(amounts.z>0.) surfaceWave+=amounts.z*caneDropSlope(p,t,max(length(du),length(dv)));
    return surfaceWave;
}

vec3 caneWaterScene(vec2 uv) {
    return caneDrawnLayer()?textureLod(caneA,uv,0.).rgb:sfSample(uv);
}
float caneSameLayer(vec2 uv,int layer,float height) {
    if(!caneDrawnLayer()) return caneLayerMask(uv,layer);
    vec4 m=caneWaterPixel(uv);
    // Account for the half-float storage precision without crossing locks.
    return m.b<.5 && abs(m.a-height)<=max(2.,abs(height)*.001)?m.g:0.;
}
// Depth contains only the topmost surface. Distort existing water colour,
// never infer a riverbed. Validate every bilinear tap to keep a foreground
// silhouette or dry bank out of the filtered result.
vec3 caneWaterDistort(vec2 uv,vec2 shift,vec3 base,int layer,float height) {
    if(dot(shift,shift)<1.e-6) return base;
    vec2 target=uv+shift*pixel;
    if(!caneWaterInside(target)) return base;
    if(dot(shift,shift)>4.) {
        vec2 mid=(floor(mix(uv,target,.5)/pixel)+.5)*pixel;
        if(caneSameLayer(mid,layer,height)<.5) return base;
    }
    vec2 texel=target/pixel-.5, f=fract(texel);
    vec3 result=base;
    for(int i=0;i<4;i++) {
        vec2 corner=vec2(i&1,i>>1);
        vec2 w=mix(1.-f,f,corner);
        vec2 at=(floor(texel)+.5+corner)*pixel;
        float weight=w.x*w.y;
        if(weight<1.e-5 || !caneWaterInside(at)) continue;
        float cover=caneSameLayer(at,layer,height);
        if(cover>0.) result+=weight*cover*(caneDecode(textureLod(caneA,at,0.).rgb)-base);
    }
    return result;
}

float caneBankContact(vec2 uv,vec3 p,float unit) {
    float contact=0.;
    float stride=floor(clamp(7./max(unit,.1),1.,4.)+.5);
    for(int i=0;i<4;i++) {
        vec2 at=uv+pixel*caneWaterAxis(i)*stride;
        if(!caneWaterInside(at) || sfDepth(at)<=.000001) continue;
        vec3 d=sfWorld(at)-p;
        float rise=smoothstep(3.,9.,d.z)*(1.-smoothstep(21.,38.,d.z));
        contact=max(contact,rise*(1.-smoothstep(10.,35.,length(d.xy))));
    }
    return contact;
}

// Trace against resolved scene depth. Break at the first blocker, even when
// the intersection is rejected. Never smear the last sample off screen.
vec4 caneWaterRay(mat4 vp,vec3 origin,vec3 dir,float unit,float rough) {
    if(dir.z<=.004) return vec4(0.);
    vec4 start=vp*vec4(origin,1.), ray=vp*vec4(dir,0.);
    float lo=0., hi=clamp(5.*unit,6.,24.);
    for(int i=0;i<18;i++) {
        vec4 q=start+hi*ray;
        if(q.w<=.001) break;
        vec2 st=.5+.5*q.xy/q.w;
        if(!caneWaterInside(st)) break;
        vec3 pos=origin+dir*hi;
        if(sfDepth(st)>.000001 && dot(pos-sfWorld(st),pos-camera.xyz)>=0.) {
            for(int j=0;j<6;j++) {
                float mid=.5*(lo+hi);
                vec4 cut=start+mid*ray;
                vec2 at=.5+.5*cut.xy/cut.w;
                vec3 test=origin+dir*mid;
                if(sfDepth(at)>.000001 && dot(test-sfWorld(at),test-camera.xyz)>=0.) {
                    hi=mid;
                    st=at;
                } else lo=mid;
            }
            // Read exact texel centres. A candidate in front of the ray
            // after refinement usually marks an unrelated silhouette.
            vec2 centre=(floor(st/pixel)+.5)*pixel;
            vec3 hit=sfWorld(centre);
            float reach=clamp(1.5+2.*unit+.006*hi,2.,18.);
            float gap=length(hit-(origin+dir*hi));
            float trust=(1.-smoothstep(.45*reach,reach,gap))*smoothstep(2.,11.,hit.z-origin.z);
            vec2 border=min(centre,1.-centre);
            trust*=smoothstep(.006,.055,min(border.x,border.y));
            if(!(trust>0.)) break;
            vec3 centreRgb=caneDecode(caneWaterScene(centre));
            vec3 sharp=centreRgb;
            vec2 subpixel=(st-centre)/pixel;
            vec3 sum=vec3(0.);
            float support=0.;
            for(int k=0;k<4;k++) {
                vec2 at=centre+pixel*caneWaterAxis(k);
                if(!caneWaterInside(at) || sfDepth(at)<=.000001) continue;
                vec3 other=sfWorld(at);
                if(other.z<=origin.z+1.) continue;
                float weight=1.-smoothstep(reach,2.*reach,length(other-hit));
                vec3 rgb=caneDecode(caneWaterScene(at));
                // Subpixel interpolation uses only the depth-matched
                // neighbours. A direct linear fetch could pull in a post.
                sharp+=weight*max(0.,dot(subpixel,caneWaterAxis(k)))*(rgb-centreRgb);
                sum+=weight*rgb;
                support+=weight;
            }
            trust*=smoothstep(.9,2.9,support);
            vec3 filtered=(sum+centreRgb)/(support+1.);
            return vec4(mix(sharp,filtered,rough),trust);
        }
        lo=hi;
        hi*=1.43;
    }
    return vec4(0.);
}

// Optional artistic water column. The original drawing has only a single
// surface depth. Thickness is supplied in metres, never inferred from colour.
vec3 caneWaterColumn(vec3 body,vec3 p,float facing,float phase,float footprint) {
    vec3 medium=canePassData[65].yzw;
    if(medium.x<=0. && medium.z<=0.) return body;
    // Snell transmission into water with IOR 1.333 bounds the optical path
    // even at grazing incidence. A dry pixel never reaches this helper.
    float cosT=sqrt(max(.001,1.-.5625*(1.-facing*facing)));
    float metres=medium.x/cosT;
    vec3 transmission=exp(-metres*vec3(.48,.16,.085));
    vec3 colour=body*transmission;
    float energy=dot(body,vec3(.2126,.7152,.0722));
    colour+=vec3(.16,.76,.93)*energy*medium.y*(1.-transmission);
    if(medium.z>0. && energy>0.) {
        vec2 q=p.xy*.032;
        vec2 wave=vec2(sin(q.x+.34*phase+sin(q.y*.86)),
                       sin(q.y*.77-.49*phase+cos(q.x)));
        q+=.78*wave;
        float focus=cos(q.y+q.x*.61+phase*.6)+sin(q.x-.57*q.y-.37*phase);
        float filterWidth=clamp(footprint*.046,.025,.75);
        float caustic=1.-smoothstep(.0,.09+filterWidth,abs(focus));
        float energyRatio=medium.z*caustic*(1.-smoothstep(.09,.62,filterWidth));
        colour+=.55*energyRatio*transmission*colour*(1.-colour);
    }
    return colour;
}
// The bright strip across moving waves is a finite light reflection.
// It can land outside the on-screen light tile, so consider the submitted
// list. A traced shadow is only required for a contributing highlight.
float caneWaterLobe(vec3 n,vec3 v,vec3 l,float roughness) {
    vec3 h=v+l;
    float cosine=clamp(dot(n,h)*inversesqrt(max(1.e-7,dot(h,h))),0.,1.);
    float a=mix(.046,.245,roughness*roughness);
    float a2=a*a;
    float q=1.-cosine*cosine*(1.-a2);
    float d=a2/max(a2,q);
    return d*d*(1.-.72*roughness)*smoothstep(.0,.13,dot(n,l));
}
bool caneWaterLit(vec3 p,vec3 l,float range,float bias) {
#ifdef CANE_STUDIO_WORLD
    if(canePassData[65].x>.0) {
        CaneBHit h=caneBWalk(p+vec3(0.,0.,bias),l,min(range,canePassData[21].w),true);
        return !h.incomplete && h.id<0;
    }
#endif
    return true;
}
vec3 caneWaterGlints(vec3 p,vec3 n,vec3 v,float spread,float unit) {
    float bias=clamp(1.2*unit,.95,5.);
    vec3 light=vec3(0.);
    for(int i=0;i<sfLightCount();++i) {
        vec4 s=caneLightData[1+2*i];
        vec3 delta=s.xyz-p;
        float range2=dot(delta,delta);
        if(delta.z<1. || range2>4.*s.w*s.w) continue;
        vec3 dir=delta*inversesqrt(range2);
        float glint=caneWaterLobe(n,v,dir,spread);
        float dist=sqrt(range2);
        float falloff=1.-smoothstep(.15,2.,dist/max(1.,s.w));
        if(glint*falloff<.002) continue;
        vec4 c=caneLightData[2+2*i];
        if(caneWaterLit(p,dir,max(.2,dist-12.),bias))
            light+=glint*falloff*c.rgb*c.a;
    }
#if defined(CANE_STUDIO_AIR) && defined(CANE_STUDIO_WORLD)
    if(canePassData[97].w>.5 && canePassData[65].x>0.) {
        vec3 dir=caneAirDirection();
        float glint=caneWaterLobe(n,v,dir,spread);
        if(dir.z>0. && glint>.001 && caneWaterLit(p,dir,canePassData[21].w,bias))
            light+=6.*glint*caneAirSource(dir).direct*caneAirTransmission(.01*p,dir);
    }
#endif
    float grazing=pow(1.-clamp(dot(v,n),0.,1.),5.);
    light*=.45+1.6*grazing;
    return light/(1.+light);
}
// Transparent jets and falling sheets have no horizontal mirror plane.
// Animate fine striations along gravity and keep the authored water tint
// and original highlights. Phase and footprint are in world centimetres.
vec3 caneStream(vec2 uv,vec3 current,vec4 mask,vec4 a,vec4 b) {
    vec4 farPoint=clipToWorld*vec4(uv*2.-1.,0.,1.);
    vec3 ray=farPoint.xyz-camera.xyz*farPoint.w;
    float scale=mask.a/max(length(ray),1e-8);
    vec3 p=camera.xyz+ray*scale;
    float unit=2.*pixel.y*scale*length(clipToWorld[1].xyz-camera.xyz*clipToWorld[1].w);
    float t=time*b.w;
    float u=dot(p.xy,vec2(.79,.613)), v=-p.z;
    float wide=sin(.106*u+.024*v-3.4*t+sin(.047*u-.92*t));
    float flow=sin(.27*u+.055*v-8.6*t+.84*wide);
    float detail=sin(.59*u-.021*v+3.1*t+.93*flow)*(1.-smoothstep(1.5,4.,unit));
    float crest=(1.-smoothstep(4.,12.,unit))*smoothstep(.41,1.,.52*flow+.31*wide+.17*detail);
    vec3 original=caneDecode(current);
    // Use the same medium and clarity as a pool. Tilt its local sampling
    // coordinates upright to keep the caustic detail off the XY plane.
    vec3 body=caneWaterColumn(original,vec3(u,v,0.),1.,t,unit);
    body*=1.+.10*a.y*wide+.07*a.z*detail;
    body+=crest*(.21*b.y+.17*canePassData[97].z)*(1.-body);
    if(all(equal(body,original))) return current;
    return mix(current,caneEncode(clamp(body,0.,1.)),mask.g);
}
vec3 caneWater(vec2 uv,vec3 current) {
    // [10] reflection, waves, ripples, rain. [11] displacement (px),
    // edge foam, reflection softness, and animation speed.
    vec4 a=canePassData[10], b=canePassData[11];
    if(!caneWaterAvailable() || (!caneDrawnLayer() && sfDepth(uv)<=.000001) ||
       (all(lessThanEqual(a,vec4(0.))) && b.y<=0. &&
        canePassData[65].y<=0. && canePassData[65].w<=0. && canePassData[97].z<=0.)) return current;
    vec3 p;
    int layer=-1;
    float z,cover;
    if(caneDrawnLayer()) {
        vec4 mask=caneWaterPixel(uv);
        if(!(mask.g>0.)) return current;
        if(mask.b>.5) return caneStream(uv,current,mask,a,b);
        vec4 farPoint=clipToWorld*vec4(uv*2.-1.,0.,1.);
        vec3 ray=farPoint.xyz-camera.xyz*farPoint.w;
        z=mask.a;
        if(abs(ray.z)<1e-8 || (z-camera.z)*ray.z<=0.) return current;
        p=camera.xyz+ray*((z-camera.z)/ray.z);
        cover=mask.g;
    } else {
        p=sfWorld(uv);
        cover=caneSurfaceCoverage(uv,p,z,layer);
        if(!(cover>0.)) return current;
        p.z=z;
    }
    mat4 vp=mat4(canePassData[4],canePassData[5],canePassData[6],canePassData[7]);
    float w=(vp*vec4(p,1.)).w;
    if(!(w>.001)) return current;
    vec3 view=normalize(camera.xyz-p);
    float side=view.z<0.?-1.:1.;
    vec3 right=clipToWorld[0].xyz, up=clipToWorld[1].xyz;
    vec2 dx=2.*pixel.x*w*(right.xy-view.xy*right.z/(side*max(abs(view.z),.001)));
    vec2 dy=2.*pixel.y*w*(up.xy-view.xy*up.z/(side*max(abs(view.z),.001)));
    float unit=2.*pixel.y*w*length(up);
    vec3 wave=caneWaveSlope(p.xy,dx,dy,time*b.w,a.yzw);
    vec2 slope=wave.xy;
    vec3 n=side*normalize(vec3(-slope,1.));
    vec3 original=caneDecode(current), body=original;
    if(b.x>0.) {
        vec2 shift=16.*vec2(dot(normalize(right).xy,slope),dot(normalize(up).xy,slope));
        body=caneWaterDistort(uv,shift*(b.x/max(1.,length(shift))),body,layer,z);
    }
    float facing=clamp(dot(view,n),0.,1.);
    body*=1.+clamp(.85*(facing-abs(view.z)),-.08,.08);
    body=caneWaterColumn(body,p,facing,time*b.w,unit);
    if(a.x>0. && side>0.) {
        vec3 ray=reflect(-view,n);
        vec4 r=caneWaterRay(vp,p+vec3(0.,0.,.5),ray,unit,b.z);
#ifdef CANE_STUDIO_WORLD
        if(canePassData[65].x>0. && ray.z>.001 && r.a<.999) {
            // Trace only the unaccounted portion. A silhouette or a missing
            // hierarchy must never provide an unchecked screen-space hit.
            float bias=clamp(unit*1.1,.8,4.);
            vec3 start=p+vec3(0.,0.,bias);
            CaneBHit h=caneBWalk(start,ray,canePassData[21].w,false);
            vec3 beyond=vec3(0.);
            float trust=0.;
            if(!h.incomplete && h.id>=0 && h.t>bias*2.) {
                vec3 tint=caneBTex(caneBTri(h.id)+6).rgb;
                beyond=max(tint*tint,caneBEmission(h.id));
                trust=smoothstep(.02,.18,-dot(caneBNormal(h,ray),ray));
                trust*=1.-smoothstep(.75,1.,h.t/canePassData[21].w);
            }
#ifdef CANE_STUDIO_AIR
            if(!h.incomplete && h.id<0 && caneAirEnabled() && canePassData[13].y>0.) {
                beyond=caneAirReflection(start,ray);
                trust=.48*smoothstep(.005,.15,ray.z)*canePassData[13].y;
            }
#endif
            float add=(1.-r.a)*trust*canePassData[65].x;
            if(add>0.) r=vec4((r.rgb*r.a+beyond*add)/(r.a+add),r.a+add);
        }
#endif
        float fresnel=.0204+.9796*pow(1.-facing,5.);
        body=mix(body,r.rgb,a.x*r.a*fresnel*(1.-.45*b.z));
    }
    if(canePassData[97].z>0.)
        body+=canePassData[97].z*caneWaterGlints(p,n,view,b.z,unit)*max(vec3(0.),1.-body);
    // The thin crest borrows the underlying colour, so a black surface
    // cannot emit light. Rain never extends beyond the validated mask.
    body+=.65*wave.z*body*(1.-body);
    if(b.y>0.) {
        float foam=b.y*caneBankContact(uv,p,unit);
        body+=foam*clamp(.27+length(slope),.27,.45)*max(vec3(0.),vec3(.81,.89,.92)-body);
    }
    if(all(equal(body,original))) return current;
    return mix(current,caneEncode(clamp(body,0.,1.)),cover);
}
)GLSL";
} // namespace slyforge::packs
