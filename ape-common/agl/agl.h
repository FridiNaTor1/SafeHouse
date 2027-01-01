#pragma once
// Agl: the Hackpack's render layer (Sanzaru's "Agl", the PS3 executable's 0x3b5000-0x474000 render code and the
// material / shader tables 0x474000-0x4ad100), ported onto the shared cane renderer (platform/vulkan's OpenGL on
// Vulkan, or OpenGL 4.3). Bentley-Release/notes/RENDER.md describes the frame and every shader family;
// RENDER_API.md is the contract with the engine (hp-engine).
#include "../spline.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct GLFWwindow;
struct GLFWmonitor;
namespace hp { struct Level; }

namespace agl {
struct InstanceState;

// column-major 4x4 (OpenGL order); the original keeps row vectors for the RSX constants (gModelViewProj rows), which
// the draw records store as rows of the same matrix
struct Mat4 {
    std::array<float, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float& at(int row, int col) { return m[size_t(col * 4 + row)]; }
    float at(int row, int col) const { return m[size_t(col * 4 + row)]; }
    static Mat4 identity() { return {}; }
    Mat4 operator*(const Mat4& b) const;
    Mat4 inverseAffine() const;
    Mat4 inverse() const;
    std::array<float, 3> point(const std::array<float, 3>& p) const;
    std::array<float, 3> dir(const std::array<float, 3>& d) const;
};

// A cooked SPIS path sampled with the original runtime spline parameter.
using SceneSpline = ape::Spline;

SceneSpline LoadSceneSpline(const hp::Level& scene, uint32_t name);

// The camera as the game sends it: the view matrix (world -> camera; the camera looks down -Z, OpenGL style once
// converted, RENDER.md "Camera") and the projection's parameters.
struct View {
    Mat4 view;
    float fovY = 45.0f;   // degrees, vertical
    float nearZ = 0.1f, farZ = 1000.0f;
    float aspect = 16.0f / 9.0f;
    // the original's projection matrix as sent (rows), when known (a reference dump): used instead of fovY/near/far
    bool hasProjection = false;
    Mat4 projection;
};

struct LoadOptions {
    bool entityOwned = false;   // also show the instances entities own (flag 0x400: prefabs, menus, enemies)
    std::string onlyGeom;       // just this geometry definition, once, at the origin
    bool extendedWaterMaterials = false;   // bind the extended v4 water parameter block
    bool transposeEnvMapBasis = false;     // upload object-to-camera columns for environment reflections
    bool sortHudBackToFront = false;       // sort HUD meshes by depth plus the authored sort offset
    bool instanceYawFacing = false;        // (Sly 4) GINS facing mode 2: the instance turned about the vertical to the camera
    // instance name hashes (prefab roots): the models placed under them keep their LOD 0 vertices (Model::cpu)
    std::vector<uint32_t> keepVerticesUnder;
};

class Level;

// ---------------------------------------------------------------- the renderer
struct WindowOptions {
    int width = 1280, height = 720;
    bool visible = true;
    const char* title = "Bentley's Hackpack";
    GLFWmonitor* monitor = nullptr;   // fullscreen on this monitor
    bool decorated = true;            // false: borderless
    // Vulkan (the shared cane layer) needs every program compiled at build time (the families, the post chain and the
    // 2D are); false: OpenGL 4.3 only
    bool allowVulkan = true;
    const char* rendererEnvironment = "BENTLEY_RENDERER";
    const char* version = "bentley dev";
    int renderer = 0;                 // Settings.ini [Graphics] Renderer: 0 Auto, 1 Vulkan, 2 OpenGL (BENTLEY_RENDERER wins)
};
// The game's window and its renderer: Vulkan (Auto, BENTLEY_RENDERER=vulkan|opengl) or OpenGL 4.3 core; the context
// is current on the calling thread and glad is loaded.
GLFWwindow* OpenWindow(const WindowOptions& options);
GLFWwindow* OpenWindow(int width, int height, bool visible, const char* title);
bool Init();
// Release levels and caller-owned textures first. Call while the context is current.
void Shutdown();
const char* BackendName();

std::unique_ptr<Level> LoadLevel(const std::vector<uint8_t>& cooked, const LoadOptions& options, std::string* error);

// What the last LoadLevel cost (developers: --bench-load, notes/FORMATS.md "Native render data"): the phases in ms
// and what went to the GPU.
struct LoadStats {
    double readMs = 0;       // the level's bytes from the install
    double parseMs = 0;      // the chunk tree / the native scene table
    double sceneMs = 0;      // scene records + mesh decoding (before the uploads)
    double texturesMs = 0, materialsMs = 0, geometryMs = 0, placeMs = 0;   // the uploads; instances / lights / cameras
    double totalMs = 0;
    double uploadMs = 0;                  // (inside the above: the GL upload calls)
    double fetchMs = 0, packMs = 0;       // (inside the above: reading textures / mesh buffers from the install; packing vertices)
    size_t levelBytes = 0;   // the level's bytes kept in memory
    size_t textureBytes = 0, vertexBytes = 0, indexBytes = 0;   // uploaded (as given to GL)
    int textures = 0, compressedTextures = 0, prims = 0, instances = 0;
};
const LoadStats& LastLoadStats();
// A text description of a loaded level's draw input (textures, materials and their state, prims with hashes of the
// vertex / index data as uploaded, models, instances, lights, emitters, cameras, the environment): equal files = the
// same draw input. Texture contents are not hashed (their upload form is the backend's).
bool DumpLevel(const Level& level, const std::string& path);

// The level's post / shadow / camera settings (Scripts/Levels/<path>/Levels.xmb <Level>: the LevelData.Level.* blocks
// the level loader's callbacks read, 0x3b8840 Bloom, 0x3b8f60 Shadow, ...). Every effect is off unless the level turns
// it on (Bentley's Arcade: all off). RENDER.md "Post".
struct LevelSettings {
    struct Bloom { bool enable = false; float threshold[3]{0.25f, 0.25f, 0.25f}; float intensity = 1; } bloom;
    struct Dof { bool enable = false; int passes = 4; float start = 30, range = 40, intensity = 1; } dof;
    struct Desaturation { bool enable = false; float tint[3]{1, 1, 1}; float intensity = 0; } desaturation;
    struct RadialBlur { bool enable = false; int times = 3; float alphaStart = 0.9f, uvIncrement = 0.01f; } radialBlur;
    struct Blur { bool enable = false; int passes = 4; float intensity = 1; } blur;
    struct Warp { bool enable = false; float tint[3]{1, 1, 1}; int gridX = 8, gridY = 8; float ampX = 0.03f, ampY = 0.03f, freqX = 0.8f, freqY = 0.8f; } warp;
    // <Shadow>: the StencilShadow settings (algorithm 0 ZPass, 1 ZFail, 2 Auto; intensity, farZCull, angle_deviation,
    // vector). The original never draws a shadow volume (no StencilShadow draw in any RSX capture): its shadows are the
    // shadow-map light C8e52b0 (RENDER.md "Shadows"), whose direction is this vector. `map`: the level draws them (the
    // hub, FrontEnd: every RSX capture of it has the two cascades; System Cracker / Spark Runner / Alter Ego have none).
    // intensity < 0: the shadow colour's alpha from the level (STATIC_EnvProps); >= 0 (the viewer's --shadow-intensity)
    // overrides it.
    struct Shadow {
        bool enable = false, map = false;
        int algorithm = 1;
        float intensity = -1, farZCull = 10, angleDeviation = 0;
        float vector[3]{0, -1, 0};
    } shadow;
    bool hasCamera = false;
    // <Camera color>: the scene's clear colour (System Cracker #0a111a: the capture's CLEAR_SURFACE 0xff0a111a)
    float fov = 55, nearZ = 1, farZ = 1000, clear[4]{0, 0, 0, 0};
    float textureGamma = 2.0f;
    // the additive particle mask (FUN_003e3350, RENDER.md "The additive mask"): the level's LevelParams h_b6bfa0be
    // (GameApp +0x128764 +0x541f8 bit 5 -> DAT_00ed585a); every minigame and the FrontEnd set it
    bool additiveMask = false;
    // Use a separate half-resolution depth and colour target for the single-layer particle mask.
    bool halfResolutionAdditiveMask = false;
    // the level has STATIC_EnvProps (SetLevelSettings fills it): FUN_003ba858 then turns the frame's Bloom off with
    // intensity 0, so the mask is added without its bloom (the arcade's capture: draw 1052, no blur before it)
    bool envProps = false;
};
void SetLevelSettings(Level& level, const LevelSettings& settings);
// The game's screen effects over the level's (GameApp's pause-screen blur and colour fades, game/screenfx.cpp): a blur
// of the picture (intensity 0..1, passes) and a desaturation (amount 0..1 towards luma x tint), drawn in the post chain
// in place of the level's own Blur / Desaturation while on.
struct ScreenFx {
    float blur = 0;
    int blurPasses = 1;
    bool desatOn = false;
    float desat = 0, tint[3]{1, 1, 1};
};
void SetScreenFx(const ScreenFx& fx);
// Sly 4's dark screen (the directors' h_7de1df64 -> Game.DarkScreen.Enabled / Distance / Ramp / MinValue, drawn by
// FUN_00466228 over the scene with the depth buffer: the IGCs' night silhouettes): each pixel's colour x
// mix(minValue, 1, saturate((view depth - distance) / ramp)), so what is nearer than `distance` goes dark. Off by default.
void SetDarkScreen(bool on, float distance = 0, float ramp = 1, float minValue = 1);
// Sly 4's radial warp (the directors' h_efe548e4 TurnOnWarpEffect, FUN_000722fc -> FUN_0042a248's 16 slots; drawn by
// FUN_00429950 / its callback FUN_00429c60 through the list FUN_00466594 runs after the dark screen, before the post
// chain): a 32 x 18 grid (FUN_00428b74) on the clip-z 0.5 plane of a fixed projection (FUN_004294f8 -> FUN_0056a280:
// fov 60 degrees, the screen's aspect, near 0.1, far 50: view depth kRadialWarpDepth), its UVs the undisplaced screen.
// Each warp in turn moves every vertex along view +z by the smoothstep falloff (FUN_004a6c18: 1 - 3f^2 + 2f^3, f =
// distance / radius) x disp (FUN_004288c8), the distance taken from the vertex (as moved so far) to `centre` (view
// space, on that plane): the projected grid bulges / pinches about the screen's centre. Opaque over the frame, textured
// with the frame itself. Empty (the default): no pass.
inline constexpr float kRadialWarpDepth = 2.0f * 0.1f * 50.0f / (0.1f + 50.0f);   // (n f / (0.5 (n + f)): 0.1996)
struct RadialWarp { float centre[3]{0, 0, -kRadialWarpDepth}; float radius = 2, disp = 0; };
void SetRadialWarps(const std::vector<RadialWarp>& warps);
// Sly 4 draws the cel outlines inside the scene pass, after the geometry and before the particles (RPCS3: the fireball's
// smoke covers El Jefe's outlines, and the dark screen darkens them); the Hackpack's original draws them after the post
// chain (its RSX captures). Off by default.
void SetOutlinesInScene(bool on);
// A light projector (Sly 4's Projector component; the original's ProjTxr_Deferred draws, FUN_00575560 /
// FUN_00573680): for the next frame, every scene pixel inside the light's frustum (lightViewProj, OpenGL clip space)
// gets texture x colour (RGBA) at its projected point, alpha blended (SRC_ALPHA / ONE_MINUS_SRC_ALPHA) over the scene
// after its deferred shadows and before the world triangles. depthFade: the ProjTxr_Deferred variant's near / far
// fade in the light's [0, 1] depth (both 0: ProjTxr_Deferred_NF, no fade). The colour's alpha is multiplied by the
// camera fade 1 - saturate((the view depth of `centre` - cullDist) / cullRange) (FUN_005ac8c0; cullRange <= 0: none);
// a projector faded to 0 is skipped.
// Drops what the game queued for the next frame (world / HUD / late triangles, the spark trail, the projectors) without
// drawing it: a frame that is not drawn (EndFrame does the same after drawing; Sly 4's SLY4_DRAW_EVERY test frames).
void DiscardQueued();
struct ProjectorFade {
    float depthFade[2]{0, 0};
    float centre[3]{0, 0, 0};
    float cullDist = 0, cullRange = 0;
};
void ProjectLight(const Level& level, const std::string& texture, const Mat4& lightViewProj, const float colour[4],
                  const ProjectorFade& fade);
// System Cracker's three render layers (SystemCracker_CreateLayers 0x2bc560, set up each frame by FUN_002bcfa8; RENDER.md
// "Scene layers"): the scene is drawn twice, the TopLayer (the camera's near .. topFar = the depth of field's start + 12)
// into a texture cleared to transparent black with a depth plane 60 m below the camera, then the BottomLayer
// (bottomNear = the start + range .. the camera's far)
// into the frame with the level's depth of field and desaturation (no bloom); the CompLayer then lays the TopLayer over
// it (ONE, ONE_MINUS_SRC_ALPHA) and runs the level's bloom. Stays on until switched off.
void SetSceneLayers(bool on, float topFar = 0, float bottomNear = 0);

// Developers' render switches (the game's debug menu, Render page; the environment gives their start values):
// lod0 (BENTLEY_AGL_LOD0: always LOD 0), pvsOff (BENTLEY_AGL_CULL=0: no PVS region culling), faceCullOff
// (BENTLEY_AGL_NOCULL: no back-face culling), maskOff (BENTLEY_AGL_MASK=0: no additive mask), layersOff
// (BENTLEY_SC_LAYERS=0: System Cracker's two scene layers drawn as one)
struct DebugFlags {
    bool lod0 = false, pvsOff = false, faceCullOff = false, maskOff = false, layersOff = false;
};
DebugFlags& Debug();

// Anti-aliasing: the original runs Edge's SPU MLAA on every frame (SCE code we do not ship); ours is our own
// morphological pass (agl_frame.cpp, shaders/post_aa.frag): edges found on the picture's luma, their run lengths and end
// shapes searched along the edge, each pixel blended with its neighbour across by the covered area. Settings.ini
// [Graphics] Edge Smoothing = Morphological (default, the original's look) | Off.
enum class AntiAlias : uint8_t { Off = 0, Morphological = 1 };
// the game's choice (Settings.ini, main.cpp): the default of every FrameOptions
void SetDefaultAntiAlias(AntiAlias mode);
// the engine's default texture 3 (MEM:Falloff.Bmp, RGBA rows top first): SlyCharacter2 / FakeFur's falloff ramp where
// the material has none; without it those draws use white (an install from before it was extracted)
void SetDefaultFalloff(int width, int height, const uint8_t* rgba);
AntiAlias DefaultAntiAlias();
// "Morphological" / "Off" (Settings.ini's values; anything else: Morphological)
AntiAlias AntiAliasFromName(const std::string& name);

// The PC display options (Settings.ini, Sly 2's keys and behaviour; RENDER.md "Internal resolution, upscaling, MSAA",
// notes/QOL.md): applied from the next BeginFrame.
// - the scene's size: [Graphics] Internal Resolution (the 3D scene's height, 0 = the window's; the width follows the
//   window's shape) or, while [Display] Upscaling is on, AMD FSR 1's preset (Ultra Quality 77 %, Quality 67 %, Balanced
//   59 %, Performance 50 % of each side); the scene and the level's post chain run at that size, then the picture is
//   scaled to the window (FSR 1: EASU + RCAS with the sharpness; else bilinear) and the HUD's 3D pass is drawn over it at
//   the window's size (the 2D GUI is the window's anyway). Edge Smoothing then runs on the scene's picture before the
//   upscale (FSR wants an anti-aliased input). Native and upscaling off: the frame as before.
// - [Graphics] Anti-Aliasing: MSAA with 2 / 4 / 8 / 16 samples (at most the GPU's) for the scene's geometry passes (both
//   of System Cracker's layers, the shadow volumes, the additive mask, the god rays' sky, the cel outlines and late
//   triangles), resolved where the post chain reads the picture or its depth; tile GPUs (Vulkan with
//   VK_EXT_multisampled_render_to_single_sampled) draw the targets themselves multisampled and resolve on the tile.
struct DisplayOptions {
    int internalHeight = 0;     // [Graphics] Internal Resolution: 0 native, else the scene's height (360 .. 2160)
    bool upscale = false;       // [Display] Upscaling (FSR 1), off by default (the user's decision, as Sly 2)
    int upscalePreset = 1;      // [Display] Upscaling Preset: 0 Ultra Quality, 1 Quality, 2 Balanced, 3 Performance
    int upscaleSharpness = 80;  // [Display] Upscaling Sharpness, 0 .. 100 %
    int msaa = 0;               // [Graphics] Anti-Aliasing: 0 off, 2 / 4 / 8 / 16 samples
};
void SetDisplayOptions(const DisplayOptions& options);
const DisplayOptions& GetDisplayOptions();
// the scene's size for a window of outW x outH under the current options (the FSR preset's or the internal height's)
void RenderSize(int outW, int outH, int* w, int* h);
// the samples MSAA uses (the option clamped to the GPU's maximum; 0: off); valid once the window is open
int MsaaSamples();
// FSR 1's render scale per axis for a preset (1.3, 1.5, 1.7, 2.0)
float FsrScale(int preset);
// The game's Brightness (Options > Game, Settings.ini [Graphics] Brightness 0..100, default 50): the original sets the
// video output's gamma, cellVideoOutSetGamma((1 - b) x 0.4 + 0.8); ours raises the whole window (3D, HUD and 2D menus)
// to that power just before it is shown or read back (agl::Present, EndFrame's swap, Read2D). b in 0..1.
void SetBrightness(float b);
float OutputGamma();

struct FrameOptions {
    bool post = true;          // the post chain (the level's effects); off: the scene as drawn
    int lightingMode = -1;     // the render context's lighting level (RENDER.md): -1 = the game's
    bool wireframe = false;
    AntiAlias antiAlias = DefaultAntiAlias();
    bool shadows = true;       // the level's shadows (the shadow-map light's cascades)
    bool particles = true;     // the level's static emitters
    bool godRays = true;       // the level's god rays (STATIC_LightRays; with the post chain)
    bool keepPicture = false;  // ReadPixels will be asked for this frame (the viewer's shots): keep the finished picture
                               // in a texture (else the tile GPUs' path draws the AA pass straight into the window)
};
// The level's own motion for one frame of dt seconds (RENDER.md "UV animation", "Particles"): the materials' UV
// animations (MTLC: scrolling, flipbooks, the neon signs' pulses) of the materials drawn since the last call, and the
// visible emitters' particles (spawned, moved, aged). The engine calls it once per game frame; the viewer per frame.
void Advance(Level& level, float dt);
// (developers: the perf traces) the level's emitters, those stepped last frame (visible and listed) and their particles
struct ParticleCount { size_t emitters = 0, stepped = 0, particles = 0; };
ParticleCount CountParticles(const Level& level);
// the random numbers the materials' animation delays draw (the original: the game's generator, 0xf95690;
// ape::GameRng().Unit()); default: agl's own
void SetMaterialRandom(float (*unit)());
// the procedural motion (rotation / position offset in its own frame) of a level instance this frame: the engine
// multiplies an entity part's transform by its template's (the System Cracker's gems, mines, holograms); false: none
bool ProceduralMotion(const Level& level, int instance, Mat4& local);
// Start the live clone from its placed source's evaluated pose and return its first local transform.
bool AdoptProceduralMotion(Level& level, int instance, Mat4& local);

void BeginFrame(int width, int height, const FrameOptions& options = {});
// the level's scene (every visible instance but the HUD geometries)
void DrawLevel(const Level& level, const View& view);
enum class DrawDumpPass { Scene, Hud, HudOverlay };
// Write one JSON draw list when the selected pass next runs. An empty path cancels the request.
// Scene uses DrawLevel; Hud and HudOverlay use the respective layers drawn during EndFrame.
void RequestDrawDump(const std::string& path, DrawDumpPass pass = DrawDumpPass::Scene);
// Write the shared fullscreen effect submissions from the next EndFrame, including input texture IDs,
// target sizes and supplied uniforms. An empty path cancels the request.
void RequestPostDump(const std::string& path);
// The HUD's 3D pass (the original's "HUD_3D" render target: GameApp's HUD camera, UI.3D.FOV / CameraPos /
// CameraTarget): the level's renderPass 0x20 instances (the GUI's STATIC_* HUD prefabs: the title logo, the button
// lozenges, the menu frames ...) drawn by EndFrame after the scene's post chain, over the picture with their own depth,
// lit by their own lights (the UI light group), no fog. Called between DrawLevel and EndFrame; once per frame.
void DrawHud(const Level& level, const View& hudView);
void DrawHudOverlay(const Level& level);
// Textured triangles of the HUD's 3D pass drawn before its geometries (the HUD menus' background, C8e0f88's
// FUN_002941a8: a fan of the menu's four corner points around their centre, PauseMenuLozengeBG_C tiled over it):
// positions in the HUD's space (DrawHud's camera), a texture of the level by its name (repeating), alpha blended.
// Queued until the frame's EndFrame.
struct HudVertex {
    float x, y, z, u, v;
    uint8_t r, g, b, a;
};
// (clamp: the texture clamped to its edges instead of repeating: Sly 4's map, its texture's wrap set to 3 / 3)
// (depthWrite false: tested against the depth but not written, a material's depth-write off)
void HudTriangles(const Level& level, const std::string& texture, const HudVertex* v, int count, bool clamp = false, bool depthWrite = true);
// a texture of the level by its name (the TEXR names, with or without .tga), as the GL texture name the 2D pass draws
// with (gui::Renderer().WrapGlTexture); 0 when the level has none of that name (the touch controls' art, game/touch.cpp)
unsigned LevelTexture(const Level& level, const std::string& texture);
// Textured triangles in the scene (world space), drawn after the particles with the depth test, optional depth write,
// alpha (additive: SRC_ALPHA + ONE) blended; a texture of the level by its name (repeating); the vertices' colours
// multiply it. Used by the FXTrail action's ribbons ("#xxxxxxxx": a texture by its name's hash).
// Queued for the next DrawLevel.
void WorldTriangles(const Level& level, const std::string& texture, const HudVertex* v, int count, bool additive, bool depthWrite = false);
// FXTrail strips use a clamped texture, depth testing and no depth writes.
void WorldTrailStrip(const Level& level, const std::string& texture, const HudVertex* v, int count, bool additive);
// Spark Runner's repeating, depth-writing additive strip. It draws over the additive mask before depth of field.
void SparkTrail(const Level& level, const std::string& texture, const HudVertex* v, int count);
// Triangles in the scene (world space) drawn by EndFrame after the post chain (before the HUD's 3D pass) over the
// scene's depth: depth test LESS, the depth written when depthWrite, alpha blended (SRC_ALPHA, ONE_MINUS_SRC_ALPHA),
// the vertices' colours x the texture (empty: white). Alter Ego's MetaBlobs (FUN_002dbe98's three fans per blob, after
// the bloom in the RSX capture). Queued until the next EndFrame (cleared there).
void WorldTrianglesLate(const Level& level, const std::string& texture, const HudVertex* v, int count, bool depthWrite);
// present: the picture into the window; swap: then flip (false: the engine draws its 2D over it first, then Present)
void EndFrame(GLFWwindow* window, bool present = true, bool swap = true, bool fitPicture = false);
bool ReadPixels(std::vector<uint8_t>& rgba, int& width, int& height);   // the last frame's picture (top row first)

// one more instance of a geometry definition of the level (by name), at a position with a yaw (degrees, about +y);
// the level must have been loaded with LoadOptions::entityOwned or have the model in its static scene
// shade: the characters' ambient cube scale (0..255, the game's entity word; 127 by default)
bool PlaceModel(Level& level, const std::string& geomName, float x, float y, float z, float yawDegrees, int shade = 127);

// ---------------------------------------------------------------- 2D (the engine's render2d: loading screen, GUI)
// Textured triangles in the PS3's 1280x720 GUI space, letterboxed 16:9 into the window, drawn straight to the window
// (OpenGL or Vulkan: the programs are compiled with the families, shaders/ui2d.*). blend 0: alpha, 1: additive.
using Texture2D = uint32_t;   // 0 = white
struct Vertex2D {
    float x, y, u, v;
    uint8_t r, g, b, a;
};
Texture2D CreateTexture2D(int width, int height, const uint8_t* rgba);   // RGBA8, rows top to bottom
void DestroyTexture2D(Texture2D t);
void Begin2D(GLFWwindow* window, int pictureWidth = 0, int pictureHeight = 0);                // the window's back buffer, the 1280x720 space letterboxed
// the 2D space on a window that is not 16:9: (1, 1) letterboxes 1280x720 (the default, the full-screen pictures);
// (sx, sy) >= 1 maps 1280 x sx by 720 x sy GUI pixels onto the whole window, the 1280x720 area in its centre (the GUI
// pass: the 3D HUD's texts follow the HUD camera to the window's edges). Applies to the next Begin2D.
void Set2DScale(float sx, float sy);
// The part of the window the next frames and 2D passes go to (window pixels, the origin at the top left; w <= 0: the
// whole window, the default): EndFrame's present scales the frame's picture into it (nothing outside it is touched),
// Begin2D's 1280x720 space is fitted into it as into a window of that size, Clear2D clears only it. A picture made of
// several views draws them one after another this way.
void SetWindowRegion(int x, int y, int w, int h);
void Clear2D(const uint8_t rgba[4]);              // black letterbox, the colour inside
void Draw2D(Texture2D t, const Vertex2D* v, int count, int blend);
void Present(GLFWwindow* window);
void SetSwapInterval(int interval);
bool Read2D(GLFWwindow* window, int* width, int* height, std::string* rgb);   // the back buffer, RGB, top row first
bool IsVulkan();

// The GPU objects agl holds (developers: --leak-check, notes/ENGINE.md "Resource lifetime / leak check"): every live
// texture / buffer / vertex array / framebuffer agl made and the bytes given to GL for it (the streamed buffers: their
// current size), plus the triangles queued for the next frame (WorldTriangles / HudTriangles)
struct GpuObjects {
    size_t textures = 0, textureBytes = 0, buffers = 0, bufferBytes = 0, vertexArrays = 0, framebuffers = 0;
    size_t queuedTriangleSets = 0;
};
GpuObjects GpuMemory();

// an instance's skinning palette (the animation's pose): count bones, each 3 rows x 4 (row-major 3x4: model-space
// animated transform x the GeomDef bind pose's inverse, the order of the mesh's blend indices). Until it is set the
// instance draws in its bind pose.
bool SetBones(Level& level, int instance, const float* rows, int count);
// a recycled instance slot (an entity removed, its slot reused for the same template): the new state, keeping the
// slot's bone palette place (SetBones would append a new palette for every reuse otherwise: Level::bones and the bone
// buffer uploaded each frame grew with every skinned spawn: hp-alterego's 2026-11-25 GTT exhaustion)
void ReuseInstance(Level& level, int slot, const InstanceState& state);

// the outline flash on a placed / level instance (by its index in the level's instances; width 0 = off): the shell
// the Outline programs draw (Entity.Character.Outline.ColorDamage / ColorPoison / ColorIce, WidthDamage)
bool SetOutline(Level& level, int instance, const float rgba[4], float width);
// the cel outline's colour on one instance (default 0x19 0x19 0x19 0xff; alpha 0: no cel outline). Sly 4: the
// character definition's OutlineColor (FUN_0011bd90, def +0xb8)
bool SetCelOutlineColour(Level& level, int instance, const uint8_t rgba[4]);

// a material's parameter words on one instance (the render material's +0x7c array as the game's components write it:
// the eye controller's 32 SlyCharacterEye words, RENDER.md "SlyCharacterEye"); materialHash: the material's name hash
bool SetMaterialWords(Level& level, int instance, uint32_t materialHash, const float* words, int count);

// a UV animation channel's value on every material an instance draws (0 u, 1 v, 2 turns), held there (the HUD
// meters' fill: C8e0e48's FUN_00286d90 writes 0.5 + 0.5 x health into the bar material's AglMaterialAnim)
bool SetMaterialUv(Level& level, int instance, int channel, float value);
// a material's diffuse colour for every instance (a director's SetColor on a <Material Name Value> object: System
// Cracker's ship lights the floor tiles green, Mat_FloorTileA #3ca046ff); materialHash: the material's name hash
bool SetMaterialColour(Level& level, uint32_t materialHash, const uint8_t rgba[4]);
// (Sly 4) offscreen views (the binocucom's speaker screens, FUN_0045a9d8 / FUN_0045a718): the instances flagged with the
// view's number (InstanceState::offscreenView, 1..kOffscreenViews) drawn with their own camera into a square target over a
// vertical gradient (bottom / top colours, RGBA 0..255, FUN_00458418), before this frame's HUD pass; the materials set
// with SetMaterialOffscreen show that picture. A view not asked for this frame keeps its last picture.
constexpr int kOffscreenViews = 4;
void DrawOffscreenView(const Level& level, int viewNumber, const View& view, int size, const uint8_t bottom[4], const uint8_t top[4]);
bool SetMaterialOffscreen(Level& level, uint32_t materialHash, int viewNumber);   // (0: its own texture again)
bool SetInstanceOffscreen(Level& level, int instance, int viewNumber);
// (Sly 4) a director Crossfade's cross-fade materials on one instance (FUN_00070bb8): every material its model draws
// gets the material `pairs` maps it to (from, to name hashes), else -- the material's shader type being keepShader (the
// eyes: h_11cccbf1 "SlyCharacterEye") -- itself, else the default material when useDefault; originalAlpha: the
// instance's own materials' alpha (0..1), the cross-fade materials drawn at 1 - originalAlpha. false (nothing set):
// a material with no cross-fade material ("Material %s has no matching cross fade material!") or none named.
struct CrossfadeSpec {
    std::vector<std::pair<uint32_t, uint32_t>> pairs;
    uint32_t defaultMaterial = 0, keepShader = 0;
    bool useDefault = false;
};
bool SetInstanceCrossfade(Level& level, int instance, const CrossfadeSpec& spec, float originalAlpha);
void ClearInstanceCrossfade(Level& level, int instance);
// A shared prop model's gvs_Color override for draws using the named diffuse texture.
bool SetPropTextureColour(Level& level, uint32_t geometryHash, uint32_t textureHash, const uint8_t rgba[4]);

}  // namespace agl
