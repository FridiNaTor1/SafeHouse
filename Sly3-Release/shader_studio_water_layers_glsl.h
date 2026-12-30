#pragma once
namespace slyforge::packs {
inline constexpr auto studioWaterLayersGLSL=R"GLSL(
#define CANE_STUDIO_WATER_LAYERS
// V2 level water only. Keep the resolved-depth rule in sync with
// sfCanalCoverage. The classic shader and v_canal call remain unchanged.
float caneHeightCoverage(vec2 uv, vec3 point, float eyeHeight) {
    float z = camera.z - eyeHeight;
    float dz = abs(point.z-z);
    float tol = clamp(length(camera.xyz-point)*.00008, .20, .80);
    if (caneLampData[0].y > .5) {
        // The resolved MSAA depth can come from anywhere inside the pixel.
        // At fixed depth the homogeneous plane residual h.z-z*h.w is linear
        // in NDC. A half pixel spans +/-pixel in NDC, even with camera roll.
        vec2 plane = vec2(clipToWorld[0].z - z*clipToWorld[0].w,
                          clipToWorld[1].z - z*clipToWorld[1].w);
        float depth = sfDepth(uv);
        float w = (clipToWorld*vec4(uv*2.-1.,depth,1.)).w;
        float halfPixel = dot(abs(plane),pixel)/max(w,1e-12);
        // Limit the allowance in centimetres at the horizon. Keep the
        // original plane tolerance, edge fade and upward-normal rejection.
        dz = max(0., dz-min(halfPixel,3.));
        if (!(dz < tol)) return 0.;

        // A parallel dry ledge can cross the centre-height band in the
        // distance. A fixed subpixel shift cancels out in depth differences.
        // Check the steeper screen axis, taking the better neighbour at an
        // edge. Allow D32F roundoff and the probe's 0.5 cm height variation.
        vec2 axis = abs(plane.x*pixel.x) > abs(plane.y*pixel.y)
                    ? vec2(pixel.x,0.) : vec2(0.,pixel.y);
        float rise = 2.*dot(plane,axis);
        vec2 dd = vec2(sfDepth(uv+axis)-depth,depth-sfDepth(uv-axis));
        float coeff = clipToWorld[2].z - z*clipToWorld[2].w;
        vec2 err = abs(dd*coeff + rise);
        float roundoff = 5e-7*abs(depth*coeff);
        float offset = max(0.,min(err.x,err.y)-roundoff)*eyeHeight/max(abs(rise),1e-8);
        dz = max(dz,offset-.5);
    }
    if (!(dz < tol)) return 0.;
    float up = sfNormalAt(uv,point).z;
    return smoothstep(.992,.9999,up) * (1.-smoothstep(.45*tol,tol,dz));
}

float caneDrawnPoint(vec2 uv, out vec3 p, out bool stream) {
    stream=false;
    p=vec3(0.);
    if(canePassData[103].x<=0.) return 0.;
    vec2 dims=canePassData[103].yz;
    vec2 cell=(floor(uv*dims)+.5)/dims;
    uvec4 b=uvec4(floor(texelFetch(caneB,clamp(ivec2(floor(uv*dims)),ivec2(0),ivec2(dims)-1),0)*255.+.5));
    uint bits=b.r+(b.g<<8u)+(b.b<<16u)+(b.a<<24u);
    if(bits==0u) return 0.;
    stream=(bits&0x40000000u)!=0u;
    float z=uintBitsToFloat(bits&0x3fffffffu);
    vec4 center=clipToWorld*vec4(cell*2.-1.,z,1.);
    vec4 h=clipToWorld*vec4(uv*2.-1.,z,1.);
    if(center.w<=0. || h.w<=0.) return 0.;
    float level=center.z/center.w;
    vec3 ray=h.xyz/h.w-camera.xyz;
    float side=sign(camera.z-level);
    if(stream) {
        // A curtain can cross the horizon and share its height with the
        // eye. Its depth comes directly from the submitted triangles.
        p=h.xyz/h.w;
    } else {
        if(side*ray.z>=-.00001) return 0.;
        p=camera.xyz+ray*((level-camera.z)/ray.z);
    }
    float solid=sfDepth(uv);
    bool translucent=(bits&0x80000000u)!=0u;
    if(solid<=.000001) return translucent?1.:0.;
    vec4 q=clipToWorld*vec4(uv*2.-1.,solid,1.);
    // Compare the distance along the viewing ray for tilted geometry.
    float dz=stream ? dot(p-q.xyz/max(q.w,1e-12),ray/max(length(ray),.0001))
                    : side*(q.z/max(q.w,1e-12)-level);
    float footprint=length(ray)*pixel.y;
    float tolerance=.19+min(2.4,footprint*(canePassData[103].w>1.? .72:.29));
    // Reject foreground characters, stone and banks. Opaque samples must
    // also agree behind the plane, including stepped levels of the locks.
    float diff=translucent?max(dz,0.):abs(dz);
    return 1.-smoothstep(tolerance*.58,tolerance,diff);
}

bool caneDrawnLayer() {
    return int(canePassData[0].x)==27 && canePassData[103].x>.5;
}
vec4 caneWaterPixel(vec2 uv) {
    ivec2 size=textureSize(sceneTexture,0);
    return texelFetch(sceneTexture,clamp(ivec2(uv*vec2(size)),ivec2(0),size-1),0);
}
bool caneWaterAvailable() {
    return caneDrawnLayer() || surface.w>0. || canePassData[66].w>0. || canePassData[67].w>0.;
}
vec2 caneRingVertex(int k) {
    uint bits=floatBitsToUint(canePassData[68+k/4][k%4])-0x20000000u;
    return 1.125*vec2(float(bits&32767u),float(bits>>15u));
}
// Exact even/odd membership for the uploaded outline, including concave
// banks. Stay a centimetre inside to absorb the <0.80 cm coordinate error.
bool caneRingContains(vec2 point,int start,int count) {
    if(count<=0 || count>77 || start+count>112) return false;
    vec2 a=caneRingVertex(start+count-1);
    bool inside=false;
    for(int i=0;i<count;++i) {
        vec2 b=caneRingVertex(start+i);
        vec2 edge=b-a, r=point-a;
        float side=edge.x*r.y-edge.y*r.x;
        if(all(greaterThanEqual(point,min(a,b)-1.)) && all(lessThanEqual(point,max(a,b)+1.)) &&
           side*side<=dot(edge,edge)) return false;
        if((a.y>point.y)!=(b.y>point.y) && ((side>0.)==(b.y>a.y))) inside=!inside;
        a=b;
    }
    return inside;
}

float caneLevelCoverage(vec2 uv,vec3 p,int layer) {
    vec4 meta=canePassData[66+layer];
    if(!(meta.w>0.) || !(camera.z>meta.z+.5) || abs(p.z-meta.z)>4.) return 0.;
    float coverage=caneHeightCoverage(uv,p,camera.z-meta.z);
    if(!(coverage>0.)) return 0.;
    return caneRingContains(p.xy-meta.xy,layer==0?0:77,int(meta.w))?coverage:0.;
}
float caneSurfaceCoverage(vec2 uv,vec3 p,out float z,out int layer) {
    layer=-1;
    z=camera.z-surface.w;
    if(surface.w>0.) return sfCanalCoverage(uv,p);
    for(int i=0;i<2;++i) {
        float coverage=caneLevelCoverage(uv,p,i);
        if(coverage>0.) {
            layer=i;
            z=canePassData[66+i].z;
            return coverage;
        }
    }
    return 0.;
}
float caneLayerMask(vec2 uv,int layer) {
    if(caneDrawnLayer()) return caneWaterPixel(uv).g;
    if(surface.w>0.) return sfCanalMask(uv);
    if(!caneWaterAvailable() || sfDepth(uv)<=.000001) return 0.;
    vec3 p=sfWorld(uv);
    // Every refraction tap must still belong to this particular level.
    if(layer>=0) return caneLevelCoverage(uv,p,layer);
    float z;
    int selected;
    return caneSurfaceCoverage(uv,p,z,selected);
}
)GLSL";
} // namespace slyforge::packs
