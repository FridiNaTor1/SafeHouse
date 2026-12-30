// SlyForge Look: Venice Weather
// SlyForge: scene-weather 1
#include "lib/weather.glsl"

// The graph supplies bloom, shafts, wet reflections and parallax.
// Edit the four weather responses in the project's weather library.
const float sfShadowTint = 0.30; // @sf shadowTint
const float sfHighlightWarmth = 0.28; // @sf highlightWarmth
const float skyStrength = 0.71;
const float waterStrength = 0.65;

// Sample only the original sky that survived depth and occlusion.
// In a tunnel the colour grade returns to a neutral baseline.
vec4 veniceProbe(vec2 at) {
    return vec4(sfSample(at),1.0)*sfSkyMask(at);
}

vec3 sfShade(vec3 rgb,vec2 uv) {
    vec4 probes = veniceProbe(vec2(0.09,0.88)) + veniceProbe(vec2(0.35,0.94))
                + veniceProbe(vec2(0.65,0.94)) + veniceProbe(vec2(0.91,0.88));
    vec3 ambient = probes.rgb/max(0.001,probes.a);
    float level = luminance(ambient);
    float confidence = smoothstep(0.15,3.8,probes.a)*smoothstep(0.02,0.12,level);
    float day = mix(0.38,smoothstep(0.22,0.66,level),confidence);
    float dusk = confidence*smoothstep(0.035,0.36,ambient.r-ambient.b)*(1.0-0.64*day);
    float night = (1.0-day)*(1.0-dusk);

    // Invert the panorama mapping once for the horizon and the cloud plane.
    vec2 polar = sfSkyUV(uv);
    float lon = (polar.x-0.5)*6.283185307;
    float angle = polar.y*3.141592654;
    float radial = sin(angle);
    vec3 ray = vec3(cos(lon)*radial,sin(lon)*radial,cos(angle));
    float sky = sfSkyMask(uv);
    float water = sfWaterMask(uv);
    float y = luminance(rgb);
    float ink = smoothstep(0.015,0.12,y);
    float shade = ink*(1.0-smoothstep(0.06,0.49,y));
    float lit = smoothstep(0.32,0.85,y);
    float horizon = 1.0-smoothstep(0.02,0.64,ray.z);
    vec3 haze = vec3(-0.19,-0.07,0.10) + day*vec3(0.10,0.05,0.01)
              + horizon*(vec3(0.14,0.13,0.04) + dusk*vec3(0.42,0.01,-0.29));
    vec3 c = rgb + sky*ink*skyStrength*(rgb*haze + 0.046*y*horizon);
    vec3 tint = vec3(0.28,0.91,1.18) + day*vec3(0.13,0.18,-0.14) + dusk*vec3(0.36,0.12,-0.12);
    c += water*waterStrength*(0.47*(1.0-lit)*(y*tint-rgb) + 0.13*dusk*lit*vec3(1.0,0.53,0.20));
    c += (1.0-sky)*shade*sfShadowTint*(0.55+night)*rgb*vec3(-0.22,0.07,0.29);
    c += (1.0-sky)*lit*sfHighlightWarmth*(0.72+day+dusk)*vec3(0.098,0.033,-0.059);
    return sceneWeather(clamp(c,0.0,1.0),uv,ray,sky,water);
}
