// Agl: the window, the programs, and the frame: the scene's buckets into an offscreen target, then the post chain
// (bloom) into the window. RENDER.md "Frame".
#include <optional>
#include "agl_internal.h"
#include "agl_jobs.h"
#include "agl_parallel.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <span>
#include <utility>

#include "gl_context.h"
#include "mesa_gl_version.h"
#include "vulkan/vk_game.h"
#if CANE_VULKAN
#include "vulkan/gl_vulkan.h"
#endif
#include "agl_shaders.h"
#include "render/gl_vertex_storage.h"
#if CANE_GLES1
#include "render/gles_sly1.h"
#endif
#include "../perfzones.h"

#if defined(CANE_DEKO3D)
#include "switch/deko/gl_deko.h"
#endif

namespace agl {
namespace {
ScreenFx g_screenFx;   // SetScreenFx
struct DarkScreen { bool on = false; float distance = 0, ramp = 1, minValue = 1; } g_dark;   // SetDarkScreen
std::vector<RadialWarp> g_radialWarps;   // SetRadialWarps
}  // namespace
void SetRadialWarps(const std::vector<RadialWarp>& warps) { g_radialWarps = warps; }
void SetScreenFx(const ScreenFx& fx) { g_screenFx = fx; }
bool g_outlinesInScene = false;
void SetOutlinesInScene(bool on) { g_outlinesInScene = on; }
void SetDarkScreen(bool on, float distance, float ramp, float minValue) { g_dark = {on, distance, std::max(ramp, 1e-3f), std::clamp(minValue, 0.0f, 1.0f)}; }
bool DarkScreenOutlines() { return g_dark.on && !g_outlinesInScene; }
float DarkScreenFactor(float viewDepth) {
    if (!g_dark.on || g_outlinesInScene) return 1.0f;   // (in the scene: the dark screen's pass darkens them)
    return g_dark.minValue + (1.0f - g_dark.minValue) * std::clamp((viewDepth - g_dark.distance) / g_dark.ramp, 0.0f, 1.0f);
}

const char* ProgramFile(const ProgramKey& k);

namespace {
struct Target {
    GLuint fbo = 0, colour = 0, depth = 0;
    bool depthTexture = false;   // depth a texture (OpenGL) or a renderbuffer (Vulkan: the layer's FBOs take those)
    int w = 0, h = 0;
    int samples = 0;             // (tile GPUs' MSAA: drawn with this many samples, resolved on the tile; 0: plain)
    unsigned gen = 0;            // (made again: a new number; the framebuffers that borrow its depth attach it again)
};
unsigned g_targetGen = 0;
struct State {
    bool vulkan = false;
    int maxSamples = -1;
    int blockCompression = -1;
    int fsrAvailable = -1;
    bool allowMsrtss = false;
    std::map<ProgramKey, Program> programs;
#if defined(CANE_DEKO3D)
    std::map<ProgramKey, Program> programsOpaque;   // without the alpha test
#endif
    std::map<std::string, Program> post;
    GLuint drawBuffer = 0, boneBuffer = 0, emptyVao = 0;
    GLuint whiteTex = 0, blackTex = 0, clearTex = 0, flatNormalTex = 0;
    GLuint falloffTex = 0;              // the engine's default texture 3 (SetDefaultFalloff), 0 until given
    std::vector<uint8_t> falloffRgba;   // (kept until the GL objects exist)
    int falloffW = 0, falloffH = 0;
    Target copy;   // the frame so far, for SlyScreenWarp
    Target depthCopy;   // the scene's depth so far, for SlyHeightFog (copySceneDepth)
    uint64_t depthCopyFrame = ~0ull, frameCounter = 0;
    unsigned depthCopyGen = 0;
    Target edges;  // Edge Smoothing's first pass
    GLuint samplerCache[3][3]{};   // wrap S x wrap T (repeat / clamp / mirror), trilinear
    GLuint linearClamp = 0;
    Target scene, bright, half[2], quarter[2], dofBlur[2], fx[2];
    // System Cracker's layers (SetSceneLayers): the TopLayer's picture and depth; `target` = the one being drawn into
    Target top;
    Target picture;   // (EndFrame: the post chain's picture with the scene's depth, sceneDepthFbo)
    const Target* target = &scene;
    struct { bool on = false; float topFar = 0, bottomNear = 0; } layers;
    bool layered = false;   // this frame's scene was drawn in the two layers (EndFrame lays them together)
    bool sceneClearPending = false;   // BeginFrame's clear of the scene's depth / stencil not done yet (clearScene)
    // the additive mask (FUN_003e3350: the particle queue 2 (FUN_003e1958(2)) into the half-size buffer, then
    // FUN_004080b8's bloom with the drawing target's Bloom, PostProc_Copy over the target: RENDER.md "The additive
    // mask"). Queue 2 = the sprite emitters whose material blends SRC_ALPHA / ONE / ADD (FUN_003caadc: blend mode 3;
    // mesh particles go to queue 3, the rest to queue 1, both drawn into the target). Taken when the level's LevelParams
    // flag is set and the target's Bloom is off: System Cracker's TopLayer (a default Bloom: threshold 64, intensity 3)
    // and the frame of every level without layers (the level's Bloom: Alter Ego threshold #404040, intensity 8 although
    // its Enable is 0; the arcade: intensity 0 after STATIC_EnvProps, no bloom). DrawLevel draws them into `lowres`
    // with the target's depth; EndFrame blooms them and adds them to the target.
    Target lowres;
    GLuint lowresFbo = 0;   // (lowres's colour + the target's depth)
    bool queueAdditive = false, lowresDrawn = false;
    bool frameMask = false;   // this frame's queue 2 belongs to the frame (no layers), not to the TopLayer
    std::vector<std::pair<int, std::vector<ParticleVertex>>> lowresQueue;
    Mat4 lowresViewProj;
    Target rayMask, rays[3];   // the god rays: the sky where the scene lets it through (full size, the scene's depth), 3 x quarter size
    int width = 0, height = 0;       // the scene's size this frame (RenderSize: the window's, or smaller / larger)
    int outW = 0, outH = 0;          // the window's (BeginFrame's): the HUD's 3D pass and the picture shown
    bool scaled = false;             // the scene is not the window's size: scaled to it before the HUD (EndFrame)
    // MSAA ([Graphics] Anti-Aliasing, DisplayOptions::msaa; RENDER.md "MSAA"): the scene's geometry is drawn into
    // multisampled renderbuffers shared by System Cracker's two layers (the TopLayer is resolved before the BottomLayer
    // starts), resolved into the single-sampled targets where the post chain reads them; aux: the additive mask's and
    // the god rays' colour with the same depth. On a tile GPU (msrtss) none of this: the targets themselves are drawn
    // with the samples and resolved on the tile as they are stored.
    struct Ms {
        GLuint fbo = 0, colour = 0, depth = 0, auxFbo = 0, auxColour = 0;
        int w = 0, h = 0, n = 0;
    } ms;
    int msrtss = 0;                  // the tile GPUs' sample count for the scene's targets (0: none)
    unsigned lowresGen[2]{}, rayMaskGen[2]{};   // (the targets' gens the aux framebuffers were attached for)
    Target native, easu;             // the window-sized picture (scaled + HUD) and FSR's EASU result
    Target hudBloom;                 // the HUD pass's bloom result (a freeze screen's FreezeEntity in it: EndFrame)
    Target hudQuarter[2];            // the HUD blur buffers when the scene and HUD use different resolutions
    Target gammaSrc;                 // the window's picture for the output gamma (Brightness)
    bool gammaDone = false;          // the gamma is in the window's picture already (Read2D before the present)
    LevelSettings settings;          // the last drawn level's (EndFrame's post chain)
    float nearZ = 0.1f, farZ = 1000;  // its projection (the depth of field's linear depth)
    // 2D
    GLuint vbo2d = 0, vao2d = 0, vboSprite = 0, vaoSprite = 0;
    GLFWwindow* window2d = nullptr;
    double time = 0;
    FrameOptions options;
    std::array<std::string, 3> drawDumpPaths;
    std::string postDumpPath;
    std::vector<uint8_t> lastFrame;   // (read from lastFinal by the first ReadPixels after the frame)
    GLuint lastFinal = 0;             // the last frame's finished picture (EndFrame's `final`)
    int lastW = 0, lastH = 0;
    // the HUD's 3D pass of this frame (DrawHud): drawn by EndFrame after the post chain
    const Level* hudLevel = nullptr;
    const Level* hudOverlay = nullptr;
    View hudView;
    struct HudTris {
        GLuint texture = 0;
        bool clamp = false, depthWrite = true;
        std::vector<HudVertex> v;
    };
    std::vector<HudTris> hudTris;
    struct WorldTris {
        GLuint texture = 0;
        bool additive = false, depthWrite = false, trailStrip = false;
        std::vector<HudVertex> v;
    };
    std::vector<WorldTris> worldTris;   // (WorldTriangles: drawn by the next scene pass, then cleared)
    WorldTris sparkTrail;
    std::vector<CelOutlineDraw> outlineDraws;   // instances in the current pass with a cel outline
    struct LateTris {
        GLuint texture = 0;
        bool depthWrite = true;
        std::vector<HudVertex> v;
        bool outlines = false;   // the cel outlines (drawOutlineQuads)
    };
    std::vector<LateTris> lateTris;   // (WorldTrianglesLate: drawn by EndFrame after the post chain, then cleared)
    struct Projector {
        GLuint texture = 0;
        Mat4 viewProj;
        float colour[4]{};
        ProjectorFade fade;
    };
    std::vector<Projector> projectors;   // (ProjectLight: drawn by the next scene pass, then cleared)
    Target projMask;                     // (one projector's colour before it is blended over the scene)
    Mat4 sceneViewProj;               // the last scene pass's view-projection (the late triangles')
    // the 2D space's scale (Set2DScale): 1280x720 stays the centred 16:9 area, the rest of the window extends it
    float scale2d[2]{1, 1};
    int picture2dWidth = 0, picture2dHeight = 0;
    int region[4] = {0, 0, 0, 0};    // SetWindowRegion (x, y from the top left, w, h; w <= 0: the whole window)
    // the hub's shadow-map light (C8e52b0, RENDER.md "Shadows"): each cascade's 1024 x 1024 depth map and light
    // view-projection (x, y -1..1, z 0..1), the casters' constants, the mask the scene pass lays over the picture
    struct Shadows {
        GLuint map[2]{}, fbo[2]{}, buffer = 0;
        Target mask;
        Mat4 light[2];
        bool drawn[2]{};
        bool ready = false;   // this frame's maps are drawn (renderShadowMaps): the scene pass writes the stencil, applies them
        float colour[4]{};
    } shadows;
    // (Sly 4) the offscreen views asked for this frame (DrawOffscreenView), drawn before the HUD pass, and their targets;
    // offscreenPass: the view being drawn (drawLevelPass takes only its instances), 0 the scene's / HUD's passes
    struct Offscreen {
        const Level* level = nullptr;
        int number = 0, size = 256;
        View view;
        uint8_t bottom[4]{}, top[4]{};
    };
    std::vector<Offscreen> offscreen;
    Target offscreenTargets[kOffscreenViews];
    int offscreenPass = 0;
} s;

// The clip z the shaders write is OpenGL's (-w..w); the Vulkan layer works with Vulkan's 0..w (glClipControl
// GL_ZERO_TO_ONE, platform/vulkan/gl_vulkan.cpp: Sly 2 sends that), so there z' = (z + w) / 2: the same clipping
// (OpenGL clipped nothing in front of the near plane that Vulkan kept, and Vulkan cut away everything nearer than
// ~2 x near: the LevelWipe's flying Sly mask) and the same depth values as OpenGL's default depth range.
void uploadViewProj(GLuint program, const Mat4& vp) {
    static const char* const rows[4] = {"uVP0", "uVP1", "uVP2", "uVP3"};
    for (int r = 0; r < 4; ++r) {
        const GLint loc = glGetUniformLocation(program, rows[r]);
        if (loc < 0) continue;
        float v[4];
        for (int c = 0; c < 4; ++c) v[c] = r == 2 && s.vulkan ? 0.5f * (vp.at(2, c) + vp.at(3, c)) : vp.at(r, c);
        glUniform4f(loc, v[0], v[1], v[2], v[3]);
    }
}

GLuint compile(GLenum type, const std::string& source, const std::string& name) {
#if CANE_GLES1
    // (OpenGL ES, Android's fallback: the GLSL 4.30 programs as GLSL ES 3.10 / 3.20, platform/render/gles_sly1.h)
    const std::string src = cane::gles1::Active() ? cane::gles1::TranslateShader(source) : source;
#else
    const std::string& src = source;
#endif
    GLuint sh = glCreateShader(type);
    const char* p = src.c_str();
    glShaderSource(sh, 1, &p, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096] = {};
        glGetShaderInfoLog(sh, sizeof log, nullptr, log);
        std::fprintf(stderr, "agl: %s: %s\n", name.c_str(), log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}
std::string withDefines(const std::string& src, const std::string& defines) {
    const size_t eol = src.find('\n');
    return src.substr(0, eol + 1) + defines + src.substr(eol + 1);
}
Program link(const std::string& vert, const std::string& frag, const std::string& defines) {
    Program p;
#if defined(CANE_DEKO3D)
    p.id = CaneDeko::CreateProgram(vert.c_str(), nullptr, frag.c_str(), defines.c_str());
#elif defined(__APPLE__)
    p.id = cane::gl_metal::Program(vert.c_str(), nullptr, frag.c_str(), defines.c_str());
#else
#if CANE_VULKAN
    if (s.vulkan) {
        p.id = CaneVk::CreateProgram(vert.c_str(), nullptr, frag.c_str(), defines.c_str());
        if (!p.id) std::fprintf(stderr, "agl: no SPIR-V program for %s + %s [%s]\n", vert.c_str(), frag.c_str(), defines.c_str());
    } else
#endif
    {
        // (CANE_VTXTEX: the draw constants and bones as texture buffers, gl_vertex_storage.h)
        const GLuint v = compile(GL_VERTEX_SHADER, withDefines(ShaderSource(vert), defines + cane::gl::vtxstore::Define()), vert);
        const GLuint f = compile(GL_FRAGMENT_SHADER, withDefines(ShaderSource(frag), defines), frag);
        if (v && f) {
            p.id = glCreateProgram();
            glAttachShader(p.id, v);
            glAttachShader(p.id, f);
            glLinkProgram(p.id);
            GLint ok = 0;
            glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
            if (!ok) {
                char log[4096] = {};
                glGetProgramInfoLog(p.id, sizeof log, nullptr, log);
                std::fprintf(stderr, "agl: link %s + %s: %s\n", vert.c_str(), frag.c_str(), log);
                glDeleteProgram(p.id);
                p.id = 0;
            }
        }
        if (v) glDeleteShader(v);
        if (f) glDeleteShader(f);
    }
#endif
    if (p.id) {
        glUseProgram(p.id);
        p.uDraw = glGetUniformLocation(p.id, "uDraw");
        // texture units: the families' samplers in a fixed order (RENDER.md "Textures")
        // texture units: the families' samplers are named after their unit (uTex0..uTex4; the post chain's uSource 0,
        // uBloom 1)
        static const char* const names[][2] = {{"uTex0", "uSource"}, {"uTex1", "uBloom"}, {"uTex2", nullptr}, {"uTex3", nullptr}, {"uTex4", nullptr}, {"uTex5", nullptr}};
        for (int u = 0; u < 6; ++u)
            for (const char* n : names[u])
                if (n) {
                    const GLint loc = glGetUniformLocation(p.id, n);
                    if (loc >= 0) glUniform1i(loc, u);
                }
    }
    return p;
}

// the next texture / renderbuffer storage drawn with n samples into one (tile GPUs' MSAA; nothing elsewhere)
void nextRenderSamples(int n) {
#if CANE_VULKAN
    if (s.vulkan && n > 1) CaneVk::SetNextImageRenderSamples(uint32_t(n));
#else
    (void)n;
#endif
}
void deleteTracked(GpuKind kind, GLuint id, auto deleteObjects) {
    if (!id) return;
    GpuUntrack(kind, id);
    deleteObjects(1, &id);
}

void deleteTarget(Target& t) {
    deleteTracked(GpuKind::Framebuffer, t.fbo, glDeleteFramebuffers);
    deleteTracked(GpuKind::Texture, t.colour, glDeleteTextures);
    if (t.depthTexture) deleteTracked(GpuKind::Texture, t.depth, glDeleteTextures);
    else deleteTracked(GpuKind::Renderbuffer, t.depth, glDeleteRenderbuffers);
    t = {};
}

void makeTarget(Target& t, int w, int h, bool depth, int renderSamples = 0) {
    if (t.w == w && t.h == h && t.fbo && (t.depth != 0) == depth && t.samples == renderSamples) return;
    deleteTarget(t);
    t.w = w, t.h = h, t.samples = renderSamples, t.gen = ++g_targetGen;
    glGenTextures(1, &t.colour);
    glBindTexture(GL_TEXTURE_2D, t.colour);
    nextRenderSamples(renderSamples);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &t.fbo);
    GpuTrack(GpuKind::Texture, t.colour, size_t(w) * size_t(h) * 4), GpuTrack(GpuKind::Framebuffer, t.fbo, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.colour, 0);
    // Vulkan: the depth is a texture too (the layer samples its depth aspect: the depth of field draws as on OpenGL).
    // (It was opt-in while 2 starts in 5 stopped with SIGFPE: the layer's glTexStorage2D made every texture RGBA8, the
    // depth texture too, and RADV's clear of that "depth" attachment divided by zero; fixed in the layer.)
    // BENTLEY_VK_DEPTH_TEX=0: the renderbuffer, no depth of field.
    static const bool vkRenderbuffer = [] {
        const char* e = std::getenv("BENTLEY_VK_DEPTH_TEX");
        return e && *e == '0';
    }();
    t.depthTexture = depth && !(s.vulkan && vkRenderbuffer);
    if (depth && s.vulkan && vkRenderbuffer) {
        glGenRenderbuffers(1, &t.depth);
        glBindRenderbuffer(GL_RENDERBUFFER, t.depth);
        nextRenderSamples(renderSamples);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
        GpuTrack(GpuKind::Renderbuffer, t.depth, size_t(w) * size_t(h) * 4);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, t.depth);
    } else if (depth) {
        // depth + stencil as a texture: the stencil holds the draws' categories (the shadow passes), the depth of field and the shadow mask read the depth
        glGenTextures(1, &t.depth);
        glBindTexture(GL_TEXTURE_2D, t.depth);
        nextRenderSamples(renderSamples);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH24_STENCIL8, w, h);
        GpuTrack(GpuKind::Texture, t.depth, size_t(w) * size_t(h) * 4);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, t.depth, 0);
    }
}

GLuint solidTexture(uint32_t rgba) {
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 4, 4);
    GpuTrack(GpuKind::Texture, t, 64);
    std::vector<uint32_t> px(16, rgba);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return t;
}
// the default falloff ramp's texture, made on first use (the pixels may come before Init)
GLuint falloffTexture() {
    if (!s.falloffTex && !s.falloffRgba.empty()) {
        glGenTextures(1, &s.falloffTex);
        glBindTexture(GL_TEXTURE_2D, s.falloffTex);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, s.falloffW, s.falloffH);
        GpuTrack(GpuKind::Texture, s.falloffTex, size_t(s.falloffW * s.falloffH * 4));
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, s.falloffW, s.falloffH, GL_RGBA, GL_UNSIGNED_BYTE, s.falloffRgba.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }
    return s.falloffTex;
}
GLuint sampler(GLenum ws, GLenum wt) {
    auto idx = [](GLenum w) { return w == GL_CLAMP_TO_EDGE ? 1 : w == GL_MIRRORED_REPEAT ? 2 : 0; };
    GLuint& sm = s.samplerCache[idx(ws)][idx(wt)];
    if (!sm) {
        glGenSamplers(1, &sm);
        glSamplerParameteri(sm, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glSamplerParameteri(sm, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glSamplerParameteri(sm, GL_TEXTURE_WRAP_S, GLint(ws));
        glSamplerParameteri(sm, GL_TEXTURE_WRAP_T, GLint(wt));
    }
    return sm;
}
}  // namespace

std::string ShaderSource(const std::string& file) { return AglEmbeddedShader(file); }

namespace {
AntiAlias g_defaultAntiAlias = AntiAlias::Morphological;
}
void SetDefaultFalloff(int width, int height, const uint8_t* rgba) {
    if (width <= 0 || height <= 0 || !rgba) return;
    s.falloffRgba.assign(rgba, rgba + size_t(width * height * 4));
    s.falloffW = width, s.falloffH = height;
}
void SetDefaultAntiAlias(AntiAlias mode) { g_defaultAntiAlias = mode; }
AntiAlias DefaultAntiAlias() { return g_defaultAntiAlias; }
AntiAlias AntiAliasFromName(const std::string& name) {
    std::string n;
    for (char c : name)
        if (c != ' ') n += char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return n == "off" || n == "none" || n == "0" ? AntiAlias::Off : AntiAlias::Morphological;
}

const Program* GetProgram(const ProgramKey& key, bool alphaTest) {
#if defined(CANE_DEKO3D)
    // A program that can discard turns off the early depth test.
    auto& programs = alphaTest ? s.programs : s.programsOpaque;
#else
    alphaTest = true;
    auto& programs = s.programs;
#endif
    auto it = programs.find(key);
    if (it != programs.end()) return it->second.id ? &it->second : nullptr;
    const std::string base = ProgramFile(key);
    Program p;
    if (!alphaTest) p = link(base + ".vert", base + ".frag", key.defines() + "#define NOKILL 1\n");
    if (!p.id) p = link(base + ".vert", base + ".frag", key.defines());
    auto& slot = programs[key] = p;
    return slot.id ? &slot : nullptr;
}
// The constants of draw k: a uniform block on deko3d, an index into the storage buffer elsewhere.
static void BindDraw(const Program& program, GLuint buffer, size_t k) {
#if defined(CANE_DEKO3D)
    (void)program;
    glBindBufferRange(GL_UNIFORM_BUFFER, 0, buffer, GLintptr(k * sizeof(DrawConstants)), GLsizeiptr(sizeof(DrawConstants)));
#else
    (void)buffer;
    glUniform1i(program.uDraw, GLint(k));
#endif
}
const Program* GetPostProgram(const char* vert, const char* frag, const char* defines) {
    const std::string k = std::string(vert) + "|" + frag + "|" + defines;
    auto it = s.post.find(k);
    if (it == s.post.end()) it = s.post.emplace(k, link(vert, frag, defines)).first;
    return it->second.id ? &it->second : nullptr;
}

// ---------------------------------------------------------------- window and setup
// (OpenGL) a lit, skinned surface program builds: its stages use all that the others do
static bool buildsPrograms() {
    ProgramKey key;
    key.family = Family::SlyCharacter;
    key.lit = 1, key.skin = true;
    const std::string base = ProgramFile(key);
    const Program p = link(base + ".vert", base + ".frag", key.defines());
    if (!p.id) return false;
    glUseProgram(0);
    glDeleteProgram(p.id);
    return true;
}
static GLFWwindow* openOnce(const WindowOptions& o, std::string& failure) {
    GLFWwindow* w = nullptr;
    if (o.allowVulkan && !o.monitor) {
        cane::vkgame::Config config;
        config.envRenderer = o.rendererEnvironment;
        config.version = o.version;
#if CANE_GLES1 && defined(__ANDROID__)
        config.glesFallback = true;   // (no Vulkan, or it failed: OpenGL ES 3.2 / 3.1 below)
#endif
        if (!o.decorated) glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
        const auto choice = o.renderer == 1 ? cane::vkgame::Choice::Vulkan : o.renderer == 2 ? cane::vkgame::Choice::OpenGL : cane::vkgame::Choice::Auto;
        w = cane::vkgame::OpenWindow(o.width, o.height, o.visible, o.title, choice, config);
    }
    if (w) {
        s.vulkan = true;
        glfwMakeContextCurrent(w);
#if CANE_VULKAN
        CaneVk::SetNativeBlockCompression(true);   // (the levels' DXT textures uploaded as stored: TexturesCompressed)
#endif
    } else {
        s.vulkan = false;
        cane::gl::ApplyWindowHints(4, 3);
        glfwWindowHint(GLFW_VISIBLE, o.visible ? GLFW_TRUE : GLFW_FALSE);
        if (!o.decorated) glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
        w = glfwCreateWindow(o.width, o.height, o.title, o.monitor, nullptr);
        if (!w) cane::gl::RestartWithMesaGl43();   // (platform/mesa_gl_version.h)
        if (!w) {
            const char* why = nullptr;
            glfwGetError(&why);
            failure = std::string("no OpenGL 4.3 window (") + (why ? why : "GLFW gave no reason") + ")";
            return nullptr;
        }
        glfwMakeContextCurrent(w);
        std::string reason;
        if (!cane::gl::CreateContext(w, &reason)) {
            failure = reason;
            glfwDestroyWindow(w);
            return nullptr;
        }
    }
    if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(cane::gl::ProcAddress))) {
        failure = "the OpenGL functions could not be loaded";
        cane::gl::DestroyContext(w);
        glfwDestroyWindow(w);
        return nullptr;
    }
#if CANE_GLES1
    if (!s.vulkan && cane::gles1::ContextIsEs()) {
        // the desktop OpenGL 4.3 calls on OpenGL ES (the few desktop-only entry points mapped; BC textures decoded)
        std::string why;
        if (!cane::gles1::Init(why)) {
            failure = "OpenGL ES: " + why;
            cane::gl::DestroyContext(w);
            glfwDestroyWindow(w);
            return nullptr;
        }
        std::printf("Renderer: %s\n", cane::gles1::Name());
    }
