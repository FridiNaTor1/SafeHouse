#pragma once
#include "../ape/core.h"
// The in-game world (Bentley-Release/notes/WORLD.md): a gameplay level loaded into live entities, the hub and the
// minigames all run on it.
//
//  - The level: its cooked pack drawn by agl (every geometry instance, the entity-owned 0x400 ones hidden until an
//    entity takes them) and its scene records (hp::Level: instances with their parents, points, splines, PVS) for the
//    game: spawn points, prefab parts, look-at targets.
//  - Entity definitions: every Entities.xmb of the pack (<Defs>: Character, EntitySimple, ...: the geometry
//    objDefName / the prefab instance objInstName, the skeleton, the components' AnimSet, the lifetime script) and the
//    AnimSets (AnimClip.xmb: clip name -> animation(s), blend in).
//  - Entities: spawned by scripts (SpawnEntity at a PNTC point) or by the game code (the FrontEnd mechanic's vignette
//    entities); each owns its instances (a geometry: one new instance; a prefab: copies of the prefab's instances,
//    placed relative to its root), its skeleton pose (AnimPlayer on the AnimLib's clips, root motion), its
//    visibility, its lifetime script (Director instance with "This" bound).
//  - The camera: the animated camera (the "Camera" object: GamePlayAnim on the Camera skeleton's clips, FOV from the
//    float track; OnCameraDone when a clip ends) and the pushed cameras (PushCamera CloseUp: a look-at camera from a
//    target with an offset, the left stick orbiting within ranges; PopCamera eases back).
//
// The update order follows the original's frame (Game_Update -> the app's level update): the directors' time
// events, then the entities (animation, root motion, parts), then the camera, then the draw.
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../agl/agl.h"
#include "../ape/leveldef.h"
#include "../game/director.h"
#include "anim.h"
#include "procanim.h"
#include "hackpack/hp_scene.h"

namespace agl { class Level; }

