#pragma once

#include "mod_atmosphere_settings.h"
#include <glad/glad.h>
#include <array>

namespace slyforge::water {

// Extra geometry for an active guest, never persisted with the level.
struct Coast {
    glm::vec2 outward{0};
    float depthMargin = 0.f;
    // Ocean rectangles precede any streamed canals that need a native mask.
    int depthFrom = 0;
};

// Inserted after sfWorld and sfSky in the optional atmosphere pass. All distances,
// wavelengths and velocities use the level's centimetre, +Z-up coordinate system.
inline constexpr const char* fragment = R"GLSL(
uniform int sfWaterCount;
uniform int sfWaterDepthFrom;
uniform vec4 sfWaterBounds[64]; // centre.xy, half-extent.xy
uniform vec4 sfWaterLevels[16]; // four plane heights per vector
uniform vec4 sfWaterFlow;     // unit direction.xy, speed in cm/s, opacity
uniform vec4 sfWaterShape;    // amplitude, wavelength, time scale, native anchor
uniform vec3 sfWaterTint;
uniform vec2 sfWaterFinish;   // foam, reflection

// Evaluate the swell in current-aligned coordinates. The second harmonic
// sharpens crests without giving the troughs the same sharp profile.
vec3 sfWaterField(vec2 p, float footprint, vec2 gust) {
    float base = 6.2831853 / sfWaterShape.y;
    float time = sfWaterShape.z * uTime;
    // Two long swells cross underneath the shorter wind-driven waves.
    // Their broad slopes survive even when high frequencies are filtered out.
    vec2 k0 = base * vec2(.271, .494);
    vec2 dx0 = vec2(.978, .823), dy0 = vec2(-.209, .568);
    vec2 phase0 = k0 * (dx0 * p.x + dy0 * p.y) - sqrt(981. * k0) * time;
    vec2 amp0 = sfWaterShape.x * vec2(.19, .134)
              * (1. - smoothstep(vec2(.6), vec2(2.8), k0 * footprint));
    vec2 slope0 = amp0 * k0 * cos(phase0);
    vec3 swell = vec3(dot(amp0, sin(phase0)), dot(slope0, dx0), dot(slope0, dy0));
    vec4 dx = vec4(.961, .827, .553, .383);
    vec4 dy = vec4(.277, -.562, .833, -.924);
    vec4 k = base * vec4(1., 1.469, 2.716, 4.938);
    vec4 phase = k * (p.x * dx + p.y * dy)
               - sqrt(981.0 * k) * time + vec4(.2, 1.3, 3.1, 5.)
               + gust.xyyx * vec4(3.1, -3.55, 4.2, -4.7);
    vec4 amp = sfWaterShape.x * vec4(.232, .196, .151, .097)
             * (1.0 - smoothstep(vec4(.55), vec4(2.6), k * footprint));
    amp *= clamp(.78 + gust.xyxy * vec4(.74, .68, -.75, -.64), .42, 1.);
    vec4 peak = .22 * (1. - smoothstep(vec4(.45), vec4(1.4), k * footprint));
    vec4 s = sin(phase);
    amp /= 1. + .5 * peak;
    vec4 slope = amp * k * cos(phase) * (1. + 2. * peak * s);
    return swell + vec3(dot(amp, s + peak * (s * s - .5)), dot(slope, dx), dot(slope, dy));
}

bool sfWaterProject(vec3 p, out vec2 tc) {
    vec4 q = uWorldToClip * vec4(p, 1.);
    if (q.w <= .001) return false;
    tc = .5 + .5 * q.xy / q.w;
    return all(lessThan(abs(tc - .5), vec2(.499)));
}

// Reuse the sky march for visible reflections. Outside the view, fade back
// to the same gradient and moon instead of mirroring the screen edge.
vec3 sfWaterEnvironment(vec3 hit, vec3 r) {
    vec3 background = sfGradient(r);
    vec2 tc;
    float reach = 0.0;
    float height = uCloud.w + 0.4 * sfCloudThickness() - hit.z;
    if (sfWaterProject(hit + r * max(45000., height / max(.01, r.z)), tc)) {
        reach = 1. - smoothstep(.39, .499, max(abs(tc.x-.5), abs(tc.y-.5)));
        if (uSkyMix < 1. && textureLod(uDepth, tc, 0.).r <= 1e-8)
            background = mix(background, textureLod(uScene, tc, 0.).rgb, (1. - uSkyMix) * reach);
    }
    vec3 reflected = sfMoon(background, r);
    if (uMoonLight > 0.) {
        float moon = max(0., dot(r, uMoonDir));
        reflected += uMoonColor * uMoonLight * (.45 * pow(moon, 80.) + .95 * pow(moon, 550.));
    }
    if (uCloud.y > 0. && height > 0. && reach > 0.) {
        vec4 deck = textureLod(uCloudLayer, tc, 0.) * reach;
        reflected = reflected * (1. - deck.a) + deck.rgb;
    }
    return reflected;
}

// Require a real depth hit above this basin before reflecting an object.
vec3 sfWaterReflected(vec3 hit, vec3 r, float d, float level) {
    vec3 reflected = sfWaterEnvironment(hit, r);
    float range = clamp(.032 * d, 30., 240.);
    for (int i = 0; i < 7; ++i) {
        vec2 tc;
        if (!sfWaterProject(hit + r * range, tc)) break;
        float z = textureLod(uDepth, tc, 0.).r;
        if (z > 0.) {
            vec3 obstacle = sfWorld(tc, z);
            vec3 delta = obstacle - hit;
            float along = dot(delta, r);
            if (obstacle.z > level + 2. && along > 0. && along <= range) {
                float error = length(delta - r * along);
                float trust = 1. - smoothstep(.035, .24, error / max(30., along));
                trust *= 1. - smoothstep(.39, .499, max(abs(tc.x-.5), abs(tc.y-.5)));
                if (trust > .01) return mix(reflected, textureLod(uScene, tc, 0.).rgb, trust);
            }
        }
        range *= 2.;
    }
    return reflected;
}

vec3 sfWater(vec3 color, inout vec3 worldPos, vec3 rayDir, inout float distanceToScene, vec2 uv, inout bool sky) {
    if (sfWaterCount == 0 || rayDir.z >= -.0001) return color;
    float view = -rayDir.z;
    // Search only plane intersections. Overlapping coplanar rectangles use
    // the most interior sample; the surface is shaded and blended just once.
    float d = 1e9, level = 0., margin = 0.;
    bool exact = false;
    bool berth = sfWaterShape.w < 0.;
    float depthMargin = abs(sfWaterShape.w) - 1.;
    for (int i = 0; i < sfWaterCount; ++i) {
        float z = sfWaterLevels[i / 4][i % 4];
        float t = (uCamera.z - z) / view;
        if (t <= 0. || t > d) continue;
        vec4 bounds = sfWaterBounds[i];
        vec2 offset = (uCamera.xy - bounds.xy) + t * rayDir.xy;
        vec2 room = bounds.zw - abs(offset);
        float inset = min(room.x, room.y);
        bool coast = berth && i == 0;
        if (coast) {
            // Match the opening between the piers and widen out to sea.
            float along = abs(dot(offset, vec2(-bounds.w, bounds.z)));
            inset = dot(offset, bounds.zw) - max(0., along - 3450.) * .45;
        }
        if (inset <= 0. || (t == d && inset <= margin)) continue;
        bool useDepth = !coast && i >= sfWaterDepthFrom && depthMargin > 0.;
        if (useDepth && (sky || abs(worldPos.z - z) > depthMargin)) continue;
        d = t;
        exact = useDepth;
        level = z;
        margin = inset;
    }
    if (margin <= 0.) return color;
    float tolerance = clamp(d * .00008, .35, 3.);
    bool nativePlane = exact || (sfWaterShape.w != 0. && !sky && abs(worldPos.z - level) <= tolerance);
    if (!sky && !nativePlane && worldPos.z > level + sfWaterShape.x) return color;

    // All basins use the same material coordinates. Orient the wave trains,
    // small ripples and foam with the current, then advect by its true speed.
    mat2 basis = mat2(sfWaterFlow.xy, vec2(-sfWaterFlow.y, sfWaterFlow.x));
    vec2 p = (uCamera.xy + d * rayDir.xy) * basis;
    p.x -= sfWaterFlow.z * uTime;
    float pixel = 2. * length(uClipToWorld[1].xyz) * d / (uResolution.y * max(.025, view));
    float edge = smoothstep(0., max(1., pixel * 1.4), margin);
    // Break the long wave trains into groups. Using world coordinates avoids
    // phase jumps when a basin is added, reordered or spans several patches.
    float activity = sfWaterShape.z * uTime;
    vec2 units = p / sfWaterShape.y;
    vec2 field = sfField(vec3(units * vec2(.032, .046), .37 - .012 * activity)).gb;
    vec2 front = mat2(.92,.39,-.39,.92) * units;
    vec2 gust = sfField(vec3(front * vec2(.116,.179) + .089 * field, .85 + .028 * activity)).gb - .5;
    float wind = field.x;
    p += (field - .5) * vec2(1.46, 1.03) * sfWaterShape.y;
    vec3 wave = sfWaterField(p, pixel, gust);
    float travel = wave.x * smoothstep(.08, .55, view) * edge / view;
    float hitD = max(.01, d - clamp(travel, -.25 * d, .25 * d));
    if (!sky && !nativePlane && distanceToScene < hitD) return color;
    vec3 hit = uCamera + hitD * rayDir;
    p += (hitD - d) * (rayDir.xy * basis);
    if (abs(hitD - d) > .05) wave = sfWaterField(p, pixel, gust);

    // Low-frequency swell bends shorter wavelets. Filter out frequencies
    // smaller than a pixel near the horizon, keeping a stable reflection.
    float swell = smoothstep(0., .035, sfWaterShape.x / sfWaterShape.y);
    vec2 q = p + clamp(wave.yz, vec2(-.45), vec2(.45)) * (.10 * sfWaterShape.y);
    float rippleK = 6.2831853 / max(9., .088 * sfWaterShape.y);
    float ripple = 1. - smoothstep(.45, 2.4, pixel * rippleK);
    float broad = 1. - smoothstep(.16, .60, pixel / sfWaterShape.y);
    vec2 slope = wave.yz + gust * (.105 * swell * broad);
    float facets = 1. - smoothstep(.045, .18, pixel / sfWaterShape.y);
    if (facets * swell > .001) {
        vec2 rough = sfField(vec3(front * vec2(.54,.91) + .135 * gust, activity * .069)).gb;
        slope += (rough - .5) * (.20 * facets * swell) * (.61 + wind);
    }
    if (ripple * swell > .001) {
        vec3 dx = vec3(.96, .72, .89), dy = vec3(-.28, .69, .456);
        vec3 k = rippleK * vec3(1., 1.8, 3.17);
        vec3 phase = k * (dx * q.x + dy * q.y) - sqrt(981. * k) * activity;
        phase += .89 * sin(.27 * phase.zxy + 3. * wind);
        vec3 chop = vec3(.059, .042, .027) * cos(phase)
                  * (1. - smoothstep(vec3(.45), vec3(2.4), k * pixel));
        slope += vec2(dot(chop, dx), dot(chop, dy)) * swell * (.38 + wind);
    }
    // Limit only the shading slope at extreme height/wavelength settings.
    slope *= inversesqrt(1. + dot(slope, slope));
    vec3 n = normalize(vec3(-(basis * slope), 1.));
    float ndv = clamp(dot(n, -rayDir), 0., 1.);
    float fresnel = .02 + .98 * pow(1. - ndv, 5.);
    float thickness = sky || exact ? 900. : nativePlane ? 85. : max(0., (distanceToScene - hitD) * view);

    // Refract the visible background only if its depth is behind the interface.
    // In particular, never drag a foreground silhouette across the shoreline.
    vec3 transmitted = color;
    vec2 sampleUv;
    if (!sky && sfWaterProject(hit + refract(rayDir, n, .7502) * min(90., thickness), sampleUv)) {
        sampleUv = uv + clamp(sampleUv - uv, vec2(-.018), vec2(.018));
        float z = textureLod(uDepth, sampleUv, 0.).r;
        if (z > 0. && sfWorld(sampleUv, z).z <= level + tolerance)
            transmitted = textureLod(uScene, sampleUv, 0.).rgb;
    }
    float absorption = 1. - exp(-thickness * .011 / max(.56, view));
    float height = wave.x / max(1., sfWaterShape.x);
    vec3 light = uMoonRadius > 0. ? uMoonDir : normalize(vec3(.78, -.44, .58));
    float illumination = clamp(.87 + .98 * dot(n.xy, light.xy) + .16 * height +
                               broad * (.18 * (wind - .5) + .135 * gust.y), .49, 1.39);
    vec3 deep = sfWaterTint * vec3(.68, .75, .83);
    vec3 shallow = sfWaterTint * vec3(1.32, 1.47, 1.23);
    vec3 body = mix(transmitted, mix(shallow, deep, absorption) * illumination, .27 + .72 * absorption);
    body += sfWaterTint * (.21 * smoothstep(.02, .75, height) * (1. - ndv));
    if (sfWaterFinish.y > 0.) {
        vec3 r = reflect(rayDir, n);
        r.z = abs(r.z);
        vec3 reflection = sfWaterReflected(hit, r, hitD, level);
        float glint = pow(max(dot(r, light), 0.), mix(94., 340., ripple));
        vec3 key = uMoonRadius > 0. ? uMoonLight * uMoonColor : mix(uHorizon, vec3(1.), .68);
        body = mix(body, reflection, sfWaterFinish.y * (.31 + .69 * fresnel));
        body += key * sfWaterFinish.y * (.56 * glint + .12 * pow(1. - r.z, 7.));
    }
    if (sfWaterFinish.x > 0.) {
        // Contact foam follows actual geometry. A depth-writing native plane
        // is not a shoreline, so it must not turn the entire canal white.
        float shore = nativePlane || sky ? 0. : 1. - smoothstep(1., clamp(.105 * sfWaterShape.y, 8., 65.), thickness);
        float crest = smoothstep(.40, .78, height + .41 * gust.x + .21 * (wind - .5));
        float density = max(shore, .72 * crest * swell * broad);
        if (density > .001) {
            float scale = clamp(.06 * sfWaterShape.y, 7., 54.);
            vec2 cell = q * vec2(.12, .18) / scale;
            vec3 foam = sfField(vec3(cell, activity * .088)).gba;
            float fine = 1. - smoothstep(.14, .61, pixel / scale);
            float lace = 1. - smoothstep(.035, .26, foam.z);
            float white = .59 * smoothstep(.31, .68, foam.x + .21 * (foam.y - .5)) + .41 * lace;
            float amount = density * mix(.33, .09 + white, fine);
            body = mix(body, vec3(.86, .96, .97), min(1., amount * sfWaterFinish.x));
        }
    }
    // Apply the following fog pass at the water, not at a submerged floor or sky.
    float coverage = sfWaterFlow.w * edge;
    distanceToScene = mix(distanceToScene, hitD, smoothstep(0., .25, coverage));
    worldPos = uCamera + rayDir * distanceToScene;
    sky = false;
    return mix(color, body, coverage);
}
)GLSL";