#endif
    // (2026-12-02) the vertex programs' storage blocks (AglDraws, AglBones): as texture buffers where the driver allows
    // fewer in the vertex stage (many Mali GLES drivers allow none; platform/render/gl_vertex_storage.h)
    if (!s.vulkan) cane::gl::vtxstore::Init(2, 0x3u);
    // (Vulkan on an older driver is still possible, platform/older_vulkan.h: whether this OpenGL builds the largest
    // program is known before anything else is made; AGL_GLFORCEFAIL=1: a test of a driver that does not)
    if (!s.vulkan && o.allowVulkan && cane::vkgame::OlderVulkanPossible()) {
        const char* force = std::getenv("AGL_GLFORCEFAIL");
        if ((force && std::atoi(force) != 0) || !buildsPrograms()) {
            failure = "this OpenGL driver does not build the game's shader programs";
            cane::gl::DestroyContext(w);
            glfwDestroyWindow(w);
            return nullptr;
        }
    }
    return w;
}
GLFWwindow* OpenWindow(const WindowOptions& o) {
    std::string failure;
    GLFWwindow* w = openOnce(o, failure);
    if (!w && o.allowVulkan && !o.monitor && cane::vkgame::OpenGLFailed(failure.c_str())) {
        // (once more, on Vulkan with the older driver)
        cane::gl::vtxstore::Reset();
#if CANE_GLES1
        cane::gles1::Reset();
#endif
        failure.clear();
        w = openOnce(o, failure);
    }
    if (!w) {
        std::fprintf(stderr, "agl: %s\n", failure.c_str());
        cane::vkgame::CannotRun(failure.c_str());
    }
    return w;
}
GLFWwindow* OpenWindow(int width, int height, bool visible, const char* title) {
    WindowOptions o;
    o.width = width, o.height = height, o.visible = visible, o.title = title;
    return OpenWindow(o);
}
const char* BackendName() {
#if CANE_GLES1
    if (!s.vulkan && cane::gles1::Active()) return "OpenGL ES";
#endif
    return s.vulkan ? "Vulkan" : "OpenGL";
}
bool TexturesCompressed() {
    static const char* mode = std::getenv("BENTLEY_AGL_TEXTURES");   // (developers: "decoded" / "legacy" force RGBA8)
    if (mode && *mode && std::strcmp(mode, "native") != 0) return false;
#if CANE_VULKAN
    if (s.vulkan) return CaneVk::NativeBlockCompression();
#endif
    if (s.vulkan) return false;
#if defined(CANE_DEKO3D)
    return true;
#endif
    // OpenGL: S3TC (every desktop driver)
    if (s.blockCompression < 0) {
        s.blockCompression = 0;
        GLint n = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (GLint i = 0; i < n; ++i)
            if (const char* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, GLuint(i))); e && !std::strcmp(e, "GL_EXT_texture_compression_s3tc")) {
                s.blockCompression = 1;
                break;
            }
    }
    return s.blockCompression != 0;
}

bool Init() {
    if (s.drawBuffer) return true;   // (once: the engine's 2D and the level drawing share it)
#if CANE_VULKAN
    // Forcing multisampled render-to-single-sampled on lavapipe leaks memory.
    if (s.vulkan) {
        const char* setting = std::getenv("BENTLEY_AGL_MSRTSS");
        const char* device = cane::vkgame::DeviceName();
        s.allowMsrtss = !(setting && *setting == '0') && !(device && (std::strstr(device, "llvmpipe") || std::strstr(device, "lavapipe")));
    }
#endif
    glGenBuffers(1, &s.drawBuffer);
    glGenBuffers(1, &s.boneBuffer);
    GpuTrack(GpuKind::Buffer, s.drawBuffer, 0);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, s.boneBuffer);
    // the bind pose: identity bones (the viewer has no animation yet; RENDER.md "Skinning")
    std::vector<float> bones(256 * 12, 0.0f);
    for (int b = 0; b < 256; ++b) bones[size_t(b * 12 + 0)] = bones[size_t(b * 12 + 5)] = bones[size_t(b * 12 + 10)] = 1.0f;
    glBufferData(GL_SHADER_STORAGE_BUFFER, GLsizeiptr(bones.size() * 4), bones.data(), GL_STATIC_DRAW);
    GpuTrack(GpuKind::Buffer, s.boneBuffer, bones.size() * 4);
    glGenVertexArrays(1, &s.emptyVao); GpuTrack(GpuKind::VertexArray, s.emptyVao, 0);
    s.whiteTex = solidTexture(0xffffffffu);
    s.blackTex = solidTexture(0xff000000u);
    s.clearTex = solidTexture(0x00000000u);
    s.flatNormalTex = solidTexture(0xffff8080u);   // (a flat normal map: X = 2 (r a) - 1 = 0, Y = 2 g - 1 = 0)
    glGenSamplers(1, &s.linearClamp);
    glSamplerParameteri(s.linearClamp, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(s.linearClamp, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(s.linearClamp, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(s.linearClamp, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return true;
}
void Shutdown() {
#if defined(CANE_DEKO3D)
    for (auto& [k, p] : s.programsOpaque)
        if (p.id) glDeleteProgram(p.id);
    s.programsOpaque.clear();
#endif
    for (auto& [k, p] : s.programs)
        if (p.id) glDeleteProgram(p.id);
    for (auto& [k, p] : s.post)
        if (p.id) glDeleteProgram(p.id);

    // The picture borrows its colour and depth attachments from other targets.
    for (GLuint id : {s.picture.fbo, s.lowresFbo, s.ms.fbo, s.ms.auxFbo, s.shadows.fbo[0], s.shadows.fbo[1]})
        deleteTracked(GpuKind::Framebuffer, id, glDeleteFramebuffers);
    for (Target* t : {&s.copy, &s.scene, &s.bright, &s.half[0], &s.half[1], &s.quarter[0], &s.quarter[1],
                      &s.dofBlur[0], &s.dofBlur[1], &s.fx[0], &s.fx[1], &s.top, &s.lowres, &s.rayMask,
                      &s.rays[0], &s.rays[1], &s.rays[2], &s.native, &s.easu, &s.hudBloom, &s.hudQuarter[0], &s.hudQuarter[1],
                      &s.gammaSrc, &s.shadows.mask, &s.depthCopy})
        deleteTarget(*t);
    for (GLuint id : {s.ms.colour, s.ms.depth, s.ms.auxColour})
        deleteTracked(GpuKind::Renderbuffer, id, glDeleteRenderbuffers);
    for (GLuint id : {s.whiteTex, s.blackTex, s.clearTex, s.flatNormalTex, s.falloffTex, s.shadows.map[0], s.shadows.map[1]})
        deleteTracked(GpuKind::Texture, id, glDeleteTextures);
    for (GLuint id : {s.emptyVao, s.vao2d, s.vaoSprite})
        deleteTracked(GpuKind::VertexArray, id, glDeleteVertexArrays);
    for (GLuint id : {s.drawBuffer, s.boneBuffer, s.vbo2d, s.vboSprite, s.shadows.buffer})
        deleteTracked(GpuKind::Buffer, id, glDeleteBuffers);
    for (const auto& row : s.samplerCache)
        for (GLuint id : row)
            if (id) glDeleteSamplers(1, &id);
    if (s.linearClamp) glDeleteSamplers(1, &s.linearClamp);

    s = State{};
    s.target = &s.scene;
    g_targetGen = 0;
    g_screenFx = {};
    g_dark = {};
    g_radialWarps.clear();
}

// ---------------------------------------------------------------- the display options (agl.h DisplayOptions)
namespace {
DisplayOptions g_display;
float g_brightness = 0.5f;   // (the Options page's slider, 0..1)
// FSR 1's programs build here (else the upscaling's size and scale fall back to the internal resolution / bilinear, as
// Sly 2's fsr::FAvailable); before the context exists: assumed
bool fsrAvailable() {
    if (!s.drawBuffer) return true;
    if (s.fsrAvailable < 0)
        s.fsrAvailable = GetPostProgram("post.vert", "post_fsr.frag", "#define FSR 1\n")
                      && GetPostProgram("post.vert", "post_fsr.frag", "#define FSR 2\n");
    return s.fsrAvailable > 0;
}
}  // namespace
void SetDisplayOptions(const DisplayOptions& o) {
    g_display = o;
    g_display.upscalePreset = std::clamp(o.upscalePreset, 0, 3);
    g_display.upscaleSharpness = std::clamp(o.upscaleSharpness, 0, 100);
    g_display.internalHeight = std::max(0, o.internalHeight);
}
const DisplayOptions& GetDisplayOptions() { return g_display; }
float FsrScale(int preset) {
    switch (preset) {
    case 0: return 1.3f;
    case 2: return 1.7f;
    case 3: return 2.0f;
    default: return 1.5f;
    }
}
void RenderSize(int outW, int outH, int* w, int* h) {
    outW = std::max(1, outW), outH = std::max(1, outH);
    *w = outW, *h = outH;
    // (Sly2-Release display.cpp: the FSR preset's size while Upscaling is on, else the internal resolution's height with
    // the window's shape)
    if (g_display.upscale && fsrAvailable()) {
        const double r = FsrScale(g_display.upscalePreset);
        *w = std::max(1, int(std::lround(outW / r))), *h = std::max(1, int(std::lround(outH / r)));
    } else if (g_display.internalHeight > 0) {
        *h = g_display.internalHeight;
        *w = std::max(1, int(std::lround(double(*h) * double(outW) / double(outH))));
    }
}
int MsaaSamples() {
    int n = g_display.msaa;
    if (n < 2) return 0;
    if (s.maxSamples < 0 && s.drawBuffer) {
        GLint m = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &m);
        s.maxSamples = m;
    }
    if (s.maxSamples > 0) n = std::min(n, s.maxSamples);
    int p = 1;
    while (p * 2 <= n) p *= 2;
    return p >= 2 ? p : 0;
}
void SetBrightness(float b) { g_brightness = std::clamp(b, 0.0f, 1.0f); }
float OutputGamma() { return (1.0f - g_brightness) * 0.4f + 0.8f; }

namespace {
// the multisampled renderbuffers (State::Ms) for a scene of w x h with n samples; none with n < 2 or on a tile GPU
void ensureMs(int w, int h, int n) {
    State::Ms& m = s.ms;
    if (n >= 2 && !s.msrtss && m.fbo && m.w == w && m.h == h && m.n == n) return;
    if (m.fbo) {
        for (GLuint f : {m.fbo, m.auxFbo}) GpuUntrack(GpuKind::Framebuffer, f), glDeleteFramebuffers(1, &f);
        for (GLuint r : {m.colour, m.depth, m.auxColour}) GpuUntrack(GpuKind::Renderbuffer, r), glDeleteRenderbuffers(1, &r);
        m = State::Ms{};
    }
    if (n < 2 || s.msrtss) return;
    m.w = w, m.h = h, m.n = n;
    auto storage = [&](GLuint& rb, GLenum format) {
        glGenRenderbuffers(1, &rb);
        glBindRenderbuffer(GL_RENDERBUFFER, rb);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, n, format, w, h);
        GpuTrack(GpuKind::Renderbuffer, rb, size_t(w) * size_t(h) * 4 * size_t(n));
    };
    storage(m.colour, GL_RGBA8);
    storage(m.depth, GL_DEPTH24_STENCIL8);
    storage(m.auxColour, GL_RGBA8);
    auto fbo = [&](GLuint& f, GLuint colour) {
        glGenFramebuffers(1, &f);
        GpuTrack(GpuKind::Framebuffer, f, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, f);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, colour);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m.depth);
    };
    fbo(m.fbo, m.colour);
    fbo(m.auxFbo, m.auxColour);
}
// the framebuffer the scene's geometry draws into for a target (the scene, System Cracker's TopLayer): the
// multisampled one while MSAA is on (not on a tile GPU), else the target's own
GLuint drawFbo(const Target& t) { return s.ms.fbo && (&t == &s.scene || &t == &s.top) ? s.ms.fbo : t.fbo; }
// a multisample resolve (or the depth's): src's picture into dst's, the same size (the scene's)
void resolveMs(GLuint src, GLuint dst, GLbitfield bits) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, src);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst);
    glBlitFramebuffer(0, 0, s.width, s.height, 0, 0, s.width, s.height, bits, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, dst);
}
}  // namespace

// ---------------------------------------------------------------- the frame
namespace {
// (RENDER.md "Mobile / tile GPUs": BENTLEY_AGL_TILER=0 brings back the frame's old pass structure, for comparisons:
// the scene's clear in BeginFrame, the copies before the HUD / late triangles and to the window, DOF / desaturation /
// the layers' composite as separate passes)
bool tilerPaths() {
    static const bool on = [] { const char* e = std::getenv("BENTLEY_AGL_TILER"); return !(e && *e == '0'); }();
    return on;
}
// The Switch draws shadows, god rays and post effects in fewer full-size passes. Elsewhere they stay one pass each, as
// in the original.
#if defined(CANE_DEKO3D)
constexpr bool kMergedPasses = true;
#else
constexpr bool kMergedPasses = false;
#endif
// the scene target bound and cleared to `rgb` (+ its depth / stencil when BeginFrame left them to clear): one clear
// where the scene's drawing starts, so the target's render pass begins with it (a clear in BeginFrame followed by
// System Cracker's TopLayer was a pass of its own: the whole target cleared and written out for nothing)
void clearScene(const float* rgb) {
    glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(s.scene));
    glViewport(0, 0, s.width, s.height);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    GLbitfield bits = GL_COLOR_BUFFER_BIT;
    if (s.sceneClearPending) {
        glDepthMask(GL_TRUE);
        glClearDepth(1.0);
        bits |= GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT;
        s.sceneClearPending = false;
    }
    glClearColor(rgb[0], rgb[1], rgb[2], 1);
    glClear(bits);
}
}  // namespace

void BeginFrame(int width, int height, const FrameOptions& options) {
    ++s.frameCounter;
    // (the display options: the scene's size for this window, MSAA; RENDER.md "Internal resolution, upscaling, MSAA")
    s.outW = std::max(1, width), s.outH = std::max(1, height), s.options = options;
    RenderSize(s.outW, s.outH, &width, &height);
    s.width = width, s.height = height, s.scaled = width != s.outW || height != s.outH;
#if defined(CANE_DEKO3D)
    CaneDeko::SetFrameResolution(unsigned(width), unsigned(height));
#endif
    const int samples = MsaaSamples();
#if CANE_VULKAN
    s.msrtss = samples >= 2 && s.allowMsrtss && CaneVk::RendersToSingleSampled() ? samples : 0;
#else
    s.msrtss = 0;
#endif
    makeTarget(s.scene, width, height, true, s.msrtss);
    ensureMs(width, height, samples);
    glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(s.scene));
    glViewport(0, 0, width, height);
    glDepthMask(GL_TRUE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    s.sceneClearPending = true;
    if (!tilerPaths()) {
        const float black[3]{0, 0, 0};
        clearScene(black);
    }
}

namespace {
Mat4 projection(const View& v) {
    if (v.hasProjection) return v.projection;
    Mat4 p;
    const float f = 1.0f / std::tan(v.fovY * 3.14159265f / 360.0f);
    p.m = {f / v.aspect, 0, 0, 0, 0, f, 0, 0, 0, 0, (v.farZ + v.nearZ) / (v.nearZ - v.farZ), -1, 0, 0, 2 * v.farZ * v.nearZ / (v.nearZ - v.farZ), 0};
    return p;
}
// the frame so far, for the programs that read it (SlyScreenWarp: the PS3 copies the colour buffer the same way)
GLuint copyScene() {
    const Target& from = *s.target;   // (the scene, or System Cracker's TopLayer while it is drawn)
    makeTarget(s.copy, from.w, from.h, false);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, drawFbo(from));   // (MSAA: a resolve)
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s.copy.fbo);
    glBlitFramebuffer(0, 0, from.w, from.h, 0, 0, from.w, from.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(from));
    return s.copy.colour;
}
// the scene's depth so far, for SlyHeightFog's gDepthMapSampler (the original renders its depth map before the
// translucent queues): a copy, once per pass target and frame, so the draw does not read the attachment it tests against
GLuint copySceneDepth() {
    const Target& from = *s.target;
    if (!from.depthTexture) return s.whiteTex;
    makeTarget(s.depthCopy, from.w, from.h, true);
    if (s.depthCopyFrame != s.frameCounter || s.depthCopyGen != from.gen) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, drawFbo(from));   // (MSAA: a resolve)
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s.depthCopy.fbo);
        glBlitFramebuffer(0, 0, from.w, from.h, 0, 0, from.w, from.h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(from));
        s.depthCopyFrame = s.frameCounter, s.depthCopyGen = from.gen;
    }
    return s.depthCopy.depth;
}
// the last frame's picture (EndFrame's `final`) into s.lastFrame, top row first
void readLastFrame() {
    if (!s.lastFinal || s.lastW <= 0 || s.lastH <= 0) return;
    s.lastFrame.assign(size_t(s.lastW) * size_t(s.lastH) * 4, 0);
    GLuint rf = 0;
    glGenFramebuffers(1, &rf);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, rf);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s.lastFinal, 0);
    glReadPixels(0, 0, s.lastW, s.lastH, GL_RGBA, GL_UNSIGNED_BYTE, s.lastFrame.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &rf);
    // bottom row first -> top row first
    const size_t rowBytes = size_t(s.lastW) * 4;
    std::vector<uint8_t> tmp(rowBytes);
    for (int y = 0; y < s.lastH / 2; ++y) {
        uint8_t* a = &s.lastFrame[size_t(y) * rowBytes];
        uint8_t* b = &s.lastFrame[size_t(s.lastH - 1 - y) * rowBytes];
        std::memcpy(tmp.data(), a, rowBytes), std::memcpy(a, b, rowBytes), std::memcpy(b, tmp.data(), rowBytes);
    }
}
struct DrawItem {
    int instance, prim;
    const MaterialState* material;
    int bucket;
    bool blend;
    float depth;
    ProgramKey key;
    int points;
    int lod = 0;   // the LOD drawn (ChooseLod)
    float fade = 1;   // the LOD fades' alpha (ChooseLod): < 1 draws it in queue 6, blended by this much
};

// Serialize the pass's sorted mesh draw list and the constants prepared for submission.
void writeDrawDump(const std::string& path, const Level& L, const DrawContext& ctx, const std::vector<DrawItem>& items,
                   std::span<const DrawConstants> consts) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return;
    auto mat = [&](const Mat4& m) {
        std::string o = "[";
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) {
                char b[32];
                std::snprintf(b, sizeof b, "%s%.6g", r || c ? "," : "", m.at(r, c));
                o += b;
            }
        return o + "]";
    };
    auto esc = [](const std::string& s) {
        std::string o;
        for (char c : s) o += (c == '"' || c == '\\') ? '_' : c;
        return o;
    };
    auto texInfo = [&](GLuint id) {
        for (const Texture& t : L.textures)
            if (t.id == id && id) {
                char b[96];
                std::snprintf(b, sizeof b, "{\"w\":%u,\"h\":%u,\"format\":\"0x%x\",\"levels\":%u}", t.w, t.h, t.format, t.levels);
                return std::string(b);
            }
        return std::string("null");
    };
    std::fprintf(f, "{\"eye\":[%g,%g,%g],\"viewproj\":%s,\"lights\":[\n", ctx.eye[0], ctx.eye[1], ctx.eye[2], mat(ctx.viewProj).c_str());
    for (size_t k = 0; k < L.lights.size(); ++k) {
        const LightState& l = L.lights[k];
        std::fprintf(f, "%s{\"name\":\"%s\",\"type\":%d,\"group\":\"0x%x\",\"pos\":[%g,%g,%g],\"dir\":[%g,%g,%g],\"colour\":[%g,%g,%g,%g],"
                     "\"intensity\":%g,\"start\":%g,\"end\":%g,\"radius\":%g,\"priority\":%d,\"enabled\":%d,\"entity\":%d,\"model\":%d,\"fade\":[%g,%g]}\n",
                     k ? "," : "", esc(l.name).c_str(), int(l.type), l.lightGroup, l.pos[0], l.pos[1], l.pos[2], l.dir[0], l.dir[1], l.dir[2], l.colour[0],
                     l.colour[1], l.colour[2], l.colour[3], l.intensity, l.startAtten, l.endAtten, l.radius, int(l.priority), int(l.enabled),
                     int(l.entityOwned), int(l.model), l.fadeDist, l.fadeRange);
    }
    std::fprintf(f, "],\"draws\":[\n");
    for (size_t k = 0; k < items.size(); ++k) {
        const DrawItem& d = items[k];
        const InstanceState& in = L.instances[size_t(d.instance)];
        const Prim& p = L.prims[size_t(d.prim)];
        const MaterialState& m = *d.material;
        const DrawConstants& dc = consts[k];
        std::fprintf(f, "%s{\"i\":%zu,\"instance\":\"%s\",\"material\":\"%s\",\"family\":\"%s\",\"program\":\"%s\",\"count\":%u,\"verts\":%u,"
                     "\"lod\":%d,\"bucket\":%d,\"lightGroup\":\"0x%x\",\"modelGroup\":\"0x%x\",\"world\":%s,\"blend\":[%d,%d,%d,%d],\"depth\":[%d,%d],\"cull\":%d,\"alphaTest\":%d,",
                     k ? "," : "", k, esc(in.name).c_str(), m.src ? esc(m.src->name).c_str() : "", FamilyName(m.family), d.key.name().c_str(),
                     p.indexCount, p.vertexCount, d.lod, d.bucket, in.lightGroup, in.model >= 0 ? L.models[size_t(in.model)].lightGroup : 0u,
                     mat(InstanceDrawWorld(*ctx.view, in, L.instanceYawFacing)).c_str(), int(m.blend), int(m.blendSrc), int(m.blendDst),
                     int(m.blendEq), int(m.depthTest), int(m.depthWrite), int(m.cull), int(m.alphaTest));
        std::fprintf(f, "\"flags\":%d,\"envBlend\":%d,\"words\":[", m.src ? int(m.src->flags) : -1, m.src ? int(m.src->envMapBlendMode) : -1);
        if (m.src)
            for (size_t w = 0; w < m.src->extra.size(); ++w) std::fprintf(f, "%s\"%08x\"", w ? "," : "", m.src->extra[w]);
        std::fprintf(f, "],\"tex\":[%s,%s,%s,%s,%s],\"vc\":{", texInfo(m.diffuse).c_str(), texInfo(m.env).c_str(), texInfo(m.normal).c_str(),
                     texInfo(m.specular).c_str(), texInfo(m.decal).c_str());
        bool first = true;
        for (int r = 0; r < 48; ++r) {
            if (!dc.vc[r][0] && !dc.vc[r][1] && !dc.vc[r][2] && !dc.vc[r][3]) continue;
            std::fprintf(f, "%s\"%d\":[%.6g,%.6g,%.6g,%.6g]", first ? "" : ",", r, dc.vc[r][0], dc.vc[r][1], dc.vc[r][2], dc.vc[r][3]);
            first = false;
        }
        std::fprintf(f, "},\"fc\":{");
        first = true;
        for (int r = 0; r < 8; ++r) {
            std::fprintf(f, "%s\"%d\":[%.6g,%.6g,%.6g,%.6g]", first ? "" : ",", r, dc.fc[r][0], dc.fc[r][1], dc.fc[r][2], dc.fc[r][3]);
            first = false;
        }
        std::fprintf(f, "},\"points\":%d}\n", dc.info[1]);
    }
    std::fprintf(f, "]}\n");
    std::fclose(f);
}
}  // namespace

void RequestDrawDump(const std::string& path, DrawDumpPass pass) {
    s.drawDumpPaths[static_cast<size_t>(pass)] = path;
}
void RequestPostDump(const std::string& path) {
    s.postDumpPath = path;
}

static void initSpriteGeometry() {
    if (s.vaoSprite) return;
    using V = ParticleVertex;
    glGenVertexArrays(1, &s.vaoSprite); GpuTrack(GpuKind::VertexArray, s.vaoSprite, 0);
    glGenBuffers(1, &s.vboSprite);
    glBindVertexArray(s.vaoSprite);
    glBindBuffer(GL_ARRAY_BUFFER, s.vboSprite);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(0));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(12));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(V), reinterpret_cast<void*>(20));
    glEnableVertexAttribArray(0), glEnableVertexAttribArray(1), glEnableVertexAttribArray(2);
}

// The level's emitters (RENDER.md "Particles"): their live particles (agl_fx.cpp: Advance moves them, BuildParticles
// makes the camera-facing quads and the mesh particles' triangles), drawn with the emitted material's blend
// (SprParticle / GeoParticle: texture x colour) after the scene's opaque and blended draws, depth test on, no depth
// write.
// The particles' triangles, by material. startParticles builds the scene's on another core (agl_jobs.h).
struct ParticleLists {
    std::map<int, std::vector<ParticleVertex>> byMaterial;
    std::set<int> meshMaterials;
    // (the lists' memory kept from frame to frame, as the vertex count per material barely changes: Japan
    // Village's 34000 particles grew their lists from empty every frame. Each material's list is given its last
    // frame's memory, emptied)
    std::map<int, std::vector<ParticleVertex>> pool;
    void Build(const Level& L, const Mat4& view, bool hud) {
        for (auto& [mi, verts] : byMaterial)
            if (verts.capacity()) verts.clear(), pool[mi].swap(verts);
        byMaterial.clear();
        meshMaterials.clear();
        BuildParticles(L, view, byMaterial, &meshMaterials, hud, &pool);
    }
};
static ParticleLists g_particles;
static jobs::Async g_particleJob, g_outlineJob;
void WaitForJobs() { g_particleJob.Wait(), g_outlineJob.Wait(); }
static bool startParticles(const Level& L, const View& view) {
    if (!kSpareCores || L.emitters.empty() || !s.options.particles) return false;
    g_particleJob.Start([&L, m = view.view] { g_particles.Build(L, m, false); });
    return true;
}
void drawParticles(const Level& L, const View& view, const Mat4& viewProj, bool hud, bool started) {
    if (L.emitters.empty() || !s.options.particles) return;
    g_particleJob.Wait();
    if (!started) g_particles.Build(L, view.view, hud);
    if (!hud && (s.queueAdditive || s.frameMask)) s.lowresViewProj = viewProj;
    const Program* p = GetPostProgram("sprite.vert", "sprite.frag");
    if (!p) return;
    using V = ParticleVertex;
    const auto& byMaterial = g_particles.byMaterial;
    const auto& meshMaterials = g_particles.meshMaterials;
    if (byMaterial.empty()) return;
    initSpriteGeometry();
    glUseProgram(p->id);
    uploadViewProj(p->id, viewProj);
    glBindVertexArray(s.vaoSprite);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    for (const auto& [mi, verts] : byMaterial) {
        if (verts.empty()) continue;
        const MaterialState& m = L.materials[size_t(mi)];
        // (queue 2, the additive mask's: sprites blending SRC_ALPHA / ONE / ADD, FUN_003caadc / FUN_003f1edc)
        const bool queue2 = m.blend && m.blendSrc == GL_SRC_ALPHA && m.blendDst == GL_ONE && m.blendEq == GL_FUNC_ADD && !meshMaterials.count(mi);
        if (!hud && (s.queueAdditive || s.frameMask) && queue2) {
            s.lowresQueue.emplace_back(mi, verts);   // (copied: the list's memory stays with the pool)
            continue;
        }
        if (m.blend) glBlendFunc(m.blendSrc, m.blendDst), glBlendEquation(m.blendEq);
        else glBlendFunc(GL_SRC_ALPHA, GL_ONE), glBlendEquation(GL_FUNC_ADD);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m.diffuse ? m.diffuse : s.whiteTex);
        glBindSampler(0, sampler(m.wrapS, m.wrapT));
        glBindBuffer(GL_ARRAY_BUFFER, s.vboSprite);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(verts.size() * sizeof(V)), verts.data(), GL_STREAM_DRAW);
        GpuTrack(GpuKind::Buffer, s.vboSprite, verts.size() * sizeof(V));
        glDrawArrays(GL_TRIANGLES, 0, GLsizei(verts.size()));
    }
    glBlendEquation(GL_FUNC_ADD);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

