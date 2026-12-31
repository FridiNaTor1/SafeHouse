#pragma once
// Independently implemented SDR metering, camera reprojection and edge filters.
// History RGB is always associated with depth from the exact same draw.
// The resolved game target has no object velocity or material identifiers.
namespace slyforge::packs {
inline constexpr auto studioTemporal = R"GLSL(
float caneLuma(vec3 x){return dot(x,vec3(.2126,.7152,.0722));}
vec3 caneSource(vec2 uv){return texture(caneA,uv).rgb;}
float caneCameraDistance(vec2 uv){
    if(sfDepth(uv)<=.000001) return 1e6;
    return length(sfWorld(uv)-camera.xyz);
}
vec3 caneAdaptation(){
    // One fragment writes one exposure. Ignore the extreme deciles, then
    // average log luminance. No per-frame readback or change to the pack.
    float hist[16];
    for(int i=0;i<16;++i) hist[i]=0.;
    for(int y=0;y<8;++y) for(int x=0;x<12;++x){
        vec2 st=(vec2(x,y)+.5)/vec2(12.,8.);
        float logY=log2(max(caneLuma(caneDecode(caneSource(st))),1./1024.));
        int bin=clamp(int(floor(logY*1.6+16.)),0,15);
        hist[bin]+=1.;
    }
    float p=0.,avg=0.;
    for(int i=0;i<16;++i){
        float q=p+hist[i];
        float w=max(0.,min(q,86.)-max(p,10.));
        avg+=w*((float(i)+.5)*.625-10.);
        p=q;
    }
    vec4 a=canePassData[55];
    float target=clamp(log2(a.x)-avg/76.,-a.y,a.y);
    float old=canePassData[54].w>0.?texture(caneB,vec2(.5)).x:target;
    float rate=target>old?a.z:a.w;
    float ev=mix(old,target,1.-exp(-rate*clamp(canePassData[3].z,0.,.25)));
    return vec3(ev,target,exp2(avg/76.));
}
vec3 caneMeter(vec2 uv,bool debug){
    float ev=texture(caneB,vec2(.5)).r;
    if(debug){
        float n=ev/max(.01,canePassData[55].y);
        return mix(vec3(.12),n>0.?vec3(1.,.62,.12):vec3(.08,.58,1.),abs(n));
    }
    if(abs(ev)<.00001) return caneSource(uv);
    return caneEncode(clamp(caneDecode(caneSource(uv))*exp2(ev),0.,1.));
}
vec3 caneDefocus(vec2 uv,bool debug){
    vec4 a=canePassData[56];
    float focal=a.x*100.;
    if(a.y>.5){
        float d=caneCameraDistance(vec2(.5));
        if(d>20. && d<50000.) focal=d;
    }
    float d=caneCameraDistance(uv);
    float coc=clamp(abs(d-focal)/max(d,1.)-a.z,0.,1.);
    float size=coc*a.w;
    vec3 inputRgb=caneSource(uv);
    if(debug) return coc*(d<focal?vec3(.2,.7,1.):vec3(1.,.54,.12));
    if(size<.55) return inputRgb;
    vec3 sum=caneDecode(inputRgb);
    float mass=1.;
    for(int i=0;i<16;++i){
        float phase=float(i)*2.39996323;
        vec2 st=uv+vec2(cos(phase),sin(phase))*sqrt((float(i)+.5)/16.)*pixel*size;
        float z=caneCameraDistance(st);
        // Keep silhouettes on their own side of the focal plane. A bright
        // highlight can carry extra weight, never a foreground colour leak.
        float v=1.-smoothstep(.06,.27,abs(z-d)/max(1.,d));
        vec3 c=caneDecode(caneSource(st));
        float w=v*(1.+caneLuma(c)*.5);
        sum+=w*c;mass+=w;
    }
    return caneEncode(sum/mass);
}
// One-pass subpixel morphological AA. Integer reads keep each edge pair on
// its exact texel centres, including at a change of orientation. No LUTs.
bool caneMorphInside(ivec2 p,ivec2 sizePx){
    return all(greaterThanEqual(p,ivec2(0))) && all(lessThan(p,sizePx));
}
float caneMorphY(ivec2 p){return caneLuma(texelFetch(caneA,p,0).rgb);}

// Follow a pair of rows along a signed tangent. In local contrast units
// this pixel is 0 and its neighbour across the edge is 1. Return distance
// and signed confidence. A valid step continues on a parallel row one
// pixel away. A corner, junction or texture break is not a step.
vec2 caneMorphEnd(ivec2 p,ivec2 sizePx,ivec2 tangent,ivec2 g,float c,float invDelta){
    for(int i=1;i<=6;++i){
        ivec2 q=p+i*tangent;
        if(!caneMorphInside(q,sizePx)) return vec2(0.);
        float a=(caneMorphY(q)-c)*invDelta;
        float b=(caneMorphY(q+g)-c)*invDelta;
        if(b-a>.4 && max(abs(a),abs(b-1.))<.42) continue;
        float side=a+b>1.?1.:0.;
        float err=max(abs(a-side),abs(b-side));
        if(err>=.42) return vec2(0.);
        ivec2 turn=q+(side>0.?-g:2*g);
        if(!caneMorphInside(turn,sizePx)) return vec2(0.);
        err=max(err,abs((caneMorphY(turn)-c)*invDelta-(1.-side)));
        if(err>=.42) return vec2(0.);
        return vec2(float(i),(2.*side-1.)*(1.-smoothstep(.12,.42,err)));
    }
    return vec2(7.,0.); // open span at the search limit, no invented crossing
}

// Integrate the positive part of the linear edge height over one pixel.
// Only the side gaining area changes. The other side resolves its own edge.
float caneMorphArea(float left,float right){
    float hi=max(left,right),lo=min(left,right);
    if(hi<=0.) return 0.;
    if(lo>=0.) return .5*(hi+lo);
    return .5*hi*hi/(hi-lo);
}

vec3 caneMorphAA(vec2 uv){
    ivec2 sizePx=textureSize(caneA,0);
    ivec2 p=clamp(ivec2(uv*vec2(sizePx)),ivec2(0),sizePx-1);
    const ivec2 dx=ivec2(1,0),dy=ivec2(0,1);
    vec3 center=texelFetch(caneA,p,0).rgb;
    if(any(lessThan(p,ivec2(1))) || any(greaterThanEqual(p,sizePx-1))) return center;
    vec3 north=texelFetch(caneA,p+dy,0).rgb,south=texelFetch(caneA,p-dy,0).rgb;
    vec3 east=texelFetch(caneA,p+dx,0).rgb,west=texelFetch(caneA,p-dx,0).rgb;
    float c=caneLuma(center),n=caneLuma(north),s=caneLuma(south);
    float e=caneLuma(east),w=caneLuma(west);
    float top=max(c,max(max(n,s),max(w,e))),bot=min(c,min(min(n,s),min(w,e)));
    float threshold=max(.015,top*canePassData[57].y);
    if(top-bot<threshold) return center;

    float ne=caneMorphY(p+dx+dy),se=caneMorphY(p+dx-dy);
    float nw=caneMorphY(p-dx+dy),sw=caneMorphY(p-dx-dy);
    float gx=2.*(e-w)+(ne-nw)+(se-sw),gy=2.*(n-s)+(ne-se)+(nw-sw);
    bool horizontal=abs(gy)>=abs(gx);
    ivec2 axis=horizontal?dx:dy;
    bool upper=horizontal?abs(n-c)>abs(s-c):abs(e-c)>abs(w-c);
    ivec2 g=(upper?1:-1)*(horizontal?dy:dx);
    vec3 other=horizontal?(upper?north:south):(upper?east:west);
    float back=horizontal?(upper?s:n):(upper?w:e);
    float across=caneLuma(other),delta=across-c;
    // Ignore weak crossings near strong ones and isolated one-pixel strokes.
    float hi=max(top,max(max(ne,nw),max(se,sw)));
    float lo=min(bot,min(min(ne,nw),min(se,sw)));
    if(abs(delta)<max(threshold,.45*(hi-lo)) || !caneMorphInside(p+2*g,sizePx)) return center;
    float noise=max(abs(back-c),abs(caneMorphY(p+2*g)-across))/abs(delta);
    if(noise>=.48) return center;
    float trust=smoothstep(.45,.85,abs(delta)/(hi-lo))*(1.-smoothstep(.12,.48,noise));

    vec2 a=caneMorphEnd(p,sizePx,-axis,g,c,1./delta);
    if(a.x==0.) return center;
    vec2 b=caneMorphEnd(p,sizePx,axis,g,c,1./delta);
    if(b.x==0. || max(a.y,b.y)<=0. || min(a.y,b.y)>0.) return center;
    float area;
    if(a.y==0. || b.y==0.){
        // A single visible step tapers to zero before the unobserved end.
        vec2 stepEnd=a.y>0.?a:b;
        area=.42*stepEnd.y*(6.5-stepEnd.x)/6.;
    }else{
        float lengthPx=a.x+b.x-1.;
        float h=.5*sign(a.y);
        float l=mix(h,-h,(a.x-1.)/lengthPx);
        float r=mix(h,-h,a.x/lengthPx);
        area=caneMorphArea(l,r)*min(abs(a.y),abs(b.y));
        if(lengthPx==1.){
            // A 45-degree run has a one-cell span at every step. Confirm
            // it two cells down the diagonal and share the triangular area
            // between the two neighbours instead of favouring one axis.
            ivec2 along=(b.y>0.?axis:-axis)-g;
            ivec2 u=p+2*along,v=p-2*along;
            if(!caneMorphInside(u,sizePx) || !caneMorphInside(v,sizePx)) return center;
            if(max(abs(caneMorphY(u)-c),abs(caneMorphY(v)-c))>.42*abs(delta)) return center;
            // The receding endpoint already proved p+2*g-step. Test
            // p+2*step-g as well. A tied gradient on a 3:4 run must give
            // the same coverage when the image is rotated a quarter turn.
            ivec2 mirror=p+2*along+g;
            if(!caneMorphInside(mirror,sizePx) || abs(caneMorphY(mirror)-across)>=.42*abs(delta)) return center;
            vec3 second=horizontal?(b.y>0.?east:west):(b.y>0.?north:south);
            other=.5*(other+second);
        }
    }
    return mix(center,other,min(.4,area)*trust);
}
vec3 caneEdgeAA(vec2 uv,int mode,bool debug){
    if(mode==2 && !debug) return caneMorphAA(uv);
    vec3 center=caneSource(uv);
    float c=caneLuma(center);
    vec2 dx=vec2(pixel.x,0.),dy=vec2(0.,pixel.y);
    float n=caneLuma(caneSource(uv+dy)), s=caneLuma(caneSource(uv-dy));
    float w=caneLuma(caneSource(uv-dx)), e=caneLuma(caneSource(uv+dx));
    float top=max(c,max(max(n,s),max(w,e)));
    float bot=min(c,min(min(n,s),min(w,e)));
    float v=top-bot;
    if(v<max(.015,top*canePassData[57].y))return debug?vec3(0.):center;
    bool horizontal=abs(n+s-2.*c)>=abs(e+w-2.*c);
    vec2 g=horizontal?dy:dx;
    float upper=horizontal?n:e,lower=horizontal?s:w;
    float side=abs(upper-c)>abs(lower-c)?1.:-1.;
    g*=side;
    if(debug)return horizontal?vec3(.27,.8,1.):vec3(1.,.65,.14);
    // Direction-guided fast approximate AA, restricted to extrema.
    float l=abs(c-.25*(n+s+w+e))/max(.001,v);
    float amount=clamp(l*.92,0.,.42);
    vec2 line=vec2(s-n,e-w);
    line=line/max(max(abs(line.x),abs(line.y)),.001);
    vec3 smoothPair=(caneSource(uv-.55*line*pixel)+caneSource(uv+.55*line*pixel))*.5;
    float y=caneLuma(smoothPair);
    if(y>=bot && y<=top) center=mix(center,smoothPair,.55);
    return mix(center,caneSource(uv+g),amount);
}
// Reproject the visible point through the previous camera. Pair each filtered
// sample with the same resolved depth and reject invalid or changed surfaces.
// During the final TAA draw only, the host stages selected main-view faces in
// the unused light list. No velocity attachment, guessed object depth or
// screen flow. Keep the existing camera-only route for every other history.
bool caneMasked(vec2 uv,int channel) {
    ivec2 c=clamp(ivec2(clamp(uv,vec2(0.),vec2(1.))*vec2(128,36)),ivec2(0),ivec2(127,35));
    uint bit=uint((c.y%4)*8+c.x%8);
    return (caneLightTiles[(c.y/4)*16+c.x/8][channel]&(1u<<bit))!=0u;
}
// UV/frame changes do not displace vertices. On these cells compare the
// actual colour residual, including equal-luma shifts. 192 floats store
// 4608 exact 24-bit-packed cells behind the 32 candidate faces.
bool caneMaterialCell(vec2 uv) {
    ivec2 c=clamp(ivec2(uv*vec2(128,36)),ivec2(0),ivec2(127,35));
    int k=((c.y/4)*16+c.x/8)*32+(c.y%4)*8+c.x%8;
    uint word=uint(caneLightData[193+k/96][(k/24)%4]);
    return (word&(1u<<uint(k%24)))!=0u;
}
// Screen barycentrics in pixel units. Require at least one pixel of support
// in both views before interpolating depth or reading a bilinear sample.
float caneCross2(vec2 a,vec2 b) { return a.x*b.y-a.y*b.x; }
bool caneInterior(vec2 uv,vec2 a,vec2 b,vec2 c,out vec3 weights) {
    vec2 side=(b-a)/pixel,leg=(c-a)/pixel,p=(uv-a)/pixel;
    float det=caneCross2(side,leg);
    if(abs(det)<1.) return false;
    weights.y=caneCross2(p,leg)/det;
    weights.z=caneCross2(side,p)/det;
    weights.x=1.-weights.y-weights.z;
    vec3 lengths=vec3(length(leg-side),length(leg),length(side));
    return all(greaterThan(weights*abs(det),lengths));
}
vec3 canePrevious(vec2 uv,out bool rigid,out bool rejected) {
    rigid=false; rejected=false;
    float z=sfDepth(uv);
    if(canePassData[58].x<.5 || z<=.000001)return vec3(-1.);
    bool tracked=canePassData[58].z>.5;
    if(tracked) {
        if(caneMasked(uv,1)) { rejected=true; return vec3(-1.); }
        uint candidates=caneLightTiles[caneTile(uv)].x;
        vec3 hit=vec3(-1.);
        for(int i=0;i<32 && candidates!=0u;++i) {
            uint bit=1u<<uint(i);
            if((candidates&bit)==0u) continue;
            candidates&=~bit;
            int k=1+6*i;
            vec4 a=caneLightData[k],b=caneLightData[k+1],c=caneLightData[k+2];
            vec3 w;
            if(!caneInterior(uv,a.xy,b.xy,c.xy,w)) continue;
            // Reversed Z is linear across the projected triangle. Test the
            // actual resolved scene sample before assigning any object motion.
            float delta=abs(dot(w,vec3(a.z,b.z,c.z))-z);
            if(delta>max(3.e-7,z*.00015)) continue;
            if(rigid) { rejected=true; return vec3(-1.); } // ambiguous surface
            vec4 x=caneLightData[k+3],y=caneLightData[k+4],t=caneLightData[k+5];
            vec3 ratio=w*vec3(a.w,b.w,c.w);
            vec4 h=ratio.x*x+ratio.y*y+ratio.z*t;
            if(!(h.w>.00001)) { rejected=true; return vec3(-1.); }
            hit=vec3(h.xy/h.w*.5+.5,h.z/h.w);
            vec3 oldWeights;
            if(!caneInterior(hit.xy,x.xy/x.w*.5+.5,y.xy/y.w*.5+.5,t.xy/t.w*.5+.5,oldWeights) ||
               caneMasked(hit.xy,2)) { rejected=true; return vec3(-1.); }
            rigid=true;
        }
        if(rigid) return hit;
        if(caneMasked(uv,3)) { rejected=true; return vec3(-1.); }
    }
    mat4 vp=mat4(canePassData[59],canePassData[60],canePassData[61],canePassData[62]);
    vec4 q=vp*vec4(sfWorld(uv),1.);
    if(q.w<=.00001) return vec3(-1.);
    vec3 old=vec3(q.xy/q.w*.5+.5,q.z/q.w);
    if(any(isnan(old)) || any(isinf(old))) return vec3(-1.);
    if(tracked && (caneMasked(old.xy,2) || caneMasked(old.xy,3))) {
        rejected=true; return vec3(-1.);
    }
    return old;
}
vec4 caneTemporal(vec2 uv) {
    vec4 tuning=canePassData[57];
    vec2 d=canePassData[0].yz;
    vec3 initial=caneSource(uv);
    float z=sfDepth(uv);
    bool rigid,rejected;
    vec3 prev=canePrevious(uv,rigid,rejected);
    bool ok=prev.z>0. && prev.z<=1. && all(greaterThan(prev.xy,d*.5)) && all(lessThan(prev.xy,1.-d*.5));
    float weight=0.;
    vec3 color=initial;
    vec2 motion=vec2(0.);
    if(ok){
        vec4 saved=texture(caneB,prev.xy);
        float previousZ=saved.w*saved.w;
        float mismatch=abs(previousZ-prev.z)/max(prev.z,.000001);
        float trust=(1.-(rigid?smoothstep(.002,.012,mismatch):smoothstep(.007,.032,mismatch)))*canePassData[58].x;
        motion=uv-prev.xy;
        // A 3x3 luminance variance interval and component bounds reject
        // stale colour, animated silhouettes, transparent edges and particles.
        vec3 lo=initial,hi=initial;
        float mean=0.,square=0.;
        for(int j=-1;j<=1;++j) for(int i=-1;i<=1;++i){
            vec3 c=caneSource(uv+vec2(i,j)*d);
            lo=min(lo,c);hi=max(hi,c);
            float l=caneLuma(c);
            mean+=l/9.;square+=l*l/9.;
        }
        float sigma=sqrt(max(square-mean*mean,0.));
        float a=caneLuma(initial),b=caneLuma(saved.rgb);
        float variance=max(.012,1.5*sigma);
        vec3 clipped=clamp(saved.rgb,lo,hi);
        clipped+=vec3(clamp(caneLuma(clipped),mean-variance,mean+variance)-caneLuma(clipped));
        float reactive=1.-smoothstep(.055,.24,abs(a-b));
        bool animatedUV=canePassData[58].w>.5 && (caneMaterialCell(uv) || caneMaterialCell(prev.xy));
        if(animatedUV) {
            vec3 diff=abs(initial-saved.rgb);
            reactive*=1.-smoothstep(.015,.10,max(diff.x,max(diff.y,diff.z)));
        }
        float displacement=length(motion/d);
        weight=tuning.z*trust*reactive/(1.+.04*displacement);
        color=mix(initial,clamp(clipped,lo,hi),weight);
        // Camera blur cannot assume a second sample belongs to this object.
        if(!rigid && !animatedUV && tuning.w>0. && trust>.7 && displacement>1.){
            vec2 v=motion*min(.75,8./displacement)*tuning.w;
            vec3 sum=color;
            float count=1.;
            for(int i=1;i<=6;++i) {
                vec2 p=uv-v*(float(i)/6.);
                if(canePassData[58].z>.5 && (caneMasked(p,1) || caneMasked(p,3))) continue;
                float depthDelta=abs(sfDepth(p)-z)/max(z,.000001);
                float same=1.-smoothstep(.01,.06,depthDelta);
                sum+=same*caneSource(p);
                count+=same;
            }
            color=sum/count;
        }
    }
    if(canePassData[58].y==1.) color=vec3(.5+clamp(motion*20.,vec2(-.5),vec2(.5)),ok?(rigid?1.:.5):0.);
    if(canePassData[58].y==2.) color=vec3(1.-weight,weight,rejected?1.:rigid?.65:.12);
    if(any(isnan(color))||any(isinf(color))) color=initial;
    if(canePassData[58].y>0.) return vec4(color,texture(sceneTexture,uv).a);
    return vec4(clamp(color,vec3(0.),vec3(8.)),sqrt(clamp(z,0.,1.)));
}
)GLSL";
} // namespace slyforge::packs
