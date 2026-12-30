#pragma once
// Append after studioLighting in the host's operation program only.
// caneB is an RGBA8 UNORM nearest atlas, caneA the current SDR colour.
// [20] grid corner and spacing, [21] node/triangle counts, room, reach,
// [22..24] emitters and CDF, [24].y = 1 for pure BVH secondary rays,
// [26] optional linear environment and gain,
// [27] diffuse/specular gains, roughness and debug ID.
// [38] ray count, second bounce strength, sky gain, ray scale.
namespace slyforge::packs::bvh {
inline constexpr auto glsl=R"GLSL(
vec4 caneBTex(int i) {
    return texelFetch(caneB,ivec2(i%1024,i/1024),0);
}
vec2 caneBPair(int i) {
    vec4 b=floor(caneBTex(i)*255.+.5);
    return b.xz+256.*b.yw;
}
int caneBTri(int id) { return 4*int(canePassData[21].x)+8*id; }
void caneBVertices(int id,out vec3 a,out vec3 b,out vec3 c) {
    int i=caneBTri(id);
    vec2 ab=caneBPair(i+1);
    vec4 grid=canePassData[20];
    a=grid.xyz+vec3(caneBPair(i),ab.x)*grid.w;
    b=grid.xyz+vec3(ab.y,caneBPair(i+2))*grid.w;
    c=grid.xyz+vec3(caneBPair(i+3),caneBPair(i+4).x)*grid.w;
}
vec3 caneBOct(vec2 v) {
    vec2 p=2.*v-1.;
    vec3 n=vec3(p,1.-abs(p.x)-abs(p.y));
    n.xy+=mix(vec2(1),vec2(-1),step(vec2(0),n.xy))*max(0.,-n.z);
    return normalize(n);
}
struct CaneBHit { int id; float t; vec2 uv; bool incomplete; };
vec3 caneBNormal(CaneBHit h,vec3 ray) {
    int i=caneBTri(h.id);
    vec4 p=caneBTex(i+5);
    vec3 n=caneBOct(caneBTex(i+4).zw)*(1.-h.uv.x-h.uv.y)+
           caneBOct(p.xy)*h.uv.x+caneBOct(p.zw)*h.uv.y;
    if(dot(n,n)<1.e-8) return -ray;
    return normalize(n)*(dot(n,ray)>0.?-1.:1.);
}
// The walk either returns a proven nearest hit, a miss, or an explicit
// incomplete result. A hit can terminate a visibility ray immediately.
#ifdef CANE_VK_RAY_QUERY
layout(set=3,binding=0) uniform accelerationStructureEXT caneRayScene;
CaneBHit caneBWalkSoftware(vec3 origin,vec3 ray,float reach,bool anyHit) {
#else
CaneBHit caneBWalk(vec3 origin,vec3 ray,float reach,bool anyHit) {
#endif
    CaneBHit hit=CaneBHit(-1,reach,vec2(0),false);
    vec3 inv=mix(vec3(-1),vec3(1),step(vec3(0),ray))/max(abs(ray),vec3(1.e-12));
    vec4 grid=canePassData[20];
    vec3 relative=grid.xyz-origin;
    int count=int(canePassData[21].x), index=0;
    for(int it=0;it<192 && index<count;++it) {
        int base=index*4;
        vec2 bounds=caneBPair(base+1), meta=caneBPair(base+3);
        vec3 p=(relative+grid.w*vec3(caneBPair(base),bounds.x))*inv;
        vec3 q=(relative+grid.w*vec3(bounds.y,caneBPair(base+2)))*inv;
        vec3 nearT=min(p,q), farT=max(p,q);
        float lo=max(max(nearT.x,nearT.y),max(0.,nearT.z));
        float hi=min(min(farT.x,farT.y),min(hit.t,farT.z));
        int endIndex=int(meta.x);
        if(lo>hi) { index=endIndex; continue; }
        ++index;
        if(index!=endIndex) continue;
        int first=int(meta.y)/4, size=int(meta.y)%4+1;
        for(int j=0;j<4 && j<size;++j) {
            int id=first+j;
            vec3 a,b,c;
            caneBVertices(id,a,b,c);
            vec3 e=b-a, f=c-a, pvec=cross(ray,f), tvec=origin-a;
            float det=dot(e,pvec);
            if(abs(det)<1.e-7) continue;
            float u=dot(tvec,pvec)/det;
            if(u<0. || u>1.) continue;
            vec3 qvec=cross(tvec,e);
            float v=dot(ray,qvec)/det;
            if(v<0. || u+v>1.) continue;
            float t=dot(f,qvec)/det;
            if(t>.05 && t<hit.t) {
                hit=CaneBHit(id,t,vec2(u,v),false);
                if(anyHit) return hit;
            }
        }
    }
    if(index<count) { hit.incomplete=true; hit.id=-1; }
    return hit;
}
#ifdef CANE_VK_RAY_QUERY
// One identity instance, one non-indexed triangle geometry. The host uses
// the same already filtered opaque atlas as the software walk. No face
// culling, no rescaling of the ray or of the caller's centimetre bias.
CaneBHit caneBWalk(vec3 origin,vec3 ray,float reach,bool anyHit) {
    CaneBHit miss=CaneBHit(-1,reach,vec2(0),false);
    if(!(reach>.05) || isinf(reach) || any(isnan(origin)) || any(isinf(origin)) ||
       any(isnan(ray)) || any(isinf(ray)) || dot(ray,ray)<=0.) return miss;
    rayQueryEXT query;
    uint flags=gl_RayFlagsOpaqueEXT;
    if(anyHit) flags|=gl_RayFlagsTerminateOnFirstHitEXT;
    rayQueryInitializeEXT(query,caneRayScene,flags,0xffu,origin,.05,ray,reach);
    // This scene has opaque triangles only. A candidate would indicate
    // unexpected geometry, so retry that ray through the original atlas.
    if(rayQueryProceedEXT(query)) {
        rayQueryTerminateEXT(query);
        return caneBWalkSoftware(origin,ray,reach,anyHit);
    }
    if(rayQueryGetIntersectionTypeEXT(query,true)!=gl_RayQueryCommittedIntersectionTriangleEXT)
        return miss;
    int id=int(rayQueryGetIntersectionPrimitiveIndexEXT(query,true));
    float t=rayQueryGetIntersectionTEXT(query,true);
    // At a segment boundary the query may accept an endpoint. Re-test
    // with the strict legacy interval so a valid hit behind it survives.
    if(id>=0 && id<int(canePassData[21].y) && t>.05 && t<reach &&
       int(rayQueryGetIntersectionGeometryIndexEXT(query,true))==0) {
        vec3 a,b,c;
        caneBVertices(id,a,b,c);
        if(abs(dot(b-a,cross(ray,c-a)))>=1.e-7)
            return CaneBHit(id,t,rayQueryGetIntersectionBarycentricsEXT(query,true),false);
    }
    return caneBWalkSoftware(origin,ray,reach,anyHit);
}
#endif
vec3 caneBEmission(int id) {
    vec3 c=caneBTex(caneBTri(id)+7).rgb;
    return 16.*c*c;
}
// One explicit sample on an emitting triangle. PDF is the product of
// the discrete CDF interval and the uniform density on its world area.
vec3 caneBLight(vec3 origin,vec3 n,vec3 xi,inout bool limited) {
    if(canePassData[24].x<.5) return vec3(0);
    int slot=0;
    for(int i=0;i<3 && xi.z>=canePassData[23][i];++i) ++slot;
    float pdf=canePassData[23][slot];
    if(slot>0) pdf-=canePassData[23][slot-1];
    if(pdf<=0.) return vec3(0);
    int id=int(canePassData[22][slot]);
    vec3 a,b,c;
    caneBVertices(id,a,b,c);
    vec3 delta=mix(a,mix(b,c,xi.y),sqrt(xi.x))-origin;
    float d=length(delta);
    if(d<1. || d>canePassData[21].w) return vec3(0);
    vec3 ray=delta/d;
    float projectedArea=.5*abs(dot(cross(b-a,c-a),ray));
    float form=max(0.,dot(n,ray))*projectedArea/(3.14159265*d*d*pdf);
    if(form<=0.) return vec3(0);
    CaneBHit test=caneBWalk(origin,ray,d-.1,true);
    limited=limited || test.incomplete;
    if(test.incomplete || test.id>=0) return vec3(0);
    return caneBEmission(id)*min(1.,form);
}
vec3 caneBIncoming(vec3 origin,vec3 ray,float bias,bool room,bool diffuse,
                   out float confidence,inout bool limited) {
    CaneBHit hit=caneBWalk(origin,ray,canePassData[21].w,false);
    confidence=0.;
    limited=limited || hit.incomplete;
    if(hit.incomplete) return vec3(0);
    mat4 vp=mat4(canePassData[4],canePassData[5],canePassData[6],canePassData[7]);
    bool hybrid=canePassData[24].y<.5;
    if(hit.id<0) {
        if(room) return vec3(0);
        // Screen-only objects can be absent from the opaque atlas.
        vec2 st;
        vec3 q;
        if(hybrid && sfHit(vp,origin,ray,bias,st,q) && length(q-origin)<=canePassData[21].w) {
            confidence=.45;
            return caneDecode(sfSample(st));
        }
#ifdef CANE_STUDIO_AIR
        // Only sky selected by the author contributes above the horizon.
        // Do not sample real foreground colours along an unconfirmed ray.
        if(ray.z>.005 && canePassData[38].z>0. && caneAirEnabled() && canePassData[13].y>0.) {
            confidence=smoothstep(.005,.16,ray.z)*.35;
            return confidence*canePassData[38].z*caneAirReflection(origin,ray);
        }
#endif
        // Only a supplied environment contributes. No artificial ambient.
        return canePassData[26].rgb*canePassData[26].w;
    }
    if(diffuse) {
        // Explicitly sampled lights were accounted for by caneBLight.
        for(int i=0;i<4 && i<int(canePassData[24].x);++i)
            if(hit.id==int(canePassData[22][i])) { confidence=1.; return vec3(0); }
    }
    vec3 tint=caneBTex(caneBTri(hit.id)+6).rgb;
    vec3 value=max(tint*tint,caneBEmission(hit.id));
    vec3 normal=caneBNormal(hit,ray);
    confidence=.75*smoothstep(0.,.08,-dot(normal,ray));
    if(room) {
        confidence=1.;
        // The unlit red test card is a specular target only.
        return diffuse ? vec3(0):value;
    }
    // A matched visible point can use the scene's fully textured colour.
    // Avoid substituting an unrelated foreground sample for an occluded hit.
    vec3 q=origin+ray*hit.t;
    vec4 clip=vp*vec4(q,1.);
    if(hybrid && clip.w>0.) {
        vec2 st=clip.xy/clip.w*.5+.5;
        if(all(greaterThan(st,pixel)) && all(lessThan(st,1.-pixel)) && sfDepth(st)>.000001) {
            float error=distance(sfWorld(st),q);
            float weight=1.-smoothstep(bias,3.*bias,error);
            vec2 edge=min(st,1.-st);
            weight*=smoothstep(0.,.04,min(edge.x,edge.y));
            value=mix(value,caneDecode(sfSample(st)),weight);
            confidence=mix(confidence,1.,weight);
        }
    }
    return value;
}
// A second independent surface event. Spawn at the first hit using its
// hemisphere, never at the visible camera point. No recursive shader calls.
vec3 caneBReflectDiffuse(vec3 origin,vec3 ray,float bias,vec3 xi,inout bool limited) {
    CaneBHit h=caneBWalk(origin,ray,canePassData[21].w,false);
    limited=limited || h.incomplete;
    if(h.incomplete || h.id<0) return vec3(0);
    for(int i=0;i<4 && i<int(canePassData[24].x);++i)
        if(h.id==int(canePassData[22][i])) return vec3(0);
    vec3 n=caneBNormal(h,ray);
    if(dot(n,n)<.95 || -dot(n,ray)<.01) return vec3(0);
    vec3 start=origin+ray*h.t+n*bias;
    vec3 tint=caneBTex(caneBTri(h.id)+6).rgb;
    // The atlas stores a baked approximation. Cap reflectance so a bright
    // surface cannot amplify light from an already lit secondary sample.
    vec3 throughput=min(tint*tint,vec3(.8));
    vec3 d=sfBounceRay(n,fract(xi.xy+vec2(.13279,.73526)));
    float confidence;
    vec3 scattered=caneBIncoming(start,d,bias,false,true,confidence,limited);
    vec3 direct=caneBLight(start,n,fract(xi.zxy+vec3(.81,.39,.18)),limited);
    return throughput*min(vec3(2.),direct+scattered);
}
vec3 caneBGgx(vec3 n,vec3 view,float roughness,vec2 xi) {
    float a=max(roughness*roughness,.0001);
    float ct=sqrt((1.-xi.x)/max(.000001,1.+(a*a-1.)*xi.x));
    vec3 x=normalize(cross(n,abs(n.z)<.999 ? vec3(0,0,1):vec3(1,0,0)));
    float phi=6.2831853*xi.y;
    vec3 h=n*ct+(x*cos(phi)+cross(n,x)*sin(phi))*sqrt(max(0.,1.-ct*ct));
    return reflect(-view,normalize(h));
}
// Independent deterministic dimensions. A single scalar multiplied for
// all three samples creates visible diagonal patterns on flat receivers.
vec3 caneBRandom(vec2 uv) {
    uvec2 cell=uvec2(uv*vec2(16384,16384));
    uvec3 v=uvec3(cell.x+16384u*cell.y)^uvec3(214013u,301957u,571291u);
    v^=v>>16u;
    v*=uvec3(0x739bb721u,0xa52741bdu,0x94b42e19u);
    v^=v>>13u;
    v*=uvec3(0xb334d245u,0x5d1e5c7bu,0x8a27bdf1u);
    v^=v>>16u;
    return vec3(v>>8u)/16777216.;
}
vec3 caneWorld(vec2 uv) {
    vec4 options=canePassData[27];
    int debug=int(options.w);
    bool room=canePassData[21].z>.5;
    vec3 p,n,view,base;
    float bias=.6;
    if(room) {
        vec3 d=normalize(vec3((uv.x-.5)*1.5,1.,(uv.y-.5)*.84));
        CaneBHit h=caneBWalk(vec3(0),d,1200.,false);
        if(h.id<0) return vec3(0);
        p=d*h.t; n=caneBNormal(h,d); view=-d;
        base=caneBTex(caneBTri(h.id)+6).rgb;
        base*=base;
    } else {
        if(sfDepth(uv)<=.000001) return vec3(0);
        p=sfWorld(uv); n=sfNormalAt(uv,p);
        float distanceToEye=length(camera.xyz-p);
        if(dot(n,n)<.95 || distanceToEye<.01 || distanceToEye>canePassData[21].w) return vec3(0);
        view=(camera.xyz-p)/distanceToEye;
        bias=max(.75,1.5*distanceToEye*max(pixel.x,pixel.y));
        base=caneDecode(texture(caneA,uv).rgb);
    }
    vec3 origin=p+n*bias;
    vec3 xi=caneBRandom(uv);
    int samples=room ? 4:clamp(int(canePassData[38].x),1,4);
    vec3 indirect=vec3(0), spec=vec3(0);
    float cd=0.,cs=0.;
    bool limited=false;
    if(debug!=6 && debug!=2 && options.x>0.) {
        vec3 warm=vec3(0);
        for(int i=0;i<4 && i<samples;++i)
            warm+=caneBLight(origin,n,fract(xi+float(i)*vec3(.25,.75,.5)),limited);
        warm/=float(samples);
        vec3 bounce=vec3(0);
        if(!room) {
            for(int i=0;i<4 && i<samples;++i) {
                vec3 seed=fract(xi+float(i)*vec3(.381966,.754878,.56984));
                vec3 dir=sfBounceRay(n,fract(seed.yz+vec2(.37,.62)));
                float confidence=0.;
                vec3 irradiance=caneBIncoming(origin,dir,bias,false,true,confidence,limited);
                cd+=confidence/float(samples);
                if(canePassData[38].y>0.)
                    irradiance+=canePassData[38].y*caneBReflectDiffuse(origin,dir,bias,seed,limited);
                bounce+=irradiance/float(samples);
            }
        }
        indirect=options.x*base*(warm+bounce);
    }
    bool generalReflection=true;
#ifdef CANE_HAS_CANAL
    // The water material does a separate Fresnel composition where enabled.
    if(!room && canePassData[65].x>0. && canePassData[10].x>0. && caneLayerMask(uv,-1)>.5)
        generalReflection=false;
#endif
    if(generalReflection && debug!=5 && debug!=1 && options.y>0.) {
        float rough=clamp(options.z,0.,1.);
        for(int i=0;i<4 && i<samples;++i) {
            vec2 sampleUV=fract(xi.xy+vec2(.68,.24)+float(i)*vec2(.25,.75));
            vec3 dir=caneBGgx(n,view,rough,sampleUV);
            if(dot(dir,n)>.001 && (!room || p.z<0.)) {
                float confidence=0.;
                vec3 value=caneBIncoming(origin,dir,bias,room,false,confidence,limited);
                cs+=confidence/float(samples);
                float weight=room ? 1.:mix(.18,1.,pow(1.-clamp(dot(view,n),0.,1.),5.));
                spec+=options.y*value*weight*(1.-rough*rough*.75)/float(samples);
            }
        }
    }
    indirect=clamp(indirect,0.,2.);
    spec=clamp(spec,0.,2.);
    if(debug==1) return caneEncode(indirect);
    if(debug==2) return caneEncode(spec);
    if(debug==3) return vec3(0.,cd,cs);
    if(debug==4) return limited ? vec3(1.,0.,.2):vec3(0.);
    if(debug==5) return indirect;
    if(debug==6) return spec;
    if(room) return caneEncode(clamp(indirect+spec,0.,1.));
    return min(indirect+spec,vec3(2));
}
)GLSL"
R"GLSL(
#ifdef CANE_STUDIO_AIR
// Linear shadow visibility for a finite solar disk. Positions are in cm.
// Each sample tests the acceleration structure rather than the depth buffer.
// A missing ray budget is unknown, never an unoccluded sky sample.
vec3 caneKeyVisibility(vec2 uv) {
    if(canePassData[97].x<=0. || sfDepth(uv)<=.000001) return vec3(0.);
    vec3 p=sfWorld(uv);
    float range=length(p-camera.xyz);
    float reach=canePassData[21].w;
    if(range<.1 || range>=reach) return vec3(0.);
    vec3 n=sfNormalAt(uv,p);
    if(dot(n,n)<.94) return vec3(0.);
    vec3 dir=caneAirDirection();
    float facing=dot(n,dir);
    float confidence=1.-smoothstep(.76*reach,reach,range);
    if(facing<=0.) return vec3(0.,0.,confidence);
    float eps=clamp(.65+range*max(pixel.x,pixel.y)*.65,.85,5.);
    vec3 origin=p+eps*(n+.14*dir);
    float softness=canePassData[97].y;
    float radius=tan(radians(mix(.27,2.1,softness)))*softness;
    vec3 right=normalize(cross(dir,abs(dir.z)>.997?vec3(1.,0.,0.):vec3(0.,0.,1.)));
    vec3 up=cross(right,dir);
    int count=softness>.001 ? 5:1;
    float visible=0.;
    for(int i=0;i<5 && i<count;++i) {
        float a=float(i)*2.39996323;
        float dist=radius*sqrt(.23*float(i));
        vec3 ray=normalize(dir+(cos(a)*right+sin(a)*up)*dist);
        CaneBHit h=caneBWalk(origin,ray,reach,true);
        if(h.incomplete) return vec3(0.);
        visible+=h.id<0?1.:0.;
    }
    return vec3(visible/float(count),facing,confidence);
}
// Reconstruct against full-resolution geometry, not across a roof edge.
// Direct relighting is opt-in. The existing stylised shading supplies fill.
vec3 caneKeyComposite(vec2 uv) {
    vec3 src=texture(caneA,uv).rgb;
    float z=sfDepth(uv);
    if(z<=.000001) return src;
    vec3 p=sfWorld(uv), n=sfNormalAt(uv,p);
    if(dot(n,n)<.94) return src;
    vec2 pixelSize=canePassData[39].xy;
    vec2 s=uv/pixelSize-.5;
    vec2 cell=floor(s+.5);
    float weight=0., openLight=0., certainty=0.;
    vec3 view=normalize(camera.xyz-p);
    float cosine=max(0.,dot(n,caneAirDirection()));
    for(int j=-1;j<=1;++j) for(int i=-1;i<=1;++i) {
        vec2 tap=cell+vec2(i,j);
        vec2 st=(tap+.5)*pixelSize;
        if(any(lessThan(st,vec2(0.))) || any(greaterThan(st,vec2(1.)))) continue;
        vec3 shadow=texture(caneB,st).rgb;
        float dz=abs(sfDepth(st)-z)/z;
        float k=exp2(-1.3*dot(tap-s,tap-s)-72.*dz-9.*abs(shadow.g-cosine));
        openLight+=k*shadow.r*shadow.b;
        certainty+=k*shadow.b;
        weight+=k;
    }
    if(certainty<.025) return src;
    float visibility=openLight/certainty;
    float trust=min(1.,certainty/max(weight,.2));
    vec3 base=caneDecode(src);
    CaneAirLight light=caneAirSource(-view);
    float amount=trust*canePassData[97].x;
    float day=1.-canePassData[14].z;
    float direct=visibility*cosine;
    if(direct>0.) direct*=caneAirTransmission(p*.01,light.dir);
    // Keep baked lamps and emissive details; a sun occluder cannot turn
    // them off. The remaining sky light cools the unlit side only.
    float y=dot(base,vec3(.2126,.7152,.0722));
    float diffuseMask=1.-smoothstep(.24,.76,y);
    vec3 fill=mix(vec3(.43,.56,.75),vec3(.55,.65,.76),day);
    vec3 shade=base*mix(vec3(1.),fill,diffuseMask*(1.-.75*direct));
    vec3 source=light.direct*mix(2.8,4.2,day);
    vec3 sun=source*direct*mix(base,vec3(y),.17);
    // Wide, weak glancing-angle sheen, not a second mirror image.
    vec3 halfVector=light.dir+view;
    float nv=clamp(dot(n,view),0.,1.);
    float nh=clamp(dot(n,halfVector)*inversesqrt(max(1.e-6,dot(halfVector,halfVector))),0.,1.);
    sun+=source*direct*pow(nh,42.)*(.018+.12*pow(1.-nv,3.))*smoothstep(.002,.065,y);
    vec3 lit=shade+sun/(1.+sun)*max(vec3(0.),1.-shade);
    return caneEncode(clamp(mix(base,lit,amount),0.,1.));
}
#endif

#ifdef CANE_LAMP_BVH
// A negative result delegates this light to contact. A complete miss
// returns full visibility, so the two shadow factors never multiply.
float caneLampVisibility(vec3 p,vec3 n,vec4 source) {
    float reach=canePassData[21].w;
    float rangeCm=length(camera.xyz-p);
    vec3 delta=source.xyz-p;
    float distanceCm=length(delta);
    float bias=clamp(.65+.4*rangeCm*max(pixel.x,pixel.y),.85,4.);
    if(canePassData[21].x<1. || canePassData[21].z>.5 ||
       rangeCm>=reach || distanceCm<=bias*2.) return -1.;
    vec3 axis=delta/distanceCm;
    vec3 start=p+bias*(n+.14*axis);
    // Radius of the emitting disc in centimetres, independent of the
    // attenuation radius. Four symmetric samples match its second moment.
    float size=min(canePassData[99].y,min(.9*source.w,.7*distanceCm));
    if(length(camera.xyz-source.xyz)+size>=reach) return -1.;
    vec3 right=normalize(cross(axis,abs(axis.z)>.995?vec3(1.,0.,0.):vec3(0.,0.,1.)));
    vec3 up=cross(axis,right);
    int count=size>0.?4:1;
    float visible=0.,used=0.;
    for(int i=0;i<4 && i<count;++i) {
        vec3 offset=(i<2?right:up)*((i%2==0?.70710678:-.70710678)*size);
        vec3 toLight=source.xyz+offset-start;
        if(dot(n,toLight)<=0.) continue;
        float reachCm=length(toLight);
        if(reachCm<=bias || reachCm>reach) return -1.;
        CaneBHit h=caneBWalk(start,toLight/reachCm,reachCm-.25,true);
        if(h.incomplete) return -1.;
        visible+=h.id<0?1.:0.;
        used+=1.;
    }
    return used>0.?mix(1.,visible/used,canePassData[99].x):-1.;
}
#endif
)GLSL";
} // namespace slyforge::packs::bvh
