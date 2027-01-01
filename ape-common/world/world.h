#pragma once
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
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "agl/agl.h"
#include "../mouse_input.h"
#include "../rng.h"
#include "../scene.h"
#include "../xmbl.h"
#include "anim.h"
#include "procanim.h"

namespace ape { class Director; }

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
    float speed = 1;                // speed="0.8" (ElectricSweepLeft): the clip's play rate (used with World::animSetClipSpeed)
    bool random = false;            // AnimClipRandom (a draw of the game RNG each time it is played)
    bool loop = false;
    // A nonzero AnimName hash restricts the event to that animation.
    struct Event {
        enum class Timing { ClipTime, Percentage, ElapsedTime, Exit };
        Timing timing = Timing::ClipTime;
        float at = 0;
        uint32_t animHash = 0;
        ape::XmbNode node;
    };
    std::vector<Event> events;
};
struct AnimSet {
    std::string name;
    std::map<uint32_t, AnimSetClip> clips;   // by clip name hash
    // (Sly 4) inherit="Sly_AnimSet_Default": the clips it does not have come from that set; h_a80f1e14 the skeleton map
    // they are played through ("SKELMAP_SlyToRioichi": another character's clips on this skeleton)
    std::string inherit, skelMap;
    const AnimSet* parent = nullptr;
    // the clip by name hash here or up the inherit chain (*inherited: it came from a parent set)
    const AnimSetClip* Find(uint32_t clip, bool* inherited = nullptr) const;
};
// (Sly 4) a Havok hkaSkeletonMapper (the level's HKMF files: SKELMAP_SlyToRioichi ...): skeleton A's pose (the clip's)
// mapped onto skeleton B. simple: bone B's model transform = bone A's x aFromB; chains: the chain's ends so, the bones
// between keep their local reference rotations blended to meet the end; unmapped bones keep B's local reference.
struct SkeletonMapper {
    std::string name, skeletonA, skeletonB;
    std::vector<std::string> bonesA, bonesB;   // the file's skeletons' bone names (their indices: the mappings')
    struct Simple {
        int a = -1, b = -1;
        Qs aFromB;
    };
    struct Chain {
        int startA = -1, endA = -1, startB = -1, endB = -1;
        Qs startAFromB, endAFromB;
    };
    std::vector<Simple> simple;
    std::vector<Chain> chains;
    std::vector<int> unmapped;
    Qs extractedMotion;
    bool keepUnmappedLocal = true;
    int type = 0;   // 0 ragdoll, 1 retargeting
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
    std::string offscreenHud;
    float range = -1;
    std::array<uint8_t, 4> colour{255, 255, 255, 255}, offscreenColour{255, 255, 255, 255};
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
    Vec3 characterTargetOffset{0, 1, 0};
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
    bool hidden = false;            // SetPartVisible: this part (and its prefab children) hidden on a shown entity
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
    // (Sly 4) the entity's colour (+0x13c, the instance colour's RGB: the radar's compass pieces in the character's
    // colour, FUN_0029d58c); off: the parts keep their instance colour
    bool tinted = false;
    float tint[3]{1, 1, 1};
    bool overlay = false;           // drawn over the scene (agl InstanceState::overlay: a HUD piece)
    // (Sly 4) drawn only into this agl offscreen view (agl::DrawOffscreenView: the binocucom's speaker actors, FUN_0036a5f0's
    // render flags 0xd000); its emitters and lights off; 0: in the scene
    uint8_t offscreenView = 0;
    // a HUD prefab the game code places in front of the scene's camera (the minigames' GameMenu / ChallengeMenu /
    // ScoreMenu): drawn in the HUD's pass (renderPass 0x20, after the post chain: sharp over the depth of field and the
    // pause blur, the UI's lights), moved from the scene camera's view to the HUD camera's (World::SetSceneToHud)
    bool hudPass = false;
    // (Sly 4) the game code's cel outline colour and own width for its instances (+0x220 / +0x228, FUN_0011fff0: the
    // characters' damage / poison flash); unset: the instances keep theirs (the def's OutlineColor at 7.25)
    bool outlineSet = false;
    uint8_t outline[4]{25, 25, 25, 255};
    float outlineWidth = 7.25f;
    // with hudPass: its transform is in the HUD camera's space already (the prize counter's cursor and zoomed prize:
    // the game code moves them into the HUD itself, FUN_002f0d58 / FUN_002ed470)
    bool hudSpace = false;
    // with hudPass from the scene: lit by the scene's lights where it is in the scene (the freeze screen's FreezeEntity:
    // System Cracker's ship over HACK COMPLETE's swirl keeps its scene look), not as a HUD piece
    bool hudSceneLit = false;
    int hudAccentLight = -1;        // the authored point light for a zoomed prize
    // its geometry's bounding radius (ApeObj vf40, Sly 4 FUN_0058051c: the box becomes the GeomDef box's centre +- r,
    // the sphere radius r -- the frustum test and the LOD choice); 0: the GeomDef's own bounds
    float boundRadius = 0;
    std::optional<uint32_t> lightGroupOverride;
    bool scaledHudLighting = false;
    // (Sly 4) a director Crossfade (parse FUN_00070390, run FUN_00070bb8; the fade FUN_00129488 / FUN_001295e8): the
    // parts' own materials' alpha from `from` to `to` (0..1) over `duration`, the cross-fade materials (spec) under them;
    // restore (h_16c2f884): the cross-fade materials dropped at the end
    struct Crossfade {
        agl::CrossfadeSpec spec;
        float from = 1, to = 1, duration = 0, time = 0;
        bool restore = false;
    };
    std::optional<Crossfade> crossfade;
    std::vector<Part> parts;
    struct PrefabMotion;
    std::unique_ptr<PrefabMotion> prefabMotion;
    // the skeleton and its pose
    const hp::hk::Skeleton* skeleton = nullptr;
    std::vector<Qs> pose;           // local, per skeleton bone
    std::vector<Mat4> model;        // model space, per skeleton bone
    std::vector<Mat4> invBind;      // the reference pose's model transforms, inverted
    // (Sly 4) the mesh's own bones the skeleton lacks (Le Paradox's Mustache1/2_L/R under Nose1): the original's
    // ApeSkeleton is built from the model's bone records (FUN_00581520, 0x70 bytes each, the parent at +100), so such a
    // bone keeps its bind transform under its parent and the ProcAnim chains find it. Indexed after the skeleton's
    // bones (skinBones / Chain::bones >= skeleton size); geomModel is their model transforms this frame
    struct GeomBone {
        uint32_t nameHash = 0;
        int parent = -1;   // a skeleton bone, or skeleton size + an earlier GeomBone
        Mat4 rel;          // bind(parent)^-1 * bind(bone), from the GeomDef's records
    };
    std::vector<GeomBone> geomBones;
    std::vector<Mat4> geomModel;
    size_t SkeletonBones() const { return skeleton ? model.size() : 0; }
    const Mat4& BoneModel(int b) const { return size_t(b) < model.size() ? model[size_t(b)] : geomModel[size_t(b) - model.size()]; }
    Mat4& BoneModel(int b) { return size_t(b) < model.size() ? model[size_t(b)] : geomModel[size_t(b) - model.size()]; }
    struct BoneRotation {
        size_t bone;
        Mat4 rotation;
        // (boneModelRotations only) about this model-space point instead of the joint's pivot: the bone swung with a
        // limb whose bones are not its children (Sly 4's wheelchair arms: every Arm_* bone a child of Chair_Body)
        bool aboutPoint = false;
        Vec3 point{};
    };
    std::vector<BoneRotation> boneRotations;   // parent-space rotations applied to the blended pose at each joint's pivot
    // (Sly 4) model-space rotations at a joint's pivot (the shooting component's spine twist, FUN_002ca150's pose
    // modifiers: the rotation in the character's frame, turned into the joint's parent space at pose time)
    std::vector<BoneRotation> boneModelRotations;
    // (Sly 4) the game's post-animation callback (FUN_0046b618, e.g. the wheelchair arms' FUN_002bf770): run at the end
    // of each pose with the skeleton's model transforms and the entity's world; it may move bones' model transforms
    std::function<void(Entity&)> postPose;
    // the AnimTree's layers over the base clip (Sly 4's <animation><tree>: an h_19a18bc2 node "UpperBody" with a
    // <ChannelMap> of per-bone ROTAlpha / TransAlpha, the "Additive" node): each plays its own clip; a track of the
    // layer's clip replaces the base pose's bone by the mask's weights (an additive layer multiplies onto it); bones
    // the layer's clip has no track for keep the base pose. The layer fades in / out over its blend times.
    struct Layer {
        uint32_t name = 0;
        AnimPlayer player;
        const AnimSetClip* setClip = nullptr;
        const hp::hk::Skeleton* retargetFrom = nullptr;
        uint32_t setAnimHash = 0;
        bool animFresh = false;
        std::vector<float> rotAlpha, transAlpha;   // per skeleton bone (empty: 1)
        bool additive = false;
        float alpha = 1;                           // the node's Alpha
        float weight = 0, fadeIn = 0, fadeOut = 0;
        bool stopping = false;
    };
    std::vector<Layer> layers;
    // (Sly 4) the IK component's two-joint solvers of type "layer" (<IK><h_75215015 Type="layer">, FUN_00292618; run
    // by the pose's post-process FUN_0034d1a8 after the AnimTree's layers are combined): the playable characters'
    // Leg_L / Leg_R. The UpperBody mask gives the attack clip the pelvis and the thighs / shins, so the legs would
    // stand in the attack's pose; each solver turns the chain first -> second -> end (hip, knee, ankle) so the effector
    // (the ankle) reaches its model-space place in the reference layer's pose (Layer="": the AnimTree's first node,
    // the locomotion), its model rotation the reference's: the legs keep walking under an upper-body attack.
    struct LayerIk {
        uint32_t layer = 0;                     // the reference layer's name hash (0: the base pose)
        int first = -1, second = -1, end = -1, effector = -1;   // skeleton bones (second a child of first, end of second)
        std::array<float, 3> hinge{0, 0, 1};   // HingeAxis in the second joint's frame
        float gain = 1;                         // the weight's goal (gain)
        float weight = 0;                       // approaches gain at Animation.IK.TwoJointSolver.Interp
        float interp = 0.2f;
        float hingeSense = 1;                   // the knee's bend about the hinge when the chain is straight (+1 / -1)
    };
    std::vector<LayerIk> layerIk;
    const AnimSet* animSet = nullptr;
    const AnimSetClip* setClip = nullptr;   // the AnimSet clip playing (its AnimEvents), with the animation picked
    uint32_t setAnimHash = 0;
    bool animFresh = false;                 // (its first frame: an event at 0 % fires)
    ape::Director* animScript = nullptr;   // the last RPlayDirScript's instance (RStopDirScript)
    AnimPlayer player;
    // the playing clip is another skeleton's (an AnimSet's skeleton map / <Anim map>): its bones' rotations on this
    // skeleton, this skeleton's own bone lengths, the root's height scaled (world.cpp "retarget")
    const hp::hk::Skeleton* retargetFrom = nullptr;
    std::array<float, 4> motionStart{0, 0, 0, 0};
    ape::Director* lifetime = nullptr;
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
    // the attachment frame's turn is the target entity's own, only its place the bone's (Sly 4's attachment flag
    // 0x40000000, FUN_000d7a00: Murray's carried item, FUN_00121fa8 with its last argument 1 -- held level as he walks)
    bool attachEntityTurn = false;
    Mat4 attachOrient;
    // the HUD pass taken from the entity it is attached to (a freeze screen's FreezeEntity draws what hangs on it:
    // System Cracker's muzzle flashes over HACK COMPLETE's swirl, RPCS3 scN_win3); given back when the target leaves it
    bool hudFromAttach = false;
    bool entityChild = false;   // spawned as its parent definition's <EntityChild> (removed with it)
    // (Sly 4) that parent: the child stays its parent's through a DetachEntity (FUN_000d72c0 takes it off the parent's
    // attachment list only); -1: the entity it is attached to
    int childOf = -1;
    int ChildOf() const { return childOf >= 0 ? childOf : attachTo; }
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
    int parent = -1;                // (h_a1df0c27 ChildEntity="Camera_Default"): the clip plays in this entity's frame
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
    explicit World(ape::Rng& random);
    virtual ~World();