namespace world {


Mat4 FromTransform(const hp::Transform& t);
Mat4 FromQs(const Qs& q);
Mat4 Translate(const Vec3& p);
Mat4 RotateY(float radians);

// ---------------------------------------------------------------- definitions
struct AnimSetClip {
    std::string name;
    std::vector<std::pair<std::string, int>> anims;   // AnimName, weight (AnimClipRandom picks by weight)
    float blendIn = 0;
    bool random = false;            // AnimClipRandom (a draw of the game RNG each time it is played)
    bool loop = false;
    // Actions at a point of the clip. A nonzero AnimName hash restricts the event to that animation.
    struct Event {
        float percent = 0;
        uint32_t animHash = 0;
        ape::XmbNode node;
    };
    std::vector<Event> events;
};
struct AnimSet {
    std::string name;
    std::map<uint32_t, AnimSetClip> clips;   // by clip name hash
};
// a ProcEyes component's eye (CompProcEyes_*: <Eye material bone ControlBone EyelidBone EyelidControlBone ...>; the
// controller FUN_0020c4d8 writes the eye material's projector words from these bones, RENDER.md "SlyCharacterEye")
struct EyeDef {
    std::string material, bone, control, lid, lidControl;
    uint32_t name = 0;                   // Name (the prefix of the clips' float tracks: EyeL_UpperLid_Blink ...)
    float pivots[4]{0.5f, 0, 0.5f, 1};   // c4e89aa8 c4e89aa9 1b750329 1b75032a -> words 28-31 (gfEyelidPivots)
    // the blink (0x20bc98: EnableBlink, then BlinkRateMin 0xd9df2696, BlinkRateMax 0xd9df25a8, the duration 0xd211f8d0)
    bool blink = false;
    float rateMin = 0, rateMax = 0, duration = 0;
    bool syncFirst = false;              // the ProcEyes' 0x2a9b2cb7: the other eyes take the first eye's timing
};
struct HudMarkerDef {
    uint32_t name = 0;
    std::string hud;
    bool startEnabled = true;
};
struct EntityDef {
    std::string name, cls;          // "BentleyHackPack", "Character"
    std::string objDefName;         // a GeomDef (STATIC_Bentley)
    std::string objInstName;        // a prefab instance (STATIC_PinballMachineA)
    std::string skeleton;           // h_46f408db: the HKSH skeleton ("SKEL_Bentley", "PinballMachineA_SKEL")
    std::string animSet;            // its Anim component's SET
    std::string animPrefix;         // Character animPrefix ("Bentley")
    std::string lifetime;           // ScriptLifetime
    bool triggerOnce = false;       // TriggerFX flags (FUN_001d5448 and FUN_001d5ee0)
    std::vector<ProcAnimDef> procAnims;   // its ProcAnim components
    std::vector<EyeDef> eyes;             // its ProcEyes component's eyes
    std::vector<HudMarkerDef> hudMarkers;
    ape::XmbNode node;
};

// ---------------------------------------------------------------- entities
struct Part {
    int instance = -1;              // agl::Level instance index
    Mat4 local;                     // relative to the entity's root (the prefab's root at the origin)
    int bone = -1;                  // attached to this skeleton bone (parentPartHash), -1: the root
    int emitter = -1;               // an agl::Level emitter instead of a geometry instance (EINS of a prefab)
    int light = -1;                 // an agl::Level light (LINS of a prefab: its own copy, placed with the entity)
    int templ = -1;                 // the instance it was cloned from (its slot is reused after the entity is removed)
    int lightTempl = -1;            // the light it was copied from (its slot is reused the same way)
    // a skinned geometry: its GeomDef's bones (BONS order = the meshes' blend indices) -> skeleton bones, and their
    // world bind pose inverted; the palette = the bone's animated model transform x that
    std::vector<int> skinBones;
    std::vector<Mat4> skinInvBind;
    mutable int pass0 = -1;         // its instance's own renderPass while the entity is drawn in the HUD's pass
    // an emitter hung under one of the entity's geometry parts (its EINS's scene parent): placed by that part's
    // instance (its procedural motion included) x local, local then relative to that part (Adopt: STATIC_PrizeSparkles'
    // emitters under its spinning STATIC_PrizeSparklesA / B)
    int parentPart = -1;
    bool ownMotion = false;         // its own instance's procedural motion (an adopted part: the caller sets it)
};
struct Entity {
    Entity();
    ~Entity();
    int id = -1;
    std::string name;               // its entity name (entityName, or the def's name with a number)
    std::string object;             // the director object it was spawned as ("BentleyIntro")
    const EntityDef* def = nullptr;
    Mat4 base;                      // where it was placed (the spawn point's world transform)
    Mat4 world;                     // base x root motion
    bool lockRenderY = false;       // ItemCollect LockY keeps the rendered pickup upright in world space
    bool visible = true;
    int shade = 0x7f;               // the ambient cube's scale word (InstanceState::cubeScale)
    float alpha = 1;                // the entity's fade (vf34: 0..255 / 255; FrontEnd: Dimitri at the prize views)
    bool overlay = false;           // drawn over the scene (agl InstanceState::overlay: a HUD piece)
    // a HUD prefab the game code places in front of the scene's camera (the minigames' GameMenu / ChallengeMenu /
    // ScoreMenu): drawn in the HUD's pass (renderPass 0x20, after the post chain: sharp over the depth of field and the
    // pause blur, the UI's lights), moved from the scene camera's view to the HUD camera's (World::SetSceneToHud)
    bool hudPass = false;
    // with hudPass: its transform is in the HUD camera's space already (the prize counter's cursor and zoomed prize:
    // the game code moves them into the HUD itself, FUN_002f0d58 / FUN_002ed470)
    bool hudSpace = false;
    // with hudPass from the scene: lit by the scene's lights where it is in the scene (the freeze screen's FreezeEntity:
    // System Cracker's ship over HACK COMPLETE's swirl keeps its scene look), not as a HUD piece
    bool hudSceneLit = false;
    int hudAccentLight = -1;        // the authored point light for a zoomed prize
    std::vector<Part> parts;
    struct PrefabMotion;
    std::unique_ptr<PrefabMotion> prefabMotion;
    // the skeleton and its pose
    const hp::hk::Skeleton* skeleton = nullptr;
    std::vector<Qs> pose;           // local, per skeleton bone
    std::vector<Mat4> model;        // model space, per skeleton bone
    std::vector<Mat4> invBind;      // the reference pose's model transforms, inverted
    struct BoneRotation {
        size_t bone;
        Mat4 rotation;
    };
    std::vector<BoneRotation> boneRotations;   // parent-space rotations applied to the blended pose at each joint's pivot
    const AnimSet* animSet = nullptr;
    const AnimSetClip* setClip = nullptr;   // the AnimSet clip playing (its AnimEvents), with the animation picked
    uint32_t setAnimHash = 0;
    bool animFresh = false;                 // (its first frame: an event at 0 % fires)
    game::Director* animScript = nullptr;   // the last RPlayDirScript's instance (RStopDirScript)
    AnimPlayer player;
    std::array<float, 4> motionStart{0, 0, 0, 0};
    game::Director* lifetime = nullptr;
    bool lifetimePending = false;  // started at the entity's first update
    float lifeRemaining = -1;      // EntitySimple's authored LifetimeMax
    std::string pendingLifetimeState;  // scene state to enter after the lifetime's startup actions
    using Chain = ProcAnimChain;
    Vec3 lastPos{0, 0, 0};                  // the world position last frame (the chains' entity velocity)
    bool hasLastPos = false;
    std::vector<Chain> chains;
    // the eyes (ProcEyes): the skeleton bones (eyeball, control, lid, lid control) and the instance + material to write
    struct Eye {
        const EyeDef* def = nullptr;
        int bones[4]{-1, -1, -1, -1};
        int instance = -1;
        uint32_t material = 0;
        float words01[2]{1, 9.75f};   // the material's own words 0, 1 (MTLH: the iris frames, the projector's fov in degrees)
        // the controller's record (0xdc bytes, 0x20c4d8): +0x30 the wait drawn for the next blink, +0x34 the time
        // waited, +0x38 the blink's time, +0x3c / +0x40 the lids' blink values when not blinking (the clips' float
        // tracks <Name>_UpperLid_Blink / _LowerLid_Blink), +0x44 / +0x48 the lids' angles (_UpperLid_Angle /
        // _LowerLid_Angle, degrees -> radians) -> words 24 / 25 / 26 / 27
        float wait = 0, waited = 0, blinkTime = 0, upperBlink = 0, lowerBlink = 0, upperAngle = 0, lowerAngle = 0;
        float words24[2]{0, 0};
    };
    std::vector<Eye> eyes;
    // AttachObject (the directors' action): placed every frame on another entity's bone at one of its GeomDef's
    // locators, times an offset (PosX/Y/Z, ROTX/Y/Z)
    int attachTo = -1, attachBone = -1;
    int attachPart = -1;            // or one of the target's rigid parts (AttachObject Part = a node of its prefab:
                                    // System Cracker's STATIC_SpaceShipGun, the muzzle flashes turn with the gun)
    Mat4 attachLocal;
    // TranslationOnly="1": only the target's position is followed, not its turn (the spark's indicators: the ball
    // rolls); attachOrient: a turn / scale the game sets on top (the spark's InputIndicator, FUN_002d3590)
    bool attachTranslationOnly = false;
    Mat4 attachOrient;
    // the HUD pass taken from the entity it is attached to (a freeze screen's FreezeEntity draws what hangs on it:
    // System Cracker's muzzle flashes over HACK COMPLETE's swirl, RPCS3 scN_win3); given back when the target leaves it
    bool hudFromAttach = false;
    // the entity's sounds (FUN_00098b90): AttachToEntity's 4 slots (round robin, +0x100: moved with the entity) and
    // AttachToAnim's 8 on the anim component (+0x180, FUN_0021f390); stopped when the entity goes (C8dfb48::vf10)
    struct Sound {
        uint32_t handle = 0, nameHash = 0;
        bool follow = false;   // AttachToEntity: the position follows the entity
    };
    std::vector<Sound> sounds;
    int soundSlot = 0;         // (+0xac bits 19-21: the next AttachToEntity slot)
};

// ---------------------------------------------------------------- the camera
struct CameraRig {
    // the animated camera: the "Camera" skeleton's clips (GamePlayAnim object="Camera")
    AnimPlayer anim;
    Mat4 animWorld;                 // the camera bone's world transform (x right, y up, looks down -z)
    float animFov = 55;
    bool animDone = true;
    // pushed cameras (PushCamera / PopCamera): a look-at from a target
    struct Pushed {
        std::string type;           // CameraType ("CloseUp")
        Vec3 target{}, offset{};
        float horizRange = 0, vertRange = 0, horizSpeed = 0, vertSpeed = 0;
        ape::MouseOrbit mouseOrbit;
        float yaw = 0, pitch = 0;   // the orbit (degrees, within the ranges)
        Mat4 from;                  // the camera when pushed: the orbit turns it about the target (at 0, 0: the same shot)
    };
    std::vector<Pushed> stack;
    float ease = 0, easeTime = 0;   // blending between the animated camera and the pushed one (0..1 towards pushed)
    bool easingOut = false;
    Mat4 world;                     // the result
    float fov = 55, nearZ = 1, farZ = 180;
};

// ---------------------------------------------------------------- the world
class World {
public:
    World();
    ~World();
    // the level (its first pack), its definitions from the level's XMBs, everything entity-owned hidden
    bool Load(const ape::ApeLevel& level, const std::vector<game::LevelXmb>& xmbs, std::string* error);
    void Unload();
    bool LoadHudSource(const ape::ApeLevel& level);
    bool Loaded() const { return m_level != nullptr; }
    const std::string& Name() const { return m_name; }

