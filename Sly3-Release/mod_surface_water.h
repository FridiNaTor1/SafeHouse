#pragma once

#include "mod_atmosphere_settings.h"
#include <glad/glad.h>

namespace slyforge::water {

// Inserted after sfWorld and sfSky in the optional atmosphere pass. All distances,
// wavelengths and velocities use the level's centimetre, +Z-up coordinate system.
inline constexpr const char* fragment = R"GLSL(
uniform vec4 sfWaterOrigin;   // centre.xyz, opacity (0 disables this branch)
uniform vec4 sfWaterArea;     // half-extent.xy, current.xy in cm/s
uniform vec4 sfWaterShape;    // amplitude, wavelength, time scale, native anchor
uniform vec3 sfWaterTint;
uniform vec2 sfWaterFinish;   // foam, reflection

// Four directional wave trains with deep-water dispersion. Return elevation and
// its exact XY derivatives, fading subpixel wavelengths before computing normals.
vec3 sfWaterField(vec2 p, float footprint) {
    vec4 dx = vec4(.94174, .64018, -.37139, .99504);
    vec4 dy = vec4(.33634, -.76822, .92848, -.09950);
    vec4 k = (6.2831853 / sfWaterShape.y) * vec4(1., 1.83, 3.65, 8.31);
    vec4 phase = k * (p.x * dx + p.y * dy)
               - sqrt(981.0 * k) * (sfWaterShape.z * uTime) + vec4(.2, 1.3, 3.1, 5.);
    vec4 amp = sfWaterShape.x * vec4(.53, .27, .14, .06)
             * (1.0 - smoothstep(vec4(.55), vec4(2.6), k * footprint));
    vec4 slope = amp * k * cos(phase);
    return vec3(dot(amp, sin(phase)), dot(slope, dx), dot(slope, dy));
}

float sfWaterNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    vec4 v = dot(i, vec2(37., 113.)) + vec4(0., 37., 113., 150.);
    v = fract(v * .1031);
    v *= v + 33.33;
    v = fract(v * (v + v));
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(v.x, v.y, f.x), mix(v.z, v.w, f.x), f.y);
}

bool sfWaterProject(vec3 p, out vec2 tc) {
    vec4 q = uWorldToClip * vec4(p, 1.);
    if (q.w <= .001) return false;
    tc = .5 + .5 * q.xy / q.w;
    return all(lessThan(abs(tc - .5), vec2(.499)));
}

// Short screen-space trace. Require a real depth hit above the water plane;
// offscreen rays, the canal floor and missing samples fall back to the sky.
vec3 sfWaterReflected(vec3 hit, vec3 r, float d) {
    vec3 reflected = sfSky(r);
    float range = clamp(.06 * d, 45., 350.);
    for (int i = 0; i < 5; ++i) {
        vec2 tc;
        if (!sfWaterProject(hit + r * range, tc)) break;
        float z = textureLod(uDepth, tc, 0.).r;
        if (z > 0.) {
            vec3 obstacle = sfWorld(tc, z);
            vec3 delta = obstacle - hit;
            float along = dot(delta, r);
            if (obstacle.z > sfWaterOrigin.z + 2. && along > 0. && along <= range) {
                float error = length(delta - r * along);
                float trust = 1. - smoothstep(.015, .18, error / max(30., along));
                trust *= 1. - smoothstep(.39, .499, max(abs(tc.x-.5), abs(tc.y-.5)));
                reflected = mix(reflected, textureLod(uScene, tc, 0.).rgb, trust);
                break;
            }
        }
        range *= 2.2;
    }
    float moon = max(0., dot(r, uMoonDir));
    return reflected + uMoonColor * (uMoonLight * .7 * pow(moon, 180.));
}