// The additive particles test against the scene depth. The half-size mask samples
// a single scene depth texel per pixel and writes it into its own depth attachment.
// straight: added to the picture directly.
void drawLowresQueue(const Level& L, const Target& depth, bool straight = false) {
    s.lowresDrawn = false;
    if (s.lowresQueue.empty()) return;
    const Program* p = GetPostProgram("sprite.vert", "sprite.frag");
    if (!p || !s.vaoSprite) return s.lowresQueue.clear();
    const Program* downsample = !straight && L.settings.halfResolutionAdditiveMask && !s.layers.on && depth.depthTexture
        ? GetPostProgram("post.vert", "post_depth.frag") : nullptr;
    if (straight) {
        glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(depth));
        glViewport(0, 0, s.width, s.height);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    } else {
        const int maskWidth = downsample ? std::max(1, s.width / 2) : s.width;
        const int maskHeight = downsample ? std::max(1, s.height / 2) : s.height;
        makeTarget(s.lowres, maskWidth, maskHeight, downsample != nullptr, downsample ? 0 : s.msrtss);
        if (!downsample && !s.lowresFbo)
            glGenFramebuffers(1, &s.lowresFbo), GpuTrack(GpuKind::Framebuffer, s.lowresFbo, 0);
        if (downsample) {
            if (s.ms.fbo) resolveMs(s.ms.fbo, depth.fbo, GL_DEPTH_BUFFER_BIT);
            glBindFramebuffer(GL_FRAMEBUFFER, s.lowres.fbo);
            glViewport(0, 0, s.lowres.w, s.lowres.h);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_ALWAYS);
            glDepthMask(GL_TRUE);
            glDisable(GL_CULL_FACE);
            glDisable(GL_BLEND);
            glUseProgram(downsample->id);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, depth.depth);
            glBindSampler(0, 0);
            glBindVertexArray(s.emptyVao);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        } else if (s.ms.fbo) {
            // (MSAA: the multisampled colour with the target's multisampled depth, resolved into the mask below)
            glBindFramebuffer(GL_FRAMEBUFFER, s.ms.auxFbo);
        } else {
            glBindFramebuffer(GL_FRAMEBUFFER, s.lowresFbo);
            if (s.lowresGen[0] != s.lowres.gen || s.lowresGen[1] != depth.gen) {
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s.lowres.colour, 0);
                if (depth.depthTexture) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, depth.depth, 0);
                else glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth.depth);
                s.lowresGen[0] = s.lowres.gen, s.lowresGen[1] = depth.gen;
            }
        }
        glViewport(0, 0, s.lowres.w, s.lowres.h);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glUseProgram(p->id);
    uploadViewProj(p->id, s.lowresViewProj);
    glBindVertexArray(s.vaoSprite);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glBlendEquation(GL_FUNC_ADD);
    for (const auto& [mi, verts] : s.lowresQueue) {
        const MaterialState& m = L.materials[size_t(mi)];
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m.diffuse ? m.diffuse : s.whiteTex);
        glBindSampler(0, sampler(m.wrapS, m.wrapT));
        glBindBuffer(GL_ARRAY_BUFFER, s.vboSprite);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(verts.size() * sizeof(ParticleVertex)), verts.data(), GL_STREAM_DRAW);
        GpuTrack(GpuKind::Buffer, s.vboSprite, verts.size() * sizeof(ParticleVertex));
        glDrawArrays(GL_TRIANGLES, 0, GLsizei(verts.size()));
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glBindVertexArray(0);
    s.lowresQueue.clear();
    if (straight) return glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (s.ms.fbo && !downsample) resolveMs(s.ms.auxFbo, s.lowres.fbo, GL_COLOR_BUFFER_BIT);
    s.lowresDrawn = true;
}

static void drawWorldTris(const Mat4& viewProj, std::span<const State::WorldTris> draws, bool afterMask = false) {
    if (draws.empty()) return;
    const Program* p = GetPostProgram("sprite.vert", "sprite.frag");
    if (!p) return;
    using V = ParticleVertex;
    static_assert(sizeof(HudVertex) == sizeof(V), "the particles' vertex layout");
    initSpriteGeometry();
    glUseProgram(p->id);
    uploadViewProj(p->id, viewProj);
    glBindVertexArray(s.vaoSprite);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    for (const State::WorldTris& t : draws) {
        glDepthFunc(t.depthWrite && !afterMask ? GL_LESS : GL_LEQUAL);
        glDepthMask(t.depthWrite ? GL_TRUE : GL_FALSE);
        glBlendFunc(GL_SRC_ALPHA, t.additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, t.texture ? t.texture : s.whiteTex);
        const GLenum wrap = t.trailStrip && !afterMask ? GL_CLAMP_TO_EDGE : GL_REPEAT;
        glBindSampler(0, sampler(wrap, wrap));
        glBindBuffer(GL_ARRAY_BUFFER, s.vboSprite);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(sizeof(HudVertex) * t.v.size()), t.v.data(), GL_STREAM_DRAW);
        GpuTrack(GpuKind::Buffer, s.vboSprite, sizeof(HudVertex) * t.v.size());
        glDrawArrays(t.trailStrip ? GL_TRIANGLE_STRIP : GL_TRIANGLES, 0, GLsizei(t.v.size()));
    }
    // (cleared by DrawLevel: System Cracker's two layers draw them both)
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

// The cel outlines as quads, four corners a line (BuildCelOutlines on the Switch).
static void drawOutlineQuads() {
#if defined(CANE_DEKO3D) && defined(__ARM_NEON)
    g_outlineJob.Wait();
    const size_t quads = OutlineQuads();
    if (!quads) return;
    constexpr GLsizei kQuads = 16384;   // as many as 16-bit indices reach
    static GLuint vao = 0, vbo = 0, ibo = 0;
    if (!vao) {
        std::vector<uint16_t> index(size_t(kQuads) * 6);
        static const uint16_t corner[6] = {0, 1, 2, 0, 2, 3};
        for (size_t k = 0; k < index.size(); ++k) index[k] = uint16_t(k / 6 * 4 + corner[k % 6]);
        glGenVertexArrays(1, &vao), glGenBuffers(1, &vbo), glGenBuffers(1, &ibo);
        glBindVertexArray(vao);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(index.size() * 2), index.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
        glEnableVertexAttribArray(0);
        GpuTrack(GpuKind::VertexArray, vao, 0), GpuTrack(GpuKind::Buffer, ibo, index.size() * 2);
    }
    const uint32_t bytes = uint32_t(quads * 48);
    void* to = CaneDeko::MapStream(vbo, bytes);
    if (!to) return;
    CopyOutlineQuads(static_cast<float*>(to));
    GpuTrack(GpuKind::Buffer, vbo, bytes);
    glBindVertexArray(vao);
    glVertexAttrib4f(1, 0, 0, 0, 1), glVertexAttrib4f(2, 25 / 255.0f, 25 / 255.0f, 25 / 255.0f, 1);   // (agl_outline.cpp: rgba)
    for (size_t first = 0; first < quads; first += size_t(kQuads))
        glDrawElementsBaseVertex(GL_TRIANGLES, GLsizei(std::min(quads - first, size_t(kQuads))) * 6, GL_UNSIGNED_SHORT, nullptr, GLint(first * 4));
    glVertexAttrib4f(2, 0, 0, 0, 1);
#endif
}
static void queueOutlines(const Level& L) {
#if defined(CANE_DEKO3D) && defined(__ARM_NEON)
    State::LateTris t;
    t.outlines = true;
    s.lateTris.push_back(std::move(t));
#endif
    QueueCelOutlines(L);
}
// the queued WorldTrianglesLate (Alter Ego's MetaBlobs) into the scene target, with the scene's depth: LESS, each set
// with its own depth write, alpha blended (the RSX capture rsx_ae: the fans after the bloom, before the HUD)
static void drawLateTris(const Mat4& viewProj, GLenum depthFunc = GL_LESS) {
    const Program* p = GetPostProgram("sprite.vert", "sprite.frag");
    if (!p) return s.lateTris.clear();
    initSpriteGeometry();
    glUseProgram(p->id);
    uploadViewProj(p->id, viewProj);
    glBindVertexArray(s.vaoSprite);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(depthFunc);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (const State::LateTris& t : s.lateTris) {
        glDepthMask(t.depthWrite ? GL_TRUE : GL_FALSE);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, t.texture ? t.texture : s.whiteTex);
        glBindSampler(0, sampler(GL_REPEAT, GL_REPEAT));
        if (t.outlines) {
            drawOutlineQuads();
            glBindVertexArray(s.vaoSprite);
            continue;
        }
        glBindBuffer(GL_ARRAY_BUFFER, s.vboSprite);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(sizeof(HudVertex) * t.v.size()), t.v.data(), GL_STREAM_DRAW);
        GpuTrack(GpuKind::Buffer, s.vboSprite, sizeof(HudVertex) * t.v.size());
        glDrawArrays(GL_TRIANGLES, 0, GLsizei(t.v.size()));
    }
    s.lateTris.clear();
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
}

// The god rays (C8e5078: STATIC_LightRays' GodRays block, RENDER.md "God rays"). The original, every other frame:
// the scene's depth downsampled to 320 x 180 (DownSampleDepth), the sky queue (bucket 1) drawn into a black 320 x 180
// target against it (vf20, vf24), then three PostProc_GodRaysScatter passes (C -> A -> C -> B, vf2c / vf30), and
// every frame the last rays added to the picture (PostProc_CopyScale x (1, 1, 1, +0x74), SRC_ALPHA + ONE, vf3c).
// The light: the instance's position on the screen (uv, top left 0) and its radius there; the share of the light's
// square (2 r x 2 r, in pixels of the height) on the screen is the visibility, the effect fades (+0x54: up 2 / s,
// down 0.7 / s) towards visibility / 2 + 1/2 while the light is in front of the camera (C8e46b8::vf10, 0x3e8bb0).
// Ours draws the sky against the scene's own depth at full size and averages it down to a quarter (the same light
// mask, without a depth copy: the depth is a renderbuffer on Vulkan); the scatter and the composite as the original.
namespace {
// The frame's fade and the light's place on the screen; false when there is nothing to draw.
bool godRaysFade(GodRays& g, const Mat4& viewProj, const View& view) {
    auto clip = [&](const std::array<float, 3>& p) {
        std::array<float, 4> c{};
        for (int r = 0; r < 4; ++r) c[size_t(r)] = viewProj.at(r, 0) * p[0] + viewProj.at(r, 1) * p[1] + viewProj.at(r, 2) * p[2] + viewProj.at(r, 3);
        return c;
    };
    const auto c = clip(g.pos);
    const Mat4 camWorld = view.view.inverse();
    const std::array<float, 3> up{camWorld.at(0, 1), camWorld.at(1, 1), camWorld.at(2, 1)}, fwd{-camWorld.at(0, 2), -camWorld.at(1, 2), -camWorld.at(2, 2)};
    const std::array<float, 3> eye{camWorld.at(0, 3), camWorld.at(1, 3), camWorld.at(2, 3)};
    float target = 0, u = 0.5f, v = 0.5f;
    const bool front = g.pvsVisible && (g.pos[0] - eye[0]) * fwd[0] + (g.pos[1] - eye[1]) * fwd[1] + (g.pos[2] - eye[2]) * fwd[2] > 0 && c[3] > 1e-4f;
    if (front) {
        u = c[0] / c[3] * 0.5f + 0.5f, v = 0.5f - c[1] / c[3] * 0.5f;
        const auto c2 = clip({g.pos[0] + up[0] * g.radius, g.pos[1] + up[1] * g.radius, g.pos[2] + up[2] * g.radius});
        const float u2 = c2[0] / c2[3] * 0.5f + 0.5f, v2 = 0.5f - c2[1] / c2[3] * 0.5f;
        const float r = std::sqrt((u2 - u) * (u2 - u) + (v2 - v) * (v2 - v));
        const float W = float(s.width), H = float(s.height), rp = r * H;
        const float x0 = std::max(u * W - rp, 0.0f), x1 = std::min(u * W + rp, W), y0 = std::max(v * H - rp, 0.0f), y1 = std::min(v * H + rp, H);
        const float vis = rp > 0 ? std::max(x1 - x0, 0.0f) * std::max(y1 - y0, 0.0f) / (4 * rp * rp) : 0;
        if (vis > 0) target = vis * 0.5f + 0.5f;
        static bool once = false;
        if (std::getenv("BENTLEY_AGL_DEBUG") && !once) once = true, std::printf("godrays: screen %.4f %.4f radius %.4f visibility %.4f\n", u, v, r, vis);
    }
    const float dt = 1.0f / 60.0f;
    if (g.fade < target) g.fade = std::min(target, g.fade + 2 * dt);
    else if (g.fade > target) g.fade = std::max(target, g.fade - 0.7f * dt);
    static const bool noFade = std::getenv("BENTLEY_AGL_GODRAYS_NOFADE") != nullptr;   // (shots: the settled look at once)
    if (noFade) g.fade = target;
    g.light[0] = u, g.light[1] = v;
    return g.fade > 0;
}
void godRaysDraw(const char* gr, const Target& out, GLuint src, int sw, int sh, const float* p0 = nullptr, const float* p1 = nullptr, const float* p2 = nullptr) {
    const Program* p = GetPostProgram("post.vert", "post_godrays.frag", gr);
    if (!p) return;
    glBindFramebuffer(GL_FRAMEBUFFER, out.fbo);
    glViewport(0, 0, out.w, out.h);
    glUseProgram(p->id);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, src);
    glBindSampler(0, s.linearClamp);
    const GLint texel = glGetUniformLocation(p->id, "uTexel");
    if (texel >= 0) glUniform4f(texel, 1.0f / float(sw), 1.0f / float(sh), 0, 0);
    const char* names[3] = {"uP0", "uP1", "uP2"};
    const float* ps[3] = {p0, p1, p2};
    for (int i = 0; i < 3; ++i)
        if (const GLint l = glGetUniformLocation(p->id, names[i]); l >= 0 && ps[i]) glUniform4fv(l, 1, ps[i]);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}
void godRaysTargets() {
    const int qw = std::max(1, s.width / 4), qh = std::max(1, s.height / 4);
    for (Target& t : s.rays) makeTarget(t, qw, qh, false);
}
// kMergedPasses: the light mask read from the scene just after its sky is drawn, instead of drawing the sky again.
void godRaysMask() {
    godRaysTargets();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glBindVertexArray(s.emptyVao);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s.scene.depth);
    glBindSampler(1, 0);
    godRaysDraw("#define GR 4\n", s.rays[2], s.scene.colour, s.width, s.height);
    glActiveTexture(GL_TEXTURE1);   // (the draws that follow write it)
    glBindTexture(GL_TEXTURE_2D, s.whiteTex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s.whiteTex);
    glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(s.scene));
    glViewport(0, 0, s.width, s.height);
    glEnable(GL_DEPTH_TEST);
}
template <class F>
void godRaysPass(GodRays& g, bool masked, F drawSky) {
    if (!masked) {
        // the light mask: the sky where the scene's depth lets it through
        // (its colour with the scene's depth: attached again whenever either target was made again; MSAA: the multisampled
        // colour with the scene's multisampled depth, resolved into it)
        makeTarget(s.rayMask, s.width, s.height, false, s.msrtss);
        if (s.rayMaskGen[0] != s.rayMask.gen || s.rayMaskGen[1] != s.scene.gen) {
            glBindFramebuffer(GL_FRAMEBUFFER, s.rayMask.fbo);
            if (s.scene.depthTexture) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, s.scene.depth, 0);
            else glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, s.scene.depth);
            s.rayMaskGen[0] = s.rayMask.gen, s.rayMaskGen[1] = s.scene.gen;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, s.ms.fbo ? s.ms.auxFbo : s.rayMask.fbo);
        glViewport(0, 0, s.width, s.height);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        drawSky();
        glDepthMask(GL_TRUE);
        if (s.ms.fbo) resolveMs(s.ms.auxFbo, s.rayMask.fbo, GL_COLOR_BUFFER_BIT);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glBindVertexArray(s.emptyVao);
        godRaysTargets();
        godRaysDraw("#define GR 1\n", s.rays[2], s.rayMask.colour, s.width, s.height);
    }
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glBindVertexArray(s.emptyVao);
    // (uv: GL's textures start at the bottom row)
    const float light[4]{g.light[0], 1.0f - g.light[1], 0, 0}, params[4]{g.density, g.weight, g.decay, g.exposure * g.fade};
    const int qw = s.rays[0].w, qh = s.rays[0].h;
    for (const auto& [from, to] : {std::pair{2, 0}, {0, 2}, {2, 1}})
        godRaysDraw("#define GR 2\n", s.rays[to], s.rays[from].colour, qw, qh, light, params, g.colour);
    // into the picture: x (1, 1, 1, intensity), SRC_ALPHA + ONE
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glBlendEquation(GL_FUNC_ADD);
    const float scale[4]{1, 1, 1, g.intensity};
    Target picture = *s.target;
    picture.fbo = drawFbo(*s.target);
    godRaysDraw("#define GR 3\n", picture, s.rays[1].colour, qw, qh, scale);
    glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(*s.target));
    glViewport(0, 0, s.width, s.height);
    glEnable(GL_DEPTH_TEST);
}
}  // namespace

namespace {
// one pass of the level's instances: the scene (hud false: every instance but the HUD geometries) or the HUD's 3D pass
// (hud true: the renderPass 0x20 instances alone, no shadows, particles or god rays, no fog)
void drawLevelPass(const Level& L, const View& view, DrawDumpPass pass, bool capture = true);
void drawHudTris();
void renderShadowMaps(const Level& L, const View& view);

// FUN_002c6690 writes a depth-only quad 60 m below the TopLayer camera.
// The horizontal plane keeps geometry below it in the blurred layer even where the two frustums overlap.
void drawTopLayerDepthPlane(const View& view) {
    const Program* program = GetPostProgram("sprite.vert", "sprite.frag");
    if (!program) return;

    constexpr float drop = 60.0f;
    constexpr std::array<std::array<float, 3>, 4> corners{{
        {-1, -1, 0}, {1, -1, 0}, {-1, 1, 0}, {1, 1, 0},
    }};
    const Mat4 proj = projection(view);
    const Mat4 unproject = proj.inverse();
    const Mat4 camera = view.view.inverse();
    const auto eye = camera.point({0, 0, 0});
    std::array<ParticleVertex, 4> vertices{};
    for (size_t i = 0; i < corners.size(); ++i) {
        const auto ray = camera.dir(unproject.point(corners[i]));
        if (std::abs(ray[1] * view.nearZ) < 1e-5f) continue;
        const float distance = -drop / ray[1];
        vertices[i] = {eye[0] + ray[0] * distance, eye[1] - drop, eye[2] + ray[2] * distance};
    }

    initSpriteGeometry();
    glUseProgram(program->id);
    uploadViewProj(program->id, proj * view.view);
    glBindVertexArray(s.vaoSprite);
    glBindBuffer(GL_ARRAY_BUFFER, s.vboSprite);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices.data(), GL_STREAM_DRAW);
    GpuTrack(GpuKind::Buffer, s.vboSprite, sizeof(vertices));
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s.whiteTex);
    glBindSampler(0, s.linearClamp);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, GLsizei(vertices.size()));
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}
}  // namespace

DebugFlags& Debug() {
    // (the BENTLEY_AGL_* variables give the start values; the game's debug menu toggles them while it runs)
    static DebugFlags d = [] {
        DebugFlags f;
        auto zero = [](const char* n) { const char* e = std::getenv(n); return e && *e == '0'; };
        f.lod0 = std::getenv("BENTLEY_AGL_LOD0") != nullptr;
        f.pvsOff = zero("BENTLEY_AGL_CULL");
        f.faceCullOff = std::getenv("BENTLEY_AGL_NOCULL") != nullptr;
        f.maskOff = zero("BENTLEY_AGL_MASK");
        f.layersOff = zero("BENTLEY_SC_LAYERS");
        return f;
    }();
    return d;
}

void SetSceneLayers(bool on, float topFar, float bottomNear) {
    s.layers.on = on && topFar > 0 && bottomNear > 0 && !Debug().layersOff;
    s.layers.topFar = topFar, s.layers.bottomNear = bottomNear;
}

void DrawLevel(const Level& L, const View& view) {
    // the frame's colour: the level's camera colour (Levels.xmb <Camera color>, as the RSX capture's first CLEAR_SURFACE;
    // black for most levels)
    // (System Cracker's layers: the scene's clear waits until the BottomLayer is drawn, after the TopLayer's pass)
    // (the shadow maps first: their passes do not depend on the scene, so the scene's render pass is not split)
    s.shadows.ready = false;
    if (!s.layers.on) renderShadowMaps(L, view);
    // (MSAA: the two layers share the multisampled target, so the BottomLayer's clear waits for the TopLayer either way)
    if (!s.layers.on || (!tilerPaths() && !s.ms.fbo)) clearScene(L.settings.clear);
    if (!s.layers.on) {
        // (developers: BENTLEY_AGL_MASK=0: no additive mask in the frame, its particles drawn straight in)
        const bool maskOff = Debug().maskOff;
        s.frameMask = L.settings.additiveMask && !L.settings.bloom.enable && !maskOff;
        s.outlineDraws.clear();
        drawLevelPass(L, view, DrawDumpPass::Scene);
        if (!s.outlineDraws.empty()) queueOutlines(L);
        s.outlineDraws.clear();
        if (s.frameMask) {
            s.frameMask = false;
            // (EndFrame blooms the mask at an intensity of 0.01 or more)
            const bool bloomed = s.options.post && !s.settings.envProps && s.settings.bloom.intensity >= 0.01f;
            drawLowresQueue(L, s.scene, kMergedPasses && !bloomed && !s.ms.fbo);
            glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(s.scene));
            glViewport(0, 0, s.width, s.height);
        }
        s.worldTris.clear();
        return;
    }
    // System Cracker's layers (FUN_002bcfa8, RENDER.md "Scene layers"): the TopLayer first (the original's order in the
    // RSX capture: draws 0..485 into its own target, near 1 / far start + 12), then the BottomLayer into the frame (near
    // start + range / far 5000). The TopLayer's depth plane blocks the lower floors within the overlap.
    // The draw dump (if asked) is the TopLayer's.
    auto clipped = [](View v, float n, float f) {
        v.nearZ = n, v.farZ = f;
        if (v.hasProjection) v.projection.at(2, 2) = (f + n) / (n - f), v.projection.at(2, 3) = 2 * f * n / (n - f);
        return v;
    };
    makeTarget(s.top, s.width, s.height, true, s.msrtss);
    glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(s.top));
    glViewport(0, 0, s.width, s.height);
    glDepthMask(GL_TRUE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0, 0, 0, 0);   // (the TopLayer's clear colour DAT_00f95aa4: transparent black, as captured)
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    s.target = &s.top;
    s.queueAdditive = true;
    // (developers: BENTLEY_AGL_DUMP_BOTTOM=1: the draw dump is the BottomLayer's instead)
    static const bool dumpBottom = std::getenv("BENTLEY_AGL_DUMP_BOTTOM") != nullptr;
    const View topView = clipped(view, view.nearZ, std::max(s.layers.topFar, view.nearZ * 2));
    drawTopLayerDepthPlane(topView);
    drawLevelPass(L, topView, DrawDumpPass::Scene, !dumpBottom);
    s.queueAdditive = false;
    drawLowresQueue(L, s.top);
    if (s.ms.fbo) {   // (MSAA: the TopLayer's picture out of the shared multisampled target before the BottomLayer)
        resolveMs(s.ms.fbo, s.top.fbo, GL_COLOR_BUFFER_BIT);
        s.sceneClearPending = true;
    }
    if (tilerPaths() || s.ms.fbo) clearScene(L.settings.clear);
    glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(s.scene));
    glViewport(0, 0, s.width, s.height);
    s.target = &s.scene;
    drawLevelPass(L, clipped(view, std::min(s.layers.bottomNear, view.farZ * 0.5f), view.farZ),
                  DrawDumpPass::Scene, dumpBottom);
    s.layered = true;
    s.worldTris.clear();
    s.outlineDraws.clear();   // (System Cracker's layers: the original draws no cel outlines there; RSX captures)
}

void DrawHudOverlay(const Level& L) { s.hudOverlay = &L; }

void DrawOffscreenView(const Level& L, int number, const View& view, int size, const uint8_t bottom[4], const uint8_t top[4]) {
    if (number < 1 || number > kOffscreenViews || size <= 0) return;
    State::Offscreen r;
    r.level = &L, r.number = number, r.size = size, r.view = view;
    std::copy_n(bottom, 4, r.bottom), std::copy_n(top, 4, r.top);
    std::erase_if(s.offscreen, [&](const State::Offscreen& o) { return o.number == number; });
    s.offscreen.push_back(r);
}

void DrawHud(const Level& L, const View& view) {
    s.hudLevel = &L;
    s.hudView = view;
}

