#pragma once
// The playable character (M4; moves): the level's collision (its Havok files through the shared
// bphys world), the player's movement on the ground and in the air, the climb moves (attach points, poles, rails /
// wires, ziplines, sidle ledges: game/climb.h), the attacks and Bentley's hover, health and damage, the player camera (game/camera.h),
// and the gameplay triggers the player enters. Tuning from Scripts/Tuning.xmb (Entity.Character.Move.*,
// Entity.Character.Attach.*, Camera.Default.*); matched with RPCS3 traces (notes/PROGRESS.md, "").
#include "abilities.h"
#include "cooked.h"
#include "bphys.h"
#include "camera.h"
#include "climb.h"
#include "combat.h"
#include "rccar.h"
#include "shooting.h"
#include "tuning.h"
#include "xmbl.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "world/colparts.h"
#include "world/world.h"

namespace cane::sly4 {

struct PlayerInput {
    float moveX = 0, moveY = 0;      // the left stick (-1..1, +y away from the camera)
    float lookX = 0, lookY = 0;      // the right stick / mouse (-1..1 per second of turning)
    bool jump = false;               // Cross pressed this frame
    bool jumpHeld = false;
    bool circle = false, circleHeld = false;     // attach / pickpocket / interact
    bool square = false;                         // attack
    bool squareHeld = false;                     // (the samurai costume's shield charge)
    bool triangle = false, triangleHeld = false; // Bentley's bomb, Murray's charge
    bool l1 = false;                             // Bentley's bomb throw
    bool l1Held = false;                         // the shooting component's aim (L1 held)
    bool sprint = false;                         // R1 held
    bool sprintPressed = false;                  // R1 pressed this frame (the sprint attack's second press)
    bool r2 = false, r2Held = false;              // ancestor powers, including the held spire focus
    // (game/actors.cpp Sneak) the ground state's sneak record (FUN_001978f0): sneak = its bit 29 (the entity's
    // +0xb8 bit 1: the sneak move, substate 5); sneakAttack = bit 17 (a takedown target in reach: FUN_001293c0, the
    // combat's AttackSneak)
    bool sneak = false;
    bool sneakAttack = false;
    // with bit 29 the state's facing ([0..2]) is the direction to the target (FUN_001978f0 753); the move keeps
    // the stick's direction ([4..6])
    bool sneakFace = false;
    float sneakFaceX = 0, sneakFaceZ = 0;
};

class EdgeGrabGeometry;
class SurfaceTypes;

class Player {
public:
    // Searchlight and damage tests use their existing sample volumes.
    static constexpr float kRadius = 0.35f, kHeight = 1.5f;
    // (R1) the rewind's flight: the React component's ballistic (FUN_00134bb8 at 0x135c20..0x135da0) with the
    // EBOOT defaults of FUN_0019fed0 (not in Tuning.xmb; RPCS3 build/ref/tv_rw): React.Rewind.Time (1.1 / 0.45 quick /
    // 0.25 the shortest), .Overshoot (1.5 / 0 quick), .QuickDist (1.5, a return of at most 4.5 m across is "quick")
    static constexpr float kRewindTime[3]{1.1f, 0.45f, 0.25f}, kRewindOvershoot[2]{1.5f, 0.0f}, kRewindQuickDist = 4.5f;
    enum class Kind { Sly, Bentley, Murray, Rioichi, Samurai, Other };
    enum class Mode { Ground, Air, Approach, Climb, Action, Dead, Hang, Crawl, PlayDead };

