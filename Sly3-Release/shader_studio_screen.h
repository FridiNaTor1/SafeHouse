#pragma once
// Private v2 operations. A holds the current encoded image. B is either
// visibility/normal at full size or a quarter-size nearest-depth bound.
// Only the unmodified scene supplies incoming light. No previous-frame taps.
namespace slyforge::packs {
inline constexpr auto studioScreen = R"GLSL(
vec3 caneScreenPoint(vec2 uv,float z){
    vec4 p=clipToWorld*vec4(uv*2.-1.,max(z,1.e-8),1.);
    return p.xyz/max(p.w,1.e-12);
}
bool caneOnGrid(ivec2 cell,ivec2 size){
    return all(greaterThanEqual(cell,ivec2(0))) && all(lessThan(cell,size));
}
vec2 caneOctPack(vec3 n){
    n/=dot(abs(n),vec3(1));
    if(n.z<0.) n.xy=(1.-abs(n.yx))*mix(vec2(-1),vec2(1),step(vec2(0),n.xy));
    return n.xy*.5+.5;
}
vec3 caneOctNormal(vec2 code){
    vec2 p=code*2.-1.;
    vec3 n=vec3(p,1.-dot(abs(p),vec2(1)));
    n.xy-=clamp(-n.z,0.,1.)*mix(vec2(-1),vec2(1),step(vec2(0),p));
    return normalize(n);
}
// Integral of the projected cosine times sin(angle), measured from the
// view vector towards one half of a slice. nv and nt include its length.
float caneArc(float angle,float nv,float nt){
    float s=sin(angle);
    return .5*(nv*s*s+nt*(angle-s*cos(angle)));
}
vec3 caneOcclusionRaw(vec2 uv){
    ivec2 size=textureSize(depthTexture,0), cell=ivec2(uv*vec2(size));
    float z=texelFetch(depthTexture,cell,0).r;
    if(z<=.000001) return vec3(1.,.5,.5);
    vec3 p=caneScreenPoint(uv,z), n=sfNormalAt(uv,p);
    if(dot(n,n)<.95) return vec3(1.,.5,.5);
    vec3 view=normalize(camera.xyz-p);
    float nv=max(dot(n,view),.00001);
    vec4 settings=canePassData[46];
    bool gtao=settings.x>=.5;
    float radius=settings.y, bias=settings.w;
    float blocked=0., openArc=0., fullArc=0.;
    // Six fixed directions, four radial taps. No per-frame noise.
    for(int i=0;i<3;i++){
        float phi=(float(i)+.25)*1.04719755;
        vec2 axis=vec2(cos(phi),sin(phi));
        vec3 delta=caneScreenPoint(uv+axis*pixel,z)-p;
        float reach=clamp(radius/max(length(delta),.0001),1.,80.);
        vec3 tangent=normalize(delta-view*dot(view,delta));
        for(int side=-1;side<=1;side+=2){
            float nt=dot(n,tangent)*float(side);
            float limit=gtao ? 1.57079633+atan(nt,nv) : 0.;
            float horizon=limit;
            for(int j=0;j<4;j++){
                float r=(float(j)+.5)*.25;
                ivec2 q=cell+side*ivec2(round(axis*(1.+(reach-1.)*r*r)));
                if(!caneOnGrid(q,size)) continue;
                float d=texelFetch(depthTexture,q,0).r;
                if(d<=.000001) continue;
                vec3 ray=caneScreenPoint((vec2(q)+.5)*pixel,d)-p;
                float dist=length(ray);
                if(dist>=radius || dist<.0001) continue;
                ray/=dist;
                float cosine=dot(ray,n);
                if(cosine<=bias) continue;
                float falloff=1.-smoothstep(.2*radius,radius,dist);
                if(gtao){
                    float angle=acos(clamp(dot(ray,view)-bias,-1.,1.));
                    horizon=min(horizon,mix(limit,angle,falloff));
                }else blocked+=falloff*(cosine-bias);
            }
            if(gtao){
                openArc+=caneArc(horizon,nv,nt);
                fullArc+=caneArc(limit,nv,nt);
            }
        }
    }
    float visibility=gtao ? openArc/max(fullArc,.00001) : 1.-blocked*(2./24.);
    return vec3(clamp(visibility,0.,1.),caneOctPack(n));
}
vec3 caneOcclusion(vec2 uv,int debug){
    ivec2 size=textureSize(depthTexture,0), cell=ivec2(uv*vec2(size));
    vec3 base=texelFetch(caneA,cell,0).rgb;
    float strength=canePassData[46].z;
    if(debug==0 && strength<=0.) return base;
    vec3 raw=texelFetch(caneB,cell,0).rgb;
    if(debug==2) return raw.rrr;
    float z=texelFetch(depthTexture,cell,0).r;
    if(z<=.000001) return debug==1 ? vec3(1.) : base;
    float visibility=raw.r, blend=canePassData[47].x;
    if(blend>0.){
        vec3 p=caneScreenPoint(uv,z), n=caneOctNormal(raw.gb);
        float scale=max(length(caneScreenPoint(uv+vec2(pixel.x,0),z)-p),.001);
        float total=4., sum=4.*raw.r;
        for(int j=-1;j<=1;j++) for(int i=-1;i<=1;i++){
            ivec2 q=cell+ivec2(i,j);
            if((i==0 && j==0) || !caneOnGrid(q,size)) continue;
            float d=texelFetch(depthTexture,q,0).r;
            if(d<=.000001) continue;
            vec3 sampleAO=texelFetch(caneB,q,0).rgb;
            vec3 delta=(caneScreenPoint((vec2(q)+.5)*pixel,d)-p)/scale;
            float w=(i*j==0 ? 2. : 1.)*smoothstep(.7,.95,dot(n,caneOctNormal(sampleAO.gb)));
            w*=1.-smoothstep(.18,.85,abs(dot(n,delta)));
            w*=1.-smoothstep(3.,7.,length(delta));
            sum+=sampleAO.r*w;
            total+=w;
        }
        visibility=mix(visibility,sum/total,blend);
    }
    if(debug==1) return vec3(visibility);
    if(visibility>=.999999) return base;
    return caneEncode(caneDecode(base)*mix(1.,visibility,strength));
}

// Reverse Z. Inflate a nonempty tile by more than one binary16 ULP before
// storage. This bound can reject empty intervals, never supply intersections.
vec3 caneScreenHiZ(vec2 uv){
    ivec2 size=textureSize(depthTexture,0);
    ivec2 origin=ivec2(uv*vec2((size+3)/4))*4;
    float nearest=0.;
    for(int j=0;j<4;j++) for(int i=0;i<4;i++){
        ivec2 q=origin+ivec2(i,j);
        if(caneOnGrid(q,size)) nearest=max(nearest,texelFetch(depthTexture,q,0).r);
    }
    return vec3(nearest>0. ? min(1.,nearest*1.0011+6.e-8) : 0.,0.,0.);
}
// Distance to the first cell boundary in projected pixels. Keep exact
// intervals for depth comparisons and bias only the next cell's address.
float caneCellExit(vec2 pos,vec2 dir,ivec2 cell,int span){
    vec2 edge=(vec2(cell)+step(vec2(0),dir))*float(span);
    vec2 t=abs(edge-pos)/max(abs(dir),vec2(1.e-8));
    if(abs(dir.x)<1.e-8) t.x=1.e8;
    if(abs(dir.y)<1.e-8) t.y=1.e8;
    return max(.0001,min(t.x,t.y));
}
// Spatial rejection of silhouettes and foreground leaks. Missing or distant
// support cannot bleed through the filter. All taps use this frame's depth.
vec4 caneScreenHit(ivec2 cell,float z,vec3 crossing,vec3 start,vec3 dir,float reach,float roughness){
    ivec2 size=textureSize(depthTexture,0);
    vec2 uv=(vec2(cell)+.5)*pixel;
    vec3 hit=caneScreenPoint(uv,z);
    float gap=abs(dot(crossing-hit,normalize(hit-camera.xyz)));
    float thickness=canePassData[47].w;
    float distanceHit=length(hit-start);
    if(gap>=thickness || distanceHit>=reach) return vec4(0);
    vec3 n=sfNormalAt(uv,hit);
    float facing=dot(n,-dir);
    if(facing<=.02 || dot(n,n)<.95) return vec4(0);
    vec2 border=min(uv,1.-uv);
    float confidence=smoothstep(0.,canePassData[48].y*.01,min(border.x,border.y));
    confidence*=smoothstep(.02,.24,facing)*(1.-smoothstep(.45*thickness,thickness,gap));
    confidence*=1.-smoothstep(.7*reach,reach,distanceHit);
    float scale=max(length(caneScreenPoint(uv+vec2(pixel.x,0),z)-hit),.001);
    float radius=clamp(roughness*distanceHit/scale*.075,1.,5.);
    vec3 light=caneDecode(texelFetch(sceneTexture,cell,0).rgb);
    float weight=1., support=0.;
    for(int i=0;i<4;i++){
        ivec2 axis=ivec2((i==0?1:0)-(i==1?1:0),(i==2?1:0)-(i==3?1:0));
        ivec2 q=cell+axis;
        if(!caneOnGrid(q,size)) continue;
        float d=texelFetch(depthTexture,q,0).r;
        if(d<=.000001) continue;
        vec3 delta=caneScreenPoint((vec2(q)+.5)*pixel,d)-hit;
        if(abs(dot(delta,n))>scale || length(delta)>7.*scale) continue;
        support+=1.;
        if(roughness<=0.) continue;
        if(radius>=1.5){
            q=cell+axis*int(round(radius));
            if(!caneOnGrid(q,size)) continue;
            d=texelFetch(depthTexture,q,0).r;
            if(d<=.000001) continue;
            delta=caneScreenPoint((vec2(q)+.5)*pixel,d)-hit;
            if(abs(dot(delta,n))>scale || length(delta)>7.*scale*radius) continue;
        }
        light+=roughness*caneDecode(texelFetch(sceneTexture,q,0).rgb);
        weight+=roughness;
    }
    return vec4(light/weight,confidence*smoothstep(1.,4.,support));
}
// Two-level projected DDA. z/w is linear along a projected segment. Stop at
// the first occluding surface even if rejected, never sample through a wall.
vec4 caneScreenTrace(mat4 vp,vec3 start,vec3 dir,float reach,float roughness,int budget){
    vec4 a=vp*vec4(start,1.), b=vp*vec4(start+dir*reach,1.);
    float nearA=a.w-a.z, nearB=b.w-b.z;
    if(nearA<=0. || a.w<=.00001) return vec4(0);
    if(nearB<=0.) b=mix(a,b,.999*nearA/(nearA-nearB));
    if(b.w<=.00001) return vec4(0);
    vec3 first=a.xyz/a.w,last=b.xyz/b.w;
    ivec2 size=textureSize(depthTexture,0);
    first.xy=(first.xy*.5+.5)*vec2(size);
    last.xy=(last.xy*.5+.5)*vec2(size);
    vec3 ray=last-first;
    float limit=max(abs(ray.x),abs(ray.y));
    float t=1.5;
    if(limit<=t) return vec4(0);
    ray/=limit;
    ivec2 oldTile=ivec2(-1);
    float bound=0.;
    for(int i=0;i<96;i++){
        if(t>=limit || i>=budget) break;
        vec3 s=first+t*ray;
        ivec2 cell=ivec2(floor(s.xy+ray.xy*.0001));
        if(!caneOnGrid(cell,size) || s.z<=.000001) break;
        if(canePassData[48].w>.5){
            ivec2 tile=cell/4;
            if(any(notEqual(tile,oldTile))){
                bound=texelFetch(caneB,tile,0).r;
                oldTile=tile;
            }
            float span=min(limit-t,caneCellExit(s.xy,ray.xy,tile,4));
            if(s.z+min(0.,ray.z*span)>bound){
                t+=span;
                continue;
            }
        }
        float stepSize=min(limit-t,caneCellExit(s.xy,ray.xy,cell,1));
        float z=texelFetch(depthTexture,cell,0).r;
        if(z>.000001 && z>=s.z+min(0.,ray.z*stepSize)){
            float dt=abs(ray.z)<1.e-10 ? .5*stepSize : clamp((z-s.z)/ray.z,0.,stepSize);
            vec3 q=s+ray*dt;
            vec3 crossing=caneScreenPoint(q.xy*pixel,q.z);
            vec4 hit=caneScreenHit(cell,z,crossing,start,dir,reach,roughness);
            // A hard step cut is especially visible on broad, receding floors.
            hit.a*=1.-smoothstep(.85,1.,float(i)/float(budget));
            return hit;
        }
        t+=stepSize;
    }
    return vec4(0);
}
vec3 caneReflection(vec2 uv,int debug){
    vec3 base=texelFetch(caneA,ivec2(uv*vec2(textureSize(depthTexture,0))),0).rgb;
    float strength=canePassData[47].y, roughness=canePassData[47].z;
    float reach=canePassData[48].x, bounce=canePassData[48].z;
    bool spec=debug==2 || ((debug==0 || debug==1 || debug==5) && strength>0. && roughness<1.);
    bool diffuse=(debug==0 || debug==3 || debug==4) && bounce>0.;
    vec3 miss=debug==0 ? base : vec3(0.);
    float z=sfDepth(uv);
    if(z<=.000001 || !(spec || diffuse)) return miss;
    vec3 p=caneScreenPoint(uv,z), n=sfNormalAt(uv,p);
    if(dot(n,n)<.95) return miss;
    mat4 vp=mat4(canePassData[4],canePassData[5],canePassData[6],canePassData[7]);
    float bias=max(.35,.65*length(caneScreenPoint(uv+vec2(pixel.x,0),z)-p));
    vec3 origin=p+n*bias, view=normalize(camera.xyz-p);
    float coverage=0.;
    vec3 reflected=vec3(0.), indirect=vec3(0.);
    if(spec){
        vec4 hit=caneScreenTrace(vp,origin,reflect(-view,n),reach,roughness,96);
        if(debug==2) return vec3(hit.w);
        float fresnel=.04+.96*pow(clamp(1.-dot(view,n),0.,1.),5.);
        coverage=hit.w*fresnel*strength*(1.-roughness*roughness);
        reflected=hit.rgb*coverage;
        if(debug==1) return caneEncode(reflected);
        if(debug==5) return reflected;
    }
    vec3 linear=caneDecode(base);
    if(diffuse){
        // Opposed cosine strata for one local bounce. The host mutes the
        // legacy look bounce when this optional contribution is active.
        for(int i=0;i<4;i++){
            vec2 xi=vec2(i%2==0 ? .32 : .68,.125+.25*float(i));
            vec4 hit=caneScreenTrace(vp,origin,sfBounceRay(n,xi),min(reach,460.),.7,28);
            indirect+=hit.rgb*hit.w;
        }
        indirect*=linear*(1.-clamp(linear,0.,1.))*(bounce*.25);
        if(debug==3) return caneEncode(indirect);
        if(debug==4) return indirect;
    }
    if(coverage<=0. && !any(greaterThan(indirect,vec3(0.)))) return base;
    return caneEncode((linear+indirect)*(1.-coverage)+reflected);
}
)GLSL";
}