    using LevelLoader = std::function<std::unique_ptr<agl::Level>(const agl::LoadOptions&, std::string*)>;
    struct LevelInput {
        std::string name;
        LevelLoader load;
        // Documents must outlive the loaded world, which retains nodes for entity definitions and clip events.
        std::span<const ape::XmblDocument* const> entityDocs;
        std::span<const ape::XmblDocument* const> animDocs;
        std::function<agl::LevelSettings()> settings;
    };
    bool Load(const LevelInput& level, std::string* error);
    void Unload();
    bool LoadHudSource(const LevelLoader& loadLevel);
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
    // the ids of the entities spawned as `parent`'s <EntityChildren>
    std::vector<int> EntityChildren(int parent) const;
    virtual bool EnableHudMarker(int, uint32_t, bool) { return false; }
    // The active stage can retire gameplay state owned by a removed entity. Cleared on unload.
    void (*onEntityRemoved)(int id) = nullptr;
    // AnimSets' inherit chains and their skeleton maps (Sly 4's ancestors play Sly's clips: Rioichi_AnimSet_Default
    // inherit="Sly_AnimSet_Default" through SKELMAP_SlyToRioichi; off: the Hackpack)
    bool animSetInheritance = false;
    // the AnimSet clips' own speed attribute multiplies the play rate (Sly 4: El Jefe's ElectricSweepLeft 0.8,
    // ElectricGridEnd 3.0, FireBall_Throw_Burst6_Fast 2.0 ...; off: the Hackpack)
    bool animSetClipSpeed = false;
    bool gamePlayAnimExtractMotion = false;  // GamePlayAnim defaults to extracted motion in Sly 4
    // a skinned instance's frustum box centre moves by its pose's bone-1 offset (the Hackpack's FUN_00449540); off: only
    // the half extents grow by it (Sly 4's FUN_00579cd0)
    bool skinBoxFollowsPose = true;
    // the meshes' bones the skeleton lacks follow their mesh parent and can carry ProcAnim chains (Sly 4's ApeSkeleton
    // from the model's bones, FUN_00581520); off: drawn in their bind pose (the Hackpack, unverified there)
    bool geomOnlyBones = false;
    // the entity definition's OutlineColor sets its instances' cel outline colour (Sly 4: FUN_0011bd90 def +0xb8, alpha 0
    // = none); off: the fixed 0x191919ff (the Hackpack)
    bool defOutlineColour = false;
    // the camera clips' extracted motion moves the camera as an entity's clip moves it (Sly 4); off: the
    // tracks alone (the Hackpack, unverified there)
    bool cameraClipMotion = false;
    // (Sly 4, with animSetInheritance) the game's skeleton maps: a clip of skeleton A played on B goes through the mapper
    // A -> B when there is one (else the by-name retarget)
    std::vector<SkeletonMapper> skeletonMappers;
    void SetVisible(Entity& e, bool visible, bool propagateChildren = false);
    // a prefab part and the parts under it shown / hidden on the entity (SetVisible Part="STATIC_SlyBicomIGCL"); the
    // parts it changed
    int SetPartVisible(Entity& e, const std::string& part, bool visible);
    // (Sly 4, the safes' gears) the entity's parts under a prefab node (the node's own part included), and the node's and
    // its scene parent's transforms in the parts' space (Part::local), from the scene: the game code turns the node (its
    // local rotation set, FUN_001e79a8) and the parts under it follow. Empty: no part is under a node of that name.
    std::vector<int> PartsUnderNode(const Entity& e, const std::string& node, Mat4* nodeLocal, Mat4* parentLocal) const;
    void EnablePrefabMotion(Entity& e);
    bool SwapGeometry(Entity& e, uint32_t geomDef);
    void SetTransform(Entity& e, const Mat4& where);   // the entity's base (no root motion) and its parts
    // the scene camera's view -> the HUD camera's (world/hud3d.cpp, each frame): the hudPass entities' parts
    void SetSceneToHud(const Mat4& m);
    // a sound on an entity (FUN_00098b90): attach = the AttachType's hash (AttachToEntity 0x7641a763 / AttachToAnim
    // 0x411d6991 / Ambient 0xf59e7e78 = 2D / anything else: once at the entity's position); 0 = nothing started
    // (the defaults play on the shared ape::audio SoundMgr: world_sound.cpp; the Hackpack's world has its own)
    // surfaceType >= 0: the sound's local register 1 (Sly 4's "use surface data", FUN_000db348's p7: surfaceType)
    virtual uint32_t PlayEntitySound(Entity& e, const std::string& sound, uint32_t attach, bool is3D = true, float volume = 1.0f,
                                     const std::string& part = {}, uint32_t exclusivityGroup = 0, int exclusivityPriority = 0,
                                     int surfaceType = -1);
    virtual void StopEntitySounds(Entity& e, uint32_t nameHash = 0);   // (0: all of them)
    // an AnimEvent's RPlaySndSFX / RStopSndSFX on the entity (FUN_00098b90 by AttachType; AttachTypePlayer instead
    // when the entity is soundPlayer); false: not a sound action
    bool AnimEventSound(int id, const ape::XmbNode& action);
    // each frame after the advance: AttachToEntity sounds follow their entity, finished ones are dropped (FUN_0021e328)
    void UpdateEntitySounds();
    int soundPlayer = -1;   // the entity whose RPlaySndSFX use AttachTypePlayer when they have one (the player)
    std::function<bool(int entity)> sneaking;   // RPlayFootstep: the character sneaks (its stealth footstep)
    // (Sly 4) the surface type under / held by a character (its proxy's support body's SurfaceType, a climb
    // path's surface), passed to its RPlayFootstep / RPlaySndSFX UseSurfaceData sounds as register 1 (FUN_000db348
    // p7); -1: not known (no register set)
    std::function<int(int entity)> surfaceType;
    // a geometry definition as an entity of its own (Director SpawnObject Def="STATIC_...": effects, warps)
    // (skeleton: the rig its clips animate, for a geometry no entity definition names one for: the binocucom frames)
    Entity* SpawnGeom(const std::string& geomName, const Mat4& where, const std::string& object = std::string(),
                      const std::string& skeleton = std::string());
    // a level instance (and every instance under it) taken over by an entity of the definition: the level's
    // entity-owned iProps (INST_EnemyGeneratorB01, INST_SC_GemA04 ... flag 0x400), shown and moved by the game
    Entity* Adopt(const std::string& instanceName, const std::string& defName);
    // an entity's instance record's own <EntityChildren> (the instance parser FUN_000cc920 reads them into the record's
    // child list, +0x10, through FUN_000c9ab8 as the definition parser does: England's INST_ENShipA1 carries its safe
    // INST_Safe1, catapult and target), spawned on it as the definition's are
    void SpawnChildren(Entity& parent, const ape::XmbNode& record);
    // the level's prefab placements: a geometry instance whose definition is a prefab's root (an entity-owned
    // template at the origin with parts under it: STATIC_WallEdgeAC + its neon strips, glows, inner walls) gets the
    // template's parts, placed relative to it (static: no entity). Returns the number of parts placed.
    // placedToo: also the level's placed instances that carry 0x400 (0x401 / 0x411: the FrontEnd street's signs,
    // INST_PARSignMonkey1 ...; a minigame's are iProps its entities adopt with their parts)
    // placedOk: which placed instances get their template's parts (Alter Ego: every one but the iProps its entities
    // adopt and place themselves: the circuit board's INST_CircuitGrid* get their STATIC_CircuitGrid layers, the
    // INST_AlterEgoBit* pickups are not drawn twice)
    int ExpandPrefabs(bool placedToo = false, const std::function<bool(const hp::Instance&)>& placedOk = {});
    // a static prefab placement's part (ExpandPrefabs: INST_CostumeA1's STATIC_CostumeClothesA) shown or hidden; the
    // number of parts changed; partGeom empty: all of them (Sly 4: the hideout's costume mannequins, adopted as entities
    // for their directors: the static copies go)
    int SetPrefabPartVisible(const std::string& placed, const std::string& partGeom, bool visible);
    // the camera from the game code (a minigame's own camera): world transform (x right, y up, looks down -z), fov
    void SetCamera(const Mat4& world, float fovY);
    void SetShade(Entity& e, int shade);
    // AttachObject: e follows target's bone `part` (or the locator's bone) at the locator (a GeomDef LCRD of one of
    // target's parts; empty: the bone itself) x offset. False if target has neither.
    bool Attach(Entity& e, Entity& target, const std::string& part, const std::string& locator, const Mat4& offset, bool translationOnly = false);
    Mat4 ObjectPose(const Entity& target, const std::string& part, const std::string& locator) const;
    // the emitters of an entity: their spawn rate (the directors' h_2eae8975 rate="N"; < 0: the definition's)
    void SetEmitRate(Entity& e, float rate);
    void StartTrail(int entity, const ape::XmbNode& action);