namespace {
GLuint textureByName(const Level& L, const std::string& texture) {
    // (the texture by its name: the level's TEXR names carry the .tga the scripts give; "#xxxxxxxx": a name's hash,
    // e.g. a tuning variable's: Spark Runner's TrailTexture)
    // (found once per name and level: the trails ask every frame, and the search below walks every texture name)
    if (auto c = L.textureByName.find(texture); c != L.textureByName.end()) return c->second;
    GLuint id = 0;
    const uint32_t h = texture.size() == 9 && texture[0] == '#' ? uint32_t(std::strtoul(texture.c_str() + 1, nullptr, 16)) : hp::xmbHash(texture);
    if (auto it = L.textureByHash.find(h); it != L.textureByHash.end()) id = L.textures[size_t(it->second)].id;
    else
        for (const auto& [hash, ref] : L.draw.level.textures)
            if (ref.name == texture || ref.name + ".tga" == texture)
                if (auto ti = L.textureByHash.find(hash); ti != L.textureByHash.end()) {
                    id = L.textures[size_t(ti->second)].id;
                    break;
                }
    L.textureByName.emplace(texture, id);
    return id;
}
}  // namespace

unsigned LevelTexture(const Level& L, const std::string& texture) {
    if (const GLuint id = textureByName(L, texture)) return id;
    // (a name with a folder or another case: the first texture whose name contains it)
    auto low = [](std::string v) {
        for (char& c : v) c = char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        return v;
    };
    const std::string want = low(texture);
    for (const auto& [hash, ref] : L.draw.level.textures)
        if (low(ref.name).find(want) != std::string::npos)
            if (auto ti = L.textureByHash.find(hash); ti != L.textureByHash.end()) return L.textures[size_t(ti->second)].id;
    return 0;
}

void WorldTriangles(const Level& L, const std::string& texture, const HudVertex* v, int count, bool additive, bool depthWrite) {
    if (count <= 0) return;
    State::WorldTris t;
    t.texture = textureByName(L, texture);
    t.additive = additive;
    t.depthWrite = depthWrite;
    t.v.assign(v, v + count);
    s.worldTris.push_back(std::move(t));
}

void ProjectLight(const Level& L, const std::string& texture, const Mat4& lightViewProj, const float colour[4], const ProjectorFade& fade) {
    State::Projector p;
    p.texture = texture.empty() ? 0 : textureByName(L, texture);
    if (!p.texture) return;
    p.viewProj = lightViewProj;
    std::copy(colour, colour + 4, p.colour);
    p.fade = fade;
    s.projectors.push_back(p);
}

void WorldTrailStrip(const Level& L, const std::string& texture, const HudVertex* v, int count, bool additive) {
    WorldTriangles(L, texture, v, count, additive);
    if (count > 0) s.worldTris.back().trailStrip = true;
}

void SparkTrail(const Level& L, const std::string& texture, const HudVertex* v, int count) {
    s.sparkTrail.v.clear();
    if (count <= 0) return;
    s.sparkTrail.texture = textureByName(L, texture);
    if (!s.sparkTrail.texture) return;
    s.sparkTrail.additive = s.sparkTrail.depthWrite = s.sparkTrail.trailStrip = true;
    s.sparkTrail.v.assign(v, v + count);
}

void WorldTrianglesLate(const Level& L, const std::string& texture, const HudVertex* v, int count, bool depthWrite) {
    if (count <= 0) return;
    State::LateTris t;
    t.texture = texture.empty() ? 0 : textureByName(L, texture);
    t.depthWrite = depthWrite;
    t.v.assign(v, v + count);
    s.lateTris.push_back(std::move(t));
}

void HudTriangles(const Level& L, const std::string& texture, const HudVertex* v, int count, bool clamp, bool depthWrite) {
    if (count <= 0) return;
    State::HudTris t;
    t.texture = textureByName(L, texture);
    t.clamp = clamp, t.depthWrite = depthWrite;
    t.v.assign(v, v + count);
    s.hudTris.push_back(std::move(t));
}

namespace {
// ---- the draw list's PVS test (C8e57b8::vf0c over FUN_004440a0's records; RENDER.md "Instance culling")
bool pvsHolds(const PvsRegion& g, const std::array<float, 3>& p) {
    for (int k = 0; k < 3; ++k)
        if (p[size_t(k)] < g.lo[size_t(k)] || p[size_t(k)] > g.hi[size_t(k)]) return false;
    if (!g.rotated) return true;
    for (int a = 0; a < 3; ++a) {   // (the six planes: n . p + d >= 0)
        float t = 0;
        for (int k = 0; k < 3; ++k) t += (p[size_t(k)] - g.centre[size_t(k)]) * g.axis[size_t(a)][size_t(k)];
        if (std::fabs(t) > g.half[size_t(a)]) return false;
    }
    return true;
}
// the camera's mask (FUN_00441970): the masks of every region holding the camera; all bits when none does
uint32_t pvsCameraMask(const Level& L, const std::array<float, 3>& eye) {
    uint32_t m = 0;
    bool found = false;
    for (const PvsRegion& g : L.pvs)
        if (pvsHolds(g, eye)) found = true, m |= g.mask;
    return found ? m : 0xffffffffu;
}
// an instance's mask (FUN_0044d3cc): its GeomDef box through its world matrix; a region's bit when the region's box
// holds the instance's world AABB (and its corners: the instance's own box's corners when placed at load,
// FUN_00441788; the AABB's when it moved since, the update's path); an instance with a pvsHash takes that region's bit
uint32_t pvsInstanceMask(const Level& L, const InstanceState& in, const Model& M) {
    if (L.pvs.empty()) return 0;
    if (in.pvsKnown && in.pvsWorld.m == in.world.m) return in.pvsMask;
    const bool placed = !in.pvsKnown;
    uint32_t m = 0;
    if (in.pvsHash) {
        if (in.pvsKnown) return in.pvsMask;
        for (const PvsRegion& g : L.pvs)
            if (g.nameHash == in.pvsHash) m = 1u << (g.id & 31);
    } else {
        std::array<float, 3> c{}, h{};
        for (int k = 0; k < 3; ++k) c[size_t(k)] = 0.5f * (M.bboxMin[size_t(k)] + M.bboxMax[size_t(k)]), h[size_t(k)] = 0.5f * (M.bboxMax[size_t(k)] - M.bboxMin[size_t(k)]);
        const auto wc = in.world.point(c);
        std::array<float, 3> lo{}, hi{};
        for (int k = 0; k < 3; ++k) {
            const float e = std::fabs(in.world.at(k, 0)) * h[0] + std::fabs(in.world.at(k, 1)) * h[1] + std::fabs(in.world.at(k, 2)) * h[2];
            lo[size_t(k)] = wc[size_t(k)] - e, hi[size_t(k)] = wc[size_t(k)] + e;
        }
        for (const PvsRegion& g : L.pvs) {
            bool in_ = true;
            if (!g.rotated || !placed) {
                for (int k = 0; k < 3; ++k) in_ = in_ && g.lo[size_t(k)] <= lo[size_t(k)] && hi[size_t(k)] <= g.hi[size_t(k)];
            }
            if (in_ && g.rotated)
                for (int n = 0; n < 8 && in_; ++n) {
                    std::array<float, 3> p{};
                    if (placed) p = in.world.point({n & 1 ? M.bboxMax[0] : M.bboxMin[0], n & 2 ? M.bboxMax[1] : M.bboxMin[1], n & 4 ? M.bboxMax[2] : M.bboxMin[2]});
                    else p = {n & 1 ? lo[0] : hi[0], n & 2 ? lo[1] : hi[1], n & 4 ? lo[2] : hi[2]};
                    float t = 0;
                    for (int a = 0; a < 3 && in_; ++a) {
                        t = 0;
                        for (int k = 0; k < 3; ++k) t += (p[size_t(k)] - g.centre[size_t(k)]) * g.axis[size_t(a)][size_t(k)];
                        in_ = std::fabs(t) <= g.half[size_t(a)];
                    }
                }
            if (in_) m |= 1u << (g.id & 31);
        }
    }
    in.pvsMask = m, in.pvsKnown = true, in.pvsWorld = in.world;
    return m;
}
// The LOD choice (C8e57b8::vf0c 0x454158, the scene's visibility pass; RENDER.md "LOD"). The instance's distance d =
// (|origin - eye| - the sphere radius x the instance's largest scale (0x448890)) x the LOD scale; the LOD is the first
// whose switchDist is beyond d, none: not drawn. Before that the instance is dropped when |origin - eye| x scale is not
// within the last switchDist + the GeomDef's own radius (C8e58e8::vf40: +0x138 = that sum squared). The fades (the GEOH
// nearZFadeRange, 1 m by default) scale the draw's alpha; one at or under 1/255 drops the draw: within nearZFadeDist
// (when > 0): max(minNearFadeAlpha, min(1 - (nearZFadeDist - d) / range, 1)); within range of the last switchDist:
// (last - d) / range; *alpha gets the product (drawLevelPass puts such a draw in queue 6, FUN_003d3da4). Returns -1: culled.
// The frustum test of C8e57b8::vf0c (RENDER.md "Instance culling": after the PVS and the distance, before the LOD):
// the instance's box (the GeomDef's bbox through its world matrix) against the view-projection's six planes; an
// instance wholly outside one plane is not drawn. The GPU would clip it anyway (nothing on screen changes); the saving
// is the draws' CPU and driver work (Spark Runner: the original 177-367 draws a frame, ours 1,100-3,000 without it).
// A skinned instance's box is the GeomDef's moved by its pose's root offset and grown by it (FUN_00449540 / FUN_004440a0:
// InstanceState::skinShift / skinGrow), so a pose that leaves the box goes with it: El Jefe's katana, parked by his arcade clips on SwordA ~20 m away in the
// basement corridor, is drawn only while El Jefe's own box is in view (RPCS3: never seen there). Instances whose owner
// does not give the box keep drawing. BENTLEY_AGL_FRUSTUM=0: off.
struct Frustum {
    float p[6][4];
    explicit Frustum(const Mat4& vp) {
        for (int i = 0; i < 6; ++i) {
            const int r = i / 2;
            const float sgn = (i & 1) ? -1.0f : 1.0f;
            for (int c = 0; c < 4; ++c) p[i][c] = vp.at(3, c) + sgn * vp.at(r, c);
        }
    }
    // false when the box (model space min / max through `world`) lies wholly outside a plane
    bool holds(const Mat4& world, const std::array<float, 3>& lo, const std::array<float, 3>& hi, float grow = 0,
               const std::array<float, 3>& shift = {0, 0, 0}) const {
        const std::array<float, 3> c{0.5f * (lo[0] + hi[0]), 0.5f * (lo[1] + hi[1]), 0.5f * (lo[2] + hi[2])};
        const std::array<float, 3> h{0.5f * (hi[0] - lo[0]) + grow, 0.5f * (hi[1] - lo[1]) + grow, 0.5f * (hi[2] - lo[2]) + grow};
        auto wc = world.point(c);
        for (int a = 0; a < 3; ++a) wc[size_t(a)] += shift[size_t(a)];
        for (const auto& q : p) {
            const float d = q[0] * wc[0] + q[1] * wc[1] + q[2] * wc[2] + q[3];
            float r = 0;   // the box's extent along the plane's normal (its axes: the world matrix's columns x h)
            for (int a = 0; a < 3; ++a)
                r += std::fabs(q[0] * world.at(0, a) + q[1] * world.at(1, a) + q[2] * world.at(2, a)) * h[size_t(a)];
            if (d + r < 0) return false;
        }
        return true;
    }
};

int ChooseLod(const Model& M, const InstanceState& in, const std::array<float, 3>& eye, float lodScale, float* alpha = nullptr) {
    if (alpha) *alpha = 1;
    const float dx = in.world.at(0, 3) - eye[0], dy = in.world.at(1, 3) - eye[1], dz = in.world.at(2, 3) - eye[2];
    const float dist2 = dx * dx + dy * dy + dz * dz;
    const float last = M.lods.back().switchDist;
    const float radius = in.boundRadius > 0 ? in.boundRadius : M.radius;   // (the instance's own bounds: FUN_0058051c)
    if (!(dist2 * lodScale * lodScale < (last + radius) * (last + radius))) return -1;
    float sc = 0;
    for (int c = 0; c < 3; ++c)
        sc = std::max(sc, std::sqrt(in.world.at(0, c) * in.world.at(0, c) + in.world.at(1, c) * in.world.at(1, c) + in.world.at(2, c) * in.world.at(2, c)));
    const float d = (std::sqrt(dist2) - radius * sc) * lodScale;
    int lod = 0;
    while (lod < int(M.lods.size()) && !(d < M.lods[size_t(lod)].switchDist)) ++lod;
    if (lod >= int(M.lods.size())) return -1;
    if (M.fadeRange > 1e-5f) {
        if (M.nearFadeDist > 0 && d < M.nearFadeDist) {
            const float f = 1.0f - (M.nearFadeDist - d) / M.fadeRange;
            const float a = std::max(M.minNearAlpha, std::min(f, 1.0f));
            if (a <= 1.0f / 255) return -1;
            if (alpha) *alpha *= a;
        }
        if (last - M.fadeRange < d) {
            const float a = (last - d) / M.fadeRange;
            if (a <= 1.0f / 255) return -1;
            if (alpha) *alpha *= std::min(a, 1.0f);
        }
    }
    return lod;
}

// ---------------------------------------------------------------- the hub's shadow-map light (RENDER.md "Shadows")
// The original's shadows are a directional shadow map (C8e52b0, made at boot by FUN_00440e08 with two cascades): each
// cascade's casters (GEOH shadowType != 0, their shadowLOD's sub-meshes) into a 1024 x 1024 depth map from the light
// (ShadowMap_Depth / _SK, back faces culled, polygon offset 1 / 98.4), then a full-screen pass (ShadowMap_DeferredShadow)
// darkens the scene where the map says the pixel is behind a caster: the 5-tap filter in cascade 0, the 3-tap one in
// cascade 1 over the pixels whose stencil & 0x50 is 0, ONF (one lookup, no self-shadowing) at half the alpha over the
// characters' (stencil 0x40). Ours draws the maps before the scene and lays both cascades over the picture in one mask.
constexpr int kShadowSize = 1024;
// the cascades' share of the shadow distance (DAT_00d27ff8, the row of two cascades: 0, 0.25, 1) and the distance (the
// level start's 75, which the hub's game code (FUN_002f9a78) turns into 50); the fade over its last 5 m (+0x5c)
constexpr float kShadowSplits[3] = {0.0f, 0.25f, 1.0f};
constexpr float kShadowDistance = 50.0f, kShadowFade = 5.0f;
// the light's depth range about the slice (the cascade's +0x14 / +0x18: -50 .. 150) and its height over the slice's top
// (RSX captures: light z 0 at 150 m over the highest corner, 1 at 50 m under it)
constexpr float kShadowNear = -50.0f, kShadowFar = 150.0f, kShadowAbove = 100.0f;
// the characters' pass: alpha x 0.5 (the light's +0x54), faded in over 0.01 of light depth (gps_vShadowParams1.x)
constexpr float kShadowCharacterScale = 0.5f, kShadowCharacterFade = 0.01f;

// the bind pose's 256 identity bones, then the instances' palettes (SetBones), when they changed
void uploadBones(const Level& L) {
    if (!L.bonesDirty || L.bones.empty()) return;
    std::vector<float> all(256 * 12, 0.0f);
    for (int b = 0; b < 256; ++b) all[size_t(b * 12 + 0)] = all[size_t(b * 12 + 5)] = all[size_t(b * 12 + 10)] = 1.0f;
    all.insert(all.end(), L.bones.begin(), L.bones.end());
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, s.boneBuffer);
#if defined(CANE_DEKO3D)
    const GLenum usage = GL_STREAM_DRAW;
#else
    const GLenum usage = GL_DYNAMIC_DRAW;
#endif
    glBufferData(GL_SHADER_STORAGE_BUFFER, GLsizeiptr(all.size() * 4), all.data(), usage);
    GpuTrack(GpuKind::Buffer, s.boneBuffer, all.size() * 4);
    const_cast<Level&>(L).bonesDirty = false;
}

// (double precision for the light matrices: the scene's far plane is 5000 m)
using Mat4d = std::array<double, 16>;   // row-major
Mat4d toD(const Mat4& m) {
    Mat4d r{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) r[size_t(i * 4 + j)] = m.at(i, j);
    return r;
}
Mat4d mulD(const Mat4d& a, const Mat4d& b) {
    Mat4d r{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            for (int k = 0; k < 4; ++k) r[size_t(i * 4 + j)] += a[size_t(i * 4 + k)] * b[size_t(k * 4 + j)];
    return r;
}
bool invertD(const Mat4d& m, Mat4d& out) {   // Gauss-Jordan with partial pivoting
    double a[4][8];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 8; ++j) a[i][j] = j < 4 ? m[size_t(i * 4 + j)] : (j - 4 == i ? 1.0 : 0.0);
    for (int c = 0; c < 4; ++c) {
        int p = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
        if (std::fabs(a[p][c]) < 1e-300) return false;
        if (p != c)
            for (int j = 0; j < 8; ++j) std::swap(a[p][j], a[c][j]);
        const double d = a[c][c];
        for (int j = 0; j < 8; ++j) a[c][j] /= d;
        for (int r = 0; r < 4; ++r)
            if (r != c) {
                const double f = a[r][c];
                for (int j = 0; j < 8; ++j) a[r][j] -= f * a[c][j];
            }
    }
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) out[size_t(i * 4 + j)] = a[i][j + 4];
    return true;
}

void renderShadowMaps(const Level& L, const View& view) {
    auto& sh = s.shadows;
    sh.ready = sh.drawn[0] = sh.drawn[1] = false;
    // (the depth as a texture: the deferred pass reads it; with BENTLEY_VK_DEPTH_TEX=0 no shadows, as no depth of field)
    // (developers: BENTLEY_AGL_SHADOWS=0: none, for comparisons)
    static const bool off = [] { const char* e = std::getenv("BENTLEY_AGL_SHADOWS"); return e && *e == '0'; }();
    if (!L.settings.shadow.map || !s.options.shadows || !s.scene.depthTexture || off) return;
    using V3 = std::array<double, 3>;
    auto dot = [](const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    auto cross = [](const V3& a, const V3& b) { return V3{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; };
    auto norm = [&](V3 a) {
        const double l = std::sqrt(dot(a, a));
        return l > 1e-12 ? V3{a[0] / l, a[1] / l, a[2] / l} : V3{0, -1, 0};
    };
    // the camera (the view's inverse: x right, y up, looking down -z) and its frustum's slopes
    const Mat4 P = projection(view);
    const Mat4 cam = view.view.inverse();
    const V3 eye{cam.at(0, 3), cam.at(1, 3), cam.at(2, 3)};
    const V3 right = norm({cam.at(0, 0), cam.at(1, 0), cam.at(2, 0)}), up = norm({cam.at(0, 1), cam.at(1, 1), cam.at(2, 1)});
    const V3 fwd = norm({-cam.at(0, 2), -cam.at(1, 2), -cam.at(2, 2)});
    const double tx = P.at(0, 0) != 0 ? 1.0 / std::fabs(P.at(0, 0)) : 1.0, ty = P.at(1, 1) != 0 ? 1.0 / std::fabs(P.at(1, 1)) : 1.0;
    // the light: the level's <Shadow vector> (every level: 0 -1 0, straight down, as the captures' light matrices)
    const float* sv = L.settings.shadow.vector;
    const V3 dir = norm({sv[0], sv[1], sv[2]});
    const V3 ax = norm(cross(std::fabs(dir[2]) < 0.9 ? V3{0, 0, 1} : V3{1, 0, 0}, dir)), ay = cross(dir, ax);
    std::vector<int> casters;
    for (int i = 0; i < int(L.instances.size()); ++i) {
        const InstanceState& in = L.instances[size_t(i)];
        if (in.visible && in.model >= 0 && in.renderPass != kHudRenderPass && L.models[size_t(in.model)].shadowLod >= 0) casters.push_back(i);
    }
    if (casters.empty()) return;
    struct Draw { int cascade, instance, prim; };
    std::vector<Draw> draws;
    std::vector<DrawConstants> consts;
    for (int c = 0; c < 2; ++c) {
        // C8e4dc8::vf1c (0x3f7050): the slice's eight corners in the light's plane; a box turned along the line from the
        // near face's centre to the far face's (axis-aligned when that is under 1 mm), x across it, y along it
        const double dn = kShadowSplits[c] * kShadowDistance, df = kShadowSplits[c + 1] * kShadowDistance;
        double u[8], v[8], top = -1e30;
        for (int k = 0; k < 8; ++k) {
            const double d = k < 4 ? dn : df, sx = (k & 1) ? 1 : -1, sy = (k & 2) ? 1 : -1;
            V3 p;
            for (int j = 0; j < 3; ++j) p[size_t(j)] = eye[size_t(j)] + fwd[size_t(j)] * d + right[size_t(j)] * sx * d * tx + up[size_t(j)] * sy * d * ty;
            u[k] = dot(p, ax), v[k] = dot(p, ay);
            top = std::max(top, -dot(p, dir));
        }
        const double nu = 0.25 * (u[0] + u[1] + u[2] + u[3]), nv = 0.25 * (v[0] + v[1] + v[2] + v[3]);
        const double fu = 0.25 * (u[4] + u[5] + u[6] + u[7]), fv = 0.25 * (v[4] + v[5] + v[6] + v[7]);
        double e1[2]{0, 1}, e2[2]{1, 0};
        const double len = std::sqrt((fu - nu) * (fu - nu) + (fv - nv) * (fv - nv));
        if (len >= 0.001) e1[0] = (fu - nu) / len, e1[1] = (fv - nv) / len, e2[0] = -e1[1], e2[1] = e1[0];
        V3 a1, a2;
        for (int j = 0; j < 3; ++j) a1[size_t(j)] = e1[0] * ax[size_t(j)] + e1[1] * ay[size_t(j)], a2[size_t(j)] = e2[0] * ax[size_t(j)] + e2[1] * ay[size_t(j)];
        // (OpenGL's clip space: x x y points against the depth axis; else the culled faces would be the front ones)
        if (dot(cross(a2, a1), dir) > 0) a2 = {-a2[0], -a2[1], -a2[2]};
        double lo1 = 1e30, hi1 = -1e30, lo2 = 1e30, hi2 = -1e30;
        for (int k = 0; k < 8; ++k) {
            const V3 q{u[k] * ax[0] + v[k] * ay[0], u[k] * ax[1] + v[k] * ay[1], u[k] * ax[2] + v[k] * ay[2]};
            lo1 = std::min(lo1, dot(q, a1)), hi1 = std::max(hi1, dot(q, a1)), lo2 = std::min(lo2, dot(q, a2)), hi2 = std::max(hi2, dot(q, a2));
        }
        const double w1 = std::max(hi1 - lo1, 1e-3), w2 = std::max(hi2 - lo2, 1e-3);
        const double h0 = top + kShadowAbove, range = kShadowFar - kShadowNear;
        Mat4 M;   // light z 0..1: (h0 - near - height) / range
        for (int j = 0; j < 3; ++j) {
            M.at(0, j) = float(2.0 / w2 * a2[size_t(j)]);
            M.at(1, j) = float(2.0 / w1 * a1[size_t(j)]);
            M.at(2, j) = float(dir[size_t(j)] / range);
            M.at(3, j) = 0;
        }
        M.at(0, 3) = float(-(hi2 + lo2) / w2), M.at(1, 3) = float(-(hi1 + lo1) / w1), M.at(2, 3) = float((h0 - kShadowNear) / range), M.at(3, 3) = 1;
        sh.light[c] = M;
        Mat4 G = M;   // (OpenGL's clip z: 2 z - 1)
        for (int j = 0; j < 4; ++j) G.at(2, j) = 2 * M.at(2, j) - M.at(3, j);
        const Frustum fr(G);
        for (int i : casters) {
            const InstanceState& in = L.instances[size_t(i)];
            const Model& model = L.models[size_t(in.model)];
            // (skinned casters: the bones place them, their bind-pose box does not hold them; never culled)
            if (in.boneRow == 0 && model.bboxMax != model.bboxMin && !fr.holds(in.world, model.bboxMin, model.bboxMax)) continue;
            const Mat4 mvp = G * in.world;
            for (int pi : model.lodPrims(model.shadowLod)) {
                const Prim& p = L.prims[size_t(pi)];
                if (!p.vao || !p.indexCount) continue;
                DrawConstants dc;
                std::memset(&dc, 0, sizeof dc);
                for (int r = 0; r < 4; ++r)
                    for (int k = 0; k < 4; ++k) dc.vc[r][k] = mvp.at(r, k);
                dc.vc[47][0] = s.vulkan ? 0.5f : 1.0f, dc.vc[47][1] = s.vulkan ? 0.5f : 0.0f;   // (uploadViewProj)
                dc.info[0] = in.boneRow;
                consts.push_back(dc);
                draws.push_back({c, i, pi});
                sh.drawn[c] = true;
            }
        }
    }
    if (draws.empty()) return;
    uploadBones(L);
    if (!sh.buffer) glGenBuffers(1, &sh.buffer);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, sh.buffer);
    glBufferData(GL_SHADER_STORAGE_BUFFER, GLsizeiptr(consts.size() * sizeof(DrawConstants)), consts.data(), GL_STREAM_DRAW);
    GpuTrack(GpuKind::Buffer, sh.buffer, consts.size() * sizeof(DrawConstants));
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, sh.buffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, s.boneBuffer);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    const Program* programs[2] = {GetPostProgram("shadow_depth.vert", "shadow_depth.frag"),
                                  GetPostProgram("shadow_depth.vert", "shadow_depth.frag", "#define SKIN 1\n")};
    for (int c = 0; c < 2; ++c) {
        if (!sh.drawn[c]) continue;
        if (!sh.map[c]) {
            glGenTextures(1, &sh.map[c]);
            glBindTexture(GL_TEXTURE_2D, sh.map[c]);
            glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT24, kShadowSize, kShadowSize);
            GpuTrack(GpuKind::Texture, sh.map[c], size_t(kShadowSize) * kShadowSize * 4);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glGenFramebuffers(1, &sh.fbo[c]);
            GpuTrack(GpuKind::Framebuffer, sh.fbo[c], 0);
            glBindFramebuffer(GL_FRAMEBUFFER, sh.fbo[c]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, sh.map[c], 0);
            if (!s.vulkan) {   // (OpenGL: a framebuffer without a colour target draws nothing into one)
                const GLenum none = GL_NONE;
                glDrawBuffers(1, &none);
                glReadBuffer(GL_NONE);
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, sh.fbo[c]);
        glViewport(0, 0, kShadowSize, kShadowSize);
        glDepthMask(GL_TRUE);
        glClearDepth(1.0);
        glClear(GL_DEPTH_BUFFER_BIT);
        for (size_t k = 0; k < draws.size(); ++k) {
            if (draws[k].cascade != c) continue;
            const Prim& p = L.prims[size_t(draws[k].prim)];
            const Program* prog = programs[p.skinned];
            if (!prog) continue;
            glUseProgram(prog->id);
            BindDraw(*prog, sh.buffer, k);
            glBindVertexArray(p.vao);
            glDrawElements(GL_TRIANGLES, GLsizei(p.indexCount), p.indexType, nullptr);
        }
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(s.scene));
    glViewport(0, 0, s.width, s.height);
    // the colour: STATIC_EnvProps' 0xd010c0a7 (FUN_003ba858), which the hub's game code (FUN_002f9a78) turns from the
    // default grey (0.5 0.5 0.5 1: FrontEnd's) into 0 0 0.05 0.5 (the captures' gps_vShadowColor); the viewer's
    // --shadow-intensity overrides its alpha
    std::memcpy(sh.colour, L.env.shadowColour, sizeof sh.colour);
    if (std::fabs(sh.colour[0] - 0.5f) < 0.002f && std::fabs(sh.colour[1] - 0.5f) < 0.002f && std::fabs(sh.colour[2] - 0.5f) < 0.002f &&
        std::fabs(sh.colour[3] - 1.0f) < 0.002f)
        sh.colour[0] = sh.colour[1] = 0, sh.colour[2] = 0.05f, sh.colour[3] = 0.5f;
    if (L.settings.shadow.intensity >= 0) sh.colour[3] = std::clamp(L.settings.shadow.intensity, 0.0f, 1.0f);
    sh.ready = true;
}

