#pragma once
// Agl internals shared by the render layer's files (not part of the engine's interface).
#include "agl.h"

#include <glad/glad.h>

#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "hackpack/hp_gltf.h"

namespace agl {

// ---------------------------------------------------------------- shader families (agl_families.cpp)
// The families the Hackpack's materials use (MTLH shaderTypeHash; FORMATS.md "Shader families"). Each is one
// hand-written GLSL program pair in Bentley-Release/shaders/ with #define permutations (RENDER.md).
enum class Family : uint8_t {
    Debug, SlyProp, SlyTerrain, SlyCharacter, SlyCharacter2, SlyCharacterCollectible, SlyCharacterEye, SlyCharacterFakeFur,
    SlyEnvMap, SlyPanorama, SlyShrub, SlyCaustics, SlyWater2, SlyScreenWarp, SlyShadowMap, SlyParticle, Count
};
const char* FamilyName(Family f);
Family FamilyOf(uint32_t shaderTypeHash);

// The RSX constant files a draw sends, as the original's programs number them: vertex registers c[0..47]
// (gModelViewProj c0-3, gmUVXForm c4-5, the family's own c6-15, gvLightData c16-27, gVecFogParams c32, eyelids
// c33-38) and fragment registers c[0..7] (gvParams c0, gObjSpcEyePos c1, gfBlendAlpha c2, the family's c3-5; the fog
// colour, fragment c32 in the original, is kept in fc[6]).
#if defined(CANE_DEKO3D)
// (bound as a uniform block, at deko3d's alignment)
struct alignas(256) DrawConstants {
#else
struct DrawConstants {
#endif
    float vc[48][4];
    float fc[8][4];
    int32_t info[4];   // x: first bone row in the bone buffer (skinned), y: flags
};
#if defined(CANE_DEKO3D)
static_assert(sizeof(DrawConstants) == 1024);
#else
static_assert(sizeof(DrawConstants) == 56 * 16 + 16, "std430 layout of AglDraw");
#endif

// A program variant: family + permutation, the defines of the GLSL files.
struct ProgramKey {
    Family family = Family::Debug;
    uint8_t lit = 0;        // 0 unlit, 1 vertex-lit (_Lit), 2 per-pixel (PP_Lit)
    uint8_t points = 0;     // point lights 0..3 (_Lit_N)
    bool spec = false, uvx = false, nrm = false, nofog = false, skin = false;
    bool operator<(const ProgramKey& o) const;
    std::string defines() const;   // "#define LIT 1\n..."
    std::string name() const;      // the original program names (vertex / fragment), for the log and RENDER.md
};

// ---------------------------------------------------------------- level resources (agl_level.cpp)
struct Texture {
    GLuint id = 0;
    uint16_t w = 0, h = 0;
    bool alpha = false;
    uint8_t levels = 1;      // mip levels
    uint32_t format = 0;     // the GTF format (base: 0x81 .. 0x8B; RENDER.md "Textures"), 0 none
    bool compressed = false; // uploaded as BCn blocks
};
// A material's UV animation (MTLC; AglMaterialAnim, 0x98 bytes: read by 0x3e6dd8 / 0x3d5ae8, stepped by 0x3cb8e8 once
// per frame the material is drawn, turned into gmUVXForm by 0x3d5d90; RENDER.md "UV animation"). Three channels:
// 0 the u offset, 1 the v offset, 2 the rotation (turns, about the pivot uOffset / vOffset).
struct UvAnimChannel {
    float speed = 0, steps = 0, limit = 1, delayMin = 0, delayMax = 0, playTime = 0;
    float pivot[2]{0.5f, 0.5f};   // (channel 2: uOffset, vOffset)
    uint8_t mode = 0;             // 0 wrap, 1 ping-pong (sine when steps == 0), 3 off
    bool sine = false;
    uint8_t state = 1;            // 0 waiting (the random delay), 1 playing, 2 stopped
    float value = 0, timer = 0, phase = 0;
};
struct MaterialAnim {
    bool present = false;
    bool grid = false;            // a 2D flipbook: u from the fraction of v's frames (0x3d5ae8's +4 flag)
    UvAnimChannel ch[3];
    mutable bool drawn = false;   // drawn since the last step (the original steps a material's animation when it draws)
};
struct MaterialState {
    const hp::Material* src = nullptr;
    bool colourSet = false;  // SetMaterialColour: the diffuse colour the scripts gave it (else the MTLH's)
    uint8_t colour[4]{0, 0, 0, 0};
    MaterialAnim anim;
    Family family = Family::Debug;
    GLuint diffuse = 0, env = 0, normal = 0, specular = 0, decal = 0;
    // render state from the material build function (0x3d67e8)
    bool blend = false, depthTest = true, depthWrite = true, alphaTest = false, cull = true;
    bool visible = true;     // MTLH flags 0x02: drawn at all (0x3d3da4 skips the prims without it)
    GLenum blendSrc = GL_ONE, blendDst = GL_ZERO, blendEq = GL_FUNC_ADD;
    int bucket = 0;          // the sort layer's render bucket
    GLenum wrapS = GL_REPEAT, wrapT = GL_REPEAT;
    float params[8]{};       // the family's material floats (vf04: the MTLH parameters as the family reads them)
};
struct Prim {
    GLuint vao = 0, vbo = 0, ibo = 0;
    uint32_t indexCount = 0, vertexCount = 0;
    GLenum indexType = GL_UNSIGNED_INT;
    int material = -1;       // index into Level::materials
    // shadow: a SlyShadowMap sub-mesh (position only, the shadow LOD's proxy): never drawn in colour, only into the
    // shadow map (as every sub-mesh of the GeomDef's shadow LOD, Model::shadowLod)
    bool hasNormal = false, hasTangent = false, hasColor = false, hasUv1 = false, skinned = false, shadow = false;
    std::array<float, 4> sphere{};   // bounding sphere (model space)
    std::array<float, 3> boxMin{}, boxMax{};
    uint32_t vertexHash = 0, indexHash = 0;   // FNV-1a of the uploaded buffers (only while DumpLevel is wanted)
};
struct Model {
    std::vector<int> prims;   // LOD 0's prims
    std::map<uint32_t, std::array<uint8_t, 4>> textureColours;
    // the mesh's cel outline (agl_outline.cpp, RENDER.md "Cel outlines"): one OUTL per sub-mesh (OUTL i = sub-mesh i:
    // its prim, -1 when that sub-mesh did not load), each with OUTB pieces: the vertices (vertScale applied), the edges
    // (the two ends, then the far vertex of each triangle on the edge) and, skinned, each vertex's bones (skeleton
    // indices) and weights; fadeStart: where the distance fade begins (0x3edbf8: 15, or the SlyCharacter /
    // SlyCharacter2 material's parameter word 4)
    struct OutlineBatch {
        int prim = -1;
        float fadeStart = 15.0f;
        std::vector<std::array<float, 3>> v;
        std::vector<std::array<uint16_t, 4>> e;
        std::vector<std::array<uint8_t, 4>> bone, weight;
        int maxBone = -1;   // (the highest bone its vertices use: the skinned instance's cull sphere)
    };
    // the GeomDef's LODs (GLOD: mesh, switchDist; lods[0].prims is empty: LOD 0 is `prims`), the fade fields and the
    // sphere radius the LOD choice reads (C8e57b8::vf0c, RENDER.md "LOD")
    struct Lod {
        std::vector<int> prims;
        float switchDist = 0;
        std::vector<OutlineBatch> outline;   // (this LOD's mesh's cel outline)
    };
    std::vector<Lod> lods;
    float radius = 0, fadeRange = 1, nearFadeDist = 0, minNearAlpha = 0;
    uint32_t geomHash = 0;
    std::string name;
    uint32_t lightGroup = 0;
    std::array<float, 3> bboxMin{}, bboxMax{};
    std::vector<OutlineBatch> outline;   // LOD 0's (the others: lods[i].outline)
    // a shadow caster (GEOH shadowType 1 or 2): the LOD whose sub-meshes go into the shadow map (GEOH shadowLOD, at most
    // the last LOD); -1: casts none. RENDER.md "Shadows".
    int shadowLod = -1;
    const std::vector<int>& lodPrims(int lod) const { return lod > 0 && size_t(lod) < lods.size() ? lods[size_t(lod)].prims : prims; }
};
// a PVS region (PVSR, 0x4655b4 / FUN_00441378): its id, the regions it sees (visRegionsMask | its own bit), its world
// box (the record's min / max rotated about their centre by `rotation`) as an AABB, and when rotated its six planes
// (here: the box's centre, axes and half sizes)
struct PvsRegion {
    uint8_t id = 0;
    uint32_t mask = 0, nameHash = 0;
    std::array<float, 3> lo{}, hi{};
    bool rotated = false;
    std::array<float, 3> centre{}, half{};
    std::array<std::array<float, 3>, 3> axis{};
};
struct InstanceState {
    int model = -1;
    // its PVS mask (FUN_0044d3cc: a bit per region whose box holds the instance's box; 0 = seen from everywhere),
    // computed again when the world matrix changes
    mutable uint32_t pvsMask = 0;
    mutable bool pvsKnown = false;
    mutable Mat4 pvsWorld;
    uint32_t pvsHash = 0;          // GINS pvsHash: the region it belongs to (none in the game's levels)
    int sceneIndex = -1;           // its scene record (hp::Level::instances), -1 for copies made by the engine
    uint32_t nameHash = 0, flags = 0;
    std::string name;
    Mat4 world;
    bool visible = true;
    float colour[4]{1, 1, 1, 1};   // the instance colour (gvs_Color scale)
    // the characters' ambient cube scale (0x486f98: the draw's +0x1c -> +0x7c -> +0x2c word, ARGB / 255; the entity
    // sets it: 0x7f in most draws, 0x3f for Murray at his cabinet in Bentley's Arcade, measured in RPCS3)
    float cubeScale[4]{127.0f / 255, 127.0f / 255, 127.0f / 255, 1};
    // the character outline (Outline programs: the damage / poison / ice flash), off while the width is 0
    float outlineColour[4]{1, 0, 0, 1};
    float outlineWidth = 0;
    int procAnim = -1; // its procedural motion (Level::procAnims), -1: none
    int boneRow = 0;   // the first row of its bone palette in Level::bones (0: the bind pose's identity bones)
    uint8_t renderPass = 0, fogGroup = 0;
    // a HUD piece in the scene (System Cracker's vehicle meter): drawn after everything else, over it, writing its own
    // depth (the depth of field then leaves it sharp; the original draws its HUD bucket after the post chain)
    bool overlay = false;
    // a HUD piece drawn after the pass's other HUD pieces (bucket + 500, its own depth test kept): the LevelWipe's
    // stripes over the corner prompts' lozenges, which write no depth (the original draws its wipe HUD last)
    bool drawLast = false;
    int8_t sortOffset = 0;
    uint32_t lightGroup = 0;
    // a scene piece moved into the HUD's pass (World entity hudPass from the scene: the freeze screen's FreezeEntity,
    // the ship in front of HACK COMPLETE's swirl): lit where it is in the scene (its scene transform), not by the HUD
    // space's place of the scene's lights
    bool lightFromScene = false;
    int hudAccentLight = -1;        // the zoomed prize's one point light
    Mat4 lightWorld;
    // material parameter words the game's components set on this instance (SetMaterialWords: the eye controller)
    std::vector<std::pair<uint32_t, std::vector<float>>> materialWords;
    const std::vector<float>* wordsFor(uint32_t materialHash) const {
        for (const auto& [h, w] : materialWords)
            if (h == materialHash) return &w;
        return nullptr;
    }
};
// A level instance's procedural motion (ApeProceduralMatrixAnimMgr, 0x45e348: the instance's TAG2 tables; RENDER.md
// "Procedural motion"): per axis a rotation (degrees; tag type 0xd044899a, read by 0x45dbd0) and a position offset
// (tag type 0x805f94ed, 0x45d348: XPosPingPong, XPosOffset, XPosAmplitude, XPosPeriod, XPosStartTime, XPosDelay,
// XPosRandomStart ...): the ceiling fans, the speakers, the stage lights, banners, curtains.
// one axis of a procedural motion (the instance job's record, SPU program spu_b2f480 0x1608: HACKPACK_SPU.md)
struct ProcChannel {
    bool active = false, pingPong = false;
    bool reverse = false;   // ping-pong: the time runs back (the record's flag bit 0)
    bool randomStart = false;
    float startTime = 0;
    float time = 0, period = 0, delay = 0, offset = 0, amplitude = 0;
    void restart();
    void advance(float dt);
    float value(bool rotation) const;
};
struct ProcSpline {
    SceneSpline curve;
    Mat4 inversePlacement;
    std::array<float, 3> origin{};
    float initialParameter = 0;
    float phase = 0, cyclesPerSecond = 0;
    float delay = 0, delayLeft = 0;

