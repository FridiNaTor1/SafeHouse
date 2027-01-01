#pragma once

// A standalone scene for the renderer while the world loader is being written: the texture blocks and meshes of
// a world file, found through a parse map of the reference port (build/loadmaps/.../file-N.map: which original
// function read which byte range), with the objects' load-time transforms taken from the reference's RAM after
// loading the same world (final.ram). Replaced by the real world walk (0x13DA18) once it lands.

#include "fastpaths.h"
#include "glob.h"
#include "light.h"
#include "screenobj.h"

#include <glm/glm.hpp>

#include <array>
#include <memory>
#include <string>
#include <vector>

#ifdef __WIIU__
struct alignas(32) SCENEGLOBSET
#else
struct SCENEGLOBSET
#endif
{
    // (what the frame's walks over all entries read first, side by side: see GLOB)
    int oid = -1;                           // the object (debugging; set by the placement)
    std::shared_ptr<GLOBSET> pglobset;      // (shared by the instances of an object: one GLOBSET, several placements)
    bool fTransform = false;                // the matrices below come from the reference RAM
    int8_t irtgt = -1;                      // drawn into this render target instead of the frame (rtgt.h)
    int8_t irtgtLit = -1;                   // the target whose lights it was last forward-lit with (-1: the frame's)
    bool fForeground = false;
    bool fOwners = false;
    bool fPosLight = false;
    bool fPosLightMoved = false;
#ifdef __WIIU__
    bool fRelightSkipped = false;           // (out of the picture at its last turn: RELIGHTVIEW)
#endif
    bool fBounds = false;
    glm::vec3 posLight{0.0f};
    std::vector<uint32_t> aiglobLit;
    const struct GLOB* pglobLitKey = nullptr;
    size_t cglobLitKey = 0;
    std::vector<struct GLGLOB*> apglInst;
    glm::vec3 posBounds{0.0f};
    float sBoundsRadius = 0.0f, sMRD = 1e10f;
    float gAlpha = 1.0f, gAlpha2 = 1.0f;
    float gFlash = 0.0f;

    size_t ib = 0;                          // stream offset of the LoadGlob
    // RenderGlob 0x1686AC..0x1687A8: whole-object sphere and owner +0x38 MRD, before group tests.
    bool fMrdOriginal = false;              // (QoL draw distance above 1x: a character's tree, its whole fade the original's)
    uint32_t vaGlob = 0;                    // where the reference keeps this glob (ALO+0x80)
    std::vector<glm::mat4> amatGlob;        // per GLOB: its world matrix
#ifdef __WIIU__
    std::vector<uint32_t> averPlaced;       // per GLOB: the owner record's verWorld amatGlob was made of (scenesw.cpp; 0: make it)
    // per GLOB: what its placement reads of it and of its owner every frame (scenesw.cpp, made with the owners)
    struct PLACEGLOB { uint32_t islot; int32_t n0; uint8_t fShown, fSkin; };
    std::vector<PLACEGLOB> aplace;
    bool fAnySkin = false;
    void NoteGlobMatWritten(size_t i) { if (i < averPlaced.size()) averPlaced[i] = 0; }   // (after every other write of amatGlob)
#else
    void NoteGlobMatWritten(size_t) {}
#endif
    std::vector<uint8_t> afVisible;         // per GLOB: not hidden in the reference's RAM
#if SLY2_FASTPATHS
    // (the Switch: afVisible is all zeros since its last clear, so an entry not drawn frame after frame is not cleared
    // again twice a frame (scenesw.cpp); whatever can show a group resets it)
    bool fVisibleCleared = false;
#endif
    std::vector<std::vector<glm::mat4>> aamatBone;  // per GLOB: skinned groups' bone matrices (bone.h; empty: none)
    std::vector<glm::mat4> amatLit;         // per GLOB: the matrix it was last forward-lit at (RelightForward)
    std::vector<std::array<LIGHTREC, 4>> aalLit;  // per GLOB: the four lights it was last forward-lit with
    std::vector<std::vector<glm::mat4>> aamatBoneLit;  // per GLOB: the bone matrices it was last forward-lit with
    glm::vec4 worldShaderLit{-1.0f};        // and the world shader colour then
    std::vector<const struct XF*> apxfOwner;  // per GLOB: its owner record (scenesw.cpp: looked up once)
    uint32_t versionLit = 0;                // and the lights' version then
    // per GLOB: this instance's own copy of the vertices (render.h PglInstanceCopyGpu) when the GLOBSET is shared by
    // several entries: each instance is lit at its own place (0x1CD9E0 / 0x1681F8 bake every object with its own
    // model matrix; the forward-lit ones take their own light context); null: the glob's own arena
    std::vector<uint64_t> akeyBake;         // per GLOB: what its bake was made from (matrix, lights, world shader)
    // per GLOB: BakeKey's value (without the instance) and the lights' version it was taken at: at the same matrix it
    // stays when the lights changed since did not touch the group (light.h FBakeLightsUnchangedSince)
    std::vector<uint64_t> akeyBakeLights;
    std::vector<uint32_t> aversionKey;
    // the GLOBs RelightForward can relight (type 0 with run-time lit vertices, glob.h FGlobLit), found once for the
    // glob array they were found in (ApplyLighting, which can give a group its vertices, forgets them): the others,
    // most of a world, are not visited each frame
    // The light context's position (0x1F2500: the root object's model position, XF +0x70, shared by its children;
    // 0x1A4478 chooses the lights there). Unset: the group's own centre.
    // The object's draw alphas (RenderGlob 0x168638's gAlpha / gAlpha2: the default ALO draw 0x1F3C10 passes its
    // fade +0x12C twice, an actor's 0x1425B0 the fade times its +0x10D4 / +0x10D8): the meshes' vertex alpha (qw8.x)
    // and the cel borders' (qw8.y).
    // The damage flash (ALO +0xD0 = RenderGlob's MODEL +0x50, sent as qw8.z; the actors' UpdateDamage 0x1A1358 pulses it
    // while hurt): P_A draws the cel border toward red by it (N06; measured on the reference).
    float sDrawScale = 1.0f;   // (PC debug menu, debugphys.h) the uniform scale in the matrices: the skinned normals lit without it
    // Drawn over the HUD (RenderGlob 0x168638: the glob set's flag bit 34, ALO +0xD0, option 69 SetSoIgnoreLocked,
    // while no screen object of priority >= 16 is shown, G_GAME +0x3BEC == 0): its kinds 3 / 4 -> 22 (23 faded),
    // 5 / 6 -> 23, 9 -> 24, 10 -> 25, drawn after kind 21 (the screen objects) over a cleared Z (group 10's
    // 0x157CF0 sends 0x2DF010). E.g. the title card's close-up Sly.
};

