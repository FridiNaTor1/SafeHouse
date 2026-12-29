#pragma once

// Shader-engine extension. Only a pack that calls sfCanalWater or
// sfCanalMask receives this code. The scene colour and depth are read-only.
namespace slyforge::packs {

inline constexpr const char* canalGLSL = R"GLSL(
#ifdef SF_WATER_SURFACES
// The submitted footprint carries the frontmost water depth at each cell
// centre. Warp it back onto this fragment's ray. This reconstructs the
// surface even when the colour pass only wrote the riverbed into depth.
float sfWaterPoint(vec2 uv, out vec3 p) {
    p=vec3(0.);
    if(caneWaterParams.x<=0.) return 0.;
    vec2 dims=caneWaterParams.yz;
    vec2 cell=(floor(uv*dims)+.5)/dims;
    uvec4 b=uvec4(floor(texture(caneWaterMap,cell)*255.+.5));
    uint bits=b.r+(b.g<<8u)+(b.b<<16u)+(b.a<<24u);
    if(bits==0u) return 0.;
    float z=uintBitsToFloat(bits&0x7fffffffu);
    vec4 center=clipToWorld*vec4(cell*2.-1.,z,1.);
    vec4 h=clipToWorld*vec4(uv*2.-1.,z,1.);
    if(center.w<=0. || h.w<=0.) return 0.;
    float level=center.z/center.w;
    vec3 ray=h.xyz/h.w-camera.xyz;
    if(ray.z>=-.00001 || level>=camera.z) return 0.;
    p=camera.xyz+ray*((level-camera.z)/ray.z);
    float solid=sfDepth(uv);
    bool translucent=(bits&0x80000000u)!=0u;
    if(solid<=.000001) return translucent?1.:0.;
    vec4 q=clipToWorld*vec4(uv*2.-1.,solid,1.);
    float dz=q.z/max(q.w,1e-12)-level;
    float footprint=length(ray)*pixel.y;
    float tolerance=.19+min(2.4,footprint*(caneWaterParams.w>1.? .72:.29));
    // Reject foreground characters, stone and banks. Opaque samples must
    // also agree behind the plane, including stepped levels of the locks.
    float diff=translucent?max(dz,0.):abs(dz);
    return 1.-smoothstep(tolerance*.58,tolerance,diff);
}
float sfCanalMask(vec2 uv){
    vec3 point;
    return sfWaterPoint(uv,point);
}
#else
// surface.w is the vertical distance from the eye to the live channel.
// A missing surface or an unsupported scene keeps this lane at zero.
float sfCanalCoverage(vec2 uv, vec3 point) {
    float z = camera.z - surface.w;
    float dz = abs(point.z-z);
    float tol = clamp(length(camera.xyz-point)*.00008, .20, .80);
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
        if (sfDepth(st) > .000001) {
            vec3 hit = sfWorld(st);
            vec3 pos = p+direction*hi;
            if (dot(pos-hit,pos-camera.xyz) >= 0.) {
                // Refine the first depth crossing. A single coarse hit
                // would paint streaks of an object below its silhouette.
                for (int j=0; j<5; ++j) {
                    float mid = .5*(lo+hi);
                    vec4 cm = origin + ray*mid;
                    vec2 uv = .5 + .5*cm.xy/cm.w;
                    vec3 test = p+direction*mid;
                    if (sfDepth(uv) > .000001 && dot(test-sfWorld(uv),test-camera.xyz) >= 0.) {
                        hi = mid;
                        st = uv;
                    } else lo = mid;
                }
                hit = sfWorld(st);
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
    vec3 p;
    float cover=sfWaterPoint(uv,p);
    if (!(cover>0.)) return color;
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
