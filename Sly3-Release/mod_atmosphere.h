#pragma once

// Post-scene inspection pass. The source framebuffer is never sampled while
// attached to the draw target. Its depth, stencil and GS alpha remain intact.
#ifndef SLY3_ATMOSPHERE_EDITOR
#include "gl.h"
#include "render.h"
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
uniform sampler2D uScene, uDepth, uCloudLayer;
uniform sampler3D uNoise;
uniform mat4 uClipToWorld, uWorldToClip;
uniform vec3 uCamera, uHorizon, uZenith, uMoonDir, uMoonRight, uMoonColor, uFogColor;
uniform float uTime, uMoonLight, uMoonRadius, uSkyMix;
uniform vec2 uResolution;
uniform vec4 uCloud, uFog, uFogLayer;
uniform bool uVolumePass, uDrawWater;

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
    return textureLod(uNoise, p * (1.0 / 48.0), 0.0).r;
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

// Finite world-space cloud slab. Clip the integration to the real surface,
// including when looking down from a camera above the cloud deck.
vec2 sfSlab(vec3 ray) {
    float bottom = uCloud.w;
    float top = bottom + clamp(abs(bottom) * 0.26, 1400.0, 6800.0);
    float z = abs(ray.z) < 1e-5 ? (ray.z < 0.0 ? -1e-5 : 1e-5) : ray.z;
    vec2 t = (vec2(bottom, top) - uCamera.z) / z;
    return vec2(max(0.0, min(t.x, t.y)), min(220000.0, max(t.x, t.y)));
}
float sfCloudDensity(vec3 p) {
    float mass = sfNoise(p) * 0.59 + sfNoise(p * 2.13 + 7.1) * 0.28 + sfNoise(p * 4.39) * 0.13;
    return smoothstep(0.73 - 0.56 * uCloud.x, 0.93 - 0.56 * uCloud.x, mass);
}
vec4 sfCloudVolume(vec3 ray) {
    vec2 slab = sfSlab(ray);
    if (slab.y <= slab.x) return vec4(0.0);
    float thick = clamp(abs(uCloud.w) * 0.26, 1400.0, 6800.0);
    float stepLength = min(slab.y - slab.x, thick * 11.0) / 10.0;
    float dist = slab.x + stepLength * (0.38 + 0.24 * sfJitter());
    vec3 drift = vec3(uTime * uCloud.z * vec2(-31.0, 11.0), 0.0);
    vec3 light = uMoonRadius > 0.0 ? uMoonDir : vec3(-0.39, 0.41, 0.82);
    vec3 bright = mix(vec3(0.94, 0.96, 1.0), uMoonColor, 0.38);
    vec3 shadow = mix(uZenith, uHorizon, 0.54) * 0.78;
    float forwardLight = pow(max(dot(ray, light), 0.0), 10.0) * uMoonLight;
    vec4 sum = vec4(0.0);
    for (int i = 0; i < 10; ++i, dist += stepLength) {
        vec3 point = uCamera + ray * dist;
        float h = (point.z - uCloud.w) / thick;
        float envelope = smoothstep(0.0, 0.23, h) * (1.0 - smoothstep(0.62, 1.0, h));
        vec3 p = (point + drift) * vec3(0.00019, 0.00019, 0.00039);
        float mass = sfCloudDensity(p) * envelope;
        if (mass < 0.005) continue;
        float shade = clamp(0.55 + 0.52 * h - sfNoise(p + light * 0.55) * 0.62, 0.08, 1.0);
        vec3 scattering = mix(shadow, bright, shade) + forwardLight * uMoonColor * 0.25;
        float absorb = 1.0 - exp(-mass * uCloud.y * stepLength * (5.0 / thick));
        sum += (1.0 - sum.a) * absorb * vec4(scattering, 1.0);
        if (sum.a > 0.987) break;
    }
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
vec3 sfFog(vec3 color, vec3 ray, float distanceToScene) {
    float end = min(distanceToScene, uFog.y);
    float segment = end - uFog.x;
    if (segment <= 0.0 || uFog.z <= 0.0 || uFog.w <= 0.0) return color;
    float stepLength = segment / 6.0;
    float t = uFog.x + stepLength * (0.34 + 0.32 * sfJitter());
    float extinction = 0.0;
    for (int i = 0; i < 6; ++i, t += stepLength) {
        vec3 p = uCamera + t * ray;
        float density = exp2(-max(p.z - uFogLayer.x, 0.0) / max(uFogLayer.y, 1.0));
        if (uFogLayer.z > 0.0) {
            vec3 q = p * vec3(0.00043, 0.00043, 0.0011) + vec3(uTime * -0.009, 0.0, 0.0);
            density *= mix(1.0, 2.0 * sfNoise(q), uFogLayer.z);
        }
        extinction += density * stepLength;
    }
    float visibility = exp(-3.0 * uFog.z * extinction / max(1.0, uFog.y - uFog.x));
    float glow = pow(max(dot(ray, uMoonDir), 0.0), 18.0) * uMoonLight;
    return mix(color, uFogColor + 0.3 * glow * uMoonColor, uFog.w * (1.0 - visibility));
}
)GLSL";