    Player();
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;
    // the level's Havok files: the art's static collision and the gameplay file's trigger volumes
    void LoadCollision(const hp::Cooked& cooked, std::function<void(const std::string&)> log);
    void SetTuning(const Tuning* tuning) { m_tuning = tuning; }
    void SetEntityDocs(const std::vector<const ape::XmblDocument*>& docs) { m_entityDocs = &docs; }
    void SetClimbs(const ClimbSet* climbs, const std::set<uint32_t>* disabledTriggers) {
        m_climbs = climbs;
        m_disabledTriggers = disabledTriggers;
    }
    RopeRider RopeAttachment() const;
    // (the local split screen, game/localcoop.h) another player's character on player 1's collision: the level's
    // bodies and trigger names read from it (its props, broken or enabled, are player 1's); call each frame before
    // Update
    void ShareCollision(const Player& owner) {
        if (m_phys != owner.m_phys) removeProxy();
        m_phys = owner.m_phys;
        m_collisionOwner = &owner;
        m_edgeGeometry = owner.m_edgeGeometry;
        m_surfaceTypes = owner.m_surfaceTypes;
        if (m_triggerNames.size() != owner.m_triggerNames.size()) m_triggerNames = owner.m_triggerNames;
        m_tuning = owner.m_tuning, m_climbs = owner.m_climbs;
        m_disabledTriggers = owner.m_disabledTriggers;
        m_entityDocs = owner.m_entityDocs;
    }
    // (the local split screen) the abilities the job turned off, as another player's
    void CopyAbilities(const Player& from) { m_disabled = from.m_disabled; }
    // the props' collision at their instances in the loaded level (after the world loads)
    void PlaceProps(world::World& w);
    // the item definitions' geometry (objDefName / objInstName hash) -> their colObjName hash (before PlaceProps)
    struct PropCollision {
        uint32_t col = 0;        // colObjName hash
        bool keepPose = false;   // a prefab's (objInstName): the body keeps its pose in the prop file
    };
    void SetPropCollision(std::map<uint32_t, PropCollision> geomToCol) { m_propCollision = std::move(geomToCol); }
    size_t PropsPlaced() const { return m_propsPlaced; }
    // (G1) the level's iProp definitions by their geometry (objDefName / objInstName hash -> definition name;
    // before PlaceProps): a placed instance of one whose definition has <ColPart>s gets their bodies
    void SetPropDefs(std::map<uint32_t, std::string> geomToDef) { m_propDefs = std::move(geomToDef); }
    // (G1) an entity's <ColPart> bodies (world/colparts.h: one per part at its PartName's node; keyframed
    // layer 3, with Mass layer 26, else layer 2; a system group per entity) and its <EntityChildren>' colObjName bodies
    // (layer 23), under the instance / entity name (RemoveProp takes them out); false: the definition has neither
    bool AddColParts(world::World& w, const world::EntityDef& def, const world::Mat4& at, const std::string& name);
    // the keyframed ColParts follow their entity's nodes (an adopted / spawned entity's clips) into the next step
    void FollowColParts(world::World& w, float dt);
    void StepColParts(world::World& w, float dt, bool dynamicBodies = false);
    bphys::World* CollisionWorld() const { return m_phys.get(); }
    bphys::Vec3 BodyCentre() const;
    // a melee record's test of this player (FUN_000193c0): the point aimed at (vf 50, FUN_00738388: the position plus
    // ent+0x1d0, (0, Size.y, 0); RPCS3 build/ref/p1: Murray (0, 1.4, 0)) and the box (FUN_0026a42c by the physics
    // component's state: 4 Crawl.ColSize, 5 PlayDead.ColSize, else the PHYSICS Size)
    float HitHeight() const { return m_proxySize[1]; }
    bphys::Vec3 HitSize() const;
    bphys::BodyId ProxyBody() const { return proxyBody(); }
    world::Mat4 ClimbPartMotion(uint32_t owner, uint32_t part) const;
    // after the world's animation (the climb paths updated again): an attached character rides its path's move of
    // this frame (position only, the rotation keeps the pose's: as the original, game/climb.cpp UpdateSplineParents)
    void CarryClimb();
    // a placed prop broken (a bomb's grate, the pump station): its collision goes
    void RemoveProp(const std::string& instance);
    // the placed prop a body belongs to (its instance / entity name hash), 0: none
    uint32_t PropOfBody(bphys::BodyId id) const;
    // An Item's own fixed rigid body, cloned from its definition's colObjName.
    bool AddFixedItemBody(const world::Entity& entity);
    // mass > 0 replaces the definition's Mass and gravityFactor >= 0 its GravityScalar (a carried
    // item: FUN_00142ba0 gives a massless one bbox volume x Move.Ground.Throw.ItemDensity and Carry.ObjGravityScalar)
    bphys::BodyId LaunchItem(const world::Entity& entity, const bphys::Vec3& velocity, const bphys::Vec3& spin = {}, float gravityScale = 1,
                             float mass = 0, float gravityFactor = -1);
    // the box of an Item's collision (its colObjName) in the item's own frame; false: none
    // a character definition's proxy (its PHYSICS component's Size / Offset, through FROM; FUN_00261fe0)
    bool CharacterProxy(const world::EntityDef* def, float size[3], float offset[3]) const;
    // an AI character's body: FUN_00016a40 hands the AI's animation delta to its EntityComp.Physics rigid body
    // (FUN_00261fe0: the same proxy as the player's, BottomRadius sphere + capsule of the PHYSICS Size), which Havok
    // solves against the world on the enemy layer (9). Moves feet by the horizontal delta, stopped by and sliding along
    // what the body meets (as the player's ground move); false: the definition has no proxy (nothing moved)
    bool MoveCharacterBody(const world::EntityDef* def, float yaw, float feet[3], float dx, float dz,
                           bphys::BodyId self = bphys::kNoBody) const;
    // an AI character's EntityComp.Physics body in the world (FUN_00261fe0: the proxy above, keyframed, on the
    // enemy layer 9, which meets the players' layer 8): added at a matrix (its feet and turn), placed again each frame,
    // off (FUN_00260c14: its suspension; placing it again brings it back), removed
    bphys::BodyId AddCharacterBody(const world::EntityDef* def, const world::Mat4& at);
    void PlaceCharacterBody(bphys::BodyId id, const world::EntityDef* def, const world::Mat4& at);
    void SuspendCharacterBody(bphys::BodyId id);
    void RemoveCharacterBody(bphys::BodyId id);
    // (FUN_00207290, a contact callback) the character's proxy at `at` (its frame: feet, yaw) within the physics
    // world's collision tolerance of `shape` at `xf`: the contact the held pocket bomb sticks on
    bool CharacterTouches(const world::EntityDef* def, const world::Mat4& at, const bphys::ConvexShape& shape,
                          const bphys::Transform& xf) const;
    // a projectile's rigid body against a character's (FUN_000ede30's body of the definition's colObjName, the
    // contact Havok reports between the two): `shape` moved from a to b, turned by `rotation`, first touching the proxy
    // at `at`; frac: how far along. 1 contact, 0 none, -1 the character has no proxy
    int CharacterSwept(const world::EntityDef* def, const world::Mat4& at, const bphys::ConvexShape& shape, const bphys::Quat& rotation,
                        const float a[3], const float b[3], float* frac = nullptr) const;
    // an Item / projectile collision shape by its colObjName (the body the level's prop files hold), convex
    // only; null: none
    const bphys::ConvexShape* ItemShape(const std::string& colObjName) const;
    // the item's centre (Item vf+0x11c, FUN_001fc570: its rigid body's centre of mass in the world), false: none
    bool ItemCentre(const world::Entity& entity, float out[3]) const;
    // the item's collision-shape box: in its own frame, or (rotation given) the world-axis box of the turned shape
    bool ItemLocalBox(const world::Entity& entity, float lo[3], float hi[3], const float* rotation = nullptr) const;
    bool UpdateItemTransform(world::World& world, world::Entity& entity, bphys::BodyId id);
    void RemoveItemBody(bphys::BodyId id);
    float ItemCollectRadiusSquared() const;
    // the placed props whose collision's box overlaps [lo, hi] (the physics world's AABB query, as El Jefe's
    // FUN_00049060 asks Havok's broadphase): their instance name hashes
    std::vector<uint32_t> PropsInBox(const float lo[3], const float hi[3]) const;
    std::optional<bool> PropTouched(uint32_t key, const std::vector<std::pair<bphys::BodyId, bphys::ContactPoint>>& hits) const;
    // a world rigid body on / off by name (the directors' EnableCollision worldRB: Col_PumpStation01)
    bool EnableBody(const std::string& name, bool on);
    // EnableCollision Entity=: a placed entity's own body, ColParts and EntityChildren off / on (the
    // Village's PadLock_A_Invisible: the padlock unlocked by the key no longer blocks the CrankA roller)
    bool EnableEntityCollision(const std::string& instance, bool on);
    // a prop's collision (geometry STATIC_<Name>) placed at a frame under a key (a frame's breakable child)
    void PlacePropAt(const std::string& geom, const world::Mat4& where, const std::string& key);
    // the player entity (placed at a checkpoint: velocity and air state reset, the camera behind it)
    void Attach(world::World& w, int entity);
    // the same character in another costume (SwitchCostume: Sly <-> Sly_SamuraiArmor): health kept
    void Reattach(world::World& w, int entity);
    void Placed();
    void QueueCheckpointAttach();
    // one frame; control: the player may move (enableplayercontrol); returns the triggers entered this frame
    std::vector<std::string> Update(float dt, const PlayerInput& in, bool control);
    // the triggers left in the last Update (a TriggerFX's onExit: the tutorial prompts go)
    const std::vector<std::string>& Exited() const { return m_exited; }
    // the player camera (game/camera.h; world transform, x right, y up, looks down -z) and its fov
    void Camera(float out[16], float* fovY) const;
    // a sphere moved from a to b through the level's collision: the first contact's fraction and normal
    bool SweepSphere(const float a[3], const float b[3], float radius, float* fraction, float normal[3]) const;
    void Abilities(const std::string& ability, bool on);
    // (abilities.h) the character's ability set (its definition's, the upgrades bought for its Type) and the
    // power: has the ability (in the set, not turned off by the job: the entity's byte +0x290 + i, 0x80 and not 0x40)
    void SetAbilitySet(const abilities::Set& set) { m_abilitySet = set; }
    bool HasAbility(int index) const;
    bool HasAbility(const std::string& name) const { return HasAbility(abilities::Find(name)); }
    // the meter's power bar shows (FUN_001229c8): an ability that uses power
    bool PowerBarShown() const;
    float Power() const { return m_power; }
    float PowerMax() const { return m_powerMax; }
    // spends power (clamped at 0) and holds this frame's recharge (the player block's flag 0x40)
    void SpendPower(float amount);
    void SetPower(float p) { m_power = std::clamp(p, 0.0f, m_powerMax); }
    // the debug menu (game/debug.h): Noclip's flight instead of Update (the stick along the camera, up / down, through
    // walls: no physics, no triggers; the camera follows)
    void Fly(float dt, const PlayerInput& in, float up, float speed);
    void SuspendCollision();
    // developers: a trigger's centre (its body's bounds), the player put there
    bool TriggerCentre(const std::string& name, float out[3]) const;
    std::vector<std::string> TriggerNames(const std::string& prefix) const;
    // the triggers another body touches now (a guard's proxy: FUN_0021c8b8 sees every character that enters a
    // TriggerDeath, the AI ones too)
    std::vector<std::string> TriggersTouching(bphys::BodyId body) const;
    // the bodies the character's proxy met in this frame's moves (FUN_0026e6c0: the character's contact
    // points; an Item's impact handler FUN_001fb910 sees them through its vf 0x14c)
    const std::vector<bphys::BodyId>& Touched() const { return m_touched; }
    // the player is in that trigger now (El Jefe's stage triggers)
    bool Inside(const std::string& trigger) const;
    // every trigger body (and the level's _Audio.hkx volumes): its name, rotation (x y z w), position and its shape's box in the body's space (the
    // ambient / sound zone volumes)
    void ForEachTrigger(const std::function<void(const std::string& name, const float rot[4], const float pos[3],
                                                 const float lo[3], const float hi[3])>& fn) const;
    // (keepCamera: the view stays and catches up, as after the RPCS3 runs' position pokes)
    void Teleport(const float pos[3], bool keepCamera = false);
    // the camera's eye and forward (the parity traces)
    const FollowCamera& Cam() const { return m_cam; }
    // the camera taking over from a cinematic's last shot (its eye) when the player gets control back
    void HandoffCamera(const float eye[3]) {
        if (m_tuning) m_cam.SetTuning(m_tuning);
        m_cam.ResetFrom(camSubject(true), eye);
    }
    // the view blended from a cinematic's last shot to the game's over `time` (the IGC's h_99f875fe EaseOutTime)
    void EaseCamera(const float view[16], float fov, float time) { m_splineCamera.Ease(view, fov, time); }
    // a camera behaviour trigger's parameters on / off this player's camera's override stack (FUN_000fef54 /
    // FUN_001071cc: game/camera.h FollowCamera::Override)
    void PushCameraOverride(uint32_t key, const FollowCamera::Override& o) { m_cam.PushOverride(key, o); }
    void RemoveCameraOverride(uint32_t key) { m_cam.RemoveOverride(key); }
    // the camera reset behind the character (the original's vtable +0x1c, FUN_00104f80) on the next frame
    void ResetCamera() { m_cam.Invalidate(); m_splineCamera.Reset(); }
    // the same at once (the camera manager's pop without a blend, FUN_000fbb88 -> vtable +0x1c)
    void ResetCameraNow() {
        if (m_tuning) m_cam.SetTuning(m_tuning);
        m_cam.Reset(camSubject(true));
        m_splineCamera.Reset();
    }
    // developers: every trigger's bounds (name, min xyz, max xyz)
    void DumpTriggers(FILE* f) const;
    // developers: the solid ground's height under (x, z) from above y (false: none)
    bool GroundAt(float x, float z, float fromY, float* y) const;
    // developers: the solid body a ray hits ("" none)
    std::string RayBody(const float a[3], const float b[3]) const;
    // (developers) the player at a position, facing yaw (radians, +z at 0), the camera behind
    void Place(const float pos[3], float yaw);
    bool Grounded() const { return m_grounded; }
    // the move used this frame ("Jump", "DoubleJump", "AttackPri", "Hover" ...): the goals' ability buttons
    const std::string& Used() const { return m_used; }
    const float* Position() const { return m_pos; }
    // the character's velocity (retail: the movement state [entity +0x14] +0x30, RPCS3 ur1: the run's 6.3 m/s
    // while held on the roller's drum) and the body the ground ray stands on (kNoBody in the air)
    const float* Velocity() const { return m_vel; }
    bphys::BodyId GroundBody() const { return m_grounded ? m_groundBody : bphys::kNoBody; }
    // grounded and supported by that body: the ground ray's, or a support contact of the proxy (where the drum and
    // the CrankA frame's ramp meet, the ray reports the ramp)
    bool StandsOn(bphys::BodyId body) const;
    // a velocity added to the next ground move only (the movement object's +0x2a0 that the Roller's FUN_001b0ac0
    // adds to: a rider slower than the drum's surface is carried back along it); summed, consumed by the move
    void AddPush(const float v[3]) { m_push[0] += v[0], m_push[1] += v[1], m_push[2] += v[2]; }
    // a ColPart's body by its entity's name and PartName (the shared ColPart set); kNoBody: none
    bphys::BodyId ColPartBody(const std::string& entity, uint32_t partName) const;
    // the character's point (FUN_0026a540 on the movement object, vf 0x40): its place +0x1e0 (the feet; RPCS3
    // pb16: = the entity's +0x90) plus its up +0x210 times the y of the movement kind's size (FUN_0026a42c: crawl
    // Entity.Character.Move.Ground.Crawl.ColSize, kind 5 PlayDead.ColSize, else +0x1b0, the PHYSICS Size -- Bentley's
    // (0.5, 0.6, 0.5) in RPCS3 and the data). The port's characters stand upright: up (0, 1, 0).
    void CharacterPoint(float out[3]) const;
    V3 CameraAnchor() const { return m_cameraAnchor; }
    float Yaw() const { return m_yaw; }
    void Face(float yaw) { m_yaw = yaw; }
    float CameraYaw() const { return m_camYaw; }
    size_t StaticBodies() const { return m_statics; }
    size_t Triggers() const { return m_triggerNames.size(); }
    Kind Character() const { return m_kind; }
    // Sly's move set: Sly, and the ancestors who play his clips through their skeleton maps (Rioichi)
    bool SlyLike() const { return m_kind == Kind::Sly || m_kind == Kind::Rioichi; }
    bool SuperSpireCharging() const { return m_superCharging; }
    // The location selected by the super spire's climb highlight query.
    bool SuperSpireTarget(float out[3]) const;
    // the samurai costume (Sly_SamuraiArmor, animPrefix SlySam): Square held charges the shield
    // (Shield_Charge_Start / _Loop), the release swings it (Shield_Charge_Release): the swing reflects a fireball
    // ("Press and hold the Square Button to charge up, then release the button to swing the shield"); immune to fire
    bool Samurai() const { return m_kind == Kind::Samurai; }
    // the swing that deflects: the active part of an attack with the deflect flag (h_faaeb4a0:
    // SlySam_AttackPrimary, the shield's release)
    bool ShieldSwinging() const { return m_fight.state() == Combat::Active && m_fight.Current() && m_fight.Current()->deflect; }
    // the view from the game code (El Jefe's tower cameras): a world transform (x right, y up, looks down -z), the
    // stick moves along it; null: the follow camera again
    void SetViewOverride(const float* m16, float fovY = 55);
    Mode State() const { return m_mode; }
    // the movement kind of the state (char +0x1a0 >> 28 & 7, the names of the table 0xad4084: 0 None, 1 ground, 2 air,
    // 3 climb, 4 crawl), as the Interact components' character lists take it (FUN_002b79f8)
    int MoveKind() const {
        switch (m_mode) {
        case Mode::Ground: case Mode::Approach: return 1;
        case Mode::Action: return m_grounded ? 1 : 2;
        case Mode::Air: return 2;
        case Mode::Climb: case Mode::Hang: return 3;
        case Mode::Crawl: return 4;
        default: return 0;
        }
    }
    // on a climb path (a rope, a pole) or hanging: the binocucom leaves him there (FUN_0013fe78's state 2
    // plays Equip_Binocucom_Pull_Out only while the word at +0x10 -> +8 is 0 -- read here as nothing holding him)
    bool Attached() const { return m_mode == Mode::Climb || m_mode == Mode::Approach || m_mode == Mode::Hang; }
    // the climb path Sly is on (-1: none)
    // the surface type under / held by the character (FUN_000db348's p7 -> the sound's register 1): on a
    // climb path its surface (FUN_004a14c0 of the climb object), else the ground body's SurfaceType (the character
    // proxy's support, FUN_0026b670 -> +0x198)
    uint8_t SurfaceType() const;
    int ClimbIndex() const { return m_mode == Mode::Climb || m_mode == Mode::Approach ? m_climb : -1; }
    float ClimbAlong() const { return m_climbS; }
    // an attack's hit this frame: the sphere (centre, radius) and its damage; false: none
    bool Hit(float centre[3], float* radius, float* damage) const;
    // a timed action the job asked for (pickpocket, takedown, bomb): the clip plays, the player waits for it
    void Act(const std::string& clip, float seconds, float faceYaw);
    float BeginPickpocket(const std::string& clip, int target);
    // Bentley's wheelchair (EntityCompWheelchair, component 0x24; its definition h_7f75e84a "Wheelchair_Bentley", read by
    // FUN_00254ca0): two robot arms (h_0000fe3c: the root h_002678e2, the chain's <bone>s, the slaves h_04b529b7 with
    // their Parent), each with a request count (+0x7a / +0xea, FUN_002540e0 / FUN_00254140), the shared arm state
    // (+0x7b / +0xeb: FUN_002bcd90's RobotArms clips Attack_BombDrop_ChargeUp -> ChargeLoop -> ChargeFinish), a target
    // point (+0x60 / +0xd0, FUN_002bca90) and a weight (+0xc0 / +0x130 asked, +0xbc / +0x12c current: FUN_00254108,
    // eased by FUN_004a8458 with EntityComp.Wheelchair.Arm.GainInterp while the state is 2). FUN_002bf770 bends the arm
    // to the target after the animation (World Entity::postPose, Player::solveArms).
    void SetWheelchair(const ape::XmbNode& wheelchair);
    // the director's component enable (h_cb5c709b entity component enable: FUN_0009bf88 sends the entity the message
    // FUN_0042ded0): the wheelchair's update and its arms' post-animation solver stop while it is off, so an IGC's own
    // clip poses the arms (ParisPrologue_IGC_BentlyFlashbackAll turns Wheelchair_Bentley off for its shots). True: the
    // component is this player's wheelchair
    bool EnableWheelchair(uint32_t component, bool enable);
    bool HasWheelchair() const { return m_arms && !m_arms->def.empty(); }
    void ArmRequest(int arm, bool on);                          // FUN_002540e0 (on) / FUN_00254140 (off)
    bool ArmReady(int arm) const { return m_arms && arm >= 0 && arm < 2 && m_arms->arm[arm].state == 2; }   // FUN_002bca64
    void ForceArmState(int arm, int state) { if (m_arms && arm >= 0 && arm < 2) m_arms->arm[arm].state = state; }
    void SetArmTarget(int arm, const float at[3]);              // FUN_002bca90: a world point
    void SetArmWeight(int arm, float weight, bool now = false); // FUN_00254108 (now: the current weight too)
    float ArmWeight(int arm) const { return m_arms && arm >= 0 && arm < 2 ? m_arms->arm[arm].weight : 0.0f; }
    int ArmRequests(int arm = 1) const { return m_arms && arm >= 0 && arm < 2 ? m_arms->arm[arm].request : 0; }
    const float* ArmPoint(int arm = 1) const { return m_arms && arm >= 0 && arm < 2 ? m_arms->arm[arm].point : nullptr; }
    float ArmTargetWeight(int arm = 1) const { return m_arms && arm >= 0 && arm < 2 ? m_arms->arm[arm].target : 0.0f; }
    int ArmState(int arm = 1) const { return m_arms && arm >= 0 && arm < 2 ? m_arms->arm[arm].state : 0; }
    // Bentley's pickpocket (FUN_0013e6f8 with the wheelchair): the state (Idle at a 0.25 s blend, he faces the guard)
    // until EndArmReach; the arm's work is game/actors.cpp's (updateArmPicks)
    bool BeginArmReach(int target);
    void EndArmReach();
    void SetArmTarget(const float at[3]) { SetArmTarget(1, at); }
    bool ArmHand(float out[3]) const { return boneWorld("Arm_A11_R", out); }
    // (FUN_002bcd90's held remote bomb) arm 1's target and asked weight
    void ArmToward(const float at[3], float weight) { if (at) SetArmTarget(1, at); SetArmWeight(1, weight); }
    // (game/carry.cpp) a state's one-shot clip as a timed action (FUN_002775a8 with the clip; the
    // state ends at the clip's end, FUN_0029879c): its length (0: no such clip); the time into it
    float PlayAction(const std::string& clip, float faceYaw, float blend = 0.25f);
    float ActionTime() const { return m_mode == Mode::Action ? m_actionTime : -1.0f; }
    float ActionLength() const { return m_actionLen; }
    // the takedown state (FUN_0013d618, game/actors.cpp updateTakedowns): a clip held (FUN_002775a8, its
    // blend) with no end of its own, the facing the caller's (vf 0x54: the entity's matrix set at once); false: no such
    // clip. EndAction: back to the ground state (vf 0x1c (1, 0)) facing yaw
    bool HoldAction(const std::string& clip, float yaw, float blend);
    void SetActionYaw(float yaw);
    void EndAction(float yaw);
    bool ActionClipDone() const;   // the held clip at its end (FUN_0029879c)
    // the carry AnimSet ("%s_Carry": Murray_Carry's Idle, Walk, Run, jumps) while he holds something
    void SetCarryAnimSet(bool on);
    // the character's Targeting component (CompTargeting_*, FUN_0026f2d0): its OffsetPos and a
    // channel by its element name (Carry, h_04c1aec6 "throw"); null: none
    void SetTargeting(const ape::XmbNode& targeting);
    const world::VisualTargeting* TargetChannel(uint32_t name) const {
        const auto it = m_targetChannels.find(name);
        return it == m_targetChannels.end() ? nullptr : &it->second;
    }
    const float* TargetOffset() const { return m_targetOffset; }
    // the hits taken so far (a carried item drops when he takes damage)
    int Hurts() const { return m_hurts; }
    // health (the character's HealthMax: Sly 100, Murray 150): damage from a direction (knockback), invulnerable
    // for Entity.Character.React.InvulnerableTime after a hit; true when it was taken
    enum class DamageType { Impact, Electric, Fire, Poison, Ice };
    bool Damage(float amount, const float from[3], DamageType type = DamageType::Impact);
    // a hazard's damage (vf 158, FUN_00127358): amount x Entity.Character.Damage.Environment (.Fire / .Electric for
    // those; poison: x Entity.Character.PoisonDamageRatio 0.25 now, the rest over
    // Entity.Character.Damage.Environment.PoisonDuration through FUN_00125a80's poison timer)
    bool EnvironmentDamage(float amount, const float from[3], DamageType type);
    bool Poisoned() const { return m_poisonTime > 0; }   // (the character's +0xb8 bit 0x40)
    // the typed reaction playing (FUN_002794f0 sets the fX component's state: Electric 2, Fire 3, Poison 4, Ice 5; the
    // reaction's end 0): Impact when none
    DamageType ReactionFx() const { return m_reactFx; }
    float Health() const { return m_health; }
    float HealthMax() const { return m_healthMax; }
    void Refill() { m_health = m_healthMax; }
    void SetHealth(float h) { m_health = std::min(h, m_healthMax); }   // (developers: SLY4_HEALTH_AT)
    bool Dead() const { return m_mode == Mode::Dead; }
    // an IGC sequence's scope holds this player (DirectorRuntime::Held: retail's +0xac bit 1): no damage
    void SetScriptHeld(bool held) { m_scriptHeld = held; }
    float DeathReactionDuration() const { return m_deathReactionDuration; }
    // the last safe ground (a cliff / water fall puts the player back there: TriggerCliff's ForceRewind): the original
    // flies the character back in an arc (RPCS3 death6: 1.9 s, x / z at a steady speed, y up to 1.46 m over the safe
    // ground and down onto it; no triggers on the way), the camera following
    // (delay: the fall goes on that long first: React.CliffTime 0.15 s, RPCS3 death6 fell 0.2 s into the trigger)
    void Rewind(float delay, bool force);
    bool Rewinding() const { return m_rewindT >= 0 || m_rewindDelay > 0 || m_rewindRejected; }
    bool TakeRejectedRewind();
    // the rewind's flight itself (after the delay)
    bool RewindFlying() const { return m_rewindT >= 0; }
    // a solid ray (camera, AI line of sight): true if something blocks a -> b
    // a solid body of one of the layers (bit per layer) between a and b
    bool Blocked(const float a[3], const float b[3], uint32_t layers = ~0u) const;
    // the collision layers the original gives our bodies (hkpGroupFilter layer; FUN_00341e24 the filter)
    static constexpr int kLayerTrigger = 0, kLayerLevel = 1, kLayerProp = 2, kLayerPlayer = 8, kLayerEnemy = 9;
    static constexpr int kLayerItem = 4, kLayerNonCollidingItem = 5;
    // an entity child's own body (AntennaAPlayer, ChimSpireBPlayer: RPCS3 layers_paris; meets 0, 3, 8, 9, 10, 12, 30)
    static constexpr int kLayerEntityChild = 23;
    // (the projectiles) the first solid hit between a and b: its fraction of the way and normal
    bool RayHit(const float a[3], const float b[3], float* frac, float normal[3]) const;