    void SetMaterialColour(const std::string& material, const uint8_t rgba[4]);   // (SetColor on a director's <Material>)
    bool SetPropTextureColour(uint32_t geometry, uint32_t texture, const uint8_t rgba[4]);
    // (Sly 4) Crossfade: false when a material of the entity's has no cross-fade material (nothing changes)
    bool StartCrossfade(Entity& e, const agl::CrossfadeSpec& spec, float from, float to, float duration, bool restore);
    void SetAlpha(Entity& e, float alpha);   // vf34 (0..1): hidden at 0, the instance colour's alpha between
    // plays a clip of the entity's AnimSet (by clip name) or an animation by name; false if neither exists
    bool PlayAnim(Entity& e, const std::string& clipOrAnim, float speed, float blend, EndState end, bool extractMotion,
                  float* duration = nullptr);
    void StopAnim(Entity& e);
    // (Sly 4) the AnimTree's layers (Entity::Layer): a layer and its mask, a clip on it (an AnimSet clip or an animation
    // by name; faded in over blendIn), its stop (faded out over blendOut)
    void SetLayer(Entity& e, uint32_t layer, std::vector<float> rotAlpha, std::vector<float> transAlpha, bool additive, float alpha);
    bool PlayLayer(Entity& e, uint32_t layer, const std::string& clipOrAnim, float speed, float blendIn, EndState end,
                   float* duration = nullptr);
    void StopLayer(Entity& e, uint32_t layer, float blendOut);
    const Entity::Layer* FindLayer(const Entity& e, uint32_t layer) const;
    void SetLayerIk(Entity& e, std::vector<Entity::LayerIk> solvers);
    const std::vector<std::unique_ptr<Entity>>& Entities() const { return m_entities; }
    // the id the next spawned / adopted entity gets: it changes whenever an entity (a new name) comes in
    int NextEntityId() const { return m_nextId; }
    // copies of the level's render instances under a scene instance (itself included): the HUD geometries' prefabs
    // (world/hud3d.cpp), hidden; (render instance, scene instance) pairs. ReleaseClones hides them and keeps their
    // slots for the next copies of the same instances.
    std::vector<std::pair<int, int>> CloneTree(const std::string& rootName);
    void ReleaseClones(const std::vector<std::pair<int, int>>& clones);