    agl::Level* Render() { return m_level.get(); }
    const hp::Level& Scene() const;   // the pack's scene records (the render layer's parse of the same pack)
    AnimLib& Anims() { return m_anims; }

    // scene records by name
    const hp::Instance* Instance(const std::string& name) const;
    Mat4 InstanceWorld(const hp::Instance& in) const;
    bool PointWorld(const std::string& name, Mat4* out) const;   // a PNTC (or any instance) by name
    // shows / hides one of the level's own instances by name with everything under it (prizes, packages); the count
    int SetInstanceTreeVisible(const std::string& name, bool visible);
    // the render instance (agl::Level::instances) of one of the level's own instances by name hash, -1 none
    int RenderInstance(uint32_t nameHash) const {
        const auto it = m_instanceByHash.find(nameHash);
        return it == m_instanceByHash.end() ? -1 : it->second;
    }

    // definitions
    const EntityDef* Def(const std::string& name) const;
    const AnimSet* FindAnimSet(const std::string& name) const;
    size_t DefCount() const { return m_defs.size(); }

    // entities
    Entity* Spawn(const std::string& defName, const Mat4& where, const std::string& entityName = std::string(),
                  const std::string& object = std::string());
    Entity* Get(int id);
    Entity* Find(const std::string& entityName);
    void Remove(int id);
    bool EnableHudMarker(int entity, uint32_t component, bool enabled);
    // The active stage can retire gameplay state owned by a removed entity. Cleared on unload.
    void (*onEntityRemoved)(int id) = nullptr;
    void SetVisible(Entity& e, bool visible, bool propagateChildren = false);
    void EnablePrefabMotion(Entity& e);
    bool SwapGeometry(Entity& e, uint32_t geomDef);
    void SetTransform(Entity& e, const Mat4& where);   // the entity's base (no root motion) and its parts
    // the scene camera's view -> the HUD camera's (world/hud3d.cpp, each frame): the hudPass entities' parts
    void SetSceneToHud(const Mat4& m) { m_sceneToHud = m; }
    void animEvent(int entityId, const ape::XmbNode& event);   // (an AnimEvent's actions)
    // a sound on an entity (FUN_00098b90): attach = the AttachType's hash (AttachToEntity 0x7641a763 / AttachToAnim
    // 0x411d6991 / Ambient 0xf59e7e78 = 2D / anything else: once at the entity's position); 0 = nothing started
    uint32_t PlayEntitySound(Entity& e, const std::string& sound, uint32_t attach, bool is3D = true, float volume = 1.0f,
                             const std::string& part = std::string(), uint32_t exclusivityGroup = 0, int exclusivityPriority = 0);
    void StopEntitySounds(Entity& e, uint32_t nameHash = 0);   // (0: all of them)
    // a geometry definition as an entity of its own (Director SpawnObject Def="STATIC_...": effects, warps)
    Entity* SpawnGeom(const std::string& geomName, const Mat4& where, const std::string& object = std::string());
    // a level instance (and every instance under it) taken over by an entity of the definition: the level's
    // entity-owned iProps (INST_EnemyGeneratorB01, INST_SC_GemA04 ... flag 0x400), shown and moved by the game
    Entity* Adopt(const std::string& instanceName, const std::string& defName);
    // the level's prefab placements: a geometry instance whose definition is a prefab's root (an entity-owned
    // template at the origin with parts under it: STATIC_WallEdgeAC + its neon strips, glows, inner walls) gets the
    // template's parts, placed relative to it (static: no entity). Returns the number of parts placed.
    // placedToo: also the level's placed instances that carry 0x400 (0x401 / 0x411: the FrontEnd street's signs,
    // INST_PARSignMonkey1 ...; a minigame's are iProps its entities adopt with their parts)
    // placedOk: which placed instances get their template's parts (Alter Ego: every one but the iProps its entities
    // adopt and place themselves: the circuit board's INST_CircuitGrid* get their STATIC_CircuitGrid layers, the
    // INST_AlterEgoBit* pickups are not drawn twice)
    int ExpandPrefabs(bool placedToo = false, const std::function<bool(const hp::Instance&)>& placedOk = {});
    // the camera from the game code (a minigame's own camera): world transform (x right, y up, looks down -z), fov
    void SetCamera(const Mat4& world, float fovY);
    void SetShade(Entity& e, int shade);
    // AttachObject: e follows target's bone `part` (or the locator's bone) at the locator (a GeomDef LCRD of one of
    // target's parts; empty: the bone itself) x offset. False if target has neither.
    bool Attach(Entity& e, Entity& target, const std::string& part, const std::string& locator, const Mat4& offset, bool translationOnly = false);
    // the emitters of an entity: their spawn rate (the directors' h_2eae8975 rate="N"; < 0: the definition's)
    void SetEmitRate(Entity& e, float rate);
    void SetMaterialColour(const std::string& material, const uint8_t rgba[4]);   // (SetColor on a director's <Material>)
    bool SetPropTextureColour(uint32_t geometry, uint32_t texture, const uint8_t rgba[4]);
    void SetAlpha(Entity& e, float alpha);   // vf34 (0..1): hidden at 0, the instance colour's alpha between
    // plays a clip of the entity's AnimSet (by clip name) or an animation by name; false if neither exists
    bool PlayAnim(Entity& e, const std::string& clipOrAnim, float speed, float blend, EndState end, bool extractMotion,
                  float* duration = nullptr);
    void StopAnim(Entity& e);
    const std::vector<std::unique_ptr<Entity>>& Entities() const { return m_entities; }
    // copies of the level's render instances under a scene instance (itself included): the HUD geometries' prefabs
    // (world/hud3d.cpp), hidden; (render instance, scene instance) pairs. ReleaseClones hides them and keeps their
    // slots for the next copies of the same instances.
    std::vector<std::pair<int, int>> CloneTree(const std::string& rootName);
    void ReleaseClones(const std::vector<std::pair<int, int>>& clones);