    std::array<float, 3> advance(float dt);
};

struct ProcAnim {
    int instance = -1;            // the animated instance (Level::instances)
    Mat4 base;                    // its world transform as placed
    ProcChannel rot[3], pos[3];
    std::optional<ProcSpline> path;
    bool updateOffScreen = false;
    float cullDist = 25;          // (a350b65f) the motion runs within this distance of the camera
    bool templ = false;           // an entity's prefab part (0x400): the engine applies it to the part's copies
    std::optional<Mat4> sourcePose; // a placed source's evaluated pose at adoption, relative to the cooked placement
    Mat4 local;                   // the motion of this frame (in the instance's own frame)
    std::vector<std::pair<int, Mat4>> followers;   // instances under it: (index, base^-1 x their world)
    void advance(float dt);
};
struct LightState {
    uint8_t type = 0, model = 0;   // LITH type / lightModel
    uint32_t lightGroup = 0, nameHash = 0;
    std::string name;
    float colour[4]{1, 1, 1, 1};
    float intensity = 1;
    float startAtten = 0, endAtten = 0, radius = 0;
    uint8_t priority = 0;          // LITH priority
    // an entity's light (LINS flags 0x400 without 0x01: a prefab's part, at the prefab's origin until its entity places it): off until
    // the engine turns it on (the explosion / missile / gun lights of the arcade's prefabs lit everything near the origin)
    bool entityOwned = false, enabled = true;
    float fadeDist = 0, fadeRange = 0;
    std::array<float, 3> pos{}, dir{0, 0, -1};
    // the intensity's animation (the LINS's TAG2 table of type 0x83a25112, read by 0x45b9b0 into a 0x50-byte record,
    // evaluated each frame by 0x4616c0; RENDER.md "Light flicker"): intensity = sqrt(the record's value)
    struct Flicker {
        bool on = false;
        bool always = false;      // record +0x0c bit 7 (the light's +0x141 bit 1): not gated by the camera
        bool reverse = false;     // +0x2c (mode 1: running back)
        uint32_t mode = 0;        // +0x28 (0x35d6d9d4): 0 saw, 1 ping-pong (cosine), 2 random steps, 3 once
        float range = 25, range2 = 625, inner2 = 400;   // +0 / +4 / +8 (0xa350b65f; 10000 for ambient / directional)
        float time = 0, period = 0;                     // +0x20 / +0x24 (0xa669f794)
        float jitter = 0;                               // +0x30 (0x4f725384)
        float u0 = 0, u1 = 0;                           // +0x34 / +0x38 (mode 2: the step's two random units)
        float offset = 0, amp = 0;                      // +0x3c (0xa4bde666) / +0x40 (0xef8ee9b0 - offset)
        bool randomStart = false;                       // 0x8106136c
    } flicker;
};
// A particle emitter definition (EMIT: EMIH + EMPC = EMPH + EPxx property chunks, FORMATS.md; RENDER.md "Particles").
// The fields are what the PPU readers (0x3f25ac EMPH ... 0x3f46b0 EPCP) leave in AglEmitProperties and its blocks: the
// spawn (0x5981b8) and the emitter step (0x3cacd0 / 0x3d0700) read them on the PPU, the particles job (spu_b5c080) the
// rest (HACKPACK_SPU.md section 5).
struct EmitterDef {
    std::string name;
    // EMPH (0x3c9888: the four variances clamped to [0, 0.75], the ring min(256, max(1, int(emitRate x ttl))))
    float ttl = 1, ttlVar = 0, rate = 0, rateVar = 0;
    uint32_t objHash = 0;
    uint8_t objType = 0, renderFlags = 0, processClass = 0, alignment = 0;
    float ptlNearZCull = 0, ptlFarZCull = 50, farCull = 50, farFade = 1;
    float burstDelay = 0, burstDelayVar = 0, burstDuration = 0, burstDurationVar = 0;
    int ring = 1;
    // renderFlags: 0x04 world-space particles (spawned through the emitter's matrix, left behind), 0x08 inherit the
    // emitter's velocity, 0x10 step while not drawn, 0x20 (or process class 1) fill the ring on the first step
    bool worldSpace = false, alwaysStep = false, prewarm = false;
    float inherit = 0;
    // EPIB (0x3f2838): the volume generator (0 sphere: random direction x radius x u, 1 sphere surface with radial
    // velocity, 2 box surface, 3 box), speed - speedVar x u along +y (radial for 1), turned about x then z by
    // angle0 + spread x u (radians; the reader's ofst - spread / 2)
    bool hasEpib = false, hasSpread = false;
    uint8_t volume = 0;
    float speed = 0, speedVar = 0, angleX0 = 0, spreadX = 0, angleZ0 = 0, spreadZ = 0, radius = 0;
    std::array<float, 3> half{};
    // EPNM: p = p0 + v tau + 1/2 force tau^2, tau = max(age - noForceTime, 0)
    std::array<float, 3> force{};
    float noForceTime = 0;
    // EPUV (0x3f4418): mode 0 none, 1 frames over the life, 2 a loop at speed, 3 ping-pong at speed, 4 a random frame
    uint8_t uvMode = 0;
    float frames = 1, invFrames = 1, frameRate = 0, pingFrames = 0;
    // the sprite's half-extent factors (props +0x5c / +0x60: the texture's aspect, a frame's width, the larger one 1)
    float aspect[2] = {1, 1};
    // EPCT (0x3f3490): fade factors ttl / alphaFadeIn and ttl / alphaFadeOut (1e8 when 0), shadeVariance x 256, keys
    bool hasColour = false;
    float fadeInK = 1e8f, fadeOutK = 1e8f;
    uint16_t shade256 = 0;
    std::vector<std::array<uint8_t, 4>> colours;
    // EPTS (0x3f3c70): keys over age / ttl, variance clamped to [0, 1]
    bool hasScale = false;
    float scaleVar = 0;
    std::vector<float> scales;
    // EPTR (0x3f3ed0): the axis (0 x, 1 y, 2 z (also for (0,0,0)), 3 any), variance clamped to [-1, 1], a random sign,
    // the start-angle range in turns, the cumulative angle (radians) at the ends of the keys' segments
    bool hasSpin = false, spinRandomDir = false;
    uint8_t spinAxisType = 2;
    std::array<float, 3> spinAxis{0, 0, 1};
    float spinVar = 0, angleRange = 0;
    std::vector<float> spinCum;
    // EPCP (0x3f46b0): up to 6 planes (kept when w != 0) the particles bounce off (0x3d0250, PPU), x bounce
    std::vector<std::array<float, 4>> planes;
    float bounce = 1;
    int material = -1;   // the SlyParticle material (sprites) or the emitted mesh's materials (objType 1)
    int model = -1;      // objType 1: the model whose LOD mesh is emitObjHash
    // objType 1: the meshes a particle picks from (0x3c9888 / 0x3c8fb8: emitObjHash's, then emitMeshHash[0..2] up to
    // the first 0; props +0x48 list, +0x58 count): the particles job takes ((state byte +0x23) x count) >> 8 (0x1c0);
    // -1 where a hash has no model
    uint32_t meshHash[3]{};
    std::vector<int> models;
};
// AglSimplePtl (36 bytes, 0x5981b8): the start position and velocity (emitter space, or world space with renderFlags
// 0x04), the birth time on the emitter's clock, and four bytes the job scales by
struct Particle {
    std::array<float, 3> p0{}, v0{};
    float birth = 0;
    uint8_t lifeByte = 127;   // 127 / (1 - ttlVar u), stored as a byte (wraps past 255 as the original's does)
    uint8_t scaleByte = 255;  // (1 - EPTS variance u) x 255
    int8_t spinByte = 127;    // (1 - EPTR variance u) x sign x 127
    int8_t angleByte = 0;     // u x angle range x 127
    uint32_t rnd = 0;         // the generator's state: the low byte shades (EPCT) and picks a frame (EPUV mode 4)
};
// An emitter placed by an EINS instance (or an entity's prefab). Drawn with the SprParticle / GeoParticle programs
// (camera-facing quads or meshes: texture x colour). RENDER.md "Particles".
struct EmitterState {
    std::string name;
    Mat4 world;
    bool visible = true, moving = false, entityOwned = false;
    // drawn in the HUD's 3D pass with the HUD camera (an entity's emitter while the entity is in the HUD pass: the
    // prize zoom's STATIC_PrizeSparkles); always stepped (no distance culling against the scene's eye)
    bool hud = false;
    float ttl = 1, rate = 0, farCull = 50;
    int material = -1;                              // emitObjHash -> a SlyParticle material
    int def = -1;                                   // Level::emitterDefs
    int sceneIndex = -1;                            // source EINS, for placed prefab copies
    // the simulation (agl_fx.cpp; the original's C8e43e0 emitter: clock +0x08, spawn count +0x10, burst timer +0x14,
    // state byte +0x40)
    std::deque<Particle> particles;                 // oldest first (the ring's tail)
    float time = 0, acc = 0, burstTimer = 0;
    uint8_t burst = 0;                              // 0 continuous, 1 emitting, 2 waiting
    bool burstEntered = false, first = true, listed = true, started = false;
    std::array<float, 3> lastPos{}, velocity{};     // world space: the emitter's motion over the last step
    uint32_t lightGroup = 0;                        // the EINS's: lit emitters are tinted by their light set (0x3cb108)
};
struct CameraState {
    std::string name;
    uint32_t nameHash = 0;
    Mat4 world;   // camera to world (xBasis, y = z x x, zBasis, position)
    float fovY = 45;
};

// The level's environment as the game reads it (FUN_003ba858, the level start): the scene's STATIC_EnvProps instance
// (name hash 0x73730754) carries a TAG2 property table (type 0xb525bca3) with the camera, the two fog sets and the
// characters' ambient cube (AmbCubeColor0..5, 0xed882bd8..dd: -x +x -y +y -z +z); RENDER.md "Environment".
struct EnvProps {
    bool found = false;
    float cameraFov = 0;
    // the ambient cube's six colours (0..1, alpha 1): the game's defaults until the level gives its own
    float ambCube[6][4] = {{0.18f, 0.13f, 0.03f, 1}, {0.27f, 0.13f, 0.17f, 1}, {0.13f, 0.09f, 0.03f, 1},
                           {0.22f, 0.2f, 0.17f, 1},  {0.21f, 0.18f, 0.15f, 1}, {0.21f, 0.18f, 0.15f, 1}};
    // fog set 0 (the plain one) and 1 (materials with flag 0x04): enable, start, end, colour (alpha = the maximum)
    struct Fog {
        bool enable = false;
        float start = 10, end = 100;
        float colour[4]{0, 0, 0, 0};
    } fog[2];
    // the shadow-map light's colour (property 0xd010c0a7, RGBA bytes; FUN_003ba858 -> the light's +0x30: gps_vShadowColor,
    // alpha = the darkening; FrontEnd's is the default grey, which the hub's game code replaces: renderShadowMaps)
    float shadowColour[4]{0.5f, 0.5f, 0.5f, 1.0f};
    bool hasShadowColour = false;
};
// The god rays (FUN_003ba858: the level's STATIC_LightRays instance, name hash 0xda6022ee, its TAG2 table of type
// "GodRays" 0x368dcbe5; the post effect C8e5078, RENDER.md "God rays"): the light's world position and bounding
// radius, the scatter's density / weight / decay / exposure and the tint (0xRRGGBBAA); fade: the effect's +0x54
struct GodRays {
    bool enable = false;
    std::array<float, 3> pos{};
    float radius = 0;
    float density = 0.172f, weight = 0.159f, decay = 0.94f, exposure = 0.42f;
    float colour[4]{1, 1, 1, 1};
    float intensity = 1;   // the composite's scale (+0x74)
    float fade = 0;        // (state: the visibility the effect fades towards, +0x54)
    float light[2]{0.5f, 0.5f};   // (per frame: the light on the screen, top left 0)
    // (per frame: the effect's +0x14 bit 6, C8e57b8::vf38: the STATIC_LightRays instance's PVS mask (FUN_003ba858 keeps
    // it, DAT_00fc53d4) is 0 or meets the camera's; off, C8e46b8::vf10 fades the rays towards 0)
    bool pvsVisible = true;
};
// a TAG2 property table (instance / camera tags): the properties by name hash -> their big-endian bytes
struct Tag2 {
    uint32_t type = 0;
    std::map<uint32_t, const uint8_t*> props;
    const uint8_t* end = nullptr;
    bool has(uint32_t h) const { return props.count(h) != 0; }
    float f(uint32_t h, float def) const;
    uint32_t u32(uint32_t h, uint32_t def) const;   // colours: 0xRRGGBBAA
    uint8_t u8(uint32_t h, uint8_t def) const;
};
bool ParseTag2(const uint8_t* payload, size_t size, Tag2& out);

class Level {
public:
    ~Level();
    hp::Cooked cooked;
    hp::LevelDraw draw;
    std::vector<Texture> textures;
    std::map<uint32_t, int> textureByHash;
    mutable std::map<std::string, GLuint> textureByName;   // (WorldTriangles / HudTriangles: the names asked for)
    std::vector<MaterialState> materials;
    std::vector<Prim> prims;
    std::vector<Model> models;
    std::map<uint32_t, int> modelByGeom;
    std::vector<InstanceState> instances;
    std::vector<LightState> lights;
    std::vector<EmitterState> emitters;
    std::vector<EmitterDef> emitterDefs;
    std::vector<ProcAnim> procAnims;
    mutable std::array<float, 3> lastEye{};   // the camera of the last frame (the emitters' distance culling)
    mutable bool eyeKnown = false;
    mutable std::array<float, 3> lastFwd{0, 0, -1};   // its view direction (the light flicker's camera plane)
    std::vector<CameraState> cameras;
    std::vector<PvsRegion> pvs;   // the level's PVS regions (RENDER.md "Instance culling")
    std::string name;
    // the level's look (fog, ambient) as the level data / the game set it (RENDER.md "Fog")
    EnvProps env;
    GodRays godRays;
    std::vector<float> bones;   // the instances' bone palettes (3 rows x 4 per bone; SetBones), after 256 identity bones
    bool bonesDirty = true;
    LevelSettings settings;   // Levels.xmb's blocks (SetLevelSettings; the viewer reads them from the install)
    const CameraState* camera(const std::string& name) const;
};

// the GPU objects' book-keeping (GpuMemory): (re)set an object's bytes when it is made / its storage given, drop it when
// it is deleted (agl_frame.cpp)
enum class GpuKind : uint8_t { Texture, Buffer, VertexArray, Framebuffer, Renderbuffer };
void GpuTrack(GpuKind kind, GLuint id, size_t bytes);
void GpuUntrack(GpuKind kind, GLuint id);

// whether the level's DXT textures go to the GPU as their blocks (Vulkan with BC sampling, OpenGL with S3TC) or are
// decoded to RGBA8 (phones; BENTLEY_AGL_TEXTURES=decoded / legacy): agl_frame.cpp
bool TexturesCompressed();
LoadStats& MutableLoadStats();
// a level's chunk tree -> GPU resources + scene (agl_level.cpp): the install's level (ape_level.cpp NativeCooked: leaves
// in their stored forms, textures / mesh buffers external) or original cooked bytes (the viewer, tools)
std::unique_ptr<Level> LoadCooked(hp::Cooked cooked, const LoadOptions& options, std::string* error);

// ---------------------------------------------------------------- effects (agl_fx.cpp)
void InitMaterialAnim(MaterialState& m);                 // from the material's MTLC records
// gmUVXForm (c4, c5) of an animated material (0x3d5d90 + 0x3d626c); false when it has none
bool MaterialUvForm(const MaterialState& m, float c4[4], float c5[4]);
float FxRandom();                                        // [0, 1] (the emitters' own generator)
// a light's flicker record as 0x45bfd0 / 0x45b9b0 create it: the random units, the random start, the first value
// (the light's intensity); called for every light with a flicker table, again for each placed prefab's copy
void InitLightFlicker(LightState& l);
// the particle quads / meshes of the visible emitters, by material: x y z u v rgba
struct ParticleVertex { float x, y, z, u, v; uint8_t r, g, b, a; };
// (meshMaterials: the materials of mesh particles, objType 1: the original queues those apart, FUN_003f1edc's queue 3)
void BuildParticles(const Level& L, const Mat4& view, std::map<int, std::vector<ParticleVertex>>& out, std::set<int>* meshMaterials = nullptr,
                    bool hud = false);   // hud: the HUD pass's emitters only (EmitterState::hud), else the scene's

// ---------------------------------------------------------------- programs (agl_frame.cpp)
struct Program {
    GLuint id = 0;
    GLint uDraw = -1;
    GLint samplers[4]{-1, -1, -1, -1};
};
// alphaTest false: the variant without the discard, where the platform has one (the Switch)
const Program* GetProgram(const ProgramKey& key, bool alphaTest = true);
const Program* GetPostProgram(const char* vert, const char* frag, const char* defines = "");
std::string ShaderSource(const std::string& file);   // the embedded GLSL (Bentley-Release/shaders)

// family behaviour (agl_families.cpp): the program variant a draw uses (vf10) and its constants (vf04 + the
// generic per-draw upload)
// the HUD geometries' render pass (GINS renderPass 0x20: the GUI's STATIC_* HUD prefabs and their UI lights): drawn by
// DrawHud with the HUD camera, never in the scene
constexpr uint8_t kHudRenderPass = 0x20;
struct DrawContext {
    bool hud = false;       // the HUD's 3D pass (no fog)
    const Level* level = nullptr;
    const View* view = nullptr;
    Mat4 viewProj;
    std::array<float, 3> eye{};
    int lightingMode = -1;  // (viewer) the texture count forced (the render material's +0x2c), -1: the material's
    // the light set and inverse world matrix per instance, worked out once per pass (FillConstants: every prim of an
    // instance has the same; before, each draw walked every light of the level). Index = instance; null: no cache.
    struct InstanceLights {
        uint32_t stamp = 0;     // the pass it belongs to (lightStamp)
        Mat4 inv;
        std::array<float, 3> eyeObj{};
        const LightState* ambient = nullptr;
        const LightState* directional = nullptr;
        const LightState* points[3]{};
        int nPoints = 0;
    };
    std::vector<InstanceLights>* lightCache = nullptr;
    uint32_t lightStamp = 1;
};
ProgramKey SelectProgram(const DrawContext& ctx, const MaterialState& m, const Prim& p, const InstanceState& in, int pointLights);
Mat4 InstanceDrawWorld(const View& view, const InstanceState& in);
void FillConstants(const DrawContext& ctx, const MaterialState& m, const Prim& p, const InstanceState& in, DrawConstants& dc);

// the characters' cel outlines of this frame (agl_outline.cpp): queued as late world triangles
float CelOutlineWidth(float dist, float fadeStart);   // (the original's line width at 720p / 0.8: agl_outline.cpp)
struct CelOutlineDraw {   // an instance the scene pass drew with an outlined mesh: the LOD it drew
    int instance = -1, lod = 0;
};
// The lines' triangles, then queued. On the Switch BuildCelOutlines only lists the work and RunOutlineWork does it, on any
// thread (agl_jobs.h).
void BuildCelOutlines(const Level& L, const std::vector<CelOutlineDraw>& draws, float lodScale, const Mat4& viewProj, const std::array<float, 3>& eye,
                      int height);
void QueueCelOutlines(const Level& L);
// Waits for what a frame left to other threads, before its level goes.
void WaitForJobs();
#if defined(CANE_DEKO3D) && defined(__ARM_NEON)
void RunOutlineWork();
// the lines: four corners of three floats each
size_t OutlineQuads();
void CopyOutlineQuads(float* to);
#else
inline void RunOutlineWork() {}
#endif

}  // namespace agl