struct SCENE
{
    std::vector<SCENEGLOBSET> aglobset;
    int nForeground = -1;   // 0: no entry has fForeground (kept by the game loop: the frame need not look through them); -1: not known
    int cblockShd = 0, cblockBulk = 0, cfail = 0;
    std::vector<std::shared_ptr<SCREENOBJ>> aso;   // the screen objects (HUD / menus / fonts)
};

// Loads every texture block and glob of the world through its parse map; checks each block ends exactly where
// the map says. Returns false on the first mismatch unless fContinue.
bool FLoadSceneFromMap(const std::vector<uint8_t>& world, const std::string& mapPath, SCENE& scene, bool fVerbose,
                       std::string& error);

// Stand-in for the light bake (P_M + the VIF1 read-back 0x167E58) on lit shaders without baked table colours:
// colour A (the shadow pass) = the world's mean baked ambient x the bake's input colour, colour B (the lit pass)
// = the mean baked light colour with an alpha from a fixed key light. Approximate; the native bake replaces it.
void ApproximateBakeLighting(SCENE& scene);

// The world's active lights (class 4 objects in the SW class bucket 0x3038 + cid * 0xC, linked by +0x20, with
// the LO flag bit 60 of +0x28 and +0x160 == 0, as 0x15E9C8 / 0x167FC0 find them; their 3 qw at +0x120) and the
// world shader colour SW+0x3E28, from the reference's RAM until the world loader's lights exist.
bool FLightsFromRam(const std::string& ramPath, LIGHTSET& lights);

// Lights every vertex the original lights at run time: the bake (P_M) for static groups, forward lighting (P_G)
// for lit-flag groups. Instances of such templates get their own vertex copies.
void ApplyLighting(SCENE& scene, const LIGHTSET& lights);
// Every frame: the forward-lit groups (mesh flag 1: characters, moving objects) again with the lights their light
// context (0x1A4478) chooses at their current position, and their colours to the GPU when fUpload. Returns the
// number of groups relit.
// alightsRtgt (CRTGT entries, or null): the render targets' own lights (0x169198 -> 0x1A4AD8) for the entries drawn
// into them; an entry without lights (actx empty) uses lights.
int RelightForward(SCENE& scene, const LIGHTSET& lights, bool fUpload, const LIGHTSET* alightsRtgt = nullptr);
// The same in three steps, so that the second may run beside the drawing (it touches no GL): ihalf 0 / 1 lights only the
// entries of that half (HalvesOfRelight: about the same vertices in each, the entries of one glob set together), -1 all
void RelightPrepare(SCENE& scene);
#ifdef __WIIU__
// The view for RelightCompute: an entry well outside it keeps what it was last lit with (its records stay as they were, so
// the first turn it is near the picture again lights it if anything changed since)
struct RELIGHTVIEW
{
    bool fOn = false;
    glm::vec3 pos{0.0f}, dir{0.0f}, left{0.0f}, up{0.0f};
    float xTan = 1.0f, yTan = 1.0f;
};
extern RELIGHTVIEW g_relightview;
#endif
void RelightCompute(SCENE& scene, const LIGHTSET& lights, bool fUpload, const LIGHTSET* alightsRtgt, int ihalf);
int RelightUpload(bool fUpload);
const std::vector<uint8_t>& HalvesOfRelight(const SCENE& scene);

// Takes the world matrices of the globs from the reference's RAM (final.ram, 32 MB EE memory).
int CApplyRamTransforms(SCENE& scene, const std::string& ramPath);
