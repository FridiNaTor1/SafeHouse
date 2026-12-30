#pragma once
// Host-owned loop bounds. The depth buffer stores the closest surface only.
// Sample real screen-space intersections and accumulate diffuse indirect light.
// No temporal history is required, so moving objects cannot leave a trail.
namespace slyforge::packs {
constexpr auto pathsGLSL = R"GLSL(
vec3 sfNormalAt(vec2 uv,vec3 p){
    vec2 dx=vec2(pixel.x,0.0), dy=vec2(0.0,pixel.y);
    vec3 a=sfWorld(uv+dx)-p, b=p-sfWorld(uv-dx);
    vec3 c=sfWorld(uv+dy)-p, d=p-sfWorld(uv-dy);
    vec3 v=cross(dot(a,a)<dot(b,b)?a:b,dot(c,c)<dot(d,d)?c:d);
    return v*inversesqrt(max(dot(v,v),1e-12))*(dot(v,camera.xyz-p)<0.0?-1.0:1.0);
}
vec3 sfBounceRay(vec3 n,vec2 xi){
    vec3 x=normalize(cross(n,abs(n.z)<0.999?vec3(0,0,1):vec3(1,0,0)));
    float a=6.2831853*xi.y;
    return (x*cos(a)+cross(n,x)*sin(a))*sqrt(xi.x)+n*sqrt(1.0-xi.x);
}
bool sfHit(mat4 vp,vec3 p,vec3 dir,float eps,out vec2 uv,out vec3 hit){
    float t=eps*2.0;
    for(int j=0;j<14;j++){
        vec3 q=p+dir*t;
        vec4 clip=vp*vec4(q,1.0);
        if(clip.w<=0.0) return false;
        uv=clip.xy/clip.w*0.5+0.5;
        if(any(lessThanEqual(uv,pixel))||any(greaterThanEqual(uv,vec2(1)-pixel))) return false;
        if(sfDepth(uv)>0.000001){
            hit=sfWorld(uv);
            vec3 eye=q-camera.xyz;
            float behind=dot(q-hit,eye)*inversesqrt(max(dot(eye,eye),1e-6));
            if(behind>=0.0 && behind<eps*1.5+0.32*t && length(hit-p)>eps*1.5) return true;
        }
        t*=1.33;
    }
    return false;
}
vec3 sfPathLighting(vec2 uv, vec3 base){
    if(surface.z<0.5 || sfDepth(uv)<=0.000001) return base;
    vec3 orig=sfWorld(uv), normal=sfNormalAt(uv,orig);
    if(dot(normal,normal)<0.95) return base;
    mat4 vp=inverse(clipToWorld);
    vec3 indirect=vec3(0.0);
    // Rotate a stratified sequence per pixel, fixed between rendered frames.
    vec2 screen=floor(uv/pixel);
    float seed=fract(52.982*fract(dot(screen,vec2(0.06711056,0.00583715))));
    for(int sampleId=0;sampleId<4;sampleId++){
        vec3 p=orig,n=normal,weight=vec3(1.0);
        for(int k=0;k<2;k++){
            if(float(k)>=surface.z) break;
            vec2 xi=fract(vec2((float(sampleId)+seed)*0.25,seed+0.618034*float(sampleId))
                        +float(k)*vec2(0.381966,0.754878));
            vec3 dir=sfBounceRay(n,xi);
            float eps=max(0.5,length(camera.xyz-p)*max(pixel.x,pixel.y)*1.8);
            vec2 st;
            vec3 hit;
            if(!sfHit(vp,p+n*eps,dir,eps,st,hit)) break;
            n=sfNormalAt(st,hit);
            if(dot(n,dir)>-0.01) break;
            vec3 light=pow(max(sfSample(st),vec3(0.0)),vec3(2.2));
            vec2 border=min(st,vec2(1.0)-st);
            weight*=smoothstep(0.0,0.05,min(border.x,border.y));
            indirect+=weight*light;
            weight*=light*0.65;
            p=hit;
        }
    }
    vec3 linear=pow(max(base,vec3(0)),vec3(2.2));
    return pow(linear+linear*indirect*0.25*(1.0-surface.x)*surface.y,vec3(1.0/2.2));
}
)GLSL";
}