inline void setUniforms(GLuint program, const Atmosphere& env, const Coast* coast = nullptr)
{
    const auto loc = [program](const char* name) { return glGetUniformLocation(program, name); };
    static_assert(MaxWaterAreas == 64, "Update the water bounds and packed heights in GLSL");
    std::array<float, 4 * MaxWaterAreas> bounds{};
    std::array<float, MaxWaterAreas> levels{};
    int count = 0;
    auto addArea = [&](const glm::vec3& center, const glm::vec2& halfSize) {
        if (count >= int(MaxWaterAreas) || halfSize.x <= 0.f || halfSize.y <= 0.f) return;
        bounds[4 * count] = center.x;
        bounds[4 * count + 1] = center.y;
        bounds[4 * count + 2] = halfSize.x;
        bounds[4 * count + 3] = halfSize.y;
        levels[count++] = center.z;
    };
    if (env.waterAreas.empty()) addArea(env.waterCenter, env.waterHalfSize);
    else for (const auto& area : env.waterAreas) addArea(area.center, area.halfSize);
    glUniform1i(loc("sfWaterCount"), count);
    if (!count) return;
    glUniform1i(loc("sfWaterDepthFrom"), coast ? coast->depthFrom : 0);
    const bool berth = coast && glm::dot(coast->outward, coast->outward) > .5f;
    if (berth) {
        bounds[2] = coast->outward.x;
        bounds[3] = coast->outward.y;
    }
    glUniform4fv(loc("sfWaterBounds[0]"), count, bounds.data());
    glUniform4fv(loc("sfWaterLevels[0]"), (count + 3) / 4, levels.data());
    const float speed = glm::length(env.waterFlow);
    const auto dir = speed > .001f ? env.waterFlow / speed : glm::vec2(1.f, 0.f);
    glUniform4f(loc("sfWaterFlow"), dir.x, dir.y, speed, glm::clamp(env.waterOpacity, 0.f, 1.f));
    // The sign marks an oriented harbour mouth. The magnitude stores the
    // optional depth tolerance while retaining zero for a free editor plane.
    const float anchor = (env.waterOid != 0 || !env.waterAreas.empty()) ? 1.f : 0.f;
    const float kind = (berth ? -1.f : 1.f) * (anchor + (coast ? coast->depthMargin : 0.f));
    glUniform4f(loc("sfWaterShape"), glm::max(env.waveHeight, 0.f), glm::max(env.waveLength, 1.f),
                env.waveSpeed, kind);
    glUniform3f(loc("sfWaterTint"), env.waterColor.x, env.waterColor.y, env.waterColor.z);
    glUniform2f(loc("sfWaterFinish"), glm::clamp(env.foam, 0.f, 1.f), glm::clamp(env.waterReflection, 0.f, 1.f));
}

} // namespace slyforge::water
