#pragma once

// Shader-engine extension. Only a pack that calls sfCanalWater or
// sfCanalMask receives this code. The scene colour and depth are read-only.
namespace slyforge::packs {

inline constexpr const char* canalGLSL = R"GLSL(
#ifdef SF_WATER_SURFACES
// Keep tint coverage independent from the strength in caneWaterParams.x.
// Zero dimensions mean no submitted mask. Never sample the scene as a mask.
float sfWaterPoint(vec2 uv, out vec3 p, out bool stream) {
    p=vec3(0.);
    stream=false;
    vec2 dims=caneWaterParams.yz;
    if(any(lessThan(dims,vec2(1.))) || !all(greaterThanEqual(uv,vec2(0.))) ||
       !all(lessThan(uv,vec2(1.)))) return 0.;
    ivec2 at=clamp(ivec2(floor(uv*dims)),ivec2(0),ivec2(dims)-1);
    vec2 cell=(vec2(at)+.5)/dims;
    uvec4 b=uvec4(floor(texelFetch(caneWaterMap,at,0)*255.+.5));
    uint bits=b.r+(b.g<<8u)+(b.b<<16u)+(b.a<<24u);
    if(bits==0u) return 0.;
    stream=(bits&0x40000000u)!=0u;
    bool translucent=(bits&0x80000000u)!=0u;
    float z=uintBitsToFloat(bits&0x3fffffffu);
    if(!(z>0. && z<=1.)) return 0.;
    vec4 center=clipToWorld*vec4(cell*2.-1.,z,1.);
    vec4 h=clipToWorld*vec4(uv*2.-1.,z,1.);
    if(center.w<=0. || h.w<=0.) return 0.;
    float level=center.z/center.w;
    vec3 ray=h.xyz/h.w-camera.xyz;
    float side=sign(camera.z-level);
    if(stream) {
        // Falling sheets may cross the horizon and cannot be reprojected
        // onto a horizontal plane. Use their actual submitted depth.
        p=h.xyz/h.w;
    } else {
        if(side*ray.z>=-.00001) return 0.;
        p=camera.xyz+ray*((level-camera.z)/ray.z);
    }
    float solid=sfDepth(uv);
    if(solid<=.000001) return translucent?1.:0.;
    vec4 q=clipToWorld*vec4(uv*2.-1.,solid,1.);
    float dz=stream ? dot(p-q.xyz/max(q.w,1e-12),ray/max(length(ray),.0001))
                    : side*(q.z/max(q.w,1e-12)-level);
    float footprint=length(ray)*pixel.y;
    float tolerance=.19+min(2.4,footprint*(caneWaterParams.w>1.? .72:.29));
    // Foreground depth wins on either side of the waterline. For opaque
    // water the back side of the tolerance band is bounded as well.
    float diff=translucent?max(dz,0.):abs(dz);
    return 1.-smoothstep(tolerance*.58,tolerance,diff);
}
float sfCanalMask(vec2 uv){
    vec3 point;
    bool stream;
    return sfWaterPoint(uv,point,stream);
}
#else
// surface.w is the vertical distance from the eye to the live channel.
// A missing surface or an unsupported scene keeps this lane at zero.
float sfCanalCoverage(vec2 uv, vec3 point) {
    float z = camera.z - surface.w;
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
        float offset = max(0.,min(err.x,err.y)-roundoff)*surface.w/max(abs(rise),1e-8);
        dz = max(dz,offset-.5);
    }
    if (!(dz < tol)) return 0.;
    float up = sfNormalAt(uv,point).z;
    return smoothstep(.992,.9999,up) * (1.-smoothstep(.45*tol,tol,dz));
}

float sfCanalMask(vec2 uv) {
    if (!(surface.w > 0.) || sfDepth(uv) <= .000001) return 0.;
    return sfCanalCoverage(uv,sfWorld(uv));
}