    // the character's attacks: the level's <attack> graph and the character definition's <Combat> component
    // (game/combat.h, the original's Combat component); null / empty: no attacks
    void SetCombat(const AttackLib* attacks, const ape::XmbNode& combat,
                   const std::map<uint32_t, ape::XmbNode>& reactions);
    bool MoveActive() const { return m_fight.Attacking(); }
    const Combat& Fight() const { return m_fight; }
    // the attack's collider this frame in the world (state Active): a sphere, a capsule (segment a-b, radius) or a box
    // (centre, axes, half sizes); each target takes the damage once per id unless multiHit
    struct HitVolume {
        int shape = 0;
        float centre[3]{}, axes[3][3]{}, half[3]{}, radius = 0, a[3]{}, b[3]{};
        float sphereHalfAngle = 0, sphereHeightLimit = 0;
        float damage = 0;
        uint16_t damageTypes = 0;
        uint32_t id = 0;
        bool multiHit = false;
        std::string reactType;
        bool hitStun = false;   // the attack's HitStun
        int attackType = 0;   // (the attack's Type: 8 sneak, a sneak attack's hit, FUN_00031e58)
        // a projectile's body swept from a to b (its colObjName's shape, turned so): the characters are hit by
        // it touching their proxy (Player::CharacterSwept), not by the segment
        const bphys::ConvexShape* sweep = nullptr;
        bphys::Quat sweepTurn{};
        // a target (a sphere at p, radius r) inside it
        bool Touches(const float p[3], float r) const;
        bool Touches(const bphys::Body& body) const;
        float Bound() const;   // the bounding sphere's radius about centre
    };
    bool HitProp(const std::string& entity, const HitVolume& volume) const;
    bool HasSpringImpacts() const { return !m_springImpacts.empty(); }
    float SpringImpactSpeed(uint32_t instance) const;
    // the proxy met that prop instance's body (or one of its ColParts) this frame
    bool TouchedProp(uint32_t instance) const;
    bool HitColParts(const std::string& entity, const HitVolume& volume) const;
    // the attack phantom against a character's body (AddCharacterBody: FUN_002d41f0 takes every entity whose
    // body the phantom touches, the AI's proxy among them); -1: no such body (suspended or none)
    int HitBody(bphys::BodyId id, const HitVolume& volume) const;
    const HitVolume* HitVol() const { return m_hitNow ? &m_hitVol : nullptr; }
    // the attacks' scripts run as directors bound to the player (the job's DirectorRuntime): start returns a handle
    struct ScriptHost {
        // (ints: the script's <int> variables set before its first state, as Start's)
        std::function<void*(const std::string& script, const std::map<uint32_t, int>* ints)> start;
        std::function<void(void*, const char* state)> state;
        std::function<void(void*)> end;
        // the player entity's lifetime state (Job lifetimeState: a name or "#hash"); a director in a state
        std::function<void(const char* state)> lifetime;
        std::function<bool(void*, const char* state)> inState;
    };
    void SetScriptHost(ScriptHost h) { m_scripts = std::move(h); }
    // a director's impulse on the player (<impulse object="This" impulse="(0, -7.5, 0)"/>: SonicBoom_FX's dive): a
    // change of velocity
    void Impulse(const float v[3]);
    // the springboards (game/springboards.h, FUN_001be078). The body of an entity's collision: its first <ColPart>
    // (the entity's +0x184 list), else its definition's colObjName body placed at the instance; kNoBody: none
    bphys::BodyId EntityBody(const std::string& entity) const;
    // the rigid body the character stands on in the standing controller state (FUN_001be078: the controller's state
    // (+0x1a0 >> 28) 1 and its support's body, vf 0xc +0x30), else kNoBody
    bphys::BodyId SupportBody() const;
    // the launch: the controller's velocity (+0x2a0) set to the springboard's, its state 2 (in the air), "Jump" from its
    // start (FUN_002775a8 speed 1, blend 0), machine 0 / 1 state 1 (the jump state), the springboard's three flags into
    // the jump state's +0x30
    struct Launch {
        float vel[3]{};
        bool noControl = false;     // +0x1c8 h_7d0d427b -> bit 30: no steering or turning (FUN_00132ac0), no Fall_Long (FUN_00149b08)
        bool orientToVel = false;   // +0x1c9 h_e019565d -> bit 11: the body along the velocity (Air.OrientToVelAngleMax / Interp)
        bool noAirMoves = false;    // +0x1ca h_846b9da2 -> bit 22: no double jump, glide or attack in the air
    };
    void Springboard(const Launch& launch);
    bool Launched() const { return m_launched; }

