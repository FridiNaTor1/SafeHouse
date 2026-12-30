#pragma once

// Post-scene inspection pass. The source framebuffer is never sampled while
// attached to the draw target. Its depth, stencil and GS alpha remain intact.
#ifndef SLY3_ATMOSPHERE_EDITOR
#include "gl.h"
#include "render.h"
#ifdef CANE_VULKAN
#include "../platform/vulkan/gl_vulkan.h"
#endif
#endif
#include "mod_atmosphere_settings.h"
#include "mod_surface_water.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace slyforge {
// A frame-local light volume. Never persisted with the level settings.
struct FogCone {
    glm::vec3 origin;
    float range;
    glm::vec3 direction;
    float cosHalfAngle;
};

// Both translation units are linked into the desktop game. The editor uses
// an OpenGL context of its own. Its shader creation, state and GPU resources
// must have different symbols from the game's Vulkan-aware implementation.
#ifdef SLY3_ATMOSPHERE_EDITOR
namespace editor_atmosphere {
#endif

namespace atmosphere_detail {

inline constexpr char vertex[] = R"GLSL(#version 330 core
out vec2 vUV;
void main() {
    vUV = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(vUV * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

inline constexpr char common[] = R"GLSL(#version 330 core
in vec2 vUV;
layout(location=0) out vec4 sfOutput;
uniform sampler2D uScene;
uniform sampler2D uDepth;
uniform sampler2D uCloudLayer;
uniform sampler2D uGlowLayer;
uniform sampler2D uLightLayer;
uniform vec4 uIndirect; // shafts, contact occlusion, indirect gain, path quality
uniform int uGlowPass;
uniform vec2 uLowTexel;
uniform vec4 uBloom; // strength, highlight threshold, radius at 1080p, soft knee
uniform vec4 uGrade; // display gain, contrast, saturation, warmth
uniform float uVignette;
#ifdef VULKAN
uniform sampler2DArray uNoise;
#else
uniform sampler3D uNoise;
#endif
uniform mat4 uClipToWorld;
uniform mat4 uWorldToClip;
uniform vec3 uCamera;
uniform vec3 uHorizon;
uniform vec3 uZenith;
uniform vec3 uMoonDir;
uniform vec3 uMoonRight;
uniform vec3 uMoonColor;
uniform vec3 uFogColor;
uniform float uTime;
uniform float uMoonLight;
uniform float uMoonRadius;
uniform float uSkyMix;
uniform vec2 uResolution;
uniform vec4 uCloud;
uniform vec4 uFog;
uniform vec4 uFogLayer;
uniform bool uVolumePass;
uniform bool uDrawWater;
uniform int uConeCount;
uniform vec4 uConeOrigin[4];
uniform vec4 uConeAxis[4];

vec4 sfField(vec3 p) {
#ifdef VULKAN
    // The native descriptor table stores 2D arrays. Interpolate the pair of
    // periodic Z slices exactly as the OpenGL 3D sampler does at texel centres.
    float z = fract(p.z) * 48.0 - 0.5;
    float a = mod(floor(z), 48.0);
    float b = mod(a + 1.0, 48.0);
    return mix(textureLod(uNoise, vec3(p.xy, a), 0.0),
               textureLod(uNoise, vec3(p.xy, b), 0.0), fract(z));
#else
    return textureLod(uNoise, p, 0.0);
#endif
}

vec3 sfWorld(vec2 uv, float depth) {
    // The host uses GL_ZERO_TO_ONE and an infinite reversed-Z perspective.
    vec4 h = uClipToWorld * vec4(uv * 2.0 - 1.0, max(depth, 1e-8), 1.0);
    return h.xyz / max(h.w, 1e-12);
}
vec3 sfRay(vec2 uv) {
    vec4 h = uClipToWorld * vec4(uv * 2.0 - 1.0, 0.0, 1.0);
    return normalize(h.xyz - h.w * uCamera);
}
float sfNoise(vec3 p) {
    return sfField(p * (1.0 / 48.0)).r;
}
float sfJitter() {
    return fract(52.982 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
}

// Procedural lunar albedo is locked to the sphere, independent of resolution,
// camera roll and animation time. The terminator lights the rims asymmetrically.
float sfCrater(vec2 p) {
    vec2 cell = floor(p);
    vec3 hash = fract(vec3(cell.xyx) * vec3(0.1031, 0.1030, 0.0973));
    hash += dot(hash, hash.yzx + 33.33);
    vec3 rnd = fract((hash.xxy + hash.yzz) * hash.zyx);
    vec2 q = fract(p) - 0.5 + (rnd.xy - 0.5) * 0.39;
    float r = length(q) / (0.10 + 0.18 * rnd.z);
    float slope = dot(q, vec2(-0.74, 0.67)) / max(length(q), 0.001);
    float rim = 1.0 - smoothstep(0.0, 0.28, abs(r - 0.9));
    return (0.075 + 0.14 * slope) * rim - (1.0 - smoothstep(0.56, 0.92, r)) * 0.09;
}
vec3 sfMoon(vec3 background, vec3 ray) {
    if (uMoonRadius <= 0.0) return background;
    float alignment = dot(ray, uMoonDir);
    if (alignment <= 0.0) return background;
    vec3 up = cross(uMoonDir, uMoonRight);
    vec2 plane = vec2(dot(ray, uMoonRight), dot(ray, up)) / uMoonRadius;
    float r = length(plane);
    vec3 halo = uMoonColor * (0.115 * exp(-r * 0.54) + 0.12 * exp(-abs(r - 1.0) * 2.3));
    vec3 lit = background + (1.0 - background) * halo;
    float edge = min(0.45, 0.62 / (uResolution.y * uMoonRadius));
    if (r >= 1.0 + edge) return lit;
    vec3 n = normalize(vec3(plane, sqrt(max(1.0 - r*r, 0.0))));
    float maria = sfNoise(n * 2.5 + 13.7) * 0.64 + sfNoise(n * 5.3) * 0.36;
    float grain = sfNoise(n * 12.0) * 0.095 + sfNoise(n * 33.0) * 0.045;
    float albedo = 0.84 + grain - 0.28 * smoothstep(0.50, 0.76, maria);
    albedo += sfCrater(n.xy * 4.2 + 0.7) + 0.6 * sfCrater(n.xy * 9.5);
    float diffuse = max(dot(n, vec3(-0.38, 0.26, 0.887)), 0.0);
    vec3 disk = uMoonColor * albedo * (0.27 + 0.92 * sqrt(diffuse));
    return mix(lit, disk, 1.0 - smoothstep(1.0 - edge, 1.0 + edge, r));
}
vec3 sfGradient(vec3 ray) {
    float z = max(ray.z, 0.0);
    return mix(uHorizon, uZenith, 1.0 - exp(-3.35 * z));
}
vec3 sfSky(vec3 ray) { return sfMoon(sfGradient(ray), ray); }

// The deck has a physical depth. Looking down on the tops, through a gap
// or along the underside samples the same field in level coordinates.
float sfCloudThickness() {
    return clamp(abs(uCloud.w) * 0.43, 1400.0, 12000.0);
}
vec2 sfSlab(vec3 ray) {
    float bottom = uCloud.w;
    float top = bottom + sfCloudThickness();
    float z = abs(ray.z) < 1e-5 ? (ray.z < 0.0 ? -1e-5 : 1e-5) : ray.z;
    vec2 t = (vec2(bottom, top) - uCamera.z) / z;
    return vec2(max(0.0, min(t.x, t.y)), min(220000.0, max(t.x, t.y)));
}
// One periodic texture carries smooth weather, rounded cells and their
// boundaries. Erode the tops more strongly so individual towers have
// different heights, while neighbouring clouds share a condensation level.
float sfCloudShape(vec3 p, float h) {
    vec2 weather = sfField(p).gb;
    float base = 1.0 - smoothstep(0.0, 0.29, h + 0.21 * (weather.y - 0.5));
    float top = smoothstep(0.32, 1.0, h);
    return dot(weather, vec2(0.70, 0.30)) + 0.81 * (uCloud.x - 0.5)
         - 0.48 - 0.48 * base - 0.55 * top;
}
float sfCloudShadow(vec3 p, float h) {
    if (h <= 0.0 || h >= 1.0) return 0.0;
    return smoothstep(-0.075, 0.12, sfCloudShape(p, h));
}
vec4 sfCloudVolume(vec3 ray) {
    vec2 slab = sfSlab(ray);
    if (slab.y <= slab.x) return vec4(0.0);
    float thick = sfCloudThickness();
    float span = min((slab.y - slab.x) / thick, 10.0);
    int count = int(clamp(12.0 + 2.5 * span, 14.0, 22.0));
    float stepSize = span / float(count);
    float dist = slab.x + thick * stepSize * (0.32 + 0.36 * sfJitter());
    float wind = uTime * uCloud.z;
    vec3 start = (uCamera + ray * dist - vec3(wind * vec2(96.0, -34.0), uCloud.w)) / thick;
    vec3 scale = vec3(0.115, 0.115, 0.18);
    vec3 p = start * scale + vec3(0.31, 0.66, 0.17);
    vec3 dp = ray * stepSize;
    float h = start.z;
    bool lunar = uMoonRadius > 0.0;
    vec3 light = lunar ? uMoonDir : normalize(vec3(0.78, -0.44, 0.58));
    vec3 toLight = light * scale;
    vec3 ambient = mix(uZenith, uHorizon, 0.38);
    vec3 direct = lunar ? uMoonColor * uMoonLight : mix(vec3(1.0, 0.97, 0.95), uHorizon, 0.42);
    float forwardLight = pow(max(dot(ray, light), 0.0), 9.0);
    float detail = 1.0 - smoothstep(0.10, 0.36, stepSize);
    float extinction = 7.6 * uCloud.y;
    vec4 sum = vec4(0.0);
    for (int i = 0; i < count; ++i, p += dp * scale, h += dp.z) {
        float shape = sfCloudShape(p, h);
        if (shape < -0.30) continue;
        // The small curls shear slowly relative to the bulk of each cloud.
        // Both motions stop and reverse with the wind control.
        vec3 q = p.yzx * 3.17 + vec3(0.0, wind * 0.0014, 0.0);
        vec2 curls = sfField(q).gb;
        shape += dot(curls - 0.5, vec2(0.14, 0.26));
        if (detail > 0.0 && shape < 0.19)
            shape += (sfField(q.zxy * 2.87 + curls.x * 0.05).b - 0.5) * 0.13 * detail;
        float mass = smoothstep(-0.065, 0.135, shape) * smoothstep(0.0, 0.11, h)
                   * (1.0 - smoothstep(0.84, 1.0, h));
        if (mass < 0.003) continue;
        // Integrate light through the same deck. The short probe picks up
        // scalloped edges, the long probe shadows lower lobes under a tower.
        float optical = 0.19 * sfCloudShadow(p + toLight * 0.11, h + light.z * 0.11)
                      + 0.43 * sfCloudShadow(p + toLight * 0.40, h + light.z * 0.40);
        float sun = exp(-extinction * (optical + 0.095 * mass));
        float rim = forwardLight * (1.0 - 0.78 * mass);
        vec3 scattering = ambient * (0.85 + 0.46 * h - 0.18 * mass)
                        + direct * (0.12 + 0.29 * h + sun * (0.54 + 0.74 * rim));
        float absorb = 1.0 - exp(-mass * extinction * stepSize);
        sum += (1.0 - sum.a) * absorb * vec4(min(scattering, vec3(1.0)), 1.0);
        if (sum.a > 0.992) break;
    }
    float haze = smoothstep(14000.0, 145000.0, slab.x);
    sum.rgb = mix(sum.rgb, uHorizon * sum.a, 0.76 * haze);
    return sum * (1.0 - smoothstep(85000.0, 220000.0, slab.x));
}

// Near silhouettes choose the neighbour on the same side of each depth
// discontinuity. A far background must not contribute a spurious normal.
vec3 sfMoonLighting(vec3 color, vec3 ray, float dist, vec3 p, float z) {
    vec2 px = 1.0 / uResolution;
    vec2 dx = vec2(px.x, 0.0), dy = vec2(0.0, px.y);
    float leftZ = textureLod(uDepth, vUV - dx, 0.0).r;
    float rightZ = textureLod(uDepth, vUV + dx, 0.0).r;
    float lowerZ = textureLod(uDepth, vUV - dy, 0.0).r;
    float upperZ = textureLod(uDepth, vUV + dy, 0.0).r;
    vec3 vx = abs(leftZ - z) < abs(rightZ - z) ? p - sfWorld(vUV - dx, leftZ) : sfWorld(vUV + dx, rightZ) - p;
    vec3 vy = abs(lowerZ - z) < abs(upperZ - z) ? p - sfWorld(vUV - dy, lowerZ) : sfWorld(vUV + dy, upperZ) - p;
    vec3 n = cross(vx, vy);
    float n2 = dot(n,n);
    if (n2 <= 1e-12 || max(length(vx), length(vy)) > max(1.0, dist * 0.08)) return color;
    n *= inversesqrt(n2);
    if (dot(n,ray) > 0.0) n = -n;
    float lambert = max(0.0, dot(n,uMoonDir));
    float light = uMoonLight * lambert * exp(-dist / 73000.0);
    return color + (1.0 - color) * uMoonColor * sqrt(max(color, vec3(0.0))) * light;
}
)GLSL";

inline constexpr char fogShader[] = R"GLSL(
float sfMist(vec3 p) {
    float density = exp2(-max(p.z - uFogLayer.x, 0.0) / max(uFogLayer.y, 1.0));
    if (uFogLayer.z > 0.0) {
        // Advect banks and curling wisps at different rates in world space.
        vec3 q = p * vec3(0.00016, 0.00016, 0.00036)
               + uTime * vec3(-0.012, 0.0045, 0.0025);
        float bank = sfField(q).g;
        float wisp = sfField(q.yzx * 2.7 + vec3(bank * 0.09, uTime * 0.011, 0.0)).b;
        density *= mix(1.0, smoothstep(0.18, 0.83, 0.66 * bank + 0.34 * wisp) * 2.0, uFogLayer.z);
    }
    return density;
}

// Intersect the actual finite light cone with the visible fog interval.
// The analytic interval keeps narrow beams visible between march samples.
float sfFogBeam(vec3 ray, float lo, float hi, vec4 origin, vec4 axis) {
    vec3 o = uCamera - origin.xyz;
    float h = dot(o, axis.xyz), v = dot(ray, axis.xyz);
    if (abs(v) < 1e-5) {
        if (h <= 0.0 || h >= origin.w) return 0.0;
    } else {
        vec2 cap = (vec2(0.0, origin.w) - h) / v;
        lo = max(lo, min(cap.x, cap.y));
        hi = min(hi, max(cap.x, cap.y));
    }
    if (hi <= lo) return 0.0;
    float k = axis.w * axis.w;
    float a = v * v - k;
    float b = v * h - k * dot(ray, o);
    float c = h * h - k * dot(o, o);
    if (abs(a) < 1e-6) {
        if (b > 1e-5) lo = max(lo, -0.5 * c / b);
        else if (b < -1e-5) hi = min(hi, -0.5 * c / b);
        else if (c < 0.0) return 0.0;
    } else {
        float disc = b * b - a * c;
        if (disc < 0.0) return 0.0;
        float center = -b / a;
        float radius = sqrt(disc) / abs(a);
        if (a < 0.0) {
            lo = max(lo, center - radius);
            hi = min(hi, center + radius);
        } else if (v > 0.0) lo = max(lo, center + radius);
        else hi = min(hi, center - radius);
    }
    if (hi <= lo) return 0.0;
    float t = (lo + hi) * 0.5;
    vec3 local = o + t * ray;
    float axial = dot(local, axis.xyz);
    float angular = axial * inversesqrt(max(0.01, dot(local, local)));
    float feather = smoothstep(axis.w, mix(axis.w, 1.0, 0.62), angular);
    float falloff = 1.0 - smoothstep(0.18, 1.0, axial / origin.w);
    return (hi - lo) * feather * falloff * sfMist(uCamera + t * ray);
}

vec3 sfFog(vec3 color, vec3 ray, float distanceToScene) {
    float end = min(distanceToScene, uFog.y);
    float segment = end - uFog.x;
    if (segment <= 0.0 || uFog.z <= 0.0 || uFog.w <= 0.0) return color;
    float stepLength = segment / 8.0;
    float t = uFog.x + stepLength * (0.38 + 0.24 * sfJitter());
    float extinction = 0.0;
    for (int i = 0; i < 8; ++i, t += stepLength)
        extinction += sfMist(uCamera + t * ray) * stepLength;
    float lit = 0.0;
    for (int i = 0; i < uConeCount; ++i)
        lit += sfFogBeam(ray, uFog.x, end, uConeOrigin[i], uConeAxis[i]);
    lit = min(lit, extinction);
    extinction -= 0.82 * lit;
    float visibility = exp(-3.0 * uFog.z * extinction / max(1.0, uFog.y - uFog.x));
    float glow = pow(max(dot(ray, uMoonDir), 0.0), 18.0) * uMoonLight;
    vec3 fogged = mix(color, uFogColor + 0.3 * glow * uMoonColor, uFog.w * (1.0 - visibility));
    float scatter = uFog.w * (1.0 - exp(-0.004 * lit * uFog.z));
    return fogged + (1.0 - fogged) * vec3(1.0, 0.86, 0.55) * (0.34 * scatter);
}
)GLSL";

inline constexpr char composite[] = R"GLSL(
// Extract highlights before filtering. The scene is display-referred RGBA8,
// so bright colored lights can glow even without an HDR emissive buffer.
vec3 sfHighlight(vec2 uv) {
    vec3 rgb = textureLod(uScene, uv, 0.).rgb;
    float peak = max(rgb.r, max(rgb.g, rgb.b));
    float excess = peak - uBloom.y;
    float knee = uBloom.w;
    float soft = clamp(excess + knee, 0., 2. * knee);
    soft = soft * soft / max(4. * knee, .00001);
    return rgb * (max(excess, soft) / max(peak, .00001));
}

vec3 sfGlowFilter() {
    if (uGlowPass == 1) {
        vec2 stepUV = .25 * uLowTexel;
        return (sfHighlight(vUV) + sfHighlight(vUV + stepUV) + sfHighlight(vUV - stepUV) +
                sfHighlight(vUV + vec2(stepUV.x, -stepUV.y)) +
                sfHighlight(vUV + vec2(-stepUV.x, stepUV.y))) * .2;
    }
    // Two separable passes at cloud resolution. The radius is independent
    // of render resolution and aspect ratio. No user-controlled loop bound.
    bool horizontal = uGlowPass == 2;
    vec2 axis = horizontal ? vec2(1., 0.) : vec2(0., 1.);
    vec2 delta = axis * (uBloom.z * uResolution.y / 4320.) / uResolution;
    const float weights[5] = float[5](.227027, .194595, .121622, .054054, .016216);
    vec3 sum = vec3(0.);
    for (int i = -4; i <= 4; ++i) {
        vec2 uv = vUV + float(i) * delta;
        vec3 tap = horizontal ? textureLod(uGlowLayer, uv, 0.).rgb : textureLod(uCloudLayer, uv, 0.).rgb;
        sum += weights[abs(i)] * tap;
    }
    return sum;
}

// Half-resolution screen-space lighting. The depth buffer represents the
// nearest visible surface. A ray leaving that representation sees the sky,
// never a repeated edge pixel. Sample directions stay stable when paused.
vec3 sfNormalAt(vec2 uv, vec3 p, float depth) {
    vec2 dx=vec2(1./uResolution.x,0.), dy=vec2(0.,1./uResolution.y);
    float l=textureLod(uDepth,uv-dx,0.).x, r=textureLod(uDepth,uv+dx,0.).x;
    float b=textureLod(uDepth,uv-dy,0.).x, a=textureLod(uDepth,uv+dy,0.).x;
    vec3 vx=abs(l-depth)<abs(r-depth)?p-sfWorld(uv-dx,l):sfWorld(uv+dx,r)-p;
    vec3 vy=abs(b-depth)<abs(a-depth)?p-sfWorld(uv-dy,b):sfWorld(uv+dy,a)-p;
    vec3 n=cross(vx,vy);
    if(dot(n,n)<1.e-10) return normalize(uCamera-p);
    return normalize(n)*(dot(n,uCamera-p)<0.?-1.:1.);
}

bool sfTraceHit(vec3 origin, vec3 dir, float bias, float jitter, out vec2 uv, out vec3 hit, out float depth) {
    float stepLen=bias*1.6+3.;
    float t=stepLen*(1.+jitter);
    for(int k=0;k<12;k++) {
        vec4 h=uWorldToClip*vec4(origin+dir*t,1.);
        if(h.w<=0.) break;
        vec2 tc=h.xy*(.5/h.w)+.5;
        if(any(greaterThan(abs(tc-.5),vec2(.499)))) break;
        float z=textureLod(uDepth,tc,0.).r;
        if(z>h.z/h.w && z>1.e-8) {
            vec3 q=sfWorld(tc,z);
            float along=dot(q-origin,dir);
            float radius=stepLen*.76+bias;
            if(along>bias && along<t+bias && length(q-origin-dir*along)<radius && t-along<radius) {
                hit=q;
                uv=tc;
                depth=z;
                return true;
            }
        }
        t+=stepLen;
        stepLen*=1.43;
    }
    return false;
}
vec3 sfWalk(vec3 p,vec3 n,vec2 seed,float bias) {
    vec3 sum=vec3(0.),weight=vec3(1.);
    for(int bounce=0;bounce<2;bounce++) {
        // Cosine-weighted hemisphere, Lambert term / PDF = surface albedo.
        vec3 x=normalize(cross(abs(n.z)<.95?vec3(0,0,1):vec3(1,0,0),n));
        vec3 y=cross(n,x);
        float angle=6.2831853*seed.x;
        vec3 dir=sqrt(seed.y)*(cos(angle)*x+sin(angle)*y)+sqrt(1.-seed.y)*n;
        vec2 uv; vec3 hit; float depth;
        if(!sfTraceHit(p+n*bias,dir,bias,seed.x,uv,hit,depth)) {
            vec3 sky=sfGradient(dir);
            sum+=weight*sky*sky*max(.0,dir.z)*.42;
            break;
        }
        vec3 albedo=textureLod(uScene,uv,0.).rgb;
        vec3 next=sfNormalAt(uv,hit,depth);
        if(dot(next,dir)>=0.) break;
        vec3 radiance=albedo*albedo;
        sum+=weight*radiance*(.67+1.25*smoothstep(.35,.9,max(max(radiance.r,radiance.g),radiance.b)));
        weight*=min(albedo*.55,vec3(.5));
        p=hit;
        n=next;
        seed=fract(seed.yx*vec2(2.714,3.126)+vec2(.717,.281));
    }
    return sum;
}

vec4 sfLightingSample() {
    float depth=textureLod(uDepth,vUV,0.).r;
    if(depth<=1.e-8) return vec4(0.);
    vec3 p=sfWorld(vUV,depth);
    float dist=length(p-uCamera);
    if(dist>=13000.) return vec4(0.);
    float bias=max(1.8,dist*1.6/uResolution.y);
    vec3 n=sfNormalAt(vUV,p,depth);
    float jitter=sfJitter();
    vec3 bounced=vec3(0.);
    float ao=0.;
    if(uIndirect.z>0.) {
        int paths=uIndirect.w>1.5?6:2;
        for(int i=0;i<paths;i++) {
            vec2 seed=vec2(fract(jitter+.61803399*float(i)),(float(i)+fract(jitter*17.73))/float(paths));
            bounced+=sfWalk(p,n,seed,bias);
        }
        bounced/=float(paths);
    }
    if(uIndirect.y>0.) {
        float rad=clamp(95./max(dist,1.),3.*uLowTexel.y,.12);
        for(int j=0;j<10;j++) {
            float th=2.399963*float(j)+jitter*6.283185;
            vec2 uv=vUV+vec2(cos(th)*uResolution.y/uResolution.x,sin(th))*rad*((.7+float(j))*.1);
            if(any(greaterThan(abs(uv-.5),vec2(.5)))) continue;
            float z=textureLod(uDepth,uv,0.).r;
            if(z<=1.e-8) continue;
            vec3 d=sfWorld(uv,z)-p;
            float len=max(length(d),.1);
            ao+=max(0.,(dot(d,n)-bias)/len-.06)*(1.-smoothstep(20.,165.,len));
        }
    }
    float fade=1.-smoothstep(8000.,13000.,dist);
    return vec4(sqrt(clamp(bounced*fade,0.,1.)),clamp(ao*.19*fade,0.,1.));
}
vec3 sfReceive(vec3 color,float depth) {
    // Joint bilateral upsample, with the original depth as edge guide.
    vec2 center=(floor(vUV/uLowTexel)+.5)*uLowTexel;
    vec4 sum=vec4(0.);
    float total=0.;
    for(int j=-1;j<=1;j++) for(int i=-1;i<=1;i++) {
        vec2 uv=center+vec2(i,j)*uLowTexel;
        float z=textureLod(uDepth,uv,0.).r;
        vec2 d=(uv-vUV)/uLowTexel;
        float weight=max(0.,1.-abs(z-depth)*44./max(depth,1.e-8))/(.65+dot(d,d));
        vec4 sampleLight=textureLod(uLightLayer,uv,0.);
        sum+=sampleLight*vec4(sampleLight.rgb,1.)*weight;
        total+=weight;
    }
    sum/=max(.001,total);
    color*=1.-min(.62,sum.a*uIndirect.y);
    return color+min(vec3(.32),sum.rgb*uIndirect.z*sqrt(max(color,vec3(0.)))*1.3)*(1.-color);
}
vec3 sfShafts(vec3 color,vec3 ray,float distanceToScene) {
    vec4 light=uWorldToClip*vec4(uMoonDir,0.);
    if(light.w<=.01) return color;
    vec2 sun=.5+.5*light.xy/light.w;
    float weight=1.-smoothstep(.48,.82,max(abs(sun.x-.5),abs(sun.y-.5)));
    if(weight<=0.) return color;
    vec2 duv=(sun-vUV)/20.;
    vec2 tc=vUV+duv*sfJitter();
    float intensity=0.;
    for(int i=0;i<20;i++,tc+=duv) {
        if(any(greaterThan(abs(tc-.5),vec2(.499)))) break;
        if(textureLod(uDepth,tc,0.).x<=1.e-8) {
            float cover=uCloud.y>0.?textureLod(uCloudLayer,tc,0.).a:0.;
            intensity+=(1.-cover)*(.05-.0014*float(i));
        }
    }
    float beam=weight*intensity*pow(max(0.,dot(ray,uMoonDir)),9.)*smoothstep(150.,3400.,distanceToScene);
    return color+(1.-color)*uMoonColor*(beam*.46*uIndirect.x*uMoonLight);
}
vec3 sfFinishScene(vec3 color) {
    if (uBloom.x > 0.) {
        vec3 glow = textureLod(uGlowLayer, vUV, 0.).rgb * uBloom.x;
        color += (1. - clamp(color, 0., 1.)) * (1. - exp(-glow));
    }
    if (any(notEqual(uGrade, vec4(1., 1., 1., 0.)))) {
        color = (color * uGrade.x - .5) * uGrade.y + .5;
        float luma = dot(color, vec3(.2126, .7152, .0722));
        color = mix(vec3(luma), color, uGrade.z);
        color *= vec3(1.) + uGrade.w * vec3(.12, .015, -.16);
    }
    if (uVignette > 0.) {
        vec2 p = vUV * 2. - 1.;
        color *= 1. - .75 * uVignette * smoothstep(.18, 1.75, dot(p, p));
    }
    return color;
}

void main() {
    if (uGlowPass == 4) {
        sfOutput = sfLightingSample();
        return;
    }
    if (uGlowPass != 0) {
        sfOutput = vec4(sfGlowFilter(), 1.);
        return;
    }
    vec3 ray = sfRay(vUV);
    if (uVolumePass) {
        sfOutput = sfCloudVolume(ray);
        return;
    }
    vec4 source = textureLod(uScene, vUV, 0.0);
    float depth = textureLod(uDepth, vUV, 0.0).r;
    bool sky = depth <= 1e-8;
    vec3 worldPos = sky ? uCamera + ray * 1e7 : sfWorld(vUV, depth);
    float distanceToScene = sky ? 1e7 : length(worldPos - uCamera);
    vec3 color = source.rgb;
    if (sky) {
        color = sfMoon(mix(color, sfGradient(ray), uSkyMix), ray);
    } else if (uMoonLight > 0.0) {
        color = sfMoonLighting(color, ray, distanceToScene, worldPos, depth);
    }
    if (!sky && (uIndirect.y > 0. || uIndirect.z > 0.) && distanceToScene < 13000.)
        color=sfReceive(color,depth);
    if (uDrawWater) color = sfWater(color, worldPos, ray, distanceToScene, vUV, sky);
    if (uCloud.y > 0.0) {
        vec2 slab = sfSlab(ray);
        if (slab.y > slab.x && distanceToScene > slab.x) {
            vec4 volume = textureLod(uCloudLayer, vUV, 0.0);
            float reach = clamp((distanceToScene - slab.x) / max(1.0, slab.y - slab.x), 0.0, 1.0);
            volume *= reach;
            color = color * (1.0 - volume.a) + volume.rgb;
            distanceToScene = mix(distanceToScene, min(distanceToScene, slab.x), volume.a);
        }
    }
    if (uFog.z > 0.0) color = sfFog(color, ray, distanceToScene);
    if (uIndirect.x>0.) color=sfShafts(color,ray,distanceToScene);
    sfOutput = vec4(sfFinishScene(color), source.a);
}
)GLSL";

inline bool backendReady(bool vulkan) {
    if (!glBindSampler || !glBlitFramebuffer) return false;
    // The Vulkan adapter uses non-indexed blend state and a texture array.
    // Keep the original material on GL contexts missing indexed operations.
    return vulkan || (glIsEnabledi && glGetBooleani_v && glColorMaski && glEnablei && glDisablei && glTexImage3D);
}

// Keep the host renderer's state cache valid. Only units 0..5, attachment 0
// and the following rasterization states are touched by this pass.
struct ScopedState {
    bool vulkan;
    static GLenum target(GLuint unit, bool vk) {
        return unit == 2 ? (vk ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_3D) : GL_TEXTURE_2D;
    }
    static constexpr GLenum caps[] = {GL_CULL_FACE, GL_DEPTH_TEST, GL_STENCIL_TEST, GL_SCISSOR_TEST,
        GL_FRAMEBUFFER_SRGB, GL_SAMPLE_ALPHA_TO_COVERAGE, GL_SAMPLE_COVERAGE, GL_SAMPLE_MASK,
        GL_RASTERIZER_DISCARD, GL_COLOR_LOGIC_OP};
    GLint program{}, vao{}, read{}, draw{}, viewport[4]{}, active{}, tex[6]{}, sampler[6]{}, polygon[2]{};
    GLboolean enabled[std::size(caps)]{}, blend{}, depthMask{}, colorMask[4]{};