inline constexpr char composite[] = R"GLSL(
void main() {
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
    sfOutput = vec4(color, source.a);
}
)GLSL";

// Keep the host renderer's state cache valid. Only units 0..3, attachment 0
// and the following rasterization states are touched by this pass.
struct ScopedState {
    static constexpr GLenum targets[] = {GL_TEXTURE_2D, GL_TEXTURE_2D, GL_TEXTURE_3D, GL_TEXTURE_2D};
    static constexpr GLenum caps[] = {GL_CULL_FACE, GL_DEPTH_TEST, GL_STENCIL_TEST, GL_SCISSOR_TEST,
        GL_FRAMEBUFFER_SRGB, GL_SAMPLE_ALPHA_TO_COVERAGE, GL_SAMPLE_COVERAGE, GL_SAMPLE_MASK,
        GL_RASTERIZER_DISCARD, GL_COLOR_LOGIC_OP};
    GLint program{}, vao{}, read{}, draw{}, viewport[4]{}, active{}, tex[4]{}, sampler[4]{}, polygon[2]{};
    GLboolean enabled[std::size(caps)]{}, blend{}, depthMask{}, colorMask[4]{};

    ScopedState() {
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
        glGetIntegerv(GL_VIEWPORT, viewport);
        glGetIntegerv(GL_POLYGON_MODE, polygon);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
        for (GLuint i = 0; i < 4; ++i) {
            glActiveTexture(GL_TEXTURE0 + i);
            glGetIntegerv(i == 2 ? GL_TEXTURE_BINDING_3D : GL_TEXTURE_BINDING_2D, &tex[i]);
            glGetIntegerv(GL_SAMPLER_BINDING, &sampler[i]);
            glBindSampler(i, 0);
        }
        for (unsigned i = 0; i < std::size(caps); ++i) {
            enabled[i] = glIsEnabled(caps[i]);
            if (enabled[i]) glDisable(caps[i]);
        }
        blend = glIsEnabledi(GL_BLEND, 0);
        glGetBooleani_v(GL_COLOR_WRITEMASK, 0, colorMask);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
        glDisablei(GL_BLEND, 0);
        glDepthMask(GL_FALSE);
        glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    }
    ~ScopedState() {
        glUseProgram(program);
        glBindVertexArray(vao);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw);
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        glPolygonMode(GL_FRONT_AND_BACK, polygon[0]);
        for (GLuint i = 0; i < 4; ++i) {
            glActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(targets[i], tex[i]);
            glBindSampler(i, sampler[i]);
        }
        glActiveTexture(active);
        glDepthMask(depthMask);
        glColorMaski(0, colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
        if (blend) glEnablei(GL_BLEND, 0);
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
    const std::string source = std::string(common) + water::fragment + composite;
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

struct Resources {
    GLuint program{}, vao{}, resolve{}, clouds{}, textures[4]{};
    int width{}, height{}, lowWidth{}, lowHeight{};
    bool failed{};

    void release() {
        if (program) glDeleteProgram(program);
        if (vao) glDeleteVertexArrays(1, &vao);
        if (resolve) glDeleteFramebuffers(1, &resolve);
        if (clouds) glDeleteFramebuffers(1, &clouds);
        if (textures[0]) glDeleteTextures(4, textures);
        *this = {};
    }

    bool allocate(int w, int h) {
        if (failed) return false;
        if (!program) {
            program = makeProgram();
            if (!program) { failed = true; return false; }
            glGenVertexArrays(1, &vao);
            glGenFramebuffers(1, &resolve);
            glGenFramebuffers(1, &clouds);
            glGenTextures(4, textures);
            if (!vao || !resolve || !clouds || !textures[0]) { failed = true; return false; }
        }
        for (GLuint i = 0; i < 4; ++i) {
            glActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(ScopedState::targets[i], textures[i]);
        }
        if (width == w && height == h) return true;

        // Upload the small periodic 3D field once, with hardware trilinear
        // interpolation. No random seed, asset files or per-frame CPU noise.
        GLint buffer{}, saved[6]{};
        constexpr GLenum unpack[] = {GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_IMAGE_HEIGHT,
            GL_UNPACK_SKIP_PIXELS, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_IMAGES};
        glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &buffer);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        for (unsigned i = 0; i < std::size(unpack); ++i) {
            glGetIntegerv(unpack[i], &saved[i]);
            glPixelStorei(unpack[i], i == 0 ? 1 : 0);
        }
        if (!width) {
            std::array<unsigned char, 48 * 48 * 48> field{};
            unsigned seed = 0x972d4a39u;
            for (auto& sample : field) {
                seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
                sample = static_cast<unsigned char>(seed >> 24);
            }
            glActiveTexture(GL_TEXTURE2);
            glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexImage3D(GL_TEXTURE_3D, 0, GL_R8, 48, 48, 48, 0, GL_RED, GL_UNSIGNED_BYTE, field.data());
        }
        width = w;
        height = h;
        // Limit the expensive view-ray march to at most ~960x540 at 16:9.
        int scale = std::max({2, (w + 959) / 960, (h + 539) / 540});
        lowWidth = (w + scale - 1) / scale;
        lowHeight = (h + scale - 1) / scale;
        for (unsigned i : {0u, 1u, 3u}) {
            glActiveTexture(GL_TEXTURE0 + i);
            const GLint filter = i == 1 ? GL_NEAREST : GL_LINEAR;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            if (i == 1)
                glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH32F_STENCIL8, w, h, 0,
                             GL_DEPTH_STENCIL, GL_FLOAT_32_UNSIGNED_INT_24_8_REV, nullptr);
            else
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, i == 3 ? lowWidth : w,
                             i == 3 ? lowHeight : h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        for (unsigned i = 0; i < std::size(unpack); ++i) glPixelStorei(unpack[i], saved[i]);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, buffer);

        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolve);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[0], 0);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, textures[1], 0);
        failed = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, clouds);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[3], 0);
        failed |= glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE;
        if (failed) std::fprintf(stderr, "SlyForge atmosphere framebuffer incomplete\n");
        return !failed;
    }
};

