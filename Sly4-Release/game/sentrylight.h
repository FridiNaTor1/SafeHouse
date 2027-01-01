#pragma once
// The SentryLights: the original's SentryLight entity class (object 0x3d0 bytes, vtable 0xb175e0, constructor
// FUN_001d1170), the swinging gun lamps of Paris' courtyard, the Geisha House, the West levels ...
//
// The original (BCUS98247):
// - The gameplay tag Sly_SentryLight (fields FUN_0043eb68; setup FUN_001d2ea8) makes an entity of SentryLightEntityDef
//   (default "SpotLightGunA"; its def must be a <SentryLight>) at each associated point instance ("SSentryLight_004"),
//   named after it, with the point's matrix. Its spline is the point's child spline instance (Spline_SpotLight004);
//   with one, up to 16 aim points i = 1..16 (isEnabled{i}, only the first on by default) go to the list (FUN_001d2d50:
//   the spline point splinePointIdx{i} - 1 (default i), its knot parameter (the point's +0x30), forward / reverse
//   move speed (0.5) and wait time (0), all made positive). Also ActivationTrigger (a trigger entity: the light is on
//   while something is inside, +0x160), SetInvisibleWhenDisabled, SentryLightHalfAngle / SentryLightLength (the
//   projector's cone: FUN_0028bc28 / FUN_0028a590, see Searchlights::SetShape), UniversalForward / ReverseMoveSpeed and
//   WaitTime (> 0: used for every aim point), MovementType (ping-pong, LINEAR), StartSeqPointIndex (1-based),
//   StartSeqReversed. An entity spawner of a SentryLight def (FUN_001d1b18) makes one without a spline: it stays put.
// - The definition (<SentryLight>, FUN_001cff58): h_5b85769d the joint (a skeleton bone or a prefab part: the light
//   turns it to look at its aim), h_503616d9 an optional yaw part (turned about its own up only).
// - Update (vf 0x10, FUN_001d2370), every frame: at the first one the trigger's state turns it on / off (FUN_001d218c);
//   later trigger edges switch it and reset it (FUN_001d0f68). On and with a spline: a wait counts down (speed 0), else
//   the speed is the universal or the aim point's forward / reverse speed x the direction; speed 0 <-> moving sends
//   the lifetime "onStartSentryLightMove" / "onStartSentryLightIdle"; u += speed x dt in [0, 1]; on reaching the aim
//   point's parameter (or passing it) the next aim point (FUN_001d0450): its wait (the universal or the point's forward /
//   reverse wait; with one, u snaps to the parameter), at the list's end ping-pong turns round, LINEAR jumps to the
//   first / last point; the direction is the sign of the spline point indices' step. Moving (or posed through a bone),
//   the spline is sampled at u and the joint looks at it (FUN_001d0b40: z towards the target, x = up x z, kept on the
//   same side as last frame) - the bone through the skeleton's post-pose callback (FUN_0046b618 -> FUN_001d3520).
// - Spotting (vf 0x14, FUN_001d2728), on and not locked: idle, the first player (the app's +0x1078; active, not hidden
//   or dead) in the projector's light cone (FUN_0028a300) -> follow: the alert origin and aim at the spline point, the
//   target the player at the origin's height; the gun aims at him (FUN_00296758), the light and its pool turn
//   AlertColor (FUN_00289dc4: no score, unlike the helicopters' CheckAlert), the lifetime "onAlertStart" (the alarm).
//   Following, while the target stays active and the aim within AlertFollowDistMax (10) of the origin (on the ground
//   plane): the aim moves towards the target (the player's x / z at the origin's height) at AlertOnTgtSpeed (5) m/s
//   and the gun is told to fire (its +0x4f4 bit 30). Else cooldown: the gun stops, the colours go back, "onAlertEnd";
//   the aim returns to the spline point at AlertCooldownTgtSpeed (5) m/s, then idle again.
// - The gun (the def's Weapon component, type 0x13: FUN_00293998 / FUN_0025de10 / FUN_00296328): its interval
//   1 / h_ba5f6fb1 (the rate: SpotLightGunA 4 -> 0.25 s; h_6807d0e1 / h_6807cff3 the min / max rates), drawn from the
//   game's generator at construction and after each shot; its timer counts up to the interval; with a fire request
//   at a full timer it fires (FUN_00295268): the muzzle flash director (h_e3d1d420, "This" = the light), the
//   projectile ProjDefName from the gun part (h_69acf13b + h_04849810) towards the target at SpeedOverride.
//   SpotLightGunA_Projectile: ImpactDamage 200, ReactType electric - RPCS3 (build/ref/spot1, the Paris courtyard):
//   spotted at 2.13 s, the first shot at once, Sly dead at 2.50 s, the job restarts at the checkpoint.
// - Enable (FUN_001d218c, the trigger and the director action EnableSentryLight entity / Object, enable, locked):
//   off stops the alert, the gun and the alert colour and sends "onDisable", on "onEnable"; then with
//   SetInvisibleWhenDisabled the entity is shown / hidden, else the projector switched on / off.
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../../ape-common/spline.h"
#include "../../ape-common/world/world.h"

namespace ape { class XmblDocument; class XmbNode; }