    void mask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) const {
        if (vulkan) glColorMask(r, g, b, a);
        else glColorMaski(0, r, g, b, a);
    }
    explicit ScopedState(bool vk) : vulkan(vk) {
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
        glGetIntegerv(GL_VIEWPORT, viewport);
        glGetIntegerv(GL_POLYGON_MODE, polygon);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
        for (GLuint i = 0; i < std::size(tex); ++i) {
            glActiveTexture(GL_TEXTURE0 + i);
            glGetIntegerv(i == 2 ? (vk ? GL_TEXTURE_BINDING_2D_ARRAY : GL_TEXTURE_BINDING_3D)
                                 : GL_TEXTURE_BINDING_2D, &tex[i]);
            glGetIntegerv(GL_SAMPLER_BINDING, &sampler[i]);
            glBindSampler(i, 0);
        }
        for (unsigned i = 0; i < std::size(caps); ++i) {
            enabled[i] = glIsEnabled(caps[i]);
            if (enabled[i]) glDisable(caps[i]);
        }
        if (vulkan) {
            blend = glIsEnabled(GL_BLEND);
            glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);
            glDisable(GL_BLEND);
        } else {
            blend = glIsEnabledi(GL_BLEND, 0);
            glGetBooleani_v(GL_COLOR_WRITEMASK, 0, colorMask);
            glDisablei(GL_BLEND, 0);
        }
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
        glDepthMask(GL_FALSE);
        mask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    }
    ~ScopedState() {
        glUseProgram(program);
        glBindVertexArray(vao);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw);
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        glPolygonMode(GL_FRONT_AND_BACK, polygon[0]);
        for (GLuint i = 0; i < std::size(tex); ++i) {
            glActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(target(i, vulkan), tex[i]);
            glBindSampler(i, sampler[i]);
        }
        glActiveTexture(active);
        glDepthMask(depthMask);
        mask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
        if (blend) {
            if (vulkan) glEnable(GL_BLEND);
            else glEnablei(GL_BLEND, 0);
        }
        for (unsigned i = 0; i < std::size(caps); ++i)
            if (enabled[i]) glEnable(caps[i]);
    }
};