// the scene's stencil for the shadow passes (each family's vf0c: the draw's category bits, written where the draw is
// opaque): SlyCharacter2 / SlyCharacterEye / SlyCharacterFakeFur 0x40 (C8e69b8 / C8e6a58 / C8e6b58), SlyWater2 0x20
// (only that bit), the rest 0; blended draws leave it (the write mask 0; RSX captures of the hub)
void shadowStencil(const MaterialState& m) {
    GLuint ref = 0, mask = 0xff;
    if (m.family == Family::SlyCharacter2 || m.family == Family::SlyCharacterEye || m.family == Family::SlyCharacterFakeFur) ref = 0x40;
    if (m.family == Family::SlyWater2) ref = mask = 0x20;
    else if (m.blend && m.blendDst != GL_ZERO) mask = 0;
    glStencilFunc(GL_ALWAYS, GLint(ref), 0xff);
    glStencilMask(mask);
}

// the deferred passes: the mask (both cascades, the scene's depth read with the scene target unbound), then the shadow
// colour over the scene under the stencil: ShadowMap_DeferredShadow_5 / _3 (stencil & 0x50 == 0), _ONF (== 0x40)
void applyShadows(const Mat4& viewProj) {
    auto& sh = s.shadows;
    if (!sh.ready) return;
    Mat4d inv{};
    if (!invertD(toD(viewProj), inv)) return;
    // (direct: each shadow drawn under its stencil test, without a mask in between)
    const bool direct = kMergedPasses && !s.ms.fbo && s.scene.depthTexture;
    const Program* mp = GetPostProgram("post.vert", "shadow_mask.frag", direct ? "#define DIRECT 1\n" : "");
    const Program* ap = direct ? GetPostProgram("post.vert", "shadow_mask.frag", "#define DIRECT 2\n") : GetPostProgram("post.vert", "shadow_apply.frag", "");
    if (!mp || !ap) return;
    // (MSAA: the multisampled depth resolved into the scene's depth texture first, as for the depth of field)
    if (s.ms.fbo) resolveMs(s.ms.fbo, s.scene.fbo, GL_DEPTH_BUFFER_BIT);
    if (!direct) makeTarget(sh.mask, s.width, s.height, false);
    glBindFramebuffer(GL_FRAMEBUFFER, direct ? drawFbo(s.scene) : sh.mask.fbo);
    glViewport(0, 0, s.width, s.height);
#if defined(CANE_DEKO3D)
    if (direct) CaneDeko::TextureBarrier();
#endif
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    float rows[2][16];
    for (int c = 0; c < 2; ++c) {
        const Mat4d m = mulD(toD(sh.light[c]), inv);
        for (int k = 0; k < 16; ++k) rows[c][k] = float(m[size_t(k)]);
    }
    auto u4 = [](const Program* p, const char* n, float x, float y, float z, float w) {
        const GLint loc = glGetUniformLocation(p->id, n);
        if (loc >= 0) glUniform4f(loc, x, y, z, w);
    };
    auto useMask = [&](const Program* p) {
        glUseProgram(p->id);
        for (int c = 0; c < 2; ++c)
            if (const GLint loc = glGetUniformLocation(p->id, c ? "uCam1" : "uCam0"); loc >= 0) glUniform4fv(loc, 4, rows[c]);
        u4(p, "uP0", 1.0f / kShadowSize, kShadowDistance - kShadowFade, kShadowFade, 0.0f);
        u4(p, "uP1", s.nearZ, s.farZ, sh.colour[3], sh.colour[3] * kShadowCharacterScale);
        u4(p, "uP2", sh.drawn[0] ? 1.0f : 0.0f, sh.drawn[1] ? 1.0f : 0.0f, kShadowCharacterFade, 0.0f);
        if (direct) u4(p, "uColour", sh.colour[0], sh.colour[1], sh.colour[2], 1.0f);
    };
    if (!direct) useMask(mp);
    const GLuint units[3] = {s.scene.depth, sh.map[0] ? sh.map[0] : sh.map[1], sh.map[1] ? sh.map[1] : sh.map[0]};
    for (int u = 0; u < 3; ++u) {
        glActiveTexture(GLenum(GL_TEXTURE0 + u));
        glBindTexture(GL_TEXTURE_2D, units[u]);
        glBindSampler(GLuint(u), 0);
    }
    glBindVertexArray(s.emptyVao);
    if (!direct) {
        glDrawArrays(GL_TRIANGLES, 0, 3);
        // the colour over the scene (MSAA: every sample of the multisampled target, its stencil per sample)
        glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(s.scene));
        glViewport(0, 0, s.width, s.height);
        for (int u = 1; u < 3; ++u) {
            glActiveTexture(GLenum(GL_TEXTURE0 + u));
            glBindTexture(GL_TEXTURE_2D, s.whiteTex);
        }
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, sh.mask.colour);
        glBindSampler(0, 0);
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBlendEquation(GL_FUNC_ADD);
    glEnable(GL_STENCIL_TEST);
    glStencilMask(0);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    if (direct)
        useMask(mp);
    else {
        glUseProgram(ap->id);
        u4(ap, "uColour", sh.colour[0], sh.colour[1], sh.colour[2], 1.0f);
        u4(ap, "uChannel", 1, 0, 0, 0);
    }
    glStencilFunc(GL_EQUAL, 0x00, 0x50);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    if (direct)
        useMask(ap);
    else
        u4(ap, "uChannel", 0, 1, 0, 0);
    glStencilFunc(GL_EQUAL, 0x40, 0xff);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    if (direct) {
        for (int u = 0; u < 3; ++u) {   // (the draws that follow write the depth)
            glActiveTexture(GLenum(GL_TEXTURE0 + u));
            glBindTexture(GL_TEXTURE_2D, s.whiteTex);
        }
        glActiveTexture(GL_TEXTURE0);
    }
    glDisable(GL_STENCIL_TEST);
    glStencilMask(0xff);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LEQUAL);
}

// the light projectors (ProjectLight), as the original's ProjTxr_Deferred draws after the deferred shadows
// (FUN_00575560 -> FUN_00573680; RSX capture of the Paris ending, draws 126..133): the stencil volume of the light's
// frustum selects the scene pixels inside it, then ProjTxr_Deferred(_NF) writes the texture x gvs_vColorTint (the
// colour bytes / 255, the alpha x the camera fade) there, blended SRC_ALPHA / ONE_MINUS_SRC_ALPHA. Here: each
// projector's colour (post_fx FX 11, reading the scene's depth; zero outside the frustum) into a mask, then the mask
// over the scene with the same blend.
void applyProjectors(const Mat4& viewProj, const Mat4& view) {
    if (s.projectors.empty() || !s.scene.depthTexture) return;
    const Program* mp = GetPostProgram("post.vert", "post_fx.frag", "#define FX 11\n");
    const Program* ap = GetPostProgram("post.vert", "post_copy.frag", "");
    if (!mp || !ap) return;
    if (s.ms.fbo) resolveMs(s.ms.fbo, s.scene.fbo, GL_DEPTH_BUFFER_BIT);
    makeTarget(s.projMask, s.width, s.height, false);
    const Mat4 inv = viewProj.inverse();
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBlendEquation(GL_FUNC_ADD);
    glBindVertexArray(s.emptyVao);
    for (const State::Projector& pr : s.projectors) {
        // the camera fade (FUN_005ac8c0: the frustum's middle point's view depth against CullDist / CullRange)
        float alpha = pr.colour[3];
        const ProjectorFade& f = pr.fade;
        if (f.cullRange > 0) {
            const float z = view.at(2, 0) * f.centre[0] + view.at(2, 1) * f.centre[1] + view.at(2, 2) * f.centre[2] + view.at(2, 3);
            alpha *= 1.0f - std::clamp((-z - f.cullDist) / f.cullRange, 0.0f, 1.0f);
        }
        if (alpha <= 0) continue;
        glBindFramebuffer(GL_FRAMEBUFFER, s.projMask.fbo);
        glViewport(0, 0, s.width, s.height);
        glDisable(GL_BLEND);
        glUseProgram(mp->id);
        const Mat4 m = pr.viewProj * inv;
        for (int r = 0; r < 4; ++r) {
            const float row[4]{m.at(r, 0), m.at(r, 1), m.at(r, 2), m.at(r, 3)};
            const std::string name = "uM" + std::to_string(r);
            if (const GLint l = glGetUniformLocation(mp->id, name.c_str()); l >= 0) glUniform4fv(l, 1, row);
        }
        const bool fades = f.depthFade[0] != 0 || f.depthFade[1] != 0;
        if (const GLint l = glGetUniformLocation(mp->id, "uP0"); l >= 0) glUniform4f(l, pr.colour[0], pr.colour[1], pr.colour[2], alpha);
        if (const GLint l = glGetUniformLocation(mp->id, "uP1"); l >= 0) glUniform4f(l, f.depthFade[0], f.depthFade[1], fades ? 1.0f : 0.0f, 0);
        const GLuint units[4] = {s.blackTex, s.blackTex, s.scene.depth, pr.texture};
        for (int u = 0; u < 4; ++u) {
            glActiveTexture(GLenum(GL_TEXTURE0 + u));
            glBindTexture(GL_TEXTURE_2D, units[u]);
            glBindSampler(GLuint(u), u == 3 ? s.linearClamp : 0);
        }
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(s.scene));
        glViewport(0, 0, s.width, s.height);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(ap->id);
        for (int u = 1; u < 4; ++u) {
            glActiveTexture(GLenum(GL_TEXTURE0 + u));
            glBindTexture(GL_TEXTURE_2D, s.whiteTex);
        }
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, s.projMask.colour);
        glBindSampler(0, 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LEQUAL);
}