namespace cane::sly4 {

class Searchlights;

class SentryLights {
public:
    struct Host {
        world::World* world = nullptr;
        Searchlights* lights = nullptr;
        // an entity of the definition at the matrix, named (-1: none)
        std::function<int(const std::string& def, const world::Mat4& at, const std::string& name)> spawn;
        // the entity's lifetime state, if its lifetime has one (FUN_004cfa08)
        std::function<void(int entity, const char* state)> lifetime;
        // something is in the trigger (+0x160)
        std::function<bool(const std::string& trigger)> occupied;
        // a director on the entity ("This"), one shot
        std::function<void(const std::string& script, int entity)> script;
        // the game's generator, [0, 1)
        std::function<float()> unit;
        // a projectile of the definition (from, dir, speed; the player's side: false)
        std::function<void(const std::string& def, const float from[3], const float dir[3], float speed)> fire;
        std::function<void(const std::string&)> trace;
        float followDistMax = 10, onTargetSpeed = 5, cooldownSpeed = 5;   // Entity.SentryLight.*
    };
    // the first player as the lights see him: feet, capsule, the point his shots aim at; active: in the world, not dead
    struct Target {
        int entity = -1;
        bool active = false;
        float feet[3]{}, radius = 0, height = 0;
        float aim[3]{};
    };
    void SetHost(Host h) { m_host = std::move(h); }
    void Clear();
    // the level's Sly_SentryLight tags: a light at each associated point (FUN_001d2ea8)
    size_t Load(const std::vector<const ape::XmblDocument*>& gameplayDocs, const std::vector<const ape::XmblDocument*>& entityDocs,
                const hp::Level& scene);
    // an entity spawner's SentryLight (FUN_001d1b18): no spline, no aim points
    void AddSpawned(int entity);
    bool IsSentryDef(const world::EntityDef& def) const;
    // every frame: the sweep (always) and the spotting (`spot`: the player in control)
    void Update(float dt, const Target& player, bool spot);
    // a job reset (the checkpoint): the original makes the level's entities again, the lights from their start
    void Reset();
    // the director action EnableSentryLight (FUN_00073748): by entity name; enable / locked when given
    bool Enable(int entity, const bool* enable, const bool* locked);
    int Find(const std::string& name) const;
    // (developers: the route pilot's "sentry" command) a light's sweep: its spline parameter and speed; false: none
    bool Sweep(const std::string& name, float* u, float* speed) const;
    size_t Count() const { return m_lights.size(); }

private:
    struct Aim {
        int pointIdx = 0;       // the spline point's index (splinePointIdx - 1)
        float param = 0;        // its knot (the point's +0x30)
        float fwdSpeed = 0, revSpeed = 0, fwdWait = 0, revWait = 0;
    };
    struct WeaponDef {
        bool valid = false;
        float minInterval = 0, maxInterval = 0;
        std::string projectile, gunPart, muzzle;
        float offset[3]{0, 0, 0};
        float speed = 0;
    };
    struct Light {
        int entity = -1;
        std::string name;
        // the definition's joint / yaw part (a skeleton bone, else a prefab part)
        int jointBone = -1, yawBone = -1;
        uint32_t jointPart = 0, yawPart = 0;
        world::Mat4 rest, aim, yawRest;   // (+0x240, +0x280, +0x2d0: world)
        bool hasSpline = false;
        ape::Spline spline;
        std::string trigger;
        std::vector<Aim> aims;
        float univFwdSpeed = 0, univRevSpeed = 0, univFwdWait = 0, univRevWait = 0;
        int movement = 0;       // 0 ping-pong, 1 LINEAR
        int startIdx = 0;
        bool startReversed = false, reversed = false, invisibleWhenDisabled = false;
        bool triggerState = false, enabled = true, locked = false, initDone = false;
        // the sweep
        int idx = 0;
        float speed = 0, wait = 0, u = 0, target = 0, dir = 1;
        std::array<float, 3> splinePos{};
        // the alert (+0x374: 0 idle, 1 follow, 2 cooldown)
        int state = 0;
        std::array<float, 3> origin{}, alertAim{}, targetPoint{};
        int targetEntity = -1;
        // the gun
        const WeaponDef* weapon = nullptr;
        float interval = 0, timer = 0;
        bool fireRequest = false, hasTarget = false;
        bool posed = false;     // (the aim matrix waits for the post-pose)
    };
    void setup(Light& l, const world::Entity& e);
    void reset(Light& l);
    bool advance(Light& l, bool initial);
    void enable(Light& l, bool on);
    void pose(Light& l);
    world::Mat4 yawMatrix(const Light& l) const;
    void postPose(const Light& l, world::Entity& e);
    void weaponStop(Light& l);
    void updateWeapon(Light& l, float dt, const Target& player);
    const WeaponDef* weaponFor(const world::EntityDef& def);
    world::Mat4 partWorld(const world::Entity& e, int bone, uint32_t part, bool* found) const;
    void trace(const char* fmt, ...) const;
    Host m_host;
    std::vector<std::unique_ptr<Light>> m_lights;
    std::map<std::string, WeaponDef> m_weapons;   // by definition name
    std::vector<const ape::XmblDocument*> m_entityDocs;
};

}  // namespace cane::sly4