inline GLuint compile(GLenum type, const char* text) {
    GLuint shader = glCreateShader(type);
    if (!shader) return 0;
    glShaderSource(shader, 1, &text, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok) return shader;
    char log[2048]{};
    glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
    std::fprintf(stderr, "SlyForge atmosphere shader: %s\n", log);
    glDeleteShader(shader);
    return 0;
}

inline GLuint makeProgram() {
    const std::string source = std::string(common) + fogShader + water::fragment + composite;
    const GLuint vs = compile(GL_VERTEX_SHADER, vertex);
    if (!vs) return 0;
    const GLuint fs = compile(GL_FRAGMENT_SHADER, source.c_str());
    const GLuint program = fs ? glCreateProgram() : 0;
    if (program) {
        glAttachShader(program, vs);
        glAttachShader(program, fs);
        glLinkProgram(program);
    }
    glDeleteShader(vs);
    if (fs) glDeleteShader(fs);
    if (!program) return 0;
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (ok) return program;
    char log[2048]{};
    glGetProgramInfoLog(program, sizeof(log), nullptr, log);
    std::fprintf(stderr, "SlyForge atmosphere link: %s\n", log);
    glDeleteProgram(program);
    return 0;
}

// Bake one tiling 48³ field per GL context, shared by clouds, foam and
// ripples. Red preserves the original moon/fog noise sequence exactly.
inline std::vector<unsigned char> makeNoiseField() {
    constexpr int n = 48, cells = 6;
    std::vector<unsigned char> data(4 * n * n * n);
    unsigned seed = 0x972d4a39u;
    auto randomByte = [&]() {
        seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
        return static_cast<unsigned char>(seed >> 24);
    };
    for (size_t i = 0; i < data.size(); i += 4) data[i] = randomByte();
    glm::vec4 lattice[cells * cells * cells];
    for (auto& sample : lattice) {
        for (int i = 0; i < 4; ++i) sample[i] = randomByte() / 255.f;
    }
    auto cell = [&](int x, int y, int z) {
        return lattice[(x + cells) % cells + cells * ((y + cells) % cells + cells * ((z + cells) % cells))];
    };
    auto byte = [](float x) { return static_cast<unsigned char>(255.f * glm::clamp(x, 0.f, 1.f) + .5f); };
    for (int z = 0; z < n; ++z) for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        const auto p = (glm::vec3(x,y,z) + .5f) * (float(cells) / n);
        const glm::ivec3 center(p);
        const auto f = glm::fract(p);
        const auto t = f * f * (3.f - 2.f * f);
        float nearest = 10.f, second = 10.f, weather = 0.f;
        for (int k = -1; k <= 1; ++k) for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) {
            const auto v = cell(center.x + i, center.y + j, center.z + k);
            const auto delta = glm::vec3(i,j,k) + .12f + .76f * glm::vec3(v) - f;
            const float d = glm::dot(delta, delta);
            second = glm::min(second, glm::max(d, nearest));
            nearest = glm::min(nearest, d);
            if (i >= 0 && j >= 0 && k >= 0)
                weather += v.w * (i ? t.x : 1.f - t.x) * (j ? t.y : 1.f - t.y) * (k ? t.z : 1.f - t.z);
        }
        const int offset = 4 * (x + n * (y + n * z));
        data[offset + 1] = byte(weather);
        data[offset + 2] = byte(1.f - std::sqrt(nearest));
        data[offset + 3] = byte(2.f * (std::sqrt(second) - std::sqrt(nearest)));
    }
    return data;
}