    // the camera
    CameraRig& Camera() { return m_camera; }
    // end: EndState::Loop wraps the clip (a director's GamePlayAnim EndState="loop" on the camera: the front end's
    // FrontEnd_Camera fly-by); anything else holds the last frame and reports the end (onCameraDone)
    bool PlayCamera(const std::string& anim, float speed, float blend, EndState end = EndState::Hold);
    // the camera's clip in an entity's frame (the directors' attach of Camera_Default to an entity; -1: the world's)
    void SetCameraParent(int entity) { m_camera.parent = entity; }
    void PushCamera(const CameraRig::Pushed& p, float ease);
    void PopCamera(float easeTime);
    void SetStaticCamera(const Mat4& world, float fovY);   // a level camera (CAMH), no animation
    // called when the animated camera's clip ends (the FrontEnd mechanic sends OnCameraDone to its director)
    std::function<void()> onCameraDone;

    // A freeze screen (Sly 4: GameApp level state 8, FUN_00489348 / FUN_0048a6d0): the entities hold except the
    // ones listed (the action's <FreezeEntity>, and what is attached to them); the camera keeps running (RPCS3: the
    // intro's Shot09 camera clip goes on through the title card). Empty: nothing held. Off by default (the Hackpack's
    // minigames hold their own worlds).
    void SetFreeze(std::vector<int> running) { m_freezeRun = std::move(running), m_frozen = true; }
    void ClearFreeze() { m_freezeRun.clear(), m_frozen = false; }
    bool Frozen() const { return m_frozen; }
    // an entity that keeps running under the freeze (always true when nothing is frozen): a listed one or one
    // attached (attachTo, at any depth) to a listed one
    bool Runs(int id);
    // start an entity's pending lifetime now instead of at its first update (FUN_000abfa4: a weapon's projectile
    // enters its lifetime's start state as it launches, also under a freeze); false if the entity went with it
    bool StartPendingLifetime(int id);
    // Advance entities and the camera. A player position anchors the audio listener when supplied.
    void Update(float dt, float stickX = 0, float stickY = 0, const Vec3* listenerTarget = nullptr);
    agl::View View(float aspect) const;
    void Draw(int width, int height);
    // The debug view changes the draw camera while gameplay continues to use View().
    using ViewHook = void (*)(agl::View&);
    void SetViewHook(ViewHook hook) { m_viewHook = hook; }