    // the shooting component (game/shooting.h: Carmelita's pistol, the Kid's revolver): its definition (null:
    // none) and what it needs from the job: fired projectiles, director scripts, active Visual candidates and
    // reticle HUD events (0 hide, 1 show, 2 onTargetStart, 3 onTargetEnd).
    struct ShotHost {
        // (target: the entity the shot follows, -1 none)
        std::function<void(const std::string& def, const float pos[3], const float dir[3], int target)> fire;
        std::function<void(const std::string& script)> script;
        std::function<std::vector<world::VisualTarget>()> visualTargets;
        std::function<void(const std::string& hud, int event)> reticle;
    };
    void SetShooting(const ape::XmbNode& shooting) { m_shootDef.Read(shooting), m_weapon = 0, m_weaponT = 0, m_shootState = 0; }
    void SetShotHost(ShotHost h) { m_shots = std::move(h); }
    // the character's shoulder camera (its <h_6605ae0f fov OFFSET> over Camera.Shoulder.*: FUN_0011a608
    // +0x520) and its centre bone (the Character's h_3675d3ca, "Spine_1": the camera's pivot)
    // (P1) a bone of the character in the world (an ItemCollect's ApproachPart)
    bool BoneWorld(const std::string& bone, float out[3]) const { return boneWorld(bone, out); }
    int EntityId() const { return m_entity; }
    void SetShoulderCamera(const float offset[3], float fov, const std::string& centreBone) {
        std::copy(offset, offset + 3, m_shoulderOff), m_shoulderFov = fov, m_centreBone = centreBone;
    }
    bool Shoots() const { return m_shootDef.valid; }
    // (game/rccar.h) the RC car (the entity class h_a273e6e4) this player drives, null: none
    const RcCar* Car() const { return m_car.get(); }
    bool Aiming() const { return m_shootState == 1; }
    const std::string& ReticleHud() const { return m_shootDef.reticle; }

private:
    ShootingDef m_shootDef;
    ShotHost m_shots;
    // the component's runtime (FUN_002c7340: the +0x18 machine; FUN_002c3cd0: the shot's clips; the
    // weapon FUN_002cb8a0 at +0x270)
    int m_shootState = 0;             // the +0x18 machine: 0 hip, 1 aim
    float m_l1T = 0;                  // (+0x26c) L1 held (hip) / let go (aim) this long
    float m_aimYaw = 0, m_aimPitch = 0;   // (+0xd0) the aim's direction
    bool m_fireQ = false;             // (+0x13c) a shot asked for
    float m_chargeT = 0;              // (+0x144) R1 held this long (the charge shot)
    bool m_chargeShot = false;        // (+0x140) the next shot is the charge entry
    void* m_chargeFx = nullptr;       // "%s_ChargeShotLifetime" (FUN_002c2420)
    int m_phase = 0;                  // (+0x130) the shot's clips: 0 none, 1 windup, 2 active, 3 finish
    float m_phaseT = 0, m_phaseLen = 0;
    const AttackDef* m_shotAtk = nullptr;
    uint32_t m_shotLayer = 0;         // the layer its clips play on (0: the base)
    int m_weapon = 0;                 // (FUN_002cb8a0) 0 idle, 2 the interval after a shot
    float m_weaponT = 0, m_weaponLen = 0;
    bool m_hasTarget = false, m_onTarget = false;
    float m_target[3]{};
    int m_targetId = -1;   // (the locked target's entity: the shot follows it, FUN_002cb098 -> FUN_000ede30)
    float m_aimBlend = 0;             // the shoulder camera's share of the view (its blend in / out)
    float m_aimCam[16]{};             // the last shoulder view (its blend out)
    float m_shoulderOff[3]{1.2f, 0.8f, -3.4f}, m_shoulderFov = 50;
    std::string m_centreBone;
    float m_shoulderCol = 1;          // the shoulder eye's share of its way out from ColOffset (the collision)
    bool m_reticleShown = false;
    const world::AnimSet* m_baseAnimSet = nullptr;   // her own AnimSet while the aim's ("%s_Shoot") plays
    const world::AnimSet* m_carryBaseAnimSet = nullptr;   // his own AnimSet while the carry's ("%s_Carry") plays
    std::map<uint32_t, world::VisualTargeting> m_targetChannels;
    float m_targetOffset[3]{};
    int m_hurts = 0;
    // The endpoint used to aim a projectile when there is no lock.
    static constexpr float kAimProbeDistance = 20.0f;
    static constexpr float kProxyCentre = 0.85f;   // the character proxy's centre over the feet (RPCS3)
    void enterAim();
    void leaveAim();
    void shotFire();
    bool selectShotTarget(float out[3], int* entity = nullptr) const;
    void shoulderView(float out[16], float* fov) const;
    bool boneWorld(const std::string& bone, float out[3]) const;
    void aimTwist();
    void shoot(float dt, const PlayerInput& in);
    bool bonePosition(const std::string& bone, float out[3]) const;
    Combat m_fight;
    uint32_t m_combatLayer = 0;
    bool m_combatBaseClip = false;
    ScriptHost m_scripts;
    void* m_script = nullptr;
    CombatDef m_fightDef;
    HitVolume m_hitVol;
    bool m_landed = false;            // landed in the last move (an air attack's AttackLand)
    float m_motionT = -1;             // (AnimVel) the attack clip's time at the last read
    bool m_rootVel = false;           // (AnimVel) this frame's horizontal velocity from the clip
    float m_rootVelXZ[2]{};
    void fight(float dt, const PlayerInput& in);
    void clearCombatAnimation();
    uint32_t combatLayer(const AttackDef& attack) const;
    int m_roar = 0;                   // (the roar state FUN_00149668: 1 running, 2 its power taken)
    bool m_hoverOut = false;          // Cross was released or the hover was interrupted
    bool m_hoverFalling = false;      // vertical damping starts at the apex
    bool m_hoverAttack = false;       // the hover's own attack (HoverAttack) is running
    // R1's double tap (the sprint state's bit 25) and the turbo (its level: SprintTurbo1 / 2)
    float m_r1Since = 0;
    int m_r1Presses = 0, m_turbo = 0;
    bool m_r1Double = false, m_r1DoubleTap = false;
    void hitVolume(const Combat::Collider& c);
    bool placeColStatic(const hp::Instance& in, const world::Mat4& m);
    bool placeProp(uint32_t geomHash, const world::Mat4& m, uint32_t key, bool placed = true);
    void move(float dt, const PlayerInput& in, bool control);
    enum class ProxyMode { Disabled = 0, Standing = 1, Crawl = 4, PlayDead = 5 };
    void buildProxy();
    void removeProxy();
    void setProxyMode(ProxyMode mode);
    void syncProxy();
    bphys::Transform proxyPose(const bphys::Vec3& feet) const;
    bphys::BodyId proxyBody() const;
    bool sweepProxy(const bphys::Vec3& feet, const bphys::Vec3& delta, bphys::CastHit& hit, float tolerance = 0.02f,
                    bool slide = false) const;
    struct AiBody {
        std::shared_ptr<bphys::Shape> shape;
        bphys::Vec3 offset;
    };
    mutable std::map<const world::EntityDef*, AiBody> m_aiBodies;
    const AiBody* aiBody(const world::EntityDef* def) const;
    bphys::Vec3 snapPostureToSupport(bphys::Vec3& feet) const;
    bool tryCrawl(bool approach);
    bool tryPlayDead(const PlayerInput& in);
    void updatePosture(float dt, const PlayerInput& in);
    void updateGlide(float dt, const PlayerInput& in);
    void endGlide();
    void climb(float dt, const PlayerInput& in);
    void sidle(const ClimbPath& path, float dt, float dx, float dz, float magnitude);
    bool tryGrabEdge(const bphys::Vec3& pos, const bphys::Vec3& step, float verticalSpeed);
    void hang(float dt, const PlayerInput& in);
    static float motionBlend(float time, const V3& rates, float distance = 1.0f);
    bool tryAttach(const PlayerInput& in);
    void startClimb(int path, float s, float projectionTime = 0, bool chargedJump = false);
    void grind(const ClimbPath& path, float dt, const PlayerInput& in, bool landing);
    void rideTrack(const ClimbPath& path, float dt, const PlayerInput& in, bool landing);
    void swing(const ClimbPath& path, float dt, const PlayerInput& in);
    void detach(float power, const float dir[3]);
    void attack(const PlayerInput& in);
    void animate(const PlayerInput& in);
    bool fallLong() const;
    bool play(const std::string& clip, bool loop, float blend = 0.15f, float speed = 1.0f);
    void stickDir(const PlayerInput& in, float* dx, float* dz, float* mag) const;