struct Resources {
    GLuint program{}, vao{}, resolve{}, clouds{}, glow{}, indirect{}, textures[6]{};
    int width{}, height{}, lowWidth{}, lowHeight{};
    bool failed{};

    void release() {
        if (program) glDeleteProgram(program);
        if (vao) glDeleteVertexArrays(1, &vao);
        if (resolve) glDeleteFramebuffers(1, &resolve);
        if (clouds) glDeleteFramebuffers(1, &clouds);
        if (glow) glDeleteFramebuffers(1, &glow);
        if (indirect) glDeleteFramebuffers(1, &indirect);
        if (textures[0]) glDeleteTextures(GLsizei(std::size(textures)), textures);
        *this = {};
    }

    bool allocate(int w, int h, bool vulkan) {
        if (failed) return false;
        if (!program) {
#if defined(CANE_VULKAN) && !defined(SLY3_ATMOSPHERE_EDITOR)
            if (vulkan) program = CaneVk::CreateProgram("atmosphere.vert", nullptr, "atmosphere.frag");
            else
#endif
                program = makeProgram();
            if (!program) {
                if (vulkan) std::fprintf(stderr, "SlyForge atmosphere: missing Vulkan SPIR-V program\n");
                failed = true;
                return false;
            }
            glGenVertexArrays(1, &vao);
            glGenFramebuffers(1, &resolve);
            glGenFramebuffers(1, &clouds);
            glGenFramebuffers(1, &glow);
            glGenFramebuffers(1, &indirect);
#if defined(CANE_VULKAN) && !defined(SLY3_ATMOSPHERE_EDITOR)
            if (vulkan) {
                glGenTextures(2, textures);
                glGenTextures(3, &textures[3]);
                const auto field = makeNoiseField();
                cane::draw::TextureDesc noise;
                noise.width = noise.height = noise.layers = 48;
                noise.minFilter = noise.magFilter = cane::draw::kFilterLinear;
                noise.pixels = field.data();
                textures[2] = CaneVk::DrawPackets()->createTexture(noise);
            } else
#endif
                glGenTextures(GLsizei(std::size(textures)), textures);
            if (!vao || !resolve || !clouds || !glow || !indirect ||
                std::find(std::begin(textures),std::end(textures),0u)!=std::end(textures)) {
                failed = true;
                return false;
            }
        }
        for (GLuint i = 0; i < std::size(textures); ++i) {
            glActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(ScopedState::target(i, vulkan), textures[i]);
        }
        if (width == w && height == h) return true;

        // The native Vulkan upload uses a packet and never changes GL unpack state.
        GLint buffer{}, saved[6]{};
        constexpr GLenum unpack[] = {GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_IMAGE_HEIGHT,
            GL_UNPACK_SKIP_PIXELS, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_IMAGES};
        if (!vulkan) {
            glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &buffer);
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
            for (unsigned i = 0; i < std::size(unpack); ++i) {
                glGetIntegerv(unpack[i], &saved[i]);
                glPixelStorei(unpack[i], i == 0 ? 1 : 0);
            }
        }
        if (!width && !vulkan) {
            const auto field = makeNoiseField();
            glActiveTexture(GL_TEXTURE2);
            glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, 48, 48, 48, 0, GL_RGBA, GL_UNSIGNED_BYTE, field.data());
        }
        width = w;
        height = h;
        // Half resolution, continuously capped. Resizing across a threshold
        // must not change the cloud detail level in a single large jump.
        const float scale = std::max({2.f, w / 864.f, h / 486.f});
        lowWidth = int(std::ceil(w / scale));
        lowHeight = int(std::ceil(h / scale));
        for (unsigned i : {0u, 1u, 3u, 4u, 5u}) {
            glActiveTexture(GL_TEXTURE0 + i);
            const GLint filter = i == 1 ? GL_NEAREST : GL_LINEAR;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            // Vulkan uses typed image storage for depth, including native
            // multisample resolves. Its TexImage2D is for RGBA uploads only.
            if (vulkan)
                glTexStorage2D(GL_TEXTURE_2D, 1, i == 1 ? GL_DEPTH32F_STENCIL8 : GL_RGBA8,
                               i >= 3 ? lowWidth : w, i >= 3 ? lowHeight : h);
            else if (i == 1)
                glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH32F_STENCIL8, w, h, 0,
                             GL_DEPTH_STENCIL, GL_FLOAT_32_UNSIGNED_INT_24_8_REV, nullptr);
            else
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, i >= 3 ? lowWidth : w,
                             i >= 3 ? lowHeight : h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        if (!vulkan) {
            for (unsigned i = 0; i < std::size(unpack); ++i) glPixelStorei(unpack[i], saved[i]);
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, buffer);
        }

        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolve);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[0], 0);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, textures[1], 0);
        failed = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE;
        for (unsigned i : {3u, 4u, 5u}) {
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, i == 3 ? clouds : i == 4 ? glow : indirect);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[i], 0);
            failed |= glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE;
        }
        if (failed) std::fprintf(stderr, "SlyForge atmosphere framebuffer incomplete\n");
        return !failed;
    }
};