inline Resources gpu;
} // namespace atmosphere_detail

inline void ReleaseAtmosphere() {
    atmosphere_detail::gpu.release();
}

inline void DrawAtmosphere(const Atmosphere& env, const CAMERA& cam, float seconds) {
    if (!env.enabled()) return;
#ifndef SLY3_ATMOSPHERE_EDITOR
    if (g_fMultiviewPass || cane::gl::ActiveBackend() || cam.sEyeShift3 != 0.0f) return;
#endif
    if (!g_gl.FboScene() || !glBindSampler || !glBlitFramebuffer || cam.sNear <= 0.0f) return;
    const int w = g_gl.renderWidth, h = g_gl.renderHeight;
    if (w <= 0 || h <= 0) return;
    const bool clouds = env.clouds && env.cloudDensity > 0 && env.cloudCover > 0;
    const bool fog = env.fog && env.fogDensity > 0 && env.fogOpacity > 0 && env.fogFar > env.fogNear;
    const bool moon = env.moon && env.moonSize > 0;
    const bool surface = env.water && env.waterOpacity > 0;
    if (!clouds && !fog && !moon && !surface && !(env.sky && env.skyMix > 0)) return;

    const glm::mat4 clip = cam.MatWorldToClip(float(w) / float(h));
    const glm::mat4 inv = glm::inverse(clip);
    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r)
        if (!std::isfinite(inv[c][r])) return;

    auto& resources = atmosphere_detail::gpu;
    if (resources.failed) return;
    const atmosphere_detail::ScopedState state;
    if (!resources.allocate(w, h)) return;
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
    glUniform1i(loc("uDrawWater"), surface);
    if (surface) water::setUniforms(program, env);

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
    glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    glUniform1i(loc("uVolumePass"), 0);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}
} // namespace slyforge