    // the scene's statistics (--world-dump)
    void Dump(FILE* out);
    // what the world holds (--leak-check, notes/ENGINE.md "Resource lifetime / leak check")
    struct Counts {
        size_t entities = 0, defs = 0, geomDefs = 0, parts = 0;
        size_t freeInstances = 0, freeEmitters = 0, freeLights = 0, clones = 0, placedTemplates = 0, spawnNames = 0;
    };
    Counts Count() const;

    // ---------------------------------------------------------------- event listeners
    // The original's GameApp listener map (Sly 4: DAT_010bb738, a list per group hash): the director's
    // RegisterListener (FUN_00084cc0's action; Entity, default THIS) puts an entity in a group; BroadcastEvent
    // (FUN_0006eb50: Sender default THIS, Event, the data by dataType) queues {sender, listener, event, data} for the
    // group's listeners -- with a range > 0 only the entity listeners strictly closer than it to the sender's position
    // (FUN_0048f92c), else every listener (FUN_00470680); at most 128 queued (0x80); the queue is delivered once a frame
    // (FUN_0048f820) to each listener entity still alive (its event handler, vf 0xac: the game's handler here).
    // InsectSwarm_Lifetime's fireflies and the Fishing Caves' plants' SwarmToLight / SwarmBack (range 35) use it.
    struct ListenerEvent {
        int sender = -1, listener = -1;
        uint32_t group = 0, event = 0;
        uint32_t dataType = 0, data = 0;   // dataType: the hash of "entity" / "float" / "hash" / "int" (0: none)
    };
    void RegisterListener(uint32_t group, int entity);
    void UnregisterListener(uint32_t group, int entity);
    // queued for the next DeliverEvents; returns how many listeners it reached
    size_t BroadcastEvent(uint32_t group, uint32_t event, int sender, float range, uint32_t dataType = 0, uint32_t data = 0);
    void DeliverEvents(const std::function<void(const ListenerEvent&)>& handler);
    const std::vector<int>* Listeners(uint32_t group) const {
        const auto it = m_listeners.find(group);
        return it == m_listeners.end() ? nullptr : &it->second;
    }

protected:
    const std::map<uint32_t, EntityDef>& Definitions() const { return m_defs; }
    virtual void beforeUnload() {}
    virtual void entitySpawned(const Entity&) {}
    virtual void removeHudMarkers(int) {}
    virtual void updateHudMarkers() {}
    virtual ape::Director* startLifetime(Entity&) { return nullptr; }
    virtual void applyPendingLifetimeState(Entity&) {}
    virtual void stopLifetime(Entity&) {}
    virtual void animEvent(int, const ape::XmbNode&) {}
    virtual int frameNumber() const { return 0; }
    virtual ape::MouseState mouseState() const { return {}; }
    virtual void afterAdvance(const Vec3*) {}

private:
    bool applyCrossfade(Entity& e);   // the crossfade's materials and alpha on the parts (and the attached entities')
    bool dispatchAnimExit(int id, const AnimSetClip*& setClip, uint32_t animHash);
    bool dispatchAnimEvents(size_t entityIndex, const AnimSetClip& setClip, uint32_t animHash, const AnimPlayer& player,
                            float before, float previousLoopOffset, bool fresh);
    struct Trail;
    std::vector<std::unique_ptr<Trail>> m_trails;
    void updateTrails(float dt);
    void drawTrails();
    void spawnChildren(Entity& parent);
    int partSceneIndex(const Part& p) const;   // its instance's scene record, else its template's
    void spawnChildList(Entity& parent, const ape::XmbNode& owner);
    void registerMotion(Entity& e);   // EnablePrefabMotion for a new entity (else its first applyEntity)
    void applyEntity(Entity& e, float dt = 0);
    void procAnim(Entity& e, float dt);
    void poseModels(Entity& e);
    void updateCamera(float dt, float sx, float sy);
    ape::Rng& m_random;
    ViewHook m_viewHook = nullptr;
    std::string m_name;
    std::unique_ptr<agl::Level> m_level;
    AnimLib m_anims;
    std::map<uint32_t, EntityDef> m_defs;
    std::map<uint32_t, AnimSet> m_animSets;
    std::map<uint32_t, int> m_instanceByHash;      // agl instance index by name hash (the level's own)
    std::vector<std::unique_ptr<Entity>> m_entities;
    bool m_entitiesInOrder = true;   // of their ids (one spawned while another was being made may come before it): Get
    std::map<uint32_t, std::vector<int>> m_listeners;   // group hash -> its listener entities (registration order)
    std::vector<ListenerEvent> m_events;                // the queue (FUN_0048f820's, 0x80 records)
    int m_nextId = 1;
    std::map<uint32_t, int> m_spawnCount;
    std::map<int, std::vector<int>> m_freeInstances;   // template instance -> clones no entity uses any more
    Mat4 m_sceneToHud;
    bool m_frozen = false;
    std::vector<int> m_freezeRun;
    std::map<uint32_t, int> m_emitterTemplates;
    std::map<int, std::vector<int>> m_freeEmitters;    // source emitter -> cloned emitters no entity uses any more
    std::map<int, std::vector<int>> m_freeLights;      // source light -> copies no entity uses any more
    std::map<uint32_t, std::vector<std::pair<uint32_t, int>>> m_prefabParts;   // placement -> (part geometry, render instance)
    std::map<uint32_t, int> m_placedTemplates;         // a geometry with no scene instance: its one hidden PlaceModel
    int cloneLight(uint32_t nameHash, const Mat4& world, int* source);
    int cloneEmitter(int source);
    int emitterTemplate(uint32_t defHash);
    struct Attachment {
        int bone = -1;
        int part = -1;
        Mat4 local;
    };
    Attachment resolveAttachment(const Entity& target, const std::string& part, const std::string& locator) const;
    Mat4 attachmentFrame(const Entity& target, int bone, int part) const;
    std::map<int, int> m_cloneTemplate;                // CloneTree's copies -> the instance they copy
    std::vector<std::unique_ptr<EntityDef>> m_geomDefs;   // SpawnGeom's definitions (one per geometry)
    std::map<uint32_t, int> m_templates;                 // prefab root (scene instance) by name hash
    void findTemplates();
    // e == nullptr: static parts; partInst: each part's scene instance appended (their bones: Adopt)
    void addTemplateParts(Entity* e, int templ, const hp::Instance& placement, std::vector<const hp::Instance*>* partInst = nullptr);
    void addTemplatePartsAt(Entity* e, int templ, const Mat4& at, uint32_t placementHash, uint32_t placementFlags,
                            std::vector<const hp::Instance*>* partInst, int depth);
    CameraRig m_camera;
};

agl::LevelSettings ReadLevelSettings(const ape::XmblDocument& levels, const ape::XmblDocument& params,
                                     const std::string& name, bool shadowMap);

} // namespace world