vec3 sfWater(vec3 color, inout vec3 worldPos, vec3 rayDir, inout float distanceToScene, vec2 uv, inout bool sky) {
    if (sfWaterOrigin.w <= 0. || rayDir.z >= -.0001 || uCamera.z <= sfWaterOrigin.z) return color;
    float d = (sfWaterOrigin.z - uCamera.z) / rayDir.z;
    vec2 planeXY = uCamera.xy + d * rayDir.xy - sfWaterOrigin.xy;
    vec2 margin = sfWaterArea.xy - abs(planeXY);
    if (min(margin.x, margin.y) <= 0.) return color;
    float view = -rayDir.z;
    float tolerance = clamp(d * .00008, .35, 3.);
    bool nativePlane = sfWaterShape.w > .5 && !sky && abs(worldPos.z - sfWaterOrigin.z) <= tolerance;
    if (!sky && !nativePlane && worldPos.z > sfWaterOrigin.z + sfWaterShape.x) return color;

    // Solve the displaced surface along the view ray, suppressing grazing-angle
    // foldover. The patch edge stays fixed when wind and current are animated.
    float pixel = d / max(uResolution.y, 1.) / max(.12, view);
    float edge = smoothstep(0., min(min(sfWaterArea.x, sfWaterArea.y), max(1., pixel * 1.4)), min(margin.x, margin.y));
    vec2 p = planeXY - sfWaterArea.zw * uTime;
    vec3 wave = sfWaterField(p, pixel);
    float travel = wave.x * smoothstep(.08, .55, view) * edge / view;
    float hitD = max(.01, d - clamp(travel, -.25 * d, .25 * d));
    if (!sky && !nativePlane && distanceToScene < hitD) return color;
    vec3 hit = uCamera + hitD * rayDir;
    p += (hitD - d) * rayDir.xy;
    wave = sfWaterField(p, pixel);
    // Fine capillary ripples only perturb the reflection normal. Their phases
    // bend around the swells and fade out before screen-space aliasing starts.
    float rippleK = 6.2831853 / max(8., .061 * sfWaterShape.y);
    vec2 q = p + wave.yz * (.11 * sfWaterShape.y);
    vec2 phase = rippleK * vec2(dot(q, vec2(.37, .93)), dot(q, vec2(.91, -.82)))
               - sqrt(981. * rippleK) * sfWaterShape.z * uTime * vec2(1., 1.11);
    phase += 1.65 * sin(phase.yx * vec2(.31, .23) + wave.yz * 4.);
    vec2 slope = .06 * cos(phase) * smoothstep(0., .03, sfWaterShape.x / sfWaterShape.y)
               * (1. - smoothstep(.5, 2.55, pixel * rippleK));
    vec3 n = normalize(vec3(-wave.yz - slope, 1.));
    float ndv = clamp(dot(n, -rayDir), 0., 1.);
    float fresnel = .02 + .98 * pow(1. - ndv, 5.);
    float thickness = sky ? 900. : nativePlane ? 85. : max(0., (distanceToScene - hitD) * view);

    // Refract the visible background only if its depth is behind the interface.
    // In particular, never drag a foreground silhouette across the shoreline.
    vec3 transmitted = color;
    vec2 sampleUv;
    if (!sky && sfWaterProject(hit + refract(rayDir, n, .7502) * min(60., thickness), sampleUv)) {
        sampleUv = uv + clamp(sampleUv - uv, vec2(-.018), vec2(.018));
        float z = textureLod(uDepth, sampleUv, 0.).r;
        if (z > 0. && sfWorld(sampleUv, z).z <= sfWaterOrigin.z + tolerance)
            transmitted = textureLod(uScene, sampleUv, 0.).rgb;
    }
    float absorption = 1. - exp(-thickness * .009);
    float illumination = clamp(.96 + dot(n.xy, vec2(.64, -.75)), .55, 1.3);
    vec3 body = mix(transmitted, sfWaterTint * illumination, .38 + .57 * absorption);
    if (sfWaterFinish.y > 0.) {
        vec3 r = reflect(rayDir, n);
        r.z = abs(r.z);
        vec3 reflection = sfWaterReflected(hit, r, hitD);
        reflection += .35 * uHorizon * pow(1. - min(1., r.z), 9.);
        body = mix(body, reflection, sfWaterFinish.y * (.24 + .76 * fresnel));
    }
    if (sfWaterFinish.x > 0.) {
        // Contact foam follows actual geometry. A depth-writing native plane
        // is not a shoreline, so it must not turn the entire canal white.
        float shore = nativePlane || sky ? 0. : 1. - smoothstep(1., clamp(.105 * sfWaterShape.y, 8., 65.), thickness);
        float crest = smoothstep(.46, .84, wave.x / max(1., sfWaterShape.x))
                    * smoothstep(.002, .033, sfWaterShape.x / sfWaterShape.y);
        float scale = clamp(.048 * sfWaterShape.y, 7., 42.);
        vec2 cell = q / scale;
        float pattern = .63 * sfWaterNoise(cell) + .37 * sfWaterNoise(cell * 2.71 + wave.yz);
        float fine = 1. - smoothstep(.12, .5, pixel / scale);
        float lace = 1. - smoothstep(.015, .105, abs(pattern - .53));
        float density = max(shore, .83 * crest);
        float foam = density * mix(.29, .55 * smoothstep(.43, .76, pattern) + .45 * lace, fine);
        body = mix(body, vec3(.86, .96, .97), foam * sfWaterFinish.x);
    }
    // Apply the following fog pass at the water, not at a submerged floor or sky.
    float coverage = sfWaterOrigin.w * edge;
    distanceToScene = mix(distanceToScene, hitD, smoothstep(0., .25, coverage));
    worldPos = uCamera + rayDir * distanceToScene;
    sky = false;
    return mix(color, body, coverage);
}
)GLSL";

inline void setUniforms(GLuint program, const Atmosphere& env)
{
    const auto loc = [program](const char* name) { return glGetUniformLocation(program, name); };
    const float opacity = env.water && env.waterHalfSize.x > 0.f && env.waterHalfSize.y > 0.f
        ? glm::clamp(env.waterOpacity, 0.f, 1.f) : 0.f;
    glUniform4f(loc("sfWaterOrigin"), env.waterCenter.x, env.waterCenter.y, env.waterCenter.z, opacity);
    if (opacity <= 0.f) return;
    glUniform4f(loc("sfWaterArea"), env.waterHalfSize.x, env.waterHalfSize.y, env.waterFlow.x, env.waterFlow.y);
    glUniform4f(loc("sfWaterShape"), glm::max(env.waveHeight, 0.f), glm::max(env.waveLength, 1.f),
                env.waveSpeed, env.waterOid != 0 ? 1.f : 0.f);
    glUniform3f(loc("sfWaterTint"), env.waterColor.x, env.waterColor.y, env.waterColor.z);
    glUniform2f(loc("sfWaterFinish"), glm::clamp(env.foam, 0.f, 1.f), glm::clamp(env.waterReflection, 0.f, 1.f));
}

} // namespace slyforge::water