void drawLevelPass(const Level& L, const View& view, DrawDumpPass pass, bool capture) {
    const bool hud = pass != DrawDumpPass::Scene;
    const bool offscreen = s.offscreenPass != 0;   // (an offscreen view: none of the scene pass's frame state)
    const bool sortHudBackToFront = hud && L.sortHudBackToFront;
    std::optional<ape::perf::Scope> zone(std::in_place, ape::perf::LevelBuild);
    DrawContext ctx;
    ctx.level = &L;
    ctx.view = &view;
    ctx.hud = hud;
    ctx.viewProj = projection(view) * view.view;
    if (offscreen)   // (the picture's top row first: y turned over)
        for (int c = 0; c < 4; ++c) ctx.viewProj.at(1, c) = -ctx.viewProj.at(1, c);
    if (!hud && !offscreen) s.sceneViewProj = ctx.viewProj;
    const Mat4 camWorld = view.view.inverse();
    ctx.eye = {camWorld.at(0, 3), camWorld.at(1, 3), camWorld.at(2, 3)};
    if (s.options.lightingMode >= 0) ctx.lightingMode = s.options.lightingMode;
    // On the Switch the particles are built meanwhile; waited for wherever this returns.
    struct Jobs {
        ~Jobs() { g_particleJob.Wait(); }
    } waitForJobs;
    const bool particlesStarted = !hud && !offscreen && startParticles(L, view);
    if (!hud && !offscreen) s.settings = L.settings;
    if (!hud && !offscreen) {
        s.nearZ = view.nearZ;
        s.farZ = view.farZ;
        if (view.hasProjection) {
            const float a = view.projection.at(2, 2), b = view.projection.at(2, 3);
            if (std::fabs(a - 1) > 1e-6f && std::fabs(a + 1) > 1e-6f)
                s.nearZ = b / (a - 1), s.farZ = b / (a + 1);
        }
    }

    struct OutlinePrim { int instance, prim; };
    std::vector<DrawItem> items;
    std::vector<OutlinePrim> outlines;  // the prims of the instances with an outline flash
    // (the instances in chunks on the helper threads, agl_parallel.h, each chunk into its own lists, joined in
    // the instances' order below: the same lists as one loop. An instance's own caches (the PVS mask) are touched only
    // by its chunk; the materials' animDrawn marks are set after the join)
    struct CullChunk {
        std::vector<DrawItem> items;
        std::vector<OutlinePrim> outlines;
        std::vector<CelOutlineDraw> outlineDraws;
        std::vector<const MaterialState*> away;   // (of the parts outside the view)
        int lodCounts[4]{}, lodCulled = 0, lodFaded = 0;
    };
    static std::vector<CullChunk> cullChunks;
    int lodCounts[4]{}, lodCulled = 0, lodFaded = 0;
    // the LOD scale (0x3ea788 -> 0xed5764): min(1, tan(fovY / 2) / tan(27.5 degrees)): a zoomed-in camera picks finer LODs
    const float lodScale = [&] {
        const Mat4 P = projection(view);
        const float t = P.at(1, 1) != 0 ? 1.0f / std::fabs(P.at(1, 1)) : 1.0f;
        return std::min(1.0f, t / std::tan(0.47996554f));
    }();
    const bool lod0Only = Debug().lod0;   // (comparisons: always LOD 0, as before; BENTLEY_AGL_LOD0)
    // the PVS (C8e57b8::vf0c's region test, RENDER.md "Instance culling"; BENTLEY_AGL_CULL=0: off): the camera's
    // regions' masks against the instance's; the scene passes only
    const bool pvsOff = Debug().pvsOff;
    const bool pvsCull = !hud && !offscreen && !pvsOff && !L.pvs.empty();
    const uint32_t camMask = pvsCull ? pvsCameraMask(L, ctx.eye) : 0xffffffffu;
    static const bool frustumOff = [] { const char* e = std::getenv("BENTLEY_AGL_FRUSTUM"); return e && *e == '0'; }();
    const Frustum frustum(ctx.viewProj);
    static const bool cullSerial = std::getenv("BENTLEY_AGL_ONLY") || std::getenv("BENTLEY_AGL_SKIP");
    const size_t cullMin = cullSerial ? L.instances.size() + 1 : kSpareCores ? 32 : 512;
    const int cullN = ParallelChunks(L.instances.size(), cullMin);
    if (cullChunks.size() < size_t(cullN)) cullChunks.resize(size_t(cullN));
    ParallelFor(L.instances.size(), cullMin, [&](int chunk, size_t first, size_t last) {
    CullChunk& cc = cullChunks[size_t(chunk)];
    cc.items.clear(), cc.outlines.clear(), cc.outlineDraws.clear(), cc.away.clear();
    std::fill(std::begin(cc.lodCounts), std::end(cc.lodCounts), 0);
    cc.lodCulled = cc.lodFaded = 0;
    std::vector<DrawItem>& items = cc.items;
    std::vector<OutlinePrim>& outlines = cc.outlines;
    int* lodCounts = cc.lodCounts;
    int& lodCulled = cc.lodCulled;
    int& lodFaded = cc.lodFaded;
    for (int i = int(first); i < int(last); ++i) {
        const InstanceState& in = L.instances[size_t(i)];
        if (!in.visible || in.model < 0) continue;
        if (in.offscreenView != s.offscreenPass) continue;   // (an offscreen view's own instances: only there)
        // the HUD geometries (renderPass 0x20) are the HUD camera's (the original's "HUD_3D" render target)
        if ((in.renderPass == kHudRenderPass) != hud) continue;
        const Model& model = L.models[size_t(in.model)];
        if (pvsCull && !in.overlay) {
            const uint32_t mask = pvsInstanceMask(L, in, model);
            if (mask && !(mask & camMask)) continue;
        }
        // Each pass tests bounds against its own camera. Material clocks start on first submission.
        // Shadow casters remain subject to each cascade's separate culling.
        std::array<float, 3> boxMin = model.bboxMin, boxMax = model.bboxMax;
        if (in.boundRadius > 0)   // (FUN_0058051c: the box's centre +- r)
            for (size_t k = 0; k < 3; ++k) {
                const float c = 0.5f * (model.bboxMin[k] + model.bboxMax[k]);
                boxMin[k] = c - in.boundRadius, boxMax[k] = c + in.boundRadius;
            }
        if (!frustumOff && !in.overlay && (in.boneRow == 0 || in.skinCull) && boxMax != boxMin &&
            !(in.boneRow ? frustum.holds(in.world, boxMin, boxMax, in.skinGrow, in.skinShift) : frustum.holds(in.world, boxMin, boxMax)))
            continue;
        const std::vector<int>* prims = &model.prims;
        int lodDrawn = 0;
        float fadeAlpha = 1;
        if (!hud && !model.lods.empty()) {
            int lod = ChooseLod(model, in, ctx.eye, lodScale, &fadeAlpha);
            if (lod >= 0 && fadeAlpha < 1.0f) ++lodFaded;
            if (lod < 0) {
                ++lodCulled;
                continue;
            }
            // (Always Show LOD 0 / LOD 0 Only: the finest mesh wherever the original draws the model at all; past its
            // last LOD distance it stays culled as in the original. Drawing it there too showed what the original never
            // draws: System Cracker's garage holograms (Mat_HoloTank, no depth test) 77 m below the camera drew sharp
            // over the TopLayer's 60 m depth plane (FUN_002c6690), the user's "Panzer code hologram")
            if (lod0Only) lod = 0;
            ++lodCounts[std::min(lod, 3)];
            lodDrawn = lod;
            if (lod > 0) prims = &model.lods[size_t(lod)].prims;
        }
        // (the cel outline of the mesh drawn: the original queues the drawn mesh's outline, 0x3d42f4)
        if ((!hud || in.lightFromScene) && !(lodDrawn > 0 ? model.lods[size_t(lodDrawn)].outline : model.outline).empty())
            cc.outlineDraws.push_back({i, lodDrawn});
        // (an instance that faces the camera is drawn turned: InstanceDrawWorld)
        const bool primCull = !frustumOff && !in.overlay && in.boneRow == 0 && !((in.flags >> 6) & 3u) && prims->size() > 1;
        for (int pi : *prims) {
            const Prim& p = L.prims[size_t(pi)];
            const MaterialState* pm = p.material >= 0 ? &L.materials[size_t(p.material)] : nullptr;
            if (p.shadow || (pm && pm->family == Family::SlyShadowMap)) continue;   // (the shadow map's only)

            if (!pm) continue;
            if (in.outlineWidth > 0 && p.hasNormal) outlines.push_back({i, pi});
            // (a part outside the view is not drawn; the families whose vertices move are, as their boxes do not hold them)
            const bool away = primCull && !p.skinned && pm->family != Family::SlyShrub && pm->family != Family::SlyWater2 &&
                              !frustum.holds(in.world, p.boxMin, p.boxMax);
            auto submit = [&](const MaterialState& m, float crossfade) {
                if (m.family == Family::SlyParticle) return;
                // the material's "visible" bit (MTLH flags 0x02 -> +0x64 bit 5): the draw submission (0x3d3da4, 0x3d42f4)
                // skips the prims whose material lacks it: collision / helper meshes (Mat_*Invisible, Mat_EnvProps) and
                // the street's STATIC_LightRays (an untextured quad in front of the moon)
                if (!m.visible) return;
                static const char* only = std::getenv("BENTLEY_AGL_ONLY");   // (debug: draw only names containing this)
                if (only && *only && in.name.find(only) == std::string::npos && (!m.src || m.src->name.find(only) == std::string::npos)) return;
                static const char* skip = std::getenv("BENTLEY_AGL_SKIP");   // (debug: leave out names containing this)
                if (skip && *skip && (in.name.find(skip) != std::string::npos || (m.src && m.src->name.find(skip) != std::string::npos))) return;
                if (away) {
                    cc.away.push_back(&m);
                    return;
                }
                const auto c = in.world.point({p.sphere[0], p.sphere[1], p.sphere[2]});
                const auto vc = view.view.point(c);
                // the queue (FUN_003d3da4): the material's bucket; a bucket-0 material with blending goes to queue 4 (the
                // blended queues sort back to front, queue 0 by distance and shader). The blended queues' sort depth
                // (C8e44dc / C8e4500::vf08): the instance origin's view z + its sortOffset x 0.5 m (Alter Ego's bit glows
                // -127 before the circuit board's layers, its chips and circles +127 after the bits, the blocks' faces Back
                // -50 .. Left -10; RPCS3 rsx_ae: the bucket-4 draws in the order of their origins' w)
                // (FUN_003d3da4: a queue-0 material goes to queue 4 when blended, else to queue 6 when the draw's alpha
                // (+0x45: the LOD fades, C8e57b8::vf0c) is not 255 -- queue 6 lays down the run's depth first, then draws
                // it blended: the object fades without showing its back faces)
                static const bool noFade = std::getenv("BENTLEY_AGL_NOFADE") != nullptr;   // (comparisons: the fades' cut-off only)
                const float fade = fadeAlpha * crossfade;
                const bool faded = fade < 1.0f && (!noFade || crossfade < 1.0f) && m.bucket == 0 && !m.blend && !in.overlay && !in.drawLast;
                const bool blended = (m.blend && m.blendDst != GL_ZERO) || faded;
                int bucket = in.overlay ? 1000 : in.drawLast ? m.bucket + 500 : m.bucket;
                // A depth-sorted HUD keeps blended and opaque pieces in the same authored bucket.
                if (bucket == 0 && m.blend && !sortHudBackToFront) bucket = 4;
                if (faded) bucket = 6;
                float depth = -vc[2];
                if (blended || sortHudBackToFront) {
                    const auto oc = view.view.point({in.world.at(0, 3), in.world.at(1, 3), in.world.at(2, 3)});
                    depth = -oc[2] - 0.5f * float(in.sortOffset);
                }
                DrawItem d{i, pi, &m, bucket, blended, depth, {}, 0};
                d.lod = lodDrawn;
                if (faded) d.fade = fade;
                d.key = SelectProgram(ctx, m, p, in, 0);
                items.push_back(d);
            };
            // (a Crossfade: the cross-fade material under the own one, each by its share of the alpha)
            const int swap = in.materialSwap.empty() ? -1 : in.swapFor(p.material);
            if (swap < 0 || swap == p.material) {
                submit(*pm, 1.0f);
                continue;
            }
            if (in.swapAlpha < 1.0f - 1.0f / 255) submit(L.materials[size_t(swap)], 1.0f);
            if (in.swapAlpha > 1.0f / 255) submit(*pm, in.swapAlpha);
        }
    }
    });
    for (int c = 0; c < cullN; ++c) {
        const CullChunk& cc = cullChunks[size_t(c)];
        items.insert(items.end(), cc.items.begin(), cc.items.end());
        outlines.insert(outlines.end(), cc.outlines.begin(), cc.outlines.end());
        s.outlineDraws.insert(s.outlineDraws.end(), cc.outlineDraws.begin(), cc.outlineDraws.end());
        for (int k = 0; k < 4; ++k) lodCounts[k] += cc.lodCounts[k];
        lodCulled += cc.lodCulled, lodFaded += cc.lodFaded;
    }
    for (const DrawItem& d : items) d.material->animDrawn = true;   // (its UV animation steps on the next Advance)
    for (int c = 0; c < cullN; ++c)
        for (const MaterialState* m : cullChunks[size_t(c)].away) m->animDrawn = true;   // (as when the GPU clips it)
    // (the cel outlines of a pass that draws them itself: below)
    const bool outlinesInPass = hud || offscreen || (g_outlinesInScene && s.target == &s.scene);
    if (!outlinesInPass && !s.layers.on) {
        g_outlineJob.Wait();
        BuildCelOutlines(L, s.outlineDraws, lodScale, ctx.viewProj, ctx.eye, s.height);
        g_outlineJob.Start([] { RunOutlineWork(); });
    }
    zone.emplace(ape::perf::Sort);
    if (static const bool lodDebug = std::getenv("BENTLEY_AGL_LOD_DEBUG") != nullptr; lodDebug && !hud) {
        static int n = 0;
        if (n++ % 120 == 0) {
            int q6 = 0;
            for (const DrawItem& d : items) q6 += d.fade < 1.0f;
            std::fprintf(stderr, "lod: scale %.3f lod0 %d lod1 %d lod2 %d culled %d faded %d (queue-6 draws %d) draws %zu\n", lodScale, lodCounts[0], lodCounts[1],
                         lodCounts[2], lodCulled, lodFaded, q6, items.size());
        }
    }
    // buckets in order; opaque first within a bucket, blended back to front (RENDER.md "Sort layers")
    // (the scene's opaque items: the instance's sortOffset (GINS, signed) first, lower earlier: System Cracker's tank
    // crosshair (0x7f) is drawn over its black outline (0x7e), both without depth test)
    std::stable_sort(items.begin(), items.end(), [&L, hud, sortHudBackToFront](const DrawItem& a, const DrawItem& b) {
        if (a.bucket != b.bucket) return a.bucket < b.bucket;
        if (sortHudBackToFront) return a.depth > b.depth;
        if (a.blend != b.blend) return !a.blend;
        if (a.blend) return a.depth > b.depth;
        if (!hud) {
            const int sa = L.instances[size_t(a.instance)].sortOffset, sb = L.instances[size_t(b.instance)].sortOffset;
            if (sa != sb) return sa < sb;
        }
        return a.key < b.key;
    });
    // Each run of solid draws roughly from near to far, so that the depth test rejects what they hide. The other draws keep
    // their place.
    if (kMergedPasses && !hud) {
        auto solid = [](const DrawItem& d) {
            return d.bucket == 0 && !d.blend && d.fade >= 1.0f && d.material->depthTest && d.material->depthWrite;
        };
        auto offset = [&L](const DrawItem& d) { return L.instances[size_t(d.instance)].sortOffset; };
        for (size_t k = 0; k < items.size();) {
            size_t e = k;
            while (e < items.size() && solid(items[e]) && offset(items[e]) == offset(items[k])) ++e;
            std::stable_sort(items.begin() + std::ptrdiff_t(k), items.begin() + std::ptrdiff_t(e),
                             [](const DrawItem& a, const DrawItem& b) { return int(a.depth / 8) < int(b.depth / 8); });
            k = std::max(e, k + 1);
        }
    }
    // (developers: BENTLEY_AGL_DRAWLIST=FILE appends one line per DrawLevel: the sorted draw list's length and a hash of
    // every item (instance, prim, material, bucket, blend, depth, program): equal files = the same draw lists)
    if (static FILE* drawList = [] { const char* p = std::getenv("BENTLEY_AGL_DRAWLIST"); return p && *p ? std::fopen(p, "w") : nullptr; }(); drawList) {
        static int frame = 0;
        uint32_t h = 2166136261u;
        auto mix = [&](const void* p, size_t n) {
            for (size_t k = 0; k < n; ++k) h = (h ^ static_cast<const uint8_t*>(p)[k]) * 16777619u;
        };
        for (const DrawItem& d : items) {
            const int mat = int(d.material - L.materials.data());
            const uint8_t key[9] = {uint8_t(d.key.family), d.key.lit, d.key.points, d.key.spec, d.key.uvx, d.key.nrm, d.key.nofog, d.key.skin, uint8_t(d.blend)};
            mix(&d.instance, 4), mix(&d.prim, 4), mix(&mat, 4), mix(&d.bucket, 4), mix(&d.depth, 4), mix(key, sizeof key);
        }
        std::fprintf(drawList, "frame %d draws %zu hash %08x\n", frame++, items.size(), h);
        std::fflush(drawList);
    }
    static const bool debug = std::getenv("BENTLEY_AGL_DEBUG") != nullptr;
    static bool debugged = false;
    if (hud && std::getenv("BENTLEY_AGL_HUD_DEBUG")) {
        static int n = 0;
        if (n++ % 120 == 0) {
            std::printf("hud pass: %zu items\n", items.size());
            for (const DrawItem& d : items) {
                const InstanceState& in = L.instances[size_t(d.instance)];
                std::printf("  %-32s %-28s %s bucket %d blend %d\n", in.name.c_str(), d.material->src ? d.material->src->name.c_str() : "?", d.key.name().c_str(),
                            d.bucket, int(d.blend));
            }
        }
    }
    // BENTLEY_AGL_DEBUG_AT=N: the N-th DrawLevel call instead of the first (e.g. a later level of a game run)
    static const long debugAt = std::getenv("BENTLEY_AGL_DEBUG_AT") ? std::atol(std::getenv("BENTLEY_AGL_DEBUG_AT")) : 0;
    static long drawCalls = 0;
    if (debugAt < 0) std::fprintf(stderr, "DrawLevel call %ld\n", drawCalls);
    if (debug && !debugged && !hud && drawCalls++ >= debugAt) {
        debugged = true;
        std::printf("DrawLevel call %ld\n", drawCalls - 1);
        std::printf("eye %.2f %.2f %.2f\n", ctx.eye[0], ctx.eye[1], ctx.eye[2]);
        for (int r = 0; r < 4; ++r)
            std::printf("viewproj %8.4f %8.4f %8.4f %8.4f\n", ctx.viewProj.at(r, 0), ctx.viewProj.at(r, 1), ctx.viewProj.at(r, 2), ctx.viewProj.at(r, 3));
        for (size_t k = 0; k < items.size() && k < 8; ++k) {
            const InstanceState& in = L.instances[size_t(items[k].instance)];
            const Prim& p = L.prims[size_t(items[k].prim)];
            const auto c = in.world.point({p.sphere[0], p.sphere[1], p.sphere[2]});
            const Mat4 mvp = ctx.viewProj;
            float clip[4];
            for (int r = 0; r < 4; ++r) clip[r] = mvp.at(r, 0) * c[0] + mvp.at(r, 1) * c[1] + mvp.at(r, 2) * c[2] + mvp.at(r, 3);
            std::printf("item %s at %.2f %.2f %.2f r %.2f -> ndc %.3f %.3f %.3f\n", in.name.c_str(), c[0], c[1], c[2], p.sphere[3], clip[0] / clip[3],
                        clip[1] / clip[3], clip[2] / clip[3]);
        }
        float nearX = -1, nearY = -1;   // BENTLEY_AGL_NEAR=x,y: only the draws whose bounds cover that pixel
        if (const char* e = std::getenv("BENTLEY_AGL_NEAR")) std::sscanf(e, "%f,%f", &nearX, &nearY);
        for (const DrawItem& d : items) {
            const InstanceState& in = L.instances[size_t(d.instance)];
            const Prim& p = L.prims[size_t(d.prim)];
            const auto& m = *d.material->src;
            if (nearX >= 0) {
                const auto c = in.world.point({p.sphere[0], p.sphere[1], p.sphere[2]});
                float clip[4];
                for (int r = 0; r < 4; ++r) clip[r] = ctx.viewProj.at(r, 0) * c[0] + ctx.viewProj.at(r, 1) * c[1] + ctx.viewProj.at(r, 2) * c[2] + ctx.viewProj.at(r, 3);
                if (clip[3] <= 0.1f) continue;
                const float sx = (clip[0] / clip[3] * 0.5f + 0.5f) * float(s.width), sy = (0.5f - clip[1] / clip[3] * 0.5f) * float(s.height);
                const float rad = p.sphere[3] / clip[3] * float(s.height) * ctx.viewProj.at(1, 1) * 0.5f;
                if ((sx - nearX) * (sx - nearX) + (sy - nearY) * (sy - nearY) > rad * rad) continue;
                std::printf("near %s at %.2f %.2f %.2f r %.2f view depth %.2f\n", in.name.c_str(), c[0], c[1], c[2], p.sphere[3], clip[3]);
            }
            DrawConstants dc;
            FillConstants(ctx, *d.material, p, in, dc);
            std::printf("draw %-28s %-24s %-14s flags %02x blend %d cull %d bucket %d nrm %d col %d tex %u params %zu -> %s | amb %.3f %.3f %.3f "
                        "dir %.3f %.3f %.3f (%.3f %.3f %.3f w %.2f) points %d cube0 %.3f %.3f %.3f dc %02x%02x%02x%02x sc %02x%02x%02x%02x\n",
                        in.name.c_str(), m.name.c_str(), FamilyName(d.material->family), m.flags, m.blendMode, m.cullMode, d.bucket,
                        p.hasNormal, p.hasColor, d.material->diffuse, m.extra.size(), d.key.name().c_str(), dc.vc[16][0], dc.vc[16][1], dc.vc[16][2],
                        dc.vc[17][0], dc.vc[17][1], dc.vc[17][2], dc.vc[18][0], dc.vc[18][1], dc.vc[18][2], dc.vc[18][3], dc.info[1], dc.vc[10][0], dc.vc[10][1], dc.vc[10][2], m.diffuseColor[0], m.diffuseColor[1], m.diffuseColor[2], m.diffuseColor[3], m.specColor[0], m.specColor[1], m.specColor[2], m.specColor[3]);
        }
    }
    zone.emplace(ape::perf::Constants);
    // (the constants' memory kept from pass to pass: every entry is filled below (FillConstants and the outline
    // entries clear theirs first), so no zeroing of the ~2.5 MB a village frame needs; glBufferData copies them.
    // deko3d: written straight into the GPU's buffer, except for a dump)
    static std::vector<DrawConstants> constsStore;
    const size_t constCount = std::max<size_t>(1, items.size() + outlines.size());
    auto& dumpPath = s.drawDumpPaths[static_cast<size_t>(pass)];
    const bool dump = capture && !dumpPath.empty();
    DrawConstants* mapped = nullptr;
#if defined(CANE_DEKO3D)
    if (!dump) mapped = static_cast<DrawConstants*>(CaneDeko::MapStream(s.drawBuffer, uint32_t(constCount * sizeof(DrawConstants))));
#endif
    if (!mapped && constsStore.size() < constCount) constsStore.resize(constCount);
    // the entry k, filled by fill(DrawConstants&)
    auto store = [&](size_t k, auto&& fill) {
        if (!mapped) return fill(constsStore[k]);
        DrawConstants dc;   // (the GPU's memory is only written, and in one go)
        fill(dc);
        std::memcpy(static_cast<void*>(&mapped[k]), &dc, offsetof(DrawConstants, info) + sizeof dc.info);
    };
    // (the light set per instance, once per pass; BENTLEY_AGL_LIGHTCACHE=0: per draw, as before)
    static std::vector<DrawContext::InstanceLights> lightCache[2];
    static const bool lightCacheOn = [] { const char* e = std::getenv("BENTLEY_AGL_LIGHTCACHE"); return !(e && *e == '0'); }();
    if (lightCacheOn) {
        std::vector<DrawContext::InstanceLights>& c = lightCache[hud ? 1 : 0];
        if (c.size() < L.instances.size()) c.resize(L.instances.size());
        static uint32_t passes[2]{};   // (per cache)
        uint32_t& pass = passes[hud ? 1 : 0];
        if (++pass == 0) {   // (the number wrapped: every entry stale again)
            for (auto& e : c) e.pass = 0;
            pass = 1;
        }
        ctx.lightPass = pass;
        ctx.lightCache = &c;
    }
    // (on the helper threads, agl_parallel.h. A chunk is a share of the instances, not of the items: an
    // instance's light set is worked out by the first of its items and kept in the light cache, so all of an
    // instance's items go to one chunk, in their order; every item writes only its own constants. The debug outputs
    // that print from here keep one thread)
    static const bool fillSerial = std::getenv("BENTLEY_AGL_LIGHTS") || std::getenv("BENTLEY_AGL_EYES");
    const int fillChunks = fillSerial || !ctx.lightCache ? 1 : ParallelChunks(items.size(), kSpareCores ? 32 : 256);
    ParallelFor(size_t(fillChunks), 1, [&](int, size_t lane, size_t laneEnd) {
        for (; lane < laneEnd; ++lane)
            for (size_t k = 0; k < items.size(); ++k) {
                const DrawItem& d = items[k];
                if (fillChunks > 1 && size_t(d.instance) % size_t(fillChunks) != lane) continue;
                const InstanceState& in = L.instances[size_t(d.instance)];
                store(k, [&](DrawConstants& dc) {
                    FillConstants(ctx, *d.material, L.prims[size_t(d.prim)], in, dc);
                    dc.info[0] = in.boneRow;
                });
            }
    });
    if (dump) {
        writeDrawDump(dumpPath, L, ctx, items, {constsStore.data(), items.size()});
        dumpPath.clear();
    }
    zone.emplace(ape::perf::Extra);
    for (size_t k = 0; k < outlines.size(); ++k) {
        store(items.size() + k, [&](DrawConstants& dc) {
        std::memset(&dc, 0, sizeof dc);
        const InstanceState& in = L.instances[size_t(outlines[k].instance)];
        const Mat4 mvp = ctx.viewProj * in.world;
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) dc.vc[r][c] = mvp.at(r, c);
        dc.vc[47][0] = s.vulkan ? 0.5f : 1.0f, dc.vc[47][1] = s.vulkan ? 0.5f : 0.0f;   // (uploadViewProj)
        dc.vc[4][3] = in.outlineWidth;   // gvScale.w
        for (int c = 0; c < 4; ++c) dc.fc[0][c] = in.outlineColour[c];
        dc.info[0] = in.boneRow;
        });
    }
    zone.emplace(ape::perf::Bones);
    uploadBones(L);
    zone.emplace(ape::perf::LevelSubmit);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, s.drawBuffer);
    if (!mapped) glBufferData(GL_SHADER_STORAGE_BUFFER, GLsizeiptr(constCount * sizeof(DrawConstants)), constsStore.data(), GL_STREAM_DRAW);
    GpuTrack(GpuKind::Buffer, s.drawBuffer, constCount * sizeof(DrawConstants));
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, s.drawBuffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, s.boneBuffer);
    glEnable(GL_DEPTH_TEST);
    // (RENDER.md "Render state": cullMode 0 / 1 cull the faces that are clockwise in the original's window space)
    static const char* face = std::getenv("BENTLEY_AGL_FRONT");
    // (an offscreen view is drawn upside down -- its picture's top row first, as the materials sample a render target --
    // which turns the faces' winding round)
    glFrontFace((face && *face == 'w') != offscreen ? GL_CW : GL_CCW);
    const bool noCull = Debug().faceCullOff;
    // (the hub's shadow maps are drawn: the scene's draws write their stencil category, applyShadows reads it)
    const bool shadowed = !hud && s.shadows.ready && s.target == &s.scene;
    GodRays* rays = nullptr;
    bool skyRead = false;   // godRaysMask is done
    if (!hud && L.godRays.enable && s.options.post && s.options.godRays && s.target == &s.scene) {
        // (the god rays' PVS test, the only one the original makes outside the geometry's draw records: C8e57b8::vf38
        // sets the effect's bit 6 from the STATIC_LightRays instance's region mask against the camera's; lights and
        // emitters have no PVS test -- the camera's mask (DAT_00fc3f04 +0x14) is read only by vf0c / vf1c / vf38)
        GodRays& gr = const_cast<Level&>(L).godRays;
        gr.pvsVisible = true;
        if (pvsCull)
            for (const InstanceState& in : L.instances)
                if (in.nameHash == 0xda6022eeu && in.model >= 0) {
                    const uint32_t mask = pvsInstanceMask(L, in, L.models[size_t(in.model)]);
                    gr.pvsVisible = !mask || (mask & camMask);
                    if (static const bool dbg = std::getenv("BENTLEY_AGL_LOD_DEBUG") != nullptr; dbg) {
                        static int n = 0;
                        if (n++ % 120 == 0) std::fprintf(stderr, "godrays pvs: mask %08x camera %08x visible %d\n", mask, camMask, int(gr.pvsVisible));
                    }
                    break;
                }
        if (godRaysFade(gr, ctx.viewProj, view)) rays = &gr;
    }
    const bool skyOpen = rays && kMergedPasses && !s.ms.fbo && s.scene.depthTexture;   // the sky writes no depth: godRaysMask finds it
    const Program* cur = nullptr;
    auto drawItem = [&](size_t k, bool depthOnly = false) {
        const DrawItem& d = items[k];
        const MaterialState& m = *d.material;
        const Program* prog = GetProgram(d.key, m.alphaTest);
        if (!prog) return;
        const Prim& p = L.prims[size_t(d.prim)];
        if (prog != cur) glUseProgram(prog->id), cur = prog;
        BindDraw(*prog, s.drawBuffer, k);
        if (d.fade < 1.0f) {
            // (queue 6's colour pass: the draw's alpha as the blend factor; the programs of these opaque materials
            // write alpha 1)
            glEnable(GL_BLEND);
            glBlendColor(0, 0, 0, d.fade);
            glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
            glBlendEquation(GL_FUNC_ADD);
        } else if (m.blend) {
            glEnable(GL_BLEND);
            glBlendFunc(m.blendSrc, m.blendDst);
            glBlendEquation(m.blendEq);
        } else
            glDisable(GL_BLEND);
        const bool overlay = d.bucket == 1000;
        glDepthFunc(m.depthTest && !overlay ? GL_LEQUAL : GL_ALWAYS);
        glDepthMask((m.depthWrite && !(skyOpen && d.bucket == 1)) || overlay ? GL_TRUE : GL_FALSE);
        if (shadowed) shadowStencil(m);
        if (m.cull && !noCull) glEnable(GL_CULL_FACE), glCullFace(GL_BACK);
        else glDisable(GL_CULL_FACE);
        if (depthOnly) {   // (queue 6's depth pass: OutlineNS state)
            glDisable(GL_BLEND);
            glDepthFunc(GL_LEQUAL);
            glDepthMask(GL_TRUE);
            glEnable(GL_CULL_FACE), glCullFace(GL_BACK);
        }
        // texture units as each family's vf04 binds them (RENDER.md "Textures")
        GLuint units[5] = {m.diffuse ? m.diffuse : s.whiteTex, 0, 0, 0, 0};
        if (m.offscreenView && s.offscreenTargets[m.offscreenView - 1].colour)   // (an offscreen view's picture)
            units[0] = s.offscreenTargets[m.offscreenView - 1].colour;
        switch (m.family) {
            case Family::SlyCharacter: case Family::SlyCharacterCollectible: case Family::SlyEnvMap: case Family::SlyCaustics:
                units[1] = m.env ? m.env : s.blackTex, units[2] = m.normal, units[3] = m.specular;
                break;
            // (the falloff ramp without a decal map: the engine's default texture 3, C8e69f8::vf04 -> FUN_003c92f8(3),
            // MEM:Falloff.Bmp: black up to N.L = 0, then up to #eaeaea; RPCS3 rsx_aeC1 binds it, 16 x 8, clamped, to
            // the boss, the NanoCannons and Bentley's parts; ours had white: every such character lit on its dark side)
            case Family::SlyCharacter2:
                units[1] = m.decal ? m.decal : falloffTexture() ? falloffTexture() : s.whiteTex, units[2] = m.normal ? m.normal : s.flatNormalTex,
                units[3] = m.specular;
                break;
            case Family::SlyCharacterFakeFur:
                units[1] = m.env ? m.env : s.whiteTex, units[2] = m.decal ? m.decal : falloffTexture() ? falloffTexture() : s.whiteTex,
                units[3] = m.normal ? m.normal : s.flatNormalTex, units[4] = m.specular;
                break;
            case Family::SlyCharacterEye:
                units[1] = m.decal ? m.decal : s.clearTex, units[2] = m.specular ? m.specular : s.blackTex;
                break;
            case Family::SlyWater2:
                if (m.extendedWater) {
                    // The extended block uses the environment, normal and specular slots for bump, wake and reflection.
                    units[1] = m.env;
                    units[2] = m.normal;
                    units[3] = m.specular ? m.specular : s.blackTex;
                } else {
                    units[1] = m.normal;
                    units[3] = m.env ? m.env : s.blackTex;
                }
                break;
            case Family::SlyScreenWarp:
                units[0] = copyScene(), units[1] = m.normal ? m.normal : (m.diffuse ? m.diffuse : s.whiteTex);
                break;
            case Family::SlyTextureWarp:   // (txrSampler1: the warp map, the material's second texture: CoalsA_N)
                units[1] = m.env ? m.env : (m.normal ? m.normal : s.flatNormalTex);
                break;
            case Family::SlyHeightFog:   // (the warp, the ramp, the scene's depth so far in TEXUNIT4)
                units[1] = m.env, units[2] = m.normal, units[4] = copySceneDepth();
                break;
            default:
                units[1] = m.normal ? m.normal : s.flatNormalTex, units[2] = m.specular ? m.specular : s.blackTex;
                break;
        }
        for (int u = 0; u < 5; ++u) {
            glActiveTexture(GLenum(GL_TEXTURE0 + u));
            glBindTexture(GL_TEXTURE_2D, units[u] ? units[u] : s.whiteTex);
            // (the default ramp is clamped: RPCS3's wrap 0x30303; N.L = 1 samples its last texel, not the wrap to black)
            // (SlyHeightFog's ramp: vf04 0x5c7e68 sets it clamped, RPCS3's wrap 0x30303)
            const bool clamp = (units[u] && units[u] == s.falloffTex) || (m.family == Family::SlyHeightFog && u == 2);
            glBindSampler(GLuint(u), clamp ? sampler(GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE) : sampler(m.wrapS, m.wrapT));
        }
        glBindVertexArray(p.vao);
        glDrawElements(GL_TRIANGLES, GLsizei(p.indexCount), p.indexType, nullptr);
    };
    if (hud) {
        drawHudTris();   // (the HUD menus' backgrounds, behind their geometries)
        glEnable(GL_DEPTH_TEST);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, s.drawBuffer);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, s.boneBuffer);
    }
    // queue 6 (C8e4500::vf10 -> FUN_003de048): each run of draws with the same sort key first lays down its depth
    // (OutlineNS / ShadowMap_Depth: colour writes off, back faces culled, LEQUAL), then draws blended over it: only
    // the nearest surface of the run shows (Alter Ego's blocks, their nobs and Bentley: not their back faces)
    auto sortKey = [&](size_t k) { return int64_t(std::llround(double(items[k].depth) * 1000.0)); };
    auto prepassRun = [&](size_t k) {
        if (items[k].bucket != 6 || !items[k].blend) return k;
        size_t e = k + 1;
        while (e < items.size() && items[e].bucket == 6 && items[e].blend && sortKey(e) == sortKey(k)) ++e;
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        for (size_t j = k; j < e; ++j) drawItem(j, true);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        return e;
    };
    size_t runEnd = 0;
    if (shadowed) glEnable(GL_STENCIL_TEST), glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    for (size_t k = 0; k < items.size(); ++k) {
        if (skyOpen && !skyRead && items[k].bucket > 1) {
            if (shadowed) glDisable(GL_STENCIL_TEST);
            godRaysMask();
            if (shadowed) glEnable(GL_STENCIL_TEST);
            skyRead = true, cur = nullptr;
        }
        if (k >= runEnd) runEnd = prepassRun(k);
        drawItem(k);
    }
    if (shadowed) glDisable(GL_STENCIL_TEST), glStencilMask(0xff);
    // the outline shells: back faces of the pushed-out mesh behind the character (front faces culled)
    if (!outlines.empty()) {
        glEnable(GL_CULL_FACE);
        glCullFace(GL_FRONT);
        glDisable(GL_BLEND);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_TRUE);
        for (size_t k = 0; k < outlines.size(); ++k) {
            const Prim& p = L.prims[size_t(outlines[k].prim)];
            const Program* prog = GetPostProgram("outline.vert", "outline.frag", p.skinned ? "#define SKIN 1\n" : "");
            if (!prog) continue;
            glUseProgram(prog->id);
            BindDraw(*prog, s.drawBuffer, items.size() + k);
            glBindVertexArray(p.vao);
            glDrawElements(GL_TRIANGLES, GLsizei(p.indexCount), p.indexType, nullptr);
        }
        glCullFace(GL_BACK);
    }
    // In the freeze HUD, LineOutline follows the character geometry and precedes the particles and bloom.
    if (outlinesInPass && !s.outlineDraws.empty()) {
        g_outlineJob.Wait();
        BuildCelOutlines(L, s.outlineDraws, lodScale, ctx.viewProj, ctx.eye, s.target->h);
        g_outlineJob.Start([] { RunOutlineWork(); });
        queueOutlines(L);
        s.outlineDraws.clear();
        if (!s.lateTris.empty()) drawLateTris(ctx.viewProj, GL_LEQUAL);
    }
    // (the HUD pass: the emitters of the entities in it, with the HUD camera: the prize zoom's sparkles, FUN_002ed470)
    zone.emplace(ape::perf::Particles);
    if (!offscreen) drawParticles(L, view, ctx.viewProj, hud, particlesStarted);
    zone.emplace(ape::perf::LevelSubmit);
    // the shadow-map light's deferred passes (the original's order: after the scene, the outlines and the particles)
    if (shadowed) {
        applyShadows(ctx.viewProj);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, s.drawBuffer);
    }
    if (!hud && s.target == &s.scene) {
        applyProjectors(ctx.viewProj, view.view);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, s.drawBuffer);
    }
    if (!hud && !offscreen) drawWorldTris(ctx.viewProj, s.worldTris);
    // the god rays (the post effect C8e5078, RENDER.md "God rays"): after the scene's draws, before the post chain
    if (rays) {
        std::vector<size_t> sky;   // the sky queue (bucket 1: the panoramas), drawn again into the light mask
        for (size_t k = 0; k < items.size() && !skyRead; ++k)
            if (items[k].bucket == 1) sky.push_back(k);
        godRaysPass(*rays, skyRead, [&]() {
            cur = nullptr;
            for (size_t k : sky) drawItem(k);
        });
    }
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}
}  // namespace