#endif
// A ray must meet a real foreground surface above the channel. Reject
// jumps across thin silhouettes and screen borders instead of stretching
// the last valid pixel over water. All coordinates use centimetres.
vec3 sfCanalHit(vec2 uv, float depth) {
    // The trace has already rejected sky samples and depths below 1e-6.
    vec4 h=clipToWorld*vec4(uv*2.-1.,depth,1.);
    return h.xyz/max(h.w,1e-12);
}
float sfCanalTrace(vec3 p, vec3 direction, float start, out vec3 radiance) {
    radiance = vec3(0.);
    if (direction.z <= .005) return 0.;
    mat4 vp = inverse(clipToWorld);
    vec4 origin = vp*vec4(p,1.), ray = vp*vec4(direction,0.);
    float lo = 0., hi = start;
    for (int i=0; i<16; ++i) {
        vec4 q = origin + ray*hi;
        if (q.w <= .001) return 0.;
        vec2 st = .5 + .5*q.xy/q.w;
        vec2 edge = min(st,1.-st);
        if (any(lessThanEqual(edge,pixel))) return 0.;
        float z = sfDepth(st);
        if (z > .000001) {
            vec3 hit = sfCanalHit(st,z);
            vec3 pos = p+direction*hi;
            if (dot(pos-hit,pos-camera.xyz) >= 0.) {
                // Refine the first depth crossing. A single coarse hit
                // would paint streaks of an object below its silhouette.
                for (int j=0; j<5; ++j) {
                    float mid = .5*(lo+hi);
                    vec4 cm = origin + ray*mid;
                    vec2 uv = .5 + .5*cm.xy/cm.w;
                    vec3 test = p+direction*mid;
                    float zm = sfDepth(uv);
                    if (zm > .000001) {
                        vec3 candidate = sfCanalHit(uv,zm);
                        if (dot(test-candidate,test-camera.xyz) >= 0.) {
                            hi = mid;
                            st = uv;
                            hit = candidate;
                            continue;
                        }
                    }
                    lo = mid;
                }
                if (hit.z <= p.z+.5) return 0.;
                float miss = length(hit-(p+direction*hi));
                float quality = 1.-smoothstep(1.+.008*hi,3.+.035*hi,miss);
                edge = min(st,1.-st);
                quality *= smoothstep(.004,.064,min(edge.x,edge.y));
                quality *= smoothstep(1.,12.,hit.z-p.z);
                vec3 rgb = sfSample(st);
                radiance = rgb*rgb;
                return quality;
            }
        }
        lo = hi;
        hi *= 1.43;
    }
    return 0.;
}

vec3 sfCanalWater(vec3 color, vec2 uv) {
#ifdef SF_WATER_SURFACES
    // sfCanalMask still supplies tint on streams and from below. Neither
    // should borrow a reflected sky from a horizontal, upward-facing pool.
    if(caneWaterParams.x<=0.) return color;
    vec3 p;
    bool stream;
    float cover=sfWaterPoint(uv,p,stream);
    if(!(cover>0.) || stream || camera.z<=p.z) return color;
#else
    if (!(surface.w > 0.) || sfDepth(uv) <= .000001) return color;
    vec3 p = sfWorld(uv);
    float cover = sfCanalCoverage(uv,p);
    if (!(cover > 0.)) return color;
    p.z = camera.z-surface.w;
#endif
    float d = length(camera.xyz-p);
    vec3 view = (camera.xyz-p)/max(d,.001);
    float footprint = pixel.y*d/max(.12,view.z);
    const vec3 k = 6.2831853/vec3(125.,59.,24.);
    const vec3 dx = vec3(.94868,-.37139,.70711);
    const vec3 dy = vec3(.31623,.92848,-.70711);
    vec3 phase = k*(p.x*dx+p.y*dy)-sqrt(981.*k)*time;
    vec3 bands = 1.-smoothstep(vec3(.48),vec3(2.23),k*footprint);
    vec3 slope = k*vec3(.39,.17,.056)*cos(phase)*bands;
    vec3 n = normalize(vec3(-dot(slope,dx),-dot(slope,dy),1.));
    vec3 reflection=vec3(0.);
    float trust = sfCanalTrace(p+vec3(0.,0.,.40),reflect(-view,n),
                              clamp(.018*d,9.,38.),reflection);
    float facing = clamp(dot(view,n),0.,1.);
    float fresnel = .035+.65*pow(1.-facing,4.);
#ifdef SF_WATER_SURFACES
    fresnel=min(.9,fresnel*caneWaterParams.x);
#endif
    vec3 body = color*color*clamp(1.+dot(n.xy,vec2(.31,-.42)),.94,1.06);
    vec3 result = mix(body,reflection,trust*fresnel);
    return mix(color,sqrt(max(result,vec3(0.))),cover);
}
)GLSL";

} // namespace slyforge::packs