    // the camera
    CameraRig& Camera() { return m_camera; }
    bool PlayCamera(const std::string& anim, float speed, float blend);
    void PushCamera(const CameraRig::Pushed& p, float ease);
    void PopCamera(float easeTime);
    void SetStaticCamera(const Mat4& world, float fovY);   // a level camera (CAMH), no animation
    // called when the animated camera's clip ends (the FrontEnd mechanic sends OnCameraDone to its director)
    std::function<void()> onCameraDone;

    // Advance entities and the camera. A player position anchors the audio listener when supplied.
    void Update(float dt, float stickX = 0, float stickY = 0, const Vec3* listenerTarget = nullptr);
    agl::View View(float aspect) const;
    void Draw(int width, int height);

    // the scene's statistics (--world-dump)
    void Dump(FILE* out);
    // what the world holds (--leak-check, notes/ENGINE.md "Resource lifetime / leak check")
    struct Counts {
        size_t entities = 0, defs = 0, geomDefs = 0, parts = 0;
        size_t freeInstances = 0, freeEmitters = 0, freeLights = 0, clones = 0, placedTemplates = 0, spawnNames = 0;
    };
    Counts Count() const;

private:
    void applyEntity(Entity& e, float dt = 0);
    void procAnim(Entity& e, float dt);
    void poseModels(Entity& e);
    void updateCamera(float dt, float sx, float sy);
    std::string m_name;
    std::unique_ptr<agl::Level> m_level;
    AnimLib m_anims;
    std::map<uint32_t, EntityDef> m_defs;
    struct HudMarker {
        int entity;
        const HudMarkerDef* def;
        std::string name;
        bool enabled;
    };
    std::vector<HudMarker> m_hudMarkers;
    void addHudMarkers(const Entity& entity);
    void updateHudMarkers();
    std::map<uint32_t, AnimSet> m_animSets;
    std::map<uint32_t, int> m_instanceByHash;      // agl instance index by name hash (the level's own)
    std::vector<std::unique_ptr<Entity>> m_entities;
    bool m_entitiesInOrder = true;   // of their ids (one spawned while another was being made may come before it): Get
    // the level's ambient sound triggers (h_e65ddb0f, C8dd910: Bank, sound, objPrefix) and sound zone triggers
    // (h_184a4683, FUN_001ca4d0: SoundZone, objPrefix): the HVK bodies named after the prefix, boxes in their own space
    struct AmbTrigger {
        std::string name, sound, zone;
        std::array<float, 4> rot{0, 0, 0, 1};   // the body's rotation (x, y, z, w) and position
        std::array<float, 3> pos{0, 0, 0}, lo{0, 0, 0}, hi{0, 0, 0};
        uint32_t handle = 0;
        bool active = false;
        bool settings = false;                   // (its sound's SPMD fade distances read)
        std::array<float, 6> ext{0, 0, 0, 0, 0, 0};
        float curve = 1;
    };
    std::vector<AmbTrigger> m_ambient;
    std::string m_zoneBefore;
    void loadAmbient(const ape::ApeLevel& level);
    void updateAmbient();
    void stopAmbient();
    int m_nextId = 1;
    std::map<uint32_t, int> m_spawnCount;
    std::map<int, std::vector<int>> m_freeInstances;   // template instance -> clones no entity uses any more
    Mat4 m_sceneToHud;
    std::map<int, std::vector<int>> m_freeEmitters;    // source emitter -> cloned emitters no entity uses any more
    std::map<int, std::vector<int>> m_freeLights;      // source light -> copies no entity uses any more
    std::map<uint32_t, int> m_placedTemplates;         // a geometry with no scene instance: its one hidden PlaceModel
    int cloneLight(uint32_t nameHash, const Mat4& world, int* source);
    std::map<int, int> m_cloneTemplate;                // CloneTree's copies -> the instance they copy
    std::vector<std::unique_ptr<EntityDef>> m_geomDefs;   // SpawnGeom's definitions (one per geometry)
    std::map<uint32_t, int> m_templates;                 // prefab root (scene instance) by name hash
    void findTemplates();
    // e == nullptr: static parts; partInst: each part's scene instance appended (their bones: Adopt)
    void addTemplateParts(Entity* e, int templ, const hp::Instance& placement, std::vector<const hp::Instance*>* partInst = nullptr);
    CameraRig m_camera;
};

World& Current();               // the running world (the FrontEnd level, then a minigame's)

// the scene view as drawn, after the game's camera (the debug menu's free camera and Freeze Camera put theirs in; the
// game's camera keeps running: its own logic, the HUD's placement and the cursor's picking see the game's view)
using ViewHook = void (*)(agl::View& view);
void SetViewHook(ViewHook hook);

// the director actions on the world (world/actions.cpp): installs the game::Director action handler
void Actions_Install();
bool Actions_Run(game::Director& d, const ape::XmbNode& action);

}  // namespace world