namespace {
// (Sly 4) the offscreen views of this frame (FUN_0045a718): each into its square target, cleared to the gradient
// (FUN_00458418: a full-screen quad, the bottom corners one colour, the top ones the other, at the far depth), then its
// instances with its camera, their cel outlines over them
void drawOffscreenViews() {
    if (s.offscreen.empty()) return;
    const Target* const target = s.target;
    std::vector<CelOutlineDraw> outlineDraws = std::move(s.outlineDraws);
    std::vector<State::LateTris> lateTris = std::move(s.lateTris);
    for (const State::Offscreen& r : s.offscreen) {
        Target& t = s.offscreenTargets[r.number - 1];
        makeTarget(t, r.size, r.size, true);
        glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
        glViewport(0, 0, r.size, r.size);
        glDepthMask(GL_TRUE);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0, 0, 0, 1);
        glClearDepth(1.0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        State::LateTris g;
        g.depthWrite = false;
        auto corner = [&](float x, float y) {   // (y turned over as the view's: the top colour at the picture's first row)
            const uint8_t* c = y > 0 ? r.bottom : r.top;
            g.v.push_back({x, y, 0.99990f, 0, 0, c[0], c[1], c[2], c[3]});
        };
        corner(-1, -1), corner(1, -1), corner(1, 1), corner(-1, -1), corner(1, 1), corner(-1, 1);
        s.lateTris.clear();
        s.lateTris.push_back(std::move(g));
        drawLateTris(Mat4{}, GL_ALWAYS);
        s.target = &t;
        s.offscreenPass = r.number;
        s.outlineDraws.clear();
        drawLevelPass(*r.level, r.view, DrawDumpPass::Scene, false);
        s.offscreenPass = 0;
    }
    s.offscreen.clear();
    s.outlineDraws = std::move(outlineDraws);
    s.lateTris = std::move(lateTris);
    s.target = target;
}

// the HUD pass's queued triangles (HudTriangles), before its geometries
void drawHudTris() {
    // the menus' backgrounds first (HudTriangles: before the geometries, with the depth), with the particles' program
    if (const Program* p = GetPostProgram("sprite.vert", "sprite.frag"); p && !s.hudTris.empty()) {
        static_assert(sizeof(HudVertex) == sizeof(ParticleVertex), "the particles' vertex layout");
        if (!s.vaoSprite) {
            glGenVertexArrays(1, &s.vaoSprite); GpuTrack(GpuKind::VertexArray, s.vaoSprite, 0);
            glGenBuffers(1, &s.vboSprite);
            glBindVertexArray(s.vaoSprite);
            glBindBuffer(GL_ARRAY_BUFFER, s.vboSprite);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(HudVertex), reinterpret_cast<void*>(0));
            glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(HudVertex), reinterpret_cast<void*>(12));
            glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(HudVertex), reinterpret_cast<void*>(20));
            glEnableVertexAttribArray(0), glEnableVertexAttribArray(1), glEnableVertexAttribArray(2);
        }
        glUseProgram(p->id);
        const Mat4 vp = projection(s.hudView) * s.hudView.view;
        uploadViewProj(p->id, vp);
        glBindVertexArray(s.vaoSprite);
        // (with the depth: in front of the menu's band of hexagons, behind its frame)
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_TRUE);
        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        for (const State::HudTris& t : s.hudTris) {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, t.texture ? t.texture : s.whiteTex);
            glBindSampler(0, t.clamp ? sampler(GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE) : sampler(GL_REPEAT, GL_REPEAT));
            glDepthMask(t.depthWrite ? GL_TRUE : GL_FALSE);
            glBindBuffer(GL_ARRAY_BUFFER, s.vboSprite);
            glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(sizeof(HudVertex) * t.v.size()), t.v.data(), GL_STREAM_DRAW);
            GpuTrack(GpuKind::Buffer, s.vboSprite, sizeof(HudVertex) * t.v.size());
            glDrawArrays(GL_TRIANGLES, 0, GLsizei(t.v.size()));
        }
        glBindVertexArray(0);
        glDepthMask(GL_TRUE);
    }
}
}  // namespace

namespace {
// a framebuffer of a full-size picture (one of the post chain's targets) with the scene's depth / stencil attached
// (attached on every use: the post targets' textures are made again when the window's size changes)
GLuint sceneDepthFbo(GLuint colour) {
    if (!s.picture.fbo) {
        glGenFramebuffers(1, &s.picture.fbo);
        GpuTrack(GpuKind::Framebuffer, s.picture.fbo, 0);
    }
    const GLuint fbo = s.picture.fbo;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colour, 0);
    if (s.scene.depthTexture) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, s.scene.depth, 0);
    else glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, s.scene.depth);
    s.picture = s.scene;   // (the target the HUD / late triangles draw into: s.target while they do, e.g. for copyScene)
    s.picture.fbo = fbo, s.picture.colour = colour;
    s.target = &s.picture;
    return fbo;
}
}  // namespace

namespace {
// The Brightness (agl.h SetBrightness): the window's picture raised to the output gamma, once before it is shown or read
// back (the original's cellVideoOutSetGamma acts on the video output: the 3D, the HUD and the 2D menus alike). Nothing at
// the default (gamma 1): the frame is not touched. A copy of the window and one full-screen pass otherwise.
void applyOutputGamma(GLFWwindow* window) {
    const float g = OutputGamma();
    if (s.gammaDone || !window || std::fabs(g - 1.0f) < 1e-4f) return;
    const Program* p = GetPostProgram("post.vert", "post_gamma.frag");
    if (!p) return;
    int fw = 0, fh = 0;
    glfwGetFramebufferSize(window, &fw, &fh);
    if (fw <= 0 || fh <= 0) return;
    makeTarget(s.gammaSrc, fw, fh, false);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s.gammaSrc.fbo);
    glBlitFramebuffer(0, 0, fw, fh, 0, 0, fw, fh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, fw, fh);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glUseProgram(p->id);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s.gammaSrc.colour);
    glBindSampler(0, s.linearClamp);
    if (const GLint l = glGetUniformLocation(p->id, "uP0"); l >= 0) glUniform4f(l, g, 0, 0, 0);
    glBindVertexArray(s.emptyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    s.gammaDone = true;
}
}  // namespace

namespace {
// the window's area the 2D pass and the present draw into (GL's origin at the bottom left): the window, or the region
void windowArea(GLFWwindow* w, int* x, int* y, int* fbw, int* fbh) {
    glfwGetFramebufferSize(w, fbw, fbh);
    *x = *y = 0;
    if (s.region[2] > 0 && s.region[3] > 0) {
        *x = s.region[0], *y = *fbh - s.region[1] - s.region[3];
        *fbw = s.region[2], *fbh = s.region[3];
    }
}
// `passes` passes of the blur (post_fx.frag FX 2 / 3) as one: its kernel convolved with itself, two texels a read through
// the bilinear filter. taps: (distance in texels, weight) pairs, the same on both sides; returns the vec4 they take.
int WideBlur(int passes, float (&taps)[16]) {
    static const double w[6] = {0.197413, 0.174666, 0.120978, 0.0655906, 0.0278347, 0.0122245};
    passes = std::clamp(passes, 1, 5);
    double k[51]{1}, sum = 0;   // from the middle outwards
    const int half = passes * 5;
    for (int p = 0; p < passes; ++p) {
        double next[51]{};
        for (int i = 0; i <= half; ++i)
            for (int j = -5; j <= 5; ++j) next[i] += w[std::abs(j)] * k[std::abs(i - j)];
        std::copy(next, next + 51, k);
    }
    std::fill(taps, taps + 16, 0.0f);
    int pairs = 0;
    for (; pairs < 8 && 2 * pairs <= half; ++pairs) {
        const double a = k[2 * pairs] * (pairs ? 1.0 : 0.5), b = k[2 * pairs + 1];
        if (a + b < 0.0005) break;
        taps[2 * pairs] = float(2 * pairs + b / (a + b)), taps[2 * pairs + 1] = float(a + b), sum += 2 * (a + b);
    }
    for (int i = 0; i < pairs; ++i) taps[2 * i + 1] = float(taps[2 * i + 1] / sum);
    return (pairs + 1) / 2;
}
}  // namespace

void EndFrame(GLFWwindow* window, bool present, bool swap, bool fitPicture) {
    ape::perf::Scope zone(ape::perf::PostChain);
    const std::string dumpPath = std::exchange(s.postDumpPath, {});
    const std::unique_ptr<FILE, decltype(&std::fclose)> dump(
        dumpPath.empty() ? nullptr : std::fopen(dumpPath.c_str(), "w"), &std::fclose);
    if (dump) {
        std::fprintf(dump.get(), "{\"sceneSize\":[%d,%d],\"sceneColour\":%u,\"outputSize\":[%d,%d],\"additiveMask\":",
                     s.width, s.height, s.scene.colour, s.outW, s.outH);
        if (!s.layered && s.lowresDrawn)
            std::fprintf(dump.get(), "{\"size\":[%d,%d],\"colour\":%u,\"generation\":%u}",
                         s.lowres.w, s.lowres.h, s.lowres.colour, s.lowres.gen);
        else
            std::fputs("null", dump.get());
        std::fputs(",\"passes\":[\n", dump.get());
    } else if (!dumpPath.empty())
        std::fprintf(stderr, "agl: could not open post dump %s\n", dumpPath.c_str());
    bool firstPass = true;
    const bool drawSparkTrail = !s.sceneClearPending && !s.sparkTrail.v.empty();
    if (s.sceneClearPending) {   // (a frame without DrawLevel)
        const float black[3]{0, 0, 0};
        clearScene(black);
    }
    // MSAA: the scene's picture resolved for the post chain, its depth too when the depth of field reads it (the
    // multisampled depth stays for the late triangles)
    const bool resolveDepth = s.options.post && (s.settings.dof.enable || g_dark.on) && s.scene.depthTexture;
    if (s.ms.fbo && !drawSparkTrail) {
        resolveMs(s.ms.fbo, s.scene.fbo, GL_COLOR_BUFFER_BIT | (resolveDepth ? GL_DEPTH_BUFFER_BIT : 0));
    }
    // post: the scene through the post chain into the window (RENDER.md "Post")
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glBindVertexArray(s.emptyVao);
    GLuint final = s.scene.colour;
    // a pass: a full-screen triangle from src (unit 0; src2 unit 1, src3 unit 2) into out
    auto pass = [&](const Program* p, const Target& out, GLuint src, GLuint src2 = 0, const float* p0 = nullptr, const float* p1 = nullptr,
                    GLuint src3 = 0, const float* p2 = nullptr, GLuint src4 = 0, GLuint src5 = 0, GLuint src6 = 0) {
        if (!p) return false;
        glBindFramebuffer(GL_FRAMEBUFFER, out.fbo);
        glViewport(0, 0, out.w, out.h);
        glUseProgram(p->id);
        const GLuint tex[6] = {src, src2 ? src2 : s.blackTex, src3 ? src3 : s.blackTex, src4 ? src4 : s.blackTex, src5, src6};
        for (int u = 0; u < (src6 ? 6 : src4 ? 4 : 3); ++u) {
            glActiveTexture(GLenum(GL_TEXTURE0 + u));
            glBindTexture(GL_TEXTURE_2D, tex[u]);
            glBindSampler(GLuint(u), s.linearClamp);
        }
        glActiveTexture(GL_TEXTURE0);
        // (texel: of the source picture)
        int sw = s.width, sh = s.height;
        for (const Target* input : {&s.quarter[0], &s.quarter[1], &s.dofBlur[0], &s.dofBlur[1],
                                    &s.native, &s.hudQuarter[0], &s.hudQuarter[1]}) {
            if (src && src == input->colour) {
                sw = input->w;
                sh = input->h;
                break;
            }
        }
        const GLint texel = glGetUniformLocation(p->id, "uTexel");
        if (texel >= 0) glUniform4f(texel, 1.0f / float(sw), 1.0f / float(sh), 0, 0);
        const GLint l0 = glGetUniformLocation(p->id, "uP0"), l1 = glGetUniformLocation(p->id, "uP1");
        if (l0 >= 0 && p0) glUniform4fv(l0, 1, p0);
        if (l1 >= 0 && p1) glUniform4fv(l1, 1, p1);
        const GLint l2 = p2 ? glGetUniformLocation(p->id, "uP2") : -1;
        if (l2 >= 0) glUniform4fv(l2, 1, p2);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        if (dump) {
            const auto program = std::find_if(s.post.begin(), s.post.end(), [p](const auto& entry) { return &entry.second == p; });
            std::string shader = program == s.post.end() ? "" : program->first;
            std::replace(shader.begin(), shader.end(), '\n', ' ');
            std::fprintf(dump.get(), "%s{\"shader\":\"%s\",\"size\":[%d,%d],\"framebuffer\":%u,\"colour\":%u,"
                         "\"targetGeneration\":%u,\"inputs\":[",
                         firstPass ? "" : ",", shader.c_str(), out.w, out.h, out.fbo, out.colour, out.gen);
            firstPass = false;
            for (int u = 0; u < (src4 ? 4 : 3); ++u) std::fprintf(dump.get(), "%s%u", u ? "," : "", tex[u]);
            std::fputs("],\"texel\":", dump.get());
            if (texel >= 0) std::fprintf(dump.get(), "[%.9g,%.9g]", 1.0f / float(sw), 1.0f / float(sh));
            else std::fputs("null", dump.get());
            const float* uniforms[]{l0 >= 0 ? p0 : nullptr, l1 >= 0 ? p1 : nullptr, l2 >= 0 ? p2 : nullptr};
            for (int i = 0; i < 3; ++i) {
                std::fprintf(dump.get(), ",\"p%d\":", i);
                if (!uniforms[i]) {
                    std::fputs("null", dump.get());
                    continue;
                }
                std::fputc('[', dump.get());
                for (int component = 0; component < 4; ++component) {
                    if (component) std::fputc(',', dump.get());
                    const float value = uniforms[i][component];
                    if (std::isfinite(value)) std::fprintf(dump.get(), "%.9g", value);
                    else std::fputs("null", dump.get());
                }
                std::fputc(']', dump.get());
            }
            std::fputs("}\n", dump.get());
        }
        return true;
    };
    // Edge Smoothing: on the Switch the edges are found first, and only they are smoothed (post_aa.frag PASS)
    auto antiAlias = [&](const Target& out, GLuint src) {
        if (kMergedPasses) {
            makeTarget(s.edges, out.w, out.h, false);
            if (pass(GetPostProgram("post.vert", "post_aa.frag", "#define PASS 1\n"), s.edges, src))
                return pass(GetPostProgram("post.vert", "post_aa.frag", "#define PASS 2\n"), out, src, s.edges.colour);
        }
        return pass(GetPostProgram("post.vert", "post_aa.frag"), out, src);
    };
    auto fx = [](int n, const char* extra = "") {
        static std::map<std::pair<int, std::string>, std::string> defs;   // (by the pass and its extra defines)
        std::string& d = defs[{n, extra}];
        if (d.empty()) d = "#define FX " + std::to_string(n) + "\n" + extra;
        return GetPostProgram("post.vert", "post_fx.frag", d.c_str());
    };
    auto gaussian = [&](const Target (&targets)[2], int passes) {
        if (kMergedPasses && passes > 1) {
            float taps[16];
            const float p0[4]{float(WideBlur(passes, taps)), 0, 0, 0};
            for (int k = 0; k < 2; ++k) {
                const Program* p = fx(2 + k, "#define WIDE 1\n");
                if (!p) return;
                glUseProgram(p->id);
                if (const GLint l = glGetUniformLocation(p->id, "uTaps"); l >= 0) glUniform4fv(l, 4, taps);
                pass(p, targets[1 - k], targets[k].colour, 0, p0);
            }
            return;
        }
        for (int i = 0; i < passes; ++i) {
            pass(fx(2), targets[1], targets[0].colour);
            pass(fx(3), targets[0], targets[1].colour);
        }
    };
    if (!s.layered && s.lowresDrawn) {
        // the frame's additive mask (FUN_003e3350 with the frame's Bloom, before the post chain): FUN_004080b8 blooms it
        // when the intensity is >= 0.01 (FUN_00407330: vThreshold = the threshold / 255 (#404040 -> 0.000984), one
        // GuassianBlur11 H + V at a quarter, BloomApply SRC_ALPHA / ONE with vAlpha.w = intensity / 6 x 0.25: Alter
        // Ego's 8 -> 0.333, as captured: rsx_ae aeA2 draws 1214..1217), then PostProc_Copy adds it (ONE / SRC_ALPHA
        // over the buffer's alpha 1, colour mask RGB: draw 1218)
        const LevelSettings& B = s.settings;
        Target msScene;
        msScene.fbo = s.ms.fbo;
        msScene.w = s.width;
        msScene.h = s.height;
        const Target& maskDst = drawSparkTrail && s.ms.fbo ? msScene : s.scene;
        const float intensity = B.envProps ? 0.0f : B.bloom.intensity;
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glBlendEquation(GL_FUNC_ADD);
        if (s.options.post && intensity >= 0.01f) {
            const int qw = std::max(1, s.width / 4), qh = std::max(1, s.height / 4);
            makeTarget(s.quarter[0], qw, qh, false);
            makeTarget(s.quarter[1], qw, qh, false);
            const float thr[4]{B.bloom.threshold[0] / 255.0f, B.bloom.threshold[1] / 255.0f, B.bloom.threshold[2] / 255.0f, 0},
                a[4]{std::clamp(intensity / 6.0f * 0.25f, 0.0f, 1.0f), 0, 0, 0};
            glDisable(GL_BLEND);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            pass(fx(s.lowres.depth ? 9 : 1), s.quarter[0], s.lowres.colour, 0, thr);
            pass(fx(2), s.quarter[1], s.quarter[0].colour);
            pass(fx(3), s.quarter[0], s.quarter[1].colour);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
            glEnable(GL_BLEND);
            if (s.lowres.depth) {
                // Accumulate the blurred light into the half-size mask before upsampling it.
                pass(fx(4), s.lowres, s.blackTex, s.quarter[0].colour, a);
                pass(GetPostProgram("post.vert", "post_copy.frag"), maskDst, s.lowres.colour);
            } else {
                pass(fx(4), maskDst, s.lowres.colour, s.quarter[0].colour, a);
            }
        } else
            pass(GetPostProgram("post.vert", "post_copy.frag"), maskDst, s.lowres.colour);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDisable(GL_BLEND);
        s.lowresDrawn = false;
    }
    if (drawSparkTrail) {
        // C8e1a08::vf40 draws the strip into the same colour and depth targets as the scene.
        glBindFramebuffer(GL_FRAMEBUFFER, drawFbo(s.scene));
        glViewport(0, 0, s.width, s.height);
        drawWorldTris(s.sceneViewProj, std::span(&s.sparkTrail, 1), true);
        glDisable(GL_DEPTH_TEST);
        glBindVertexArray(s.emptyVao);
        if (s.ms.fbo)
            resolveMs(s.ms.fbo, s.scene.fbo, GL_COLOR_BUFFER_BIT | (resolveDepth ? GL_DEPTH_BUFFER_BIT : 0));
    }
    if (s.options.post) {
        // the level's post chain (Levels.xmb, RENDER.md "Post"): blur / depth of field, radial blur, desaturation,
        // screen warp, then the bloom (the original's order in the RSX capture: DofApply, Monochrome, bloom). Every
        // step reads `final` and writes the other full-size target.
        // System Cracker's layers (RENDER.md "Scene layers"): the BottomLayer (the frame so far) gets the level's depth
        // of field and desaturation, the TopLayer is laid over it, then the CompLayer's bloom; the game's screen effects
        // (the pause blur / fades) then apply to the whole picture, before the bloom
        const bool layered = s.layered;
        LevelSettings L = s.settings;
        LevelSettings::Blur fxBlur;
        LevelSettings::Desaturation fxDesat;
        if (g_screenFx.blur > 0) fxBlur.enable = true, fxBlur.intensity = g_screenFx.blur, fxBlur.passes = g_screenFx.blurPasses;
        if (g_screenFx.desatOn) {
            fxDesat.enable = true, fxDesat.intensity = g_screenFx.desat;
            std::copy(g_screenFx.tint, g_screenFx.tint + 3, fxDesat.tint);
        }
        // (the pause blur replaces the level's own Blur, but runs after the depth of field: the RSX capture of Spark
        // Runner's challenges over the pause screen, hub2b "chal": DofApply (draws 122..127), then the pause blur's copy,
        // one GuassianBlur H + V at a quarter and UpSample4x with vAlpha.w = BlurIntensity 0.9 (128..131), then
        // Monochrome with the DesatColor tint (132))
        bool fxBlurAfterDof = false;
        if (!layered) {
            if (fxBlur.enable) L.blur.enable = false, fxBlurAfterDof = true;
            if (fxDesat.enable) L.desaturation = fxDesat;
        }
        makeTarget(s.fx[0], s.width, s.height, false);
        makeTarget(s.fx[1], s.width, s.height, false);
        int next = 0;
        auto step = [&](const Program* p, GLuint src2, const float* p0, const float* p1 = nullptr, GLuint src3 = 0, const float* p2 = nullptr,
                        GLuint src4 = 0, GLuint src5 = 0, GLuint src6 = 0) {
            if (pass(p, s.fx[next], final, src2, p0, p1, src3, p2, src4, src5, src6)) final = s.fx[next].colour, next ^= 1;
        };
        const int qw = std::max(1, s.width / 4), qh = std::max(1, s.height / 4);
        auto blurStep = [&](const LevelSettings::Blur& B) {
            makeTarget(s.quarter[0], qw, qh, false);
            makeTarget(s.quarter[1], qw, qh, false);
            const float zero[4]{0, 0, 0, 0};
            pass(fx(1), s.quarter[0], final, 0, zero);
            gaussian(s.quarter, std::max(1, B.passes));
            const float p0[4]{std::clamp(B.intensity, 0.0f, 1.0f), 0, 0, 0};
            step(fx(8), s.quarter[0].colour, p0);
        };
        auto desatStep = [&](const LevelSettings::Desaturation& D) {
            const float p0[4]{D.tint[0], D.tint[1], D.tint[2], std::clamp(D.intensity, 0.0f, 1.0f)};
            step(fx(5), 0, p0);
        };
        // the TopLayer's low-res particles: FUN_004080b8's bloom over them (a default Bloom: vThreshold 64 / 255,
        // vAlpha 3 / 6 x 0.25 = 0.125, as captured: draws 479..482), then added to the layer's colour (PostProc_Copy,
        // ONE / SRC_ALPHA over the buffer's alpha 1, colour mask RGB: draw 483)
        // (folded: the bloom alone, the depth of field's pass adds both: post_fx.frag TOPFX)
        constexpr float kTopBloom = 3.0f / 6.0f * 0.25f;
        auto topLowresBloom = [&](bool folded = false) {
            makeTarget(s.quarter[0], qw, qh, false);
            makeTarget(s.quarter[1], qw, qh, false);
            const float thr[4]{64.0f / 255.0f, 64.0f / 255.0f, 64.0f / 255.0f, 0}, a[4]{kTopBloom, 0, 0, 0};
            pass(fx(1), s.quarter[0], s.lowres.colour, 0, thr);
            gaussian(s.quarter, 1);
            if (folded) return;
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE);
            glBlendEquation(GL_FUNC_ADD);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
            pass(fx(4), s.top, s.lowres.colour, s.quarter[0].colour, a);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDisable(GL_BLEND);
        };
        // the radial warp (agl.h SetRadialWarps; FUN_00429950 / FUN_00429c60, run with the dark screen by FUN_00466594):
        // the frame copied, then the displaced grid drawn over it with the frame as its texture (no blend, no depth, no
        // culling: the callback's NV4097 state)
        auto radialWarpStep = [&]() {
            const Program* sprite = GetPostProgram("sprite.vert", "sprite.frag");
            if (!sprite || !pass(GetPostProgram("post.vert", "post_copy.frag"), s.fx[next], final)) return;
            constexpr int kX = 32, kY = 18;   // (FUN_00428f34 -> FUN_00428b74(0x20, 0x12))
            const float aspect = float(s.width) / float(std::max(1, s.height));
            const float d = kRadialWarpDepth, tanHalf = std::tan(0.5f * 1.0471976f);   // (FUN_0056a280(1.0472, aspect, 0.1, 50))
            // the grid in the fixed projection's view space (FUN_00429260: the corners' clip (+-1, +-1, 0.5) through its
            // inverse; row 0 at the top, v = row / 18), moved by each warp in order (FUN_004288c8, along DAT_01164b70 = +z)
            std::vector<std::array<float, 3>> pos(size_t((kX + 1) * (kY + 1)));
            for (int r = 0; r <= kY; ++r)
                for (int c = 0; c <= kX; ++c) {
                    const float nx = -1.0f + 2.0f * float(c) / kX, ny = 1.0f - 2.0f * float(r) / kY;
                    pos[size_t(r * (kX + 1) + c)] = {nx * aspect * tanHalf * d, ny * tanHalf * d, -d};
                }
            for (const RadialWarp& w : g_radialWarps)
                for (auto& p : pos) {
                    const float dx = p[0] - w.centre[0], dy = p[1] - w.centre[1], dz = p[2] - w.centre[2];
                    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                    if (!(w.radius >= dist)) continue;   // (FUN_004a6c18: 0 past the radius)
                    const float f = dist / w.radius;
                    p[2] += (1.0f - f * f * (3.0f - 2.0f * f)) * w.disp;
                }
            using V = ParticleVertex;
            std::vector<V> tris;
            tris.reserve(size_t(kX * kY * 6));
            auto vert = [&](int r, int c) {
                const auto& p = pos[size_t(r * (kX + 1) + c)];
                // (the texture at the undisplaced point: GL's picture has v 0 at the bottom)
                tris.push_back({p[0], p[1], p[2], float(c) / kX, 1.0f - float(r) / kY, 255, 255, 255, 255});
            };
            for (int r = 0; r < kY; ++r)
                for (int c = 0; c < kX; ++c) {
                    vert(r, c), vert(r + 1, c), vert(r, c + 1);
                    vert(r, c + 1), vert(r + 1, c), vert(r + 1, c + 1);
                }
            // the fixed projection (its depth not needed: z 0, w = view depth)
            Mat4 proj;
            proj.m.fill(0.0f);
            proj.at(0, 0) = 1.0f / (tanHalf * aspect), proj.at(1, 1) = 1.0f / tanHalf, proj.at(3, 2) = -1.0f;
            initSpriteGeometry();
            glBindFramebuffer(GL_FRAMEBUFFER, s.fx[next].fbo);
            glViewport(0, 0, s.fx[next].w, s.fx[next].h);
            glUseProgram(sprite->id);
            uploadViewProj(sprite->id, proj);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, final);
            glBindSampler(0, s.linearClamp);
            glBindVertexArray(s.vaoSprite);
            glBindBuffer(GL_ARRAY_BUFFER, s.vboSprite);
            glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(tris.size() * sizeof(V)), tris.data(), GL_STREAM_DRAW);
            GpuTrack(GpuKind::Buffer, s.vboSprite, tris.size() * sizeof(V));
            glDrawArrays(GL_TRIANGLES, 0, GLsizei(tris.size()));
            glBindVertexArray(s.emptyVao);
            final = s.fx[next].colour, next ^= 1;
        };
        if (g_dark.on && s.scene.depthTexture) {
            // the dark screen first: the original draws it over the scene (FUN_00466228, blend SRC_ALPHA on the frame)
            // before the post chain; constants (FUN_00466228's second vector): distance, max(ramp, eps), clamp(min, 0, 1)
            const float p0[4]{g_dark.distance, g_dark.ramp, g_dark.minValue, 0};
            const float p1[4]{1.0f / s.nearZ, (s.nearZ - s.farZ) / (s.farZ * s.nearZ), 0, 0};
            step(fx(10), 0, p0, p1, s.scene.depth);
        }
        if (!g_radialWarps.empty()) radialWarpStep();
        if (L.blur.enable) blurStep(L.blur);
        // (tile GPUs, RENDER.md "Mobile / tile GPUs": the desaturation, and System Cracker's TopLayer laid over the
        // BottomLayer, done in the depth of field's pass when nothing runs between them: one full-size pass instead of
        // three; the same arithmetic, without the 8-bit rounding of the two intermediate pictures)
        bool desatDone = false, compositeDone = false;
        if (L.dof.enable && s.scene.depthTexture) {   // (the depth as a texture: OpenGL and Vulkan; not with BENTLEY_VK_DEPTH_TEX=0)
            const bool merge = tilerPaths() && !fxBlurAfterDof && !L.radialBlur.enable;
            const bool mergeDesat = merge && L.desaturation.enable;
            const bool mergeComp = merge && layered && !L.warp.enable;
            const bool foldTop = kMergedPasses && mergeComp && s.lowresDrawn;
            if (mergeComp && s.lowresDrawn) {   // (the TopLayer's own bloom first: it only reads and writes the TopLayer)
                topLowresBloom(foldTop);
                s.lowresDrawn = false;
            }
            // C8e5018::vf20 starts with one bilinear copy into the PS3's 320 x 180 blur buffer at 720p.
            // Keep its texel spacing relative to the view height at other render sizes.
            const int dofHeight = std::min(720 / 4, s.height);
            const int dofWidth = std::max(1, int(std::lround(double(dofHeight) * s.width / s.height)));
            makeTarget(s.dofBlur[0], dofWidth, dofHeight, false);
            makeTarget(s.dofBlur[1], dofWidth, dofHeight, false);
            pass(GetPostProgram("post.vert", "post_copy.frag"), s.dofBlur[0], final);
            gaussian(s.dofBlur, L.dof.passes);
            // C8e5018::vf1c reconstructs view depth using the camera of the depth target.
            const float p0[4]{L.dof.intensity, L.dof.start, L.dof.range, 4 * kTopBloom};
            const float p1[4]{1.0f / s.nearZ, (s.nearZ - s.farZ) / (s.farZ * s.nearZ), 0, 0};
            const float p2[4]{L.desaturation.tint[0], L.desaturation.tint[1], L.desaturation.tint[2], std::clamp(L.desaturation.intensity, 0.0f, 1.0f)};
            static const char* const variants[4] = {"#define DOF 1\n", "#define DOF 1\n#define DESAT 1\n", "#define DOF 1\n#define COMP 1\n",
                                                    "#define DOF 1\n#define DESAT 1\n#define COMP 1\n"};
            const std::string variant = std::string(variants[(mergeDesat ? 1 : 0) + (mergeComp ? 2 : 0)]) + (foldTop ? "#define TOPFX 1\n" : "");
            step(fx(8, variant.c_str()), s.dofBlur[0].colour, p0, p1, s.scene.depth, p2, mergeComp ? s.top.colour : 0,
                 foldTop ? s.lowres.colour : 0, foldTop ? s.quarter[0].colour : 0);
            desatDone = mergeDesat, compositeDone = mergeComp;
        }
        if (fxBlurAfterDof) blurStep(fxBlur);
        if (L.radialBlur.enable) {
            const float p0[4]{float(L.radialBlur.times), L.radialBlur.uvIncrement, L.radialBlur.alphaStart, 0};
            step(fx(6), 0, p0);
        }
        if (L.desaturation.enable && !desatDone) desatStep(L.desaturation);
        if (L.warp.enable) {
            s.time += 1.0 / 60.0;
            const float p0[4]{L.warp.ampX, L.warp.ampY, L.warp.freqX, L.warp.freqY}, p1[4]{float(L.warp.gridX), float(L.warp.gridY), float(s.time), 0};
            step(fx(7), 0, p0, p1);
        }
        if (layered && s.lowresDrawn) topLowresBloom();
        if (layered) {
            if (!compositeDone) {
                // the CompLayer: the TopLayer's picture over the BottomLayer's (FUN_002bcfa8: FUN_002f9810(1, 1, 0x303,
                // 0x8006) = ONE, ONE_MINUS_SRC_ALPHA, ADD, then FUN_002f8f48 draws the TopLayer's texture; capture draw 750)
                const Target* dst = final == s.scene.colour ? &s.scene : (final == s.fx[0].colour ? &s.fx[0] : &s.fx[1]);
                glEnable(GL_BLEND);
                glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                glBlendEquation(GL_FUNC_ADD);
                pass(GetPostProgram("post.vert", "post_copy.frag"), *dst, s.top.colour);
                glDisable(GL_BLEND);
            }
            if (fxBlur.enable) blurStep(fxBlur);
            if (fxDesat.enable) desatStep(fxDesat);
        }
        if (L.bloom.enable) {
            // last, after the depth of field and the desaturation (the RSX capture of System Cracker: DofApply,
            // Monochrome, then the bloom). FUN_00407330: PostProc_BloomCopyThreshold + DownSample4x with vThreshold =
            // the threshold colour / 255 (the callback already made it 0..1: #404040 -> 0.000984, as captured), one
            // GuassianBlur11 H + V, BloomUpSample4x + BloomApply (x 4) blended by vAlpha.w = intensity / 6 x 0.25
            // (intensity 2 -> 1/12, as captured)
            makeTarget(s.quarter[0], qw, qh, false);
            makeTarget(s.quarter[1], qw, qh, false);
            const float thr[4]{L.bloom.threshold[0] / 255.0f, L.bloom.threshold[1] / 255.0f, L.bloom.threshold[2] / 255.0f, 0};
            pass(fx(1), s.quarter[0], final, 0, thr);
            pass(fx(2), s.quarter[1], s.quarter[0].colour);
            pass(fx(3), s.quarter[0], s.quarter[1].colour);
            const float a[4]{std::clamp(L.bloom.intensity / 6.0f * 0.25f, 0.0f, 1.0f), 0, 0, 0};
            if (kMergedPasses) {   // added to the picture in place
                const float scale[4]{4 * a[0], 4 * a[0], 4 * a[0], 1};
                glEnable(GL_BLEND);
                glBlendFunc(GL_ONE, GL_ONE);
                glBlendEquation(GL_FUNC_ADD);
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
                pass(GetPostProgram("post.vert", "post_godrays.frag", "#define GR 3\n"),
                     final == s.fx[0].colour ? s.fx[0] : final == s.fx[1].colour ? s.fx[1] : s.scene, s.quarter[0].colour, 0, scale);
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                glDisable(GL_BLEND);
            } else
                step(fx(4), s.quarter[0].colour, a);
        }
    }
    if (s.layered && !s.options.post) {   // (no post chain: the TopLayer straight over the BottomLayer)
        glEnable(GL_BLEND);
        if (s.lowresDrawn) {
            glBlendFunc(GL_ONE, GL_ONE);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
            pass(GetPostProgram("post.vert", "post_copy.frag"), s.top, s.lowres.colour);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        }
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glBlendEquation(GL_FUNC_ADD);
        pass(GetPostProgram("post.vert", "post_copy.frag"), s.scene, s.top.colour);
        glDisable(GL_BLEND);
    }
    s.layered = false, s.lowresDrawn = false;
    // the late world triangles (WorldTrianglesLate: Alter Ego's MetaBlobs, drawn after the bloom in the original): the
    // picture so far back into the scene target, over its depth
    // (tile GPUs: drawn straight into the picture's own target with the scene's depth attached, no copy back into the
    // scene target first: RENDER.md "Mobile / tile GPUs")
    auto bindWithSceneDepth = [&]() {
        if (final != s.scene.colour && tilerPaths()) {
            glBindFramebuffer(GL_FRAMEBUFFER, sceneDepthFbo(final));
        } else {
            if (final != s.scene.colour) pass(GetPostProgram("post.vert", "post_copy.frag"), s.scene, final);
            glBindFramebuffer(GL_FRAMEBUFFER, s.scene.fbo);
            final = s.scene.colour;
        }
        glViewport(0, 0, s.scene.w, s.scene.h);
    };
    if (!s.lateTris.empty() && s.ms.fbo) {
        // MSAA: the picture so far into the multisampled target (every sample), the late triangles (the cel outlines,
        // Alter Ego's MetaBlobs) over the scene's multisampled depth, then resolved back into the picture's target
        Target msT;
        msT.fbo = s.ms.fbo, msT.w = s.width, msT.h = s.height;
        pass(GetPostProgram("post.vert", "post_copy.frag"), msT, final);
        glBindFramebuffer(GL_FRAMEBUFFER, s.ms.fbo);
        glViewport(0, 0, s.width, s.height);
        drawLateTris(s.sceneViewProj);
        const Target& dst = final == s.fx[0].colour ? s.fx[0] : final == s.fx[1].colour ? s.fx[1] : s.scene;
        resolveMs(s.ms.fbo, dst.fbo, GL_COLOR_BUFFER_BIT);
        s.target = &s.scene;
        glDisable(GL_CULL_FACE);
        glBindVertexArray(s.emptyVao);
    } else if (!s.lateTris.empty()) {
        bindWithSceneDepth();
        drawLateTris(s.sceneViewProj);
        s.target = &s.scene;
        glDisable(GL_CULL_FACE);
        glBindVertexArray(s.emptyVao);
    }
    // the display options' scaling (RENDER.md "Internal resolution, upscaling, MSAA"): the scene's picture (Edge
    // Smoothing first: FSR wants an anti-aliased input) to the window's size, FSR 1 (EASU, then RCAS with the sharpness)
    // or bilinear; the HUD's 3D pass then draws over it at the window's resolution
    if (s.scaled) {
        if (s.options.antiAlias == AntiAlias::Morphological) {
            makeTarget(s.bright, s.width, s.height, false);
            if (antiAlias(s.bright, final)) final = s.bright.colour;
        }
        makeTarget(s.native, s.outW, s.outH, true);
        const Program* easu = g_display.upscale ? GetPostProgram("post.vert", "post_fsr.frag", "#define FSR 1\n") : nullptr;
        const Program* rcas = g_display.upscale ? GetPostProgram("post.vert", "post_fsr.frag", "#define FSR 2\n") : nullptr;
        if (easu && rcas) {
            makeTarget(s.easu, s.outW, s.outH, false);
            auto fsrPass = [&](const Program* p, const Target& out, GLuint src) {
                glBindFramebuffer(GL_FRAMEBUFFER, out.fbo);
                glViewport(0, 0, out.w, out.h);
                glUseProgram(p->id);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, src);
                glBindSampler(0, s.linearClamp);
                if (const GLint l = glGetUniformLocation(p->id, "posOut"); l >= 0) glUniform2f(l, 0, 0);
                return p->id;
            };
            // EASU (FsrEasuCon's con0: output pixel -> source pixel), the source rectangle the whole scene picture
            const GLuint e = fsrPass(easu, s.easu, final);
            const float sx = float(s.width) / float(s.outW), sy = float(s.height) / float(s.outH);
            if (const GLint l = glGetUniformLocation(e, "con0"); l >= 0) glUniform4f(l, sx, sy, 0.5f * sx - 0.5f, 0.5f * sy - 0.5f);
            if (const GLint l = glGetUniformLocation(e, "srcMin"); l >= 0) glUniform2i(l, 0, 0);
            if (const GLint l = glGetUniformLocation(e, "srcMax"); l >= 0) glUniform2i(l, s.width - 1, s.height - 1);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            // RCAS: the sharpness as Sly 2's (fsr::GSharpness: 100 % the most, 0 % two stops less)
            const GLuint r = fsrPass(rcas, s.native, s.easu.colour);
            const float sharp = std::exp2(-2.0f * float(100 - g_display.upscaleSharpness) / 100.0f);
            if (const GLint l = glGetUniformLocation(r, "sharpness"); l >= 0) glUniform1f(l, sharp);
            if (const GLint l = glGetUniformLocation(r, "srcMin"); l >= 0) glUniform2i(l, 0, 0);
            if (const GLint l = glGetUniformLocation(r, "srcMax"); l >= 0) glUniform2i(l, s.outW - 1, s.outH - 1);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        } else {
            pass(GetPostProgram("post.vert", "post_copy.frag"), s.native, final);
        }
        final = s.native.colour;
    }
    // the HUD's 3D pass (GameApp's "HUD_3D" render target, after the scene and its post effects): the picture so far
    // back into the scene target, its depth cleared, the HUD geometries drawn over it with the HUD camera
    if (s.hudLevel) {
        drawOffscreenViews();
        if (s.scaled) {   // (the window-sized picture with its own depth)
            glBindFramebuffer(GL_FRAMEBUFFER, s.native.fbo);
            glViewport(0, 0, s.outW, s.outH);
            s.target = &s.native;
        } else
            bindWithSceneDepth();
        glDepthMask(GL_TRUE);
        glClearDepth(1.0);
        glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        drawLevelPass(*s.hudLevel, s.hudView, DrawDumpPass::Hud);
        if (s.hudOverlay) drawLevelPass(*s.hudOverlay, s.hudView, DrawDumpPass::HudOverlay);
        s.hudOverlay = nullptr;
        // a scene entity drawn over the HUD (a freeze screen's FreezeEntity: System Cracker's ship over HACK COMPLETE's
        // swirl, with its muzzle flashes): the frame's bloom runs once more over the picture, after the HUD's 3D draws
        // and before its 2D text (RPCS3 scN_rsxwin: draws 255..258 repeat the level bloom 220..223 -- BloomCopyThreshold
        // vThreshold 0.000984, GuassianBlur11 H + V, BloomApply vAlpha.w 1/12 -- over the swirl, the ship and the flash
        // sprites; the glow round the ship's outlines and the flash's halo)
        bool hudBloom = false;
        if (s.options.post && s.settings.bloom.enable)
            for (const InstanceState& in : s.hudLevel->instances)
                if (in.visible && in.lightFromScene && in.renderPass == kHudRenderPass) {
                    hudBloom = true;
                    break;
                }
        s.hudTris.clear();
        s.hudLevel = nullptr;
        if (hudBloom) {
            // (the target the HUD drew into: the window-sized picture, or the one holding `final`)
            const Target& src = s.scaled ? s.native : final == s.fx[0].colour ? s.fx[0] : final == s.fx[1].colour ? s.fx[1] : s.scene;
            const LevelSettings& B = s.settings;
            const int qw = std::max(1, src.w / 4), qh = std::max(1, src.h / 4);
            auto& quarter = s.scaled ? s.hudQuarter : s.quarter;
            makeTarget(quarter[0], qw, qh, false);
            makeTarget(quarter[1], qw, qh, false);
            makeTarget(s.hudBloom, src.w, src.h, false);
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_CULL_FACE);
            glDisable(GL_BLEND);
            glDisable(GL_STENCIL_TEST);
            glBindVertexArray(s.emptyVao);
            const float thr[4]{B.bloom.threshold[0] / 255.0f, B.bloom.threshold[1] / 255.0f, B.bloom.threshold[2] / 255.0f, 0};
            const float a[4]{std::clamp(B.bloom.intensity / 6.0f * 0.25f, 0.0f, 1.0f), 0, 0, 0};
            pass(fx(1), quarter[0], final, 0, thr);
            pass(fx(2), quarter[1], quarter[0].colour);
            pass(fx(3), quarter[0], quarter[1].colour);
            if (pass(fx(4), s.hudBloom, final, quarter[0].colour, a)) pass(GetPostProgram("post.vert", "post_copy.frag"), src, s.hudBloom.colour);
            final = src.colour;
        }
        s.target = &s.scene;
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glBindVertexArray(s.emptyVao);
    }
    s.offscreen.clear();   // (asked for each frame: none left over from a frame without a HUD pass)
    static const bool eagerReadback = [] { const char* e = std::getenv("BENTLEY_AGL_READBACK"); return e && *e == '1'; }();
    int winW = 0, winH = 0, winX = 0, winY = 0;
    if (present && window) windowArea(window, &winX, &winY, &winW, &winH);
    const bool region = s.region[2] > 0 && s.region[3] > 0;
    // (tile GPUs: the AA pass draws straight into the window: no full-size target written, read again and copied;
    // the frame's picture then is not kept for ReadPixels: FrameOptions::keepPicture)
    bool presented = false;
    if (s.options.antiAlias == AntiAlias::Morphological && !s.scaled) {
        // our morphological AA (the original's MLAA runs last, on the finished picture; scaled: before the upscale)
        if (tilerPaths() && present && window && !region && winW == s.width && winH == s.height && !s.options.keepPicture && !eagerReadback) {
            Target win;
            win.fbo = 0, win.w = winW, win.h = winH;
            presented = antiAlias(win, final);
        }
        if (!presented) {
            makeTarget(s.bright, s.width, s.height, false);
            if (antiAlias(s.bright, final)) final = s.bright.colour;
        }
    }
    // the picture for ReadPixels (the screenshot of the frame as presented): read when asked (the viewer's shots), not
    // every frame: a full-size glReadPixels a frame waited for the GPU to finish the frame and copied the whole picture
    // to memory (3120 x 1440: 18 MB a frame on the phone; RENDER.md "Mobile / tile GPUs"). The texture keeps the picture
    // until the next frame draws. (BENTLEY_AGL_READBACK=1: every frame, as before, for measurements.)
    s.lastFinal = presented ? 0 : final, s.lastW = s.scaled ? s.outW : s.width, s.lastH = s.scaled ? s.outH : s.height;
    s.lastFrame.clear();
    if (eagerReadback) readLastFrame();
    if (present && window && presented) {
        if (swap) applyOutputGamma(window), cane::gl::SwapBuffers(window), s.gammaDone = false;
    } else if (present && window) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        const int width = fitPicture ? std::min(winW, s.outW) : winW;
        const int height = fitPicture ? std::min(winH, s.outH) : winH;
        if ((width != winW || height != winH) && !region) {
            glDisable(GL_SCISSOR_TEST);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
        }
        if (region) glDisable(GL_SCISSOR_TEST), glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glViewport(winX + (winW - width) / 2, winY + (winH - height) / 2, width, height);
        const Program* copy = GetPostProgram("post.vert", "post_copy.frag");
        if (copy) {
            glUseProgram(copy->id);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, final);
            glBindSampler(0, s.linearClamp);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        if (swap) applyOutputGamma(window), cane::gl::SwapBuffers(window), s.gammaDone = false;
    }
    if (dump) std::fputs("]}\n", dump.get());
    glBindVertexArray(0);
    // (queued triangles a frame did not draw: a frame without the scene / HUD pass kept them for good before, and their
    // texture ids could outlive their level)
    DiscardQueued();
}