    const Tuning* m_tuning = nullptr;
    const ClimbSet* m_climbs = nullptr;
    const std::set<uint32_t>* m_disabledTriggers = nullptr;
    const std::vector<const ape::XmblDocument*>* m_entityDocs = nullptr;
    V3 m_cameraAnchor{};
    V3 m_proxySize{0.65f, 1.0f, 0.5f}, m_proxyOffset{};
    float m_proxyMass = 100.0f;
    struct Proxy {
        bphys::BodyId body = bphys::kNoBody;
        bphys::Vec3 offset;
        float supportHeight = 0;
    };
    std::array<Proxy, size_t(ProxyMode::PlayDead) + 1> m_proxies;
    ProxyMode m_proxyMode = ProxyMode::Disabled;
    bphys::BodyId m_groundPhantom = bphys::kNoBody;
    bphys::Vec3 m_groundPhantomOffset;
    enum class PosturePhase { Entering, Active, Leaving };
    PosturePhase m_posturePhase = PosturePhase::Active;
    float m_postureTurnRate = 0;
    const Player* m_collisionOwner = nullptr;  // the primary player's ColPart state in split screen
    std::shared_ptr<bphys::World> m_phys;   // (shared with the other players' Player: ShareCollision)
    std::shared_ptr<EdgeGrabGeometry> m_edgeGeometry;
    std::shared_ptr<SurfaceTypes> m_surfaceTypes;           // shared like the edge geometry
    bphys::BodyId m_groundBody = bphys::kNoBody;            // the body the ground ray stood on last
    // the climb behaviour's Climb_<Type>_FX script (FUN_00137a28: started on the attach with its Surface,
    // sent "end" on the exit) and the path it is for
    void updateClimbFx();
    void* m_climbFx = nullptr;
    int m_climbFxPath = -1;
    size_t m_statics = 0, m_propsPlaced = 0;
    std::map<uint32_t, bphys::BodyCinfo> m_propTemplates;   // STATIC_<Name> -> COL_<Name>
    std::map<uint32_t, bphys::BodyCinfo> m_propBodyByName;  // the props' files' solid bodies by name hash
    std::map<uint32_t, bphys::BodyCinfo> m_colStatic;       // STATIC_<Name> -> COLSTATIC_<Name> (FUN_003451c0)
    std::map<uint32_t, bphys::BodyCinfo> m_actorBodyByName;  // the actors' files' solid bodies (their projectiles')
    std::map<uint32_t, PropCollision> m_propCollision;      // a definition's geometry / prefab hash -> its collision
    std::map<uint32_t, bphys::BodyId> m_propBodies;          // placed instance name hash -> its body
    std::map<uint32_t, std::string> m_propDefs;              // (G1) an iProp geometry hash -> its definition's name
    struct ColPartSpring {
        bphys::BodyId body = bphys::kNoBody, parent = bphys::kNoBody;
        bphys::Transform rest;
        bphys::Vec3 localPivot;
        uint32_t partName = 0;
        float frequency = 1, damping = 0;
        float maxAngle = 0, deflectAngle = -1, maxAngularImpulse = -1;
        float impulseScale = 1;
    };
    struct ColPartSet {
        uint32_t key = 0;                     // the instance / entity name hash
        std::string name;
        int entity = -1;                      // the entity its keyframed parts follow (once adopted / spawned)
        int searched = -1;                    // World::NextEntityId at its last search that found none
        std::vector<world::ColPartBody> parts;
        std::vector<ColPartSpring> springs;
        std::vector<bphys::BodyId> children;  // its EntityChildren's bodies
        bool reported = false;                // (SLY4_COLLISION_DEBUG: its parts' frames reported once)
    };
    void setColPartHinge(const ColPartSpring& spring, const bphys::Vec3& axis);
    void loadClimbPart(const ClimbPath& path, const bphys::Vec3& point, const bphys::Vec3& velocity);
    world::Mat4 colPartMotion(const ColPartSpring& spring) const;
    std::vector<ColPartSet> m_colParts;
    bool m_stepColParts = false;
    uint32_t m_nextColGroup = 0x200;   // a new system group per ColPart entity
    // the queries' filter info: a game layer (the player's, 8), so the ones no game layer meets (26) stay out (the
    // original's queries all carry their caller's layer; FUN_00341e24's table)
    static uint32_t queryFilter() { return bphys::GroupFilter::calcFilterInfo(kLayerPlayer); }
    std::map<uint32_t, bphys::BodyCinfo> m_disabledBodies;   // EnableCollision Enable="0": name hash -> its body
    std::map<uint32_t, std::vector<bphys::BodyCinfo>> m_disabledEntities;   // EnableCollision Entity= off: its bodies
    std::vector<std::string> m_triggerNames;
    struct AudioVolume {
        std::string name;
        float rot[4], pos[3], lo[3], hi[3];
    };
    std::vector<AudioVolume> m_audioVolumes;   // (<Level>_Audio.hkx's bodies: the sound volumes, not collided with)   // body id -> trigger name ("" for solid bodies)
    std::set<uint32_t> m_inside;                // triggers the player is in
    std::vector<std::string> m_exited;
    world::World* m_world = nullptr;
    int m_entity = -1;
    Kind m_kind = Kind::Sly;
    std::string m_prefix = "Sly";
    Mode m_mode = Mode::Ground;
    float m_pos[3]{}, m_vel[3]{};
    float m_push[3]{};   // AddPush
    float m_speed = 0;                          // the ground speed along the facing
    float m_yaw = 0;                            // the character's facing (radians, +z forward at 0)
    float m_camYaw = 0;                         // the view's heading (the stick moves along it)
    mutable FollowCamera m_cam;                 // the original's player camera (game/camera.h)
    SplineCamera m_splineCamera;
    FollowCamera::Subject camSubject(bool control) const;
    void updateCamera(float dt, float lookX, float lookY, bool control);
    bool m_grounded = false, m_doubleJumped = false, m_hovering = false;
    float m_airTime = 0;
    // the land state (FUN_0013bf08): the fall's time / speed for Fall_Long (FUN_00149b08: Air.FallLongTimeMin /
    // FallLongVelMin), the landing to play (1), playing (2), hard (from the long fall: Land_Hard)
    float m_fallTime = 0, m_fallSpeed = 0;
    int m_land = 0;
    bool m_landHard = false;
    std::string m_landClip;
    float m_glideTime = -1;
    float m_glideTurn = 0;
    bool m_glideFalling = false;
    int m_glider = -1;
    float m_groundTime = 0, m_skidTime = -1;
    // climbing
    int m_climb = -1;
    float m_climbS = 0, m_climbSpeed = 0, m_climbLength = 0;
    float m_ziplineRoll = 0, m_ziplineAngular = 0;
    enum class ApproachStage { Setup, Flight, Snap };
    ApproachStage m_approachStage = ApproachStage::Setup;
    float m_approachT = 0, m_approachTime = 0;
    float m_approachFrom[3]{};
    bphys::Vec3 m_approachDestination{}, m_approachSplinePoint{};
    bphys::Quat m_approachRotation, m_approachTargetRotation;
    float m_approachYaw = 0, m_approachTargetYaw = 0;
    float m_springCharge = 0, m_springTurn = 0;
    bool m_superSpringCharging = false, m_superSpringFlight = false;
    std::vector<std::pair<bphys::BodyId, float>> m_springImpacts;
    std::vector<bphys::BodyId> m_touched;
    bphys::Vec3 m_grindForward{0, 0, 1};
    float m_grindFacing = 1;
    bool m_trackHopping = false, m_trackExtraHop = false;
    float m_trackHeight = 0, m_trackVerticalSpeed = 0;
    float m_trackSide = 0, m_trackSideSpeed = 0, m_trackLean = 0;
    int m_trackHopSide = 0;
    float m_poleTime = 0, m_poleLandOffset = 0;
    bool m_poleLand = false;        // FUN_00153a28's land substate
    bphys::Quat m_poleRotation{};   // FUN_00153a28's character rotation on a pole
    bool m_sidleFromGround = false;
    bphys::Vec3 m_swingRadial{0, -1, 0}, m_swingVelocity{}, m_swingAxis{0, 0, 1};
    float m_swingPhase = 0;
    float m_attachQueue = 0;                    // Circle pressed in the air: tried for Attach.QueueTimeMax
    float m_detachCool = 0;                     // (no re-attach to the same path right after leaving it)
    // R2 focuses from a point. Cross launches toward the selected climb path.
    bool m_superCharging = false;
    struct ClimbTarget {
        int path = -1;
        float along = 0.0f;
    };
    ClimbTarget m_superTarget;
    float m_arcTime = 0;
    // a springboard's launch until the landing (the jump state's +0x30 bits 30 / 11 / 22) and the body's pitch
    // along the velocity (bit 11)
    Launch m_launch;
    bool m_launched = false;
    // the air state's jump substate (level 1 value 1: the input jump FUN_0013b768, the double jump, a springboard)
    // rather than the fall substate 0 (off an edge); FUN_00149f98 hands a jump to the fall only with Fall_Long
    bool m_airJump = false;
    float m_orientPitch = 0;
    bool launchNoControl() const { return m_launched && m_launch.noControl; }
    bool launchNoAirMoves() const { return m_launched && m_launch.noAirMoves; }
    ClimbTarget superTarget() const;
    void setSuperCharging(bool charging);
    int m_lastClimb = -1;
    struct Hang {
        bphys::BodyId body = bphys::kNoBody;
        bphys::Vec3 point, tangent, forward, from;
        float fromYaw = 0, time = 0, climbStart = 0;
        bool climbing = false, jumpQueued = false, releasedStick = false;
    } m_hang;
    float m_edgeCool = 0;
    bool m_climbJump = false;
    // actions / attacks
    float m_actionTime = 0, m_actionLen = 0;
    int m_pickpocketTarget = -1;
    bool m_armPick = false;   // (BeginArmReach) the state lasts until EndArmReach
    // the wheelchair's arms (shared with the entity's postPose hook)
    struct ArmDef {
        std::string root;
        std::vector<std::string> bones;
        std::vector<std::pair<std::string, std::string>> slaves;   // (slave, master)
    };
    struct WheelArms {
        std::vector<ArmDef> def;
        struct Arm {
            int root = -1;
            std::vector<int> bones;
            std::vector<std::pair<int, int>> slaves;
            int request = 0;
            int state = 0;   // (+0x7b / +0xeb; the state machine runs on arm 0's)
            float point[3]{};
            float weight = 0, target = 0;
        } arm[2];
        const hp::hk::Skeleton* skeleton = nullptr;   // (the bones resolved on it)
        float dt = 0;
        float fps = 240, springL = 500, springA = 510, dampingW = 0, lengthMax = 1.5f;
    };
    std::shared_ptr<WheelArms> m_arms;
    uint32_t m_wheelchairName = 0;
    bool m_wheelchairOn = true;
    void updateWheelchair(float dt);
    static void solveArms(world::Entity& e, WheelArms& arms);
    bool m_hitNow = false;
    float m_hitCentre[3]{}, m_hitRadius = 0, m_hitDamage = 0;
    // health
    float m_health = 100, m_healthMax = 100, m_invulnerable = 0, m_deathReactionDuration = 0;
    bool m_scriptHeld = false;
    float m_poisonTime = 0, m_poisonRate = 0;   // ([0x6e] / [0x6f]: FUN_00125a80's poison timer and its health per second)
    // the character's outline (+0x220 colour / +0x228 width, blended toward +0x224 / +0x22c by FUN_0011fff0) and the
    // reaction's flash (FUN_00134bb8: Outline.Color* at WidthDamage for the reaction's first Outline.DamageTime)
    uint8_t m_outline[4]{0, 0, 0, 0}, m_ownOutline[4]{25, 25, 25, 255};
    float m_outlineWidth = 7.25f;
    bool m_outlineInit = false;
    float m_flashTime = -1;
    DamageType m_reactFx = DamageType::Impact;
    DamageType m_flashType = DamageType::Impact;
    void updateOutline(float dt);
    bool m_deathFreeze = false;
    struct DamageReaction {
        ape::XmbNode hit, death;
    };
    std::array<DamageReaction, static_cast<size_t>(DamageType::Ice) + 1> m_damageReactions;
    float m_safe[3]{};
    float m_rewindDelay = 0, m_rewindT = -1, m_rewindFrom[3]{}, m_rewindVel[3]{}, m_rewindTime = 0, m_rewindG = 0;   // (Rewind: from + vel t + g t^2 / 2 for rewindTime seconds)
    bool m_rewindForced = false, m_rewindRejected = false;
    std::string m_clip, m_used;
    // the clip the player's own state machine left on the entity at its last update (a director's clip replaces it)
    const world::AnimClip* m_ownClip = nullptr;
    bool ownStateMachine() const {
        const world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
        return e && m_ownClip && e->player.clip == m_ownClip && (m_mode == Mode::Ground || m_mode == Mode::Air) && m_rewindT < 0;
    }
    std::set<std::string> m_disabled;           // abilities turned off by the job (Jump_off ...)
    abilities::Set m_abilitySet;                // the character's abilities
    float m_power = -1, m_powerMax = 100;       // the power (-1: full at the first attach)
    float m_powerRecharge = 25;                 // per second (the character definition's h_ab72696c)
    bool m_powerSpent = false;                  // something spent power this frame: no recharge
    void updatePower(float dt);
    bool m_viewOverride = false;
    float m_view[16]{}, m_viewFov = 55;
    size_t m_dynamicItems = 0;
    // the RC car's drive, its gun (the Weapon component's timer up to 1 / h_ba5f6fb1) and reticle
    std::unique_ptr<RcCar> m_car;
    ape::XmbNode m_carWeapon;
    float m_carGunT = 0, m_carGunInterval = 0;
    bool m_carReticle = false;
    void updateCar(float dt, const PlayerInput& in, bool control);
    void carFire();
    void attachCar();
    bool carTarget(float out[3], int* entity) const;
    // the items that settle where they land (ItemCollect h_7a3fbffb, def +0x12c bit 26: CoinDynamic, the
    // health pickups, gems, pickpocket loot): true once a downward contact with a fixed / keyframed body was disabled
    // (FUN_001fd7d8 sets +0x1b0 |= 0x800), until the item update's ray puts it on the ground (FUN_00200d98)
    std::map<bphys::BodyId, bool> m_landing;
    void landItem(bphys::BodyId id);
};

}  // namespace cane::sly4