inline Resources gpu;
} // namespace atmosphere_detail

inline void ReleaseAtmosphere() {
    atmosphere_detail::gpu.release();
}

inline void DrawAtmosphere(const Atmosphere& env, const CAMERA& cam, float seconds,
                           const FogCone* cones = nullptr, int coneCount = 0,
                           const water::Coast* coast = nullptr) {
    if (!env.enabled()) return;
    bool vulkan = false;
#ifndef SLY3_ATMOSPHERE_EDITOR
    if (g_fMultiviewPass || cam.sEyeShift3 != 0.0f) return;
    if (cane::gl::ActiveBackend()) {
#ifdef CANE_VULKAN
        vulkan = CaneVk::Initialized();
#endif
        if (!vulkan) return;
    }
#endif
    if (!g_gl.FboScene() || !atmosphere_detail::backendReady(vulkan) || cam.sNear <= 0.0f) return;
    const int w = g_gl.renderWidth, h = g_gl.renderHeight;
    if (w <= 0 || h <= 0) return;
    const bool clouds = env.clouds && env.cloudDensity > 0 && env.cloudCover > 0;
    const bool fog = env.fog && env.fogDensity > 0 && env.fogOpacity > 0 && env.fogFar > env.fogNear;
    const bool moon = env.moon && env.moonSize > 0;
    const bool surface = env.water && env.waterOpacity > 0;
    if (!clouds && !fog && !moon && !surface && !(env.sky && env.skyMix > 0) && !env.post.enabled()) return;

    const glm::mat4 clip = cam.MatWorldToClip(float(w) / float(h));
    const glm::mat4 inv = glm::inverse(clip);
    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r)
        if (!std::isfinite(inv[c][r])) return;

    auto& resources = atmosphere_detail::gpu;
    if (resources.failed) return;
    const atmosphere_detail::ScopedState state(vulkan);
    if (!resources.allocate(w, h, vulkan)) return;
    const GLuint target = g_gl.FboScene();
    glBindFramebuffer(GL_READ_FRAMEBUFFER, target);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resources.resolve);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT, GL_NEAREST);

    const GLuint program = resources.program;
    glUseProgram(program);
    glBindVertexArray(resources.vao);
    const auto loc = [program](const char* name) { return glGetUniformLocation(program, name); };
    const auto vec3 = [&](const char* name, const glm::vec3& v) { glUniform3fv(loc(name), 1, &v.x); };
    const auto unit = [](float v) { return glm::clamp(v, 0.f, 1.f); };
    glUniform1i(loc("uScene"), 0);
    glUniform1i(loc("uDepth"), 1);
    glUniform1i(loc("uNoise"), 2);
    glUniform1i(loc("uCloudLayer"), 3);
    glUniform1i(loc("uGlowLayer"), 4);
    glUniform1i(loc("uLightLayer"), 5);
    const auto& post = env.post;
    const float indirect = post.traceQuality > 0 ? post.indirect : 0.f;
    glUniform4f(loc("uIndirect"), moon ? post.rays : 0.f, post.occlusion, indirect, float(post.traceQuality));
    glUniform4f(loc("uBloom"), post.bloom, post.threshold, post.radius, post.knee);
    glUniform4f(loc("uGrade"), std::exp2(post.exposure / 2.2f), post.contrast, post.saturation, post.warmth);
    glUniform1f(loc("uVignette"), post.vignette);
    glUniform2f(loc("uLowTexel"), 1.f / resources.lowWidth, 1.f / resources.lowHeight);
    glUniformMatrix4fv(loc("uClipToWorld"), 1, GL_FALSE, &inv[0][0]);
    glUniformMatrix4fv(loc("uWorldToClip"), 1, GL_FALSE, &clip[0][0]);
    glUniform2f(loc("uResolution"), float(w), float(h));
    glUniform1f(loc("uTime"), std::isfinite(seconds) ? seconds : 0.0f);
    vec3("uCamera", cam.pos);
    vec3("uHorizon", env.horizon);
    vec3("uZenith", env.zenith);
    glUniform1f(loc("uSkyMix"), env.sky ? unit(env.skyMix) : 0.f);
    const float y = glm::radians(env.moonYaw), e = glm::radians(env.moonElevation);
    vec3("uMoonDir", {std::cos(y) * std::cos(e), std::sin(y) * std::cos(e), std::sin(e)});
    vec3("uMoonRight", {-std::sin(y), std::cos(y), 0.f});
    vec3("uMoonColor", env.moonColor);
    glUniform1f(loc("uMoonRadius"), moon ? std::sin(glm::radians(glm::clamp(env.moonSize, .01f, 170.f) * .5f)) : 0.f);
    glUniform1f(loc("uMoonLight"), moon ? glm::max(0.f, env.moonLight) : 0.f);
    glUniform4f(loc("uCloud"), unit(env.cloudCover), clouds ? env.cloudDensity : 0.f,
                env.cloudSpeed, env.cloudHeight);
    vec3("uFogColor", env.fogColor);
    glUniform4f(loc("uFog"), glm::max(0.f, env.fogNear), env.fogFar,
                fog ? env.fogDensity : 0.f, unit(env.fogOpacity));
    glUniform4f(loc("uFogLayer"), env.fogBase, env.fogHeight, unit(env.fogNoise), 0.f);
    int count = 0;
    if (fog && cones && coneCount > 0) {
        std::array<glm::vec4, 4> origins{}, axes{};
        for (int i = 0; i < std::min(coneCount, 4); ++i) {
            const auto& cone = cones[i];
            const float length = glm::length(cone.direction);
            if (!std::isfinite(length) || length < 1e-5f ||
                !std::isfinite(glm::dot(cone.origin, cone.origin)) ||
                !std::isfinite(cone.range) || cone.range <= 0.f ||
                !(cone.cosHalfAngle > 0.f && cone.cosHalfAngle < 1.f)) continue;
            origins[count] = glm::vec4(cone.origin, cone.range);
            axes[count++] = glm::vec4(cone.direction / length, cone.cosHalfAngle);
        }
        if (count) {
            glUniform4fv(loc("uConeOrigin[0]"), count, &origins[0].x);
            glUniform4fv(loc("uConeAxis[0]"), count, &axes[0].x);
        }
    }
    glUniform1i(loc("uConeCount"), count);
    glUniform1i(loc("uDrawWater"), surface);
    if (surface) water::setUniforms(program, env, coast);

    // Reuse the cloud attachment as scratch before the cloud pass. Detach
    // each destination from its sampler so neither backend reads its output.
    const auto glowPass = loc("uGlowPass");
    if (post.bloom > 0.f) {
        glViewport(0, 0, resources.lowWidth, resources.lowHeight);
        for (int stage = 1; stage <= 3; ++stage) {
            const unsigned slot = stage == 2 ? 3 : 4;
            glActiveTexture(GL_TEXTURE0 + slot);
            glBindTexture(GL_TEXTURE_2D, 0);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, slot == 3 ? resources.clouds : resources.glow);
            glUniform1i(glowPass, stage);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glBindTexture(GL_TEXTURE_2D, resources.textures[slot]);
        }
    }
    if (indirect > 0.f || post.occlusion > 0.f) {
        glActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resources.indirect);
        glViewport(0, 0, resources.lowWidth, resources.lowHeight);
        glUniform1i(glowPass, 4);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindTexture(GL_TEXTURE_2D, resources.textures[5]);
    }
    glUniform1i(glowPass, 0);
    if (clouds) {
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resources.clouds);
        glViewport(0, 0, resources.lowWidth, resources.lowHeight);
        glUniform1i(loc("uVolumePass"), 1);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindTexture(GL_TEXTURE_2D, resources.textures[3]);
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target);
    glViewport(0, 0, w, h);
    state.mask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    glUniform1i(loc("uVolumePass"), 0);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}
#ifdef SLY3_ATMOSPHERE_EDITOR
} // namespace editor_atmosphere
#endif
} // namespace slyforge