void DiscardQueued() {
    s.worldTris.clear();
    s.sparkTrail.v.clear();
    s.hudTris.clear();
    s.lateTris.clear();
    s.projectors.clear();
}

// ---------------------------------------------------------------- the GPU objects' book-keeping (GpuMemory)
namespace {
std::map<uint64_t, size_t>& gpuObjects() {
    static std::map<uint64_t, size_t> m;   // (kind << 32 | id) -> bytes
    return m;
}
}  // namespace
void GpuTrack(GpuKind kind, GLuint id, size_t bytes) {
    if (id) gpuObjects()[uint64_t(kind) << 32 | id] = bytes;
}
void GpuUntrack(GpuKind kind, GLuint id) { gpuObjects().erase(uint64_t(kind) << 32 | id); }
GpuObjects GpuMemory() {
    GpuObjects o;
    for (const auto& [key, bytes] : gpuObjects())
        switch (GpuKind(key >> 32)) {
        case GpuKind::Texture: ++o.textures, o.textureBytes += bytes; break;
        case GpuKind::Buffer: ++o.buffers, o.bufferBytes += bytes; break;
        case GpuKind::VertexArray: ++o.vertexArrays; break;
        case GpuKind::Framebuffer: ++o.framebuffers; break;
        case GpuKind::Renderbuffer: ++o.textures, o.textureBytes += bytes; break;
        }
    o.queuedTriangleSets = s.worldTris.size() + s.hudTris.size() + s.lateTris.size() + !s.sparkTrail.v.empty();
    return o;
}

// ---------------------------------------------------------------- 2D (RENDER_API.md "2D")
namespace {
// the 1280x720 space letterboxed into the window's framebuffer
void viewport2d(GLFWwindow* w, int* fbw, int* fbh) {
    int ox = 0, oy = 0;
    windowArea(w, &ox, &oy, fbw, fbh);
    if (s.picture2dWidth > 0 && s.picture2dHeight > 0) {
        const int width = std::min(*fbw, s.picture2dWidth);
        const int height = std::min(*fbh, s.picture2dHeight);
        glViewport(ox + (*fbw - width) / 2, oy + (*fbh - height) / 2, width, height);
        return;
    }
    int vw = *fbw, vh = *fbw * 9 / 16;
    if (vh > *fbh) vh = *fbh, vw = *fbh * 16 / 9;
    // (Set2DScale: the 16:9 area grown by the scale, at most the window)
    vw = std::min(*fbw, int(float(vw) * s.scale2d[0] + 0.5f)), vh = std::min(*fbh, int(float(vh) * s.scale2d[1] + 0.5f));
    glViewport(ox + (*fbw - vw) / 2, oy + (*fbh - vh) / 2, vw, vh);
}
}  // namespace

bool IsVulkan() { return s.vulkan; }

void Set2DScale(float sx, float sy) { s.scale2d[0] = std::max(1.0f, sx), s.scale2d[1] = std::max(1.0f, sy); }

Texture2D CreateTexture2D(int width, int height, const uint8_t* rgba) {
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, width, height);
    GpuTrack(GpuKind::Texture, t, size_t(width) * size_t(height) * 4);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}
void DestroyTexture2D(Texture2D t) {
    if (t) GpuUntrack(GpuKind::Texture, t), glDeleteTextures(1, &t);
}
void Begin2D(GLFWwindow* window, int pictureWidth, int pictureHeight) {
    s.window2d = window;
    s.picture2dWidth = pictureWidth;
    s.picture2dHeight = pictureHeight;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    int fw = 0, fh = 0;
    viewport2d(window, &fw, &fh);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);
    glDepthMask(GL_FALSE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}
void SetWindowRegion(int x, int y, int w, int h) {
    s.region[0] = x, s.region[1] = y, s.region[2] = std::max(0, w), s.region[3] = std::max(0, h);
}
void Clear2D(const uint8_t c[4]) {
    if (!s.window2d) return;
    int fw = 0, fh = 0, ox = 0, oy = 0;
    windowArea(s.window2d, &ox, &oy, &fw, &fh);
    const bool region = s.region[2] > 0 && s.region[3] > 0;
    if (region) glEnable(GL_SCISSOR_TEST), glScissor(ox, oy, fw, fh);
    else glDisable(GL_SCISSOR_TEST);
    glViewport(ox, oy, fw, fh);
    glClearColor(0, 0, 0, 1);   // (the letterbox)
    glClear(GL_COLOR_BUFFER_BIT);
    viewport2d(s.window2d, &fw, &fh);
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    glEnable(GL_SCISSOR_TEST);
    glScissor(vp[0], vp[1], vp[2], vp[3]);
    glClearColor(c[0] / 255.f, c[1] / 255.f, c[2] / 255.f, c[3] / 255.f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
}
void Draw2D(Texture2D t, const Vertex2D* v, int count, int blend) {
    if (count <= 0) return;
    const Program* p = GetPostProgram("ui2d.vert", "ui2d.frag");
    if (!p) return;
    if (!s.vao2d) {
        glGenVertexArrays(1, &s.vao2d); GpuTrack(GpuKind::VertexArray, s.vao2d, 0);
        glGenBuffers(1, &s.vbo2d);
        glBindVertexArray(s.vao2d);
        glBindBuffer(GL_ARRAY_BUFFER, s.vbo2d);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex2D), reinterpret_cast<void*>(0));
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex2D), reinterpret_cast<void*>(8));
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vertex2D), reinterpret_cast<void*>(16));
        glEnableVertexAttribArray(0), glEnableVertexAttribArray(1), glEnableVertexAttribArray(2);
    }
    glUseProgram(p->id);
    // the 2D space's scale (Set2DScale): the viewport is the grown area, 1280x720 in its centre
    const GLint scale = glGetUniformLocation(p->id, "uScale");
    if (scale >= 0) glUniform2f(scale, s.scale2d[0], s.scale2d[1]);
    glBindVertexArray(s.vao2d);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, t ? t : s.whiteTex);
    glBindSampler(0, s.linearClamp);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, blend == 1 ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    glBindBuffer(GL_ARRAY_BUFFER, s.vbo2d);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(sizeof(Vertex2D) * size_t(count)), v, GL_STREAM_DRAW);
    GpuTrack(GpuKind::Buffer, s.vbo2d, sizeof(Vertex2D) * size_t(count));
    glDrawArrays(GL_TRIANGLES, 0, count);
    glBindVertexArray(0);
}
void Present(GLFWwindow* window) {
    applyOutputGamma(window);
    cane::gl::SwapBuffers(window);
    s.gammaDone = false;
}
void SetSwapInterval(int interval) { cane::gl::SwapInterval(interval); }
bool Read2D(GLFWwindow* window, int* width, int* height, std::string* rgb) {
    applyOutputGamma(window);   // (the picture as it is shown: the Brightness's gamma in it)
    glfwGetFramebufferSize(window, width, height);
    std::vector<uint8_t> tmp(size_t(*width) * size_t(*height) * 4);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, *width, *height, GL_RGBA, GL_UNSIGNED_BYTE, tmp.data());
    rgb->resize(size_t(*width) * size_t(*height) * 3);
    for (int y = 0; y < *height; ++y)
        for (int x = 0; x < *width; ++x) {
            const uint8_t* src = &tmp[(size_t(*height - 1 - y) * size_t(*width) + size_t(x)) * 4];
            char* dst = &(*rgb)[(size_t(y) * size_t(*width) + size_t(x)) * 3];
            dst[0] = char(src[0]), dst[1] = char(src[1]), dst[2] = char(src[2]);
        }
    return true;
}

bool ReadPixels(std::vector<uint8_t>& rgba, int& width, int& height) {
    if (s.lastFrame.empty()) readLastFrame();
    if (s.lastFrame.empty()) return false;
    rgba = s.lastFrame, width = s.lastW, height = s.lastH;
    return true;
}

}  // namespace agl
