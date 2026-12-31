// System Cracker: the cabinet's game menu, the stages, the results and the save (notes/SYSTEMCRACKER.md). Ported from
// the executable's game mode / HUD class C8e18f0 (0x2bc6d4-0x2c3878: vf24 0x2c3878 the per-frame state machine, the
// challenges 0x2c3668 / 0x2c33b0 / 0x2c328c / 0x2c316c, the score 0x2bcccc / 0x2c2e54, the camera 0x2c1480) and the
// player ship SystemCrackerShip (vtable 0x8d8b10; vf10 0x142550 the state machine, 0x1411d8 the movement and the
// aim, vf180 0x13e4d8 the state entries, vf158 0x13b270 the hits), driven by the game's data: the entity definitions
// of the level packs (SystemCracker_Ship speed 60 / Damp 2.5 / HealthMax 100 / the weapon's rate and projectile,
// SystemCrackerDrone speed / TurnSpeed / TouchDamage / HealthMax / radius / ShootRadius, the Scoring components), the
// stage's GAMEPLAY spawners, its Goals.xmb, its directors, and the Mechanic.SystemCracker.* tuning.
#include "systemcracker.h"
#include "minigame_host.h"

#if BENTLEY_AGL
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <GLFW/glfw3.h>

#include "agl/agl_internal.h"
#include "arcade.h"
#include "collision_layers.h"
#include "minigame_mission.h"
#include "world/goals.h"
#if BENTLEY_PHYSICS
#include "bphys.h"
#include "bphys_native.h"
#include "world/colparts.h"
#endif

namespace game {
namespace sc {

namespace {

using world::Mat4;
using V3 = std::array<float, 3>;

V3 add(V3 a, V3 b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 sub(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 mul(V3 a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float len(V3 a) { return std::sqrt(dot(a, a)); }
V3 facing(float yaw) { return {std::sin(yaw), 0, std::cos(yaw)}; }
float flatDist(V3 a, V3 b) { return std::hypot(a[0] - b[0], a[2] - b[2]); }
V3 norm(V3 a) {
    const float l = len(a);
    return l > 1e-6f ? mul(a, 1.0f / l) : V3{0, 0, 0};
}
V3 posOf(const Mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }
V3 colOf(const Mat4& m, int c) { return {m.at(0, c), m.at(1, c), m.at(2, c)}; }
// the game's yaw: +z forward, about +y (the ship's model faces +z)
Mat4 placeAt(V3 p, float yaw) { return world::Translate(p) * world::RotateY(yaw); }
Mat4 rotateZ(float a) {
    Mat4 m;
    const float c = std::cos(a), s = std::sin(a);
    m.at(0, 0) = c, m.at(0, 1) = -s, m.at(1, 0) = s, m.at(1, 1) = c;
    return m;
}
float yawOf(V3 dir) { return std::atan2(dir[0], dir[2]); }
float wrapPi(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}
constexpr float kDronePi = 3.1415f;
constexpr float kDroneTurn = 6.283f;

float droneAngle(float yaw) {
    while (yaw < 0) yaw += kDroneTurn;
    while (yaw > kDroneTurn) yaw -= kDroneTurn;
    return yaw;
}

float blendDroneYaw(float yaw, float target, float weight) {
    if (target - yaw > kDronePi) target -= kDroneTurn;
    if (yaw - target > kDronePi) target += kDroneTurn;
    return droneAngle(target * weight + yaw * (1.0f - weight));
}
// an attribute's name hash: "h_0f61fbd2" is a name only known by its hash (the extractor's spelling)
uint32_t key(const char* a) {
    if (a[0] == 'h' && a[1] == '_' && std::strlen(a) == 10) return uint32_t(std::strtoul(a + 2, nullptr, 16));
    return ape::HashName(a);
}
std::string attr(const ape::XmbNode& n, const char* a) {
    const char* s = n ? n.GetString(key(a)) : nullptr;
    return s ? s : "";
}
float fattr(const ape::XmbNode& n, const char* a, float def) {
    float v = def;
    if (n) n.GetFloat(key(a), &v, def);
    return v;
}
int iattr(const ape::XmbNode& n, const char* a, int def) {
    int32_t v = def;
    if (n) n.GetInt(key(a), &v, def);
    return v;
}
// an attribute as a number whatever its stored type (the directors' playerIndex: not an XMB int)
int numattr(const ape::XmbNode& n, const char* a, int def) {
    int32_t v = def;
    if (!n || n.GetInt(key(a), &v, def) == 0) return v;
    if (const char* s = n.GetString(key(a)); s && *s) return std::atoi(s);
    uint32_t u = 0;
    if (n.GetU32(key(a), &u, uint32_t(def)) == 0) return int(u);
    return def;
}

ape::TuneRef s_cameraDist("Mechanic.SystemCracker.CameraDist");
ape::TuneRef s_powerMax("Game.Player.Power.Max"), s_powerRecharge("Game.Player.Power.Recharge");
ape::TuneRef s_pickupSafetyDist("Entity.ItemCollect.AutoCollect.SafetyCollectDist");

// ---------------------------------------------------------------- the arcade (game/arcade.h)
// The cabinet's front end is the arcades' shared one (the original's C8e1988 GameMenu and the challenge functions
// System Cracker's C8e18f0 and Alter Ego's C8e1ac8 both call): the FrontEnd LevelParams' <arcade Name="SystemCracker">
// games, the save's records (12 bytes per cell at 0x200 + (ArcadeIndex x 24 + cell) x 12: the challenge bits, the cell
// opened, its coins), the tokens, the "?" blocks, the local leaderboard and the 3D menus
// with System Cracker's token art; traces SC_Menu / SC_Results / SC_Save / SC_Prize / SC_HighScore.
arcade::Arcade g_arcade("SystemCracker", "SC", "SC");

// ---------------------------------------------------------------- level resources
struct Resource {
    std::string path;
    ape::Bytes data;   // the stored form (HVKD: the install's little-endian Havok; SBKD: the bank as is)
};
std::vector<Resource> resources(const ape::ApeLevel& level, const char* group) {
    std::vector<Resource> out;
    for (const auto& pack : level.packs) {
        if (!pack) continue;
        const size_t n = pack->NodeCount();
        for (size_t i = 0; i + 1 < n; ++i) {
            const ape::CookedNode& h = pack->Node(i);
            const ape::CookedNode& d = pack->Node(i + 1);
            if (std::memcmp(h.tag, group, 3) != 0 || h.tag[3] != 'H' || std::memcmp(d.tag, group, 3) != 0 || d.tag[3] != 'D') continue;
            const ape::Bytes hb = pack->LeafData(i);
            std::string path;
            for (size_t k = 0; k < hb.size(); ++k) {
                if (hb[k] >= 0x20 && hb[k] < 0x7f) path += char(hb[k]);
                else if (path.size() > 4) break;
                else path.clear();
            }
            if (d.blob != 0xFFFFFFFF) {
                out.push_back({path, pack->LeafData(i + 1)});
                continue;
            }
            // a container (SBKD > SBXF > SBXH + SBXD): its first child's chunk, rebuilt (tag, size, payload)
            ape::Bytes bytes;
            size_t k = i + 2;
            std::function<void()> node = [&] {
                const size_t me = k++;
                const ape::CookedNode& c = pack->Node(me);
                bytes.insert(bytes.end(), c.tag, c.tag + 4);
                for (int b = 0; b < 4; ++b) bytes.push_back(uint8_t(c.size >> (8 * b)));
                if (c.blob != 0xFFFFFFFF) {
                    const ape::Bytes leaf = hp::decode(hp::Codec(uint16_t(pack->LeafCodec(me))), pack->LeafData(me));
                    bytes.insert(bytes.end(), leaf.begin(), leaf.end());
                } else {
                    for (uint32_t ch = 0; ch < c.children; ++ch) node();
                }
            };
            if (d.children > 0 && k < n) node();
            out.push_back({path, std::move(bytes)});
        }
    }
    return out;
}

// ---------------------------------------------------------------- the stage's physics (ape-physics)
// The level's fixed bodies (the arena kit's COLSTATIC_ pieces at their instances) in a bphys::World. The ship is a
// plain rigid body as the original builds it (FUN_00133b80; notes/PHYSICS.md "System Cracker": capsule (0, 0.5, 0)-
// (0, 4, 0) r 1.5, mass 1, quality CHARACTER, no rotation, gravity factor 9.75 while playing), its velocity set every
// frame and its own setTransform back to the floor height before the frame's step. The enemies still move as
// kinematic spheres sliding along the walls (linear casts): their bodies (layer 9 capsules) are not ported yet.
// Triggers are the HVKF bodies named after a trigger definition's objPrefix.
struct TriggerVol {
    std::string name;                 // the body's name ("TriggerA01Exit", "Trigger_GameGoalA")
    const world::EntityDef* def = nullptr;
    std::string component;            // CompSystemCracker_TriggerTeleport / Generic / Keypad
#if BENTLEY_PHYSICS
    bphys::ShapeRef shape;
    bphys::Transform xf;
#endif
    V3 lo{}, hi{};                    // world box
    ape::XmbNode keyEvents;           // named keys accepted by a keypad's OnEnter state
    bool hasNoSpaceship = false;      // keypad's feedback for ships without AllowAttach
    bool inside = false;
    bool activated = false;
    int entity = -1;                  // the trigger's entity (its transform: the scripts' "LocalMatrix")
    Director* script = nullptr;
    int enters = 0;
};
struct Physics {
#if BENTLEY_PHYSICS
    std::unique_ptr<bphys::World> world;
    bphys::ShapeRef speederProjectile;
    std::map<std::string, bphys::ShapeRef> projectileShapes;
    float speederProjectileRestitution = 0;
    std::map<std::string, bphys::BodyCinfo> propColliders;
    Debris debris;
    uint32_t nextFirewallGroup = 0x100;
    uint32_t nextPropGroup = 0x200;   // a new system group for every ColPart entity (colPartBodies)
    // the stage file's own bodies by name hash (the level's physics list FUN_0026c48c searches for EnableCollision
    // worldRB): each body's world id (kNoBody while it is out of the world) and its set-up to add it back
    std::map<uint32_t, std::vector<std::pair<bphys::BodyId, bphys::BodyCinfo>>> levelBodies;
#endif
    std::vector<TriggerVol> triggers;
    size_t bodies = 0;
};

// ---------------------------------------------------------------- actors
// (Drone: CompAI_SystemCrackerDrone / FastEnemyDrone / FastEnemyGunDrone (fires) / MineDrone (lays mines); Mine:
// CompAI_SystemCrackerMine; Giant: CompAI_GiantGunship*; LaserDrone: CompAI_SystemCrackerLaserA / B; Target: a
// scripted iProp (SCSwitchA / B, TankBarrier, SCEdgeAA: their lifetime's damage / destroy states);
// Propeller: PropellerA / B (DamageAmount, KnockbackImpulse); WarpPool: WarpPoolA / B / C (Vortex or Warp)
enum class Kind { Ship, Drone, Gunship, Barrier, Key, Gem, Pickup, Shot, EnemyShot, Prop, Mine, Giant, LaserDrone, Target, Propeller, WarpPool };
enum class DroneState { Idle, Forward, Follow, MineDropMove, MineDropRotate, RandomMove };
#if BENTLEY_PHYSICS
struct PropellerTrigger {
    int instance = -1;
    bphys::Transform offset;
    bphys::Vec3 half;
};
using world::ColPartBody;   // (world/colparts.h: the shared ColPart rule)
#endif
struct DroneSteering {
    DroneState state = DroneState::Idle;
    float targetYaw = 0, thrust = 0, followPhase = 0;
    float mineRate = 0;
    bool separates = false;
    V3 contact{};
};
struct Actor {
    Kind kind = Kind::Prop;
    int entity = -1;
    std::string def, name;
    V3 pos{}, vel{};
    float yaw = 0, floorY = 0;
    float radius = 1, health = 1, maxHealth = 1, touchDamage = 0, speed = 0, turnSpeed = 0;
    int score = 0;
    // weapons (Weapon component: rate h_ba5f6fb1 shots/s, the part's projectile, SpeedOverride, its offset)
    float fireRate = 0, fireTimer = 0, shootRadius = 0, projSpeed = 0, projDamage = 1, projLife = 5;
    bool reflectAlways = false; // projectile definition bit 25 (FUN_00081a90)
    std::string projDef;
    std::string shootEffect;          // the weapon part's h_e3d1d420 (SystemCracker_ShootEffect: the muzzle flash director)
    V3 muzzle{0, 0, 1.4f};
    // shots / pickups
    float life = -1, age = 0, damage = 0;
    float noCollectTime = 0;
#if BENTLEY_PHYSICS
    const bphys::BodyCinfo* pickupCollider = nullptr;
    bphys::Quat pickupRotation{};
#endif
    // A turret follows its parent gunship's attachment and can disable its weapon or protect its hull.
    int parentEntity = -1;
    int childStage = 0;               // its <ChildEntity stage=> spawned last (+0x29c, FUN_00148fac)
    V3 parentOffset{};
    float orbitRate = 0, orbitPhase = 0;
    bool orbits = false;
    bool preventShoot = false, protectParent = false, shielded = false;
    bool lifeSpawnPending = false;    // send spawn after the lifetime starts (and SinglePlayer for the ship)
    bool moving = false;              // the ship: ShipMoving / ShipStopped sent last
    std::string collectType;
    std::vector<std::string> classes;   // every CollectClass of its Scoring (DigitalBooster: SpeedBooster, Boost)
    float collectValue = 0, boostTime = 0;
    int boost = 0;
    int spawner = -1;
    int owner = 0;                    // a player's shot: that player (its slot)
    int shooterEntity = -1;           // a shot: the entity that fired it (its projectile never meets that one's bodies)
    uint32_t shooterClass = 0;        // a shot: its shooter's definition class (the projectile's team, FUN_000ad888's +0x25c)
    int shipStruck = -1;              // an enemy's shot: the player whose ship body its step met (shotWall)
    bool dead = false;
    float hitFlash = 0;
    uint32_t pendingDamageType = 0;   // the ship's last hit before its lifetime update
    int keyAnchor = -1;
    V3 keySpringPos{}, keySpringVel{};
    float keySpringTime = 0;
    // the hull's springs (SystemCrackerShip +0x1c0, five 0x90-byte records; FUN_0013e4d8 sets them up, FUN_00135758
    // steps one): 0 the centre (free in y only), 1..4 the corners; their lag tilts and bobs the drawn hull
    struct HullSpring {
        V3 local{}, target{}, pos{}, vel{}, normal{0, 1, 0};
        float k = 200, damp = 5, mass = 1;
        bool lockXZ = false, floor = false;
    };
    std::array<HullSpring, 5> hull{};
    V3 hullFloor{0, 1, 0};   // +0x580: the floor's normal, eased
    V3 hullUp{0, 1, 0};      // the corners' up (the last step's)
    float hullTime = 0;
    bool hullReady = false;
    // the ship's gun node (findGun): its part, its rest transform, its yaw relative to the hull
    int gunPart = -1;
    Mat4 gunLocal;
    float gunRel = 0;
    // the parts that turn with the gun (its scene children: the gun's glow outline STATIC_SpaceShipGunGlows /
    // STATIC_CannonGlow, the tank's STATIC_TankCannon / STATIC_TankTurretGlows, the speeder's STATIC_SpeederGunGlow)
    // and their rest transforms
    std::vector<std::pair<int, Mat4>> gunKids;
    // the AI (the def's CompAI_ component) and its data
    std::string ai;
    V3 home{};                        // where it spawned (GiantGunship: RadiusLimit around it)
    float radiusLimit = 0;
    std::string mineDef;              // MineDrone: its def's Mine
    float mineTimer = 0;
    float vortexRadius = 0, vortexStrength = 0, vortexCooldown = 0;
    bool linkedWarp = false;
    float warpCharge = 0;
    std::optional<V3> poolCapturePosition;
    std::optional<V3> groundCameraAnchor;
    float vortexCapture = 0, vortexImmunity = 0; // ship state 200 and the grace period on return to play
    V3 vortexHeading{};
    float scatter = 0;                // the weapon's ScatterRange (degrees of yaw)
    int hits = 0, hitCount = 0;       // Target: hits to break (TankBarrier h_b981f897 = 3), taken
    bool lassoScored = false;
    // a lobbed shell (the tank's Giga Bomb: SystemCracker_ProjectileTank): its weapon part's h_25da775a pitch, the
    // projectile's GravityScalar and <Blast RadiusMax Damage>; a shot: its gravity, the height it lands at, the blast
    float projPitch = 0, projGravity = 0, projBlastRadius = 0, projBlastRadiusMin = 0, projBlastDamage = 0;
    float gravity = 0, landY = 0, blastRadius = 0, blastRadiusMin = 0, blastDamage = 0;
    float knockback = 0, spin = 0;    // Propeller: KnockbackImpulse; LaserDrone / HealthDynamic: turn rate (rad / s)
    float propellerCullDistSq = 0;
    float damp = 2.5f, stopDamp = 2.5f, rotRate = 10;   // the ship's def: Damp, StopDamp
    float rotStrength = 180.0f, rotDamp = 10.0f;
    float dying = -1;                 // its lifetime's destroy state runs, the entity goes after this
    float hurt = 0;                   // (contact damage cooldown)
    int firewallIndex = 0;
    float firewallParameter = 0;
    bool firewallWaiting = false, firewallGuarding = false;
    // the damage scales of the definition (the generic entity's vf15c / vf154, FUN_000a51d0 / FUN_000a5018; the drones'
    // FUN_0014a6c0 / FUN_0014a210): a projectile's impact x h_86d97bf8 (the dumps' "LollapaloozaInterp"; 0: TankBarrier,
    // SCEdgeAA, the switches, the laser drones, the Panzer-only turrets), a blast x BlastDamageScalar (h_ad6099f3)
    float impactScale = 1, blastScale = 1;
    // (the ship's other two: SystemCrackerShip::vf150 melee x MeleeDamageScalar h_824f3b6f, vf158 x h_825857b0)
    float meleeScale = 1, fireScale = 1;
    bool carriable = false;
    float bodyLift = 0;               // its drone-class body's place above it (the definition's height: enemyBodyMake)           // +0x28c: what the ship's pick-up takes (CompAI_SystemCrackerKey: the keys)
    uint32_t body = 0xFFFFFFFFu;      // its bphys body (dynamic drone capsule or keyframed enemy/crystal)
    int generatorExitFrames = 0;
    world::PointPickupMotion scoreMotion;
    DroneSteering drone;
#if BENTLEY_PHYSICS
    std::vector<ColPartBody> colParts;     // its definition's <ColPart> bodies (colPartBodies); body = the first
    std::vector<PropellerTrigger> propellerTriggers;
#endif
};

struct Spawner {
    std::string name, def, group;     // the PNTC, the entity def (the GAMEPLAY Tag), its group (parent PNTC)
    std::string type;                 // Sly_EntitySpawner
    Mat4 where;
    int limit = 0, spawned = 0, burst = 1, alive = 0;
    float spawnDelay = 0, respawnDelay = 0, timer = -1;
    int retiredFrame = -1;
    bool enabled = false, field = false, scripted = false, autoStart = false;
    bool firewall = false, fieldCenterPlane = false;
    V3 fieldMin{}, fieldMax{};
    agl::SceneSpline firewallSpline;
    std::vector<Actor*> firewallLinks;
};

// a fixed laser (GAMEPLAY Sly_LaserFixed: its PNTC, the beam along the point's z axis to the walls both ways), in a
// laser group (its parent PNTC: SLaserGroup_DockingGateA04) that EnableLaser switches; it blocks and hurts the ship
struct Laser {
    std::string name, group;
    V3 a{}, b{};
    bool on = true;
    int entity = -1;
    float hurt = 0;
    // the moving ones (GAMEPLAY Sly_LaserSpline: both ends ride MoveableSpline1 / 2; Sly_LaserAnchor: from its point
    // to the end riding MoveableSpline) and the fields (Sly_LaserField: the area inside its outline hurts)
    enum class Type { Fixed, Spline, Anchor, Field } type = Type::Fixed;
    struct Rider {
        std::vector<V3> path;   // the spline, sampled (world)
        std::vector<float> at;  // the arc length at each sample
        float speed = 0, t = 0, dir = 1;   // SplineMoveSpeed (the spline's fraction a second), where, which way
        bool loop = false;      // SplineMoveType Loop (else PingPong)
        V3 pos() const;
        void step(float dt);
    } r1, r2;
    std::string geom = "STATIC_LaserBC";   // LaserGeomDef / a field's OutlineGeomDef
    std::string sound;                  // LaserSound (+0x130: ~Laser_Arm), its handle (+0x134)
    uint32_t soundHandle = 0;
    std::vector<V3> outline;    // a field's (closed)
    std::vector<int> outlineEntities;
    float damage = 10;          // a field's DamageAmount; a beam's LaserDamageAmount (+0x12c)
    // The laser system's state (one 0x150 slot per laser: FUN_002ba40c / FUN_002b4510; set up by FUN_002b38d8 for
    // the fixed ones, FUN_002b3098 for the anchors; FUN_002b46d8 every frame):
    // the ends' director scripts (FUN_002b2100: Point1DirScript / Point2DirScript, PointSpline1 / 2DirScript,
    // PointAnchorDirScript / PointSplineDirScript; empty: Entity.Laser.DefaultDirScriptPt1 / 2), started at the laser's
    // setup, their "This" object put at the end (translation only) and moved with it
    std::string pointScript[2];
    std::vector<int> pointObjects[2];   // the script's objects after its first update ("This" first)
    int pointThis[2] = {-1, -1};
    bool pointsStarted = false;
    bool alwaysShow = false;            // AlwaysShowEndPoints (+0x144 bit 29): the ends shown while the beam is off
    bool flicker = false;               // InitType Flicker (+0x114 == 1)
    bool visible = false;               // the beam shown and hurting (+0x144 bit 28); `on` is bit 27 (enabled)
    float flickDelay = 0, flickTime = 0, flickToggle = 0;   // +0x138 / +0x13c / +0x140
    bool started = false;               // (the first enable is the setup's: FUN_002b1668 with force)
};
V3 Laser::Rider::pos() const {
    if (path.empty()) return {0, 0, 0};
    const float total = at.back();
    const float want = std::clamp(t, 0.0f, 1.0f) * total;
    for (size_t i = 1; i < path.size(); ++i)
        if (at[i] >= want || i + 1 == path.size()) {
            const float l = at[i] - at[i - 1];
            const float k = l > 0 ? std::clamp((want - at[i - 1]) / l, 0.0f, 1.0f) : 0.0f;
            return {path[i - 1][0] + (path[i][0] - path[i - 1][0]) * k, path[i - 1][1] + (path[i][1] - path[i - 1][1]) * k,
                    path[i - 1][2] + (path[i][2] - path[i - 1][2]) * k};
        }
    return path.front();
}
void Laser::Rider::step(float dt) {
    if (path.size() < 2 || speed <= 0) return;
    t += dir * speed * dt;
    if (loop) {
        t -= std::floor(t);
    } else {
        if (t > 1) t = 2 - t, dir = -1;
        if (t < 0) t = -t, dir = 1;
    }
}

// (Menu: the arcade's menus own the frame: the grid, the challenges, the results, the name entry, the board, a prize)
enum class Mode { Off, Menu, Loading, Intro, Play, Teleport, Win, Fail, Pause };
const char* modeName(Mode m) {
    static const char* n[] = {"Off", "Menu", "Loading", "Intro", "Play", "Teleport", "Win", "Fail", "Pause"};
    return n[int(m)];
}

struct Goal {
    std::string name, text, checkPoint, onActivate, scriptComplete;
    // the other players' checkpoints: checkPoint2 .. checkPoint9 (FUN_00322d88 reads checkPoint for player 1 and
    // checkPoint%d for the slots after it; SC09Multi's "Spawn_Player2_Default")
    std::vector<std::string> playerCheckPoints;
    bool final = false;               // h_0f61fbd2 ("win": the stage's end)
    float wait = -1;
    std::string scoreType, custom;    // triggerEnter / custom
    std::string vehicle;              // associatedDef: the player's ship for this part
    std::string onComplete;           // <script Type="onComplete">
    // the GoalSet's own script attributes (the goal parser FUN_00322d88 makes a script entry of each: CutsceneActivate /
    // ScriptActivate when it activates, CutsceneComplete / ScriptComplete when it completes; world/goals.cpp
    // kSetScripts). Sly 4's missions put the win there: System Cracker01's last goal "win" (Wait 0.01 s) has
    // CutsceneComplete="WinSystemCracker" (the "Win" broadcast, then HACK COMPLETE); the Hackpack's stages have none
    std::vector<std::string> setActivate, setComplete;
    float timer = -1, failTimer = -1;  // GoalTimer limit (a survival goal completes then), a nested NOR timer (fails)
    float timerWarn = 10;              // GoalTimer h_d4a5405e (default 10): its last seconds tick (the Timer HUD's onUpdate)
    float elapsed = 0;
    int target = 1, progress = 0;
    std::vector<std::string> entities;
    // its nested goal sets (not a NOR time limit): SC09's "Spawns" SEQUENTIAL set of waves (destroy / spawnerGroupDepleted
    // scores, their onActivate / onComplete scripts: the next wave, the key gates, the generators); run by the shared
    // goal tree (world::Goals, the original's FUN_00322d88 sets) while this goal is active
    ape::XmbNode node;
    bool nested = false;
};

// a beam loop's trail retracting after it broke or closed, and a closed loop's grid
struct RetractingLoop {
    std::vector<V3> points;
    size_t left, right;   // remaining prefix [0, left) and suffix [right, size)
    float age;
    float brokenTime = -1.0f;
};
struct ClosedLoop {
    std::vector<agl::HudVertex> grid;
    std::vector<V3> border;
    float age = 0;
    float remaining = 1.0f;
    bool visible = false;
};

// one player (a LevelParams <Player>: SystemCracker_Ship, or SystemCracker_P1_Ship / _P2_Ship in a 2-player level):
// its controllable (the ship, Player%02d_Controllable), the pad it reads, its rigid body, reticle, aim, carried key,
// power-ups, beam loop and power, and the vehicle it drives
struct Player {
    std::string def;                  // its playerControllableDefName
    int port = 0;                     // the pad port it reads (ape::Pad)
    Actor* ship = nullptr;
#if BENTLEY_PHYSICS
    bphys::BodyId body = bphys::kNoBody;   // the ship's rigid body (FUN_00133b80, notes/PHYSICS.md "System Cracker")
#endif
    bool hasKey = false;
    int keyEntity = -1;
    // the entities the ship's body touched in this frame's step (its contact list, +0x69c / +0x6a0: FUN_0013f930 walks it)
    std::vector<int> contacts;
    float keyLift = 0;
    float speedBoost = 0, shootBoost = 0, shield = 0;
    int speedBoostValue = 0;          // the SpeedBooster's Boost (ship +0x6c8)
    float triggerHurt = 0;            // the ship's shared DamageTrigger/laser cooldown (+0x668)
    int shieldBoost = 2;
    // the beam loop: its trail, the power meter (0..100), the retracting trails; a lassoed warp pool
    bool looping = false;
    bool canLoop = false;   // the vehicle's def h_b8a0f299 (ship +0x628, FUN_00133b80 from the def's +0x118): the Speeder only
    std::vector<V3> loop;
    std::vector<RetractingLoop> loopRemnants;
    std::vector<ClosedLoop> loopGrids;
    float loopAge = 0, loopPhase = 0;
    float power = 0;
    std::string vehicle;              // the active goal's associatedDef
    struct Warp {
        V3 center{}, heading{};
        float targetYaw = 0, angularSpeed = 0;
    } warp;
    bool aimMouse = false;
    int reticle = -1;
    V3 reticlePos{};
    float reticleDist = 18;
    float reticleHold = 0;
    bool reticleGroundProbe = false;
    V3 aim{0, 0, 1};
    float meleeHurt = 0;      // the ship's melee damage cooldown (+0x664)
    float meleeDamage = 0;
    const char* meleeSource = nullptr;
    // its win flight (SystemCrackerShip state 7: every ship gets the level's "ChangeScriptState Win" broadcast)
    V3 winStart{};
    float winYaw = 0;
    int winShots = 0;
    // the triggers it is in (TriggerVol index: the original's per-player trigger contacts; allPlayersEnter)
    std::vector<bool> inTrigger;
    // its controllable's name (FUN_00487690: Player%02d_Controllable, the slot + 1)
    std::string controllable() const;
};

struct State {
    Mode mode = Mode::Off;
    float modeTime = 0;
    int game = 0;                     // the stage (index into the arcade's games; -1: a mission)
    std::string level;
    std::string levelPath;            // its definition's path (SystemCracker/SystemCrackerA, MiniGames/SystemCracker01)
    // a mission of another game (Sly 4's hacking, StartMission): the level by name, no arcade; 1 won, 2 left
    bool mission = false;
    std::string missionLevel;
    int missionState = 0;
    ape::ApeLevel apeLevel;
    std::vector<LevelXmb> xmbs;
    Physics phys;
    std::vector<std::unique_ptr<Actor>> actors;
    std::vector<V3> droneNeighbors[2];
    unsigned droneNeighborRead = 0;
    // the players: the level's LevelParams <Player playerControllableDefName> entries in order (the original's player
    // slots, GameApp +0x1280f0, each controllable named Player%02d_Controllable; FUN_00487690), and the one the code
    // being run is for (the per-player passes set it: the ship's update, its triggers; 0 otherwise)
    std::vector<Player> players = std::vector<Player>(1);
    size_t cur = 0;
    std::vector<Spawner> spawners;
    std::map<std::string, std::vector<int>> groups;   // spawner group -> spawners
    std::vector<Laser> lasers;
    std::vector<Goal> goals;
    size_t goal = 0;
    float goalWait = -1;
    world::Goals sub;                       // the active goal's nested sets (Goal::nested)
    bool subActive = false;
    std::set<std::string> depletedGroups;   // (spawnerGroupDepleted told once a group)
    std::string checkPoint;
    std::vector<std::string> playerCheckPoints;   // players 2..: their checkpoints (the goals' checkPoint2 ..)
    Mat4 camRot;                      // Camera_001's rotation (the minigame's camera keeps it)
    float fov = 55;
    V3 camPos{};
    // the camera of two or more players (Sly 4's FUN_003e0720): the point it looks at on the players' plane and its
    // distance factor (GameApp mechanic +0x5c, 0.87 .. 1.1); placed afresh at the next update when !on
    struct SharedCamera {
        bool on = false;
        V3 look{};
        float zoom = 1;
    } shared;
    // the run
    int chain = 0;                    // the scoring events in a row (the multiplier: chain / 10 + 1)
    float multTime = 0;
    int score = 0, masks = 0, gems = 0, gemsTotal = 0, kills = 0, deaths = 0, damageTaken = 0, shots = 0;
    float time = 0;
    int warpOpen = -1;
    std::map<std::string, int> collected;   // challenge classes
    bool won = false;
    // the win (SystemCrackerShip state 7 from the "Win" broadcast, state 8 behind the results; C8e18f0 vf24 states
    // 0xf / 0xe): the ship's flight up to the camera (+0x660 time x 2, +0x670 its start, +0x5a0 its yaw in the camera's
    // frame), the camera held where it was, then the stage again behind the hacking wipe with the results
    float winT = 0;                   // (+0x660: dt x 2 a frame)
    float winFireEnd = std::numeric_limits<float>::infinity();
    bool winResults = false;          // the wipe to the results started
    int winFreezeEnded = -1;          // FreezeScreen_Ended() when the win started
    std::string message;              // a centre message (HACK COMPLETE, the goal text)
    float messageTime = 0;
    std::map<std::string, std::string> trace;   // (debug)
    // (the stage chosen on the cabinet's grid in the FrontEnd level, game/cabinetgrid.cpp: g_arcade.fromCabinet; its
    // challenges are shown in the stage, and leaving goes back to that grid: the original's flow, RPCS3 gui4_a)
    GameApp* app = nullptr;
    // the pause menu's Restart: GameApp's restart reloads the stage behind the restart page and its mechanic starts
    // at the challenges again (FUN_003576a4 -> GameApp +0x2c bit 6 -> vf24 FUN_00356f40, state 6); shown as the
    // cabinet's challenges (the stage's ChallengeMenu HUD, × plays the loaded stage) also outside the cabinet's flow
    bool stageChallenges = false;
    bool resultsBackdrop = false;
    world::PointPickups scorePopups;
    bool doScoring = false;
    int lastHudScore = 0;
    struct HealthDrop {
        V3 pos, velocity;
        float yaw, spin, gravity, delay;
    };
    std::vector<HealthDrop> healthDrops;
    float healthDropCooldown = 0;
};
State g;
Player& P() { return g.players[g.cur]; }
std::string Player::controllable() const {
    char b[32];
    std::snprintf(b, sizeof b, "Player%02d_Controllable", int(this - g.players.data()) + 1);
    return b;
}
bool multiPlayer() { return g.players.size() > 1; }
// the code after it runs for player i (its ship's update, its triggers, a script's playerIndex), then the one before
struct ForPlayer {
    size_t was;
    explicit ForPlayer(size_t i) : was(g.cur) { g.cur = i; }
    ~ForPlayer() { g.cur = was; }
    ForPlayer(const ForPlayer&) = delete;
    ForPlayer& operator=(const ForPlayer&) = delete;
};
// the player whose ship is nearest to p (3D), the earlier slot on a tie: the original's AI target (FUN_0002dc20 walks
// the player slots, GameApp +0x1078 every 0x20c80, and keeps the nearer controllable); null when no ship is there
Player* nearestPlayer(V3 p) {
    Player* best = nullptr;
    float bestDist = 0;
    for (Player& pl : g.players) {
        if (!pl.ship) continue;
        const float d = len(sub(pl.ship->pos, p));
        if (!best || d < bestDist) best = &pl, bestDist = d;
    }
    return best;
}

// the render layers (SystemCracker_CreateLayers 0x2bc560 / FUN_002bcfa8; RENDER.md "Scene layers"): while a stage's
// level is up, the TopLayer draws the camera's near .. the depth of field's start + 12 (DAT_00e2a05c, the minigames'
// static init), the BottomLayer the start + range .. the camera's far, blurred by the level's depth of field. The
// layers belong to the System Cracker mechanic (the level whose LevelParams <Mechanic Type="SystemCracker"> made it),
// whatever the level is called: Sly 4's are "System Cracker01" .. "System Cracker09Multi" (before an earlier change a name test
// for "SystemCracker" left them with one layer: no blurred floors below, the whole picture desaturated)
void syncLayers() {
    world::World& w = world::Current();
    const agl::Level* L = w.Render();
    const bool stage = g.mode != Mode::Off && g.mode != Mode::Loading && L && !g.level.empty() && w.Name() == g.level;
    static const bool off = [] { const char* e = std::getenv("BENTLEY_SC_LAYERS"); return e && *e == '0'; }();   // (developers: one layer)
    if (!stage || off) return agl::SetSceneLayers(false);
    const agl::LevelSettings::Dof& dof = L->settings.dof;
    agl::SetSceneLayers(true, dof.start + 12.0f, dof.start + dof.range);
}

void setMode(Mode m) {
    ape::TraceCall("SC_Mode", "%s @%d", modeName(m), ape::Frame());
    g.mode = m;
    g.modeTime = 0;
    syncLayers();
}

// ---------------------------------------------------------------- entity defs -> actors
const world::EntityDef* defOf(const std::string& name) { return world::Current().Def(name); }
ape::XmbNode componentNode(const std::string& compName, uint32_t kind = 0) {
    // the <components> of every Entities.xmb: <Weapon Name=...>, <Scoring Name=...>, <b* Name Type>
    for (const LevelXmb& x : g.xmbs) {
        if (std::memcmp(x.kind, "ENTF", 4) != 0) continue;
        const ape::XmbNode ents = x.doc->FindRoot("ENTITIES");
        for (ape::XmbNode cs = ents ? ents.FirstChild("components") : ape::XmbNode(); cs; cs = cs.NextSibling("components"))
            for (ape::XmbNode c = cs.FirstChild(); c; c = c.NextSibling())
                if ((!kind || c.NameHash() == kind) && attr(c, "Name") == compName) return c;
    }
    return {};
}
std::vector<ape::XmbNode> componentsOf(const world::EntityDef& def) {
    std::vector<ape::XmbNode> out;
    for (ape::XmbNode cs = def.node.FirstChild("components"); cs; cs = cs.NextSibling("components"))
        for (ape::XmbNode c = cs.FirstChild("component"); c; c = c.NextSibling("component"))
            if (const ape::XmbNode n = componentNode(attr(c, "Name"))) out.push_back(n);
    return out;
}
void readWeapon(Actor& a, const world::EntityDef& def) {
    for (const ape::XmbNode& c : componentsOf(def)) {
        if (c.NameHash() != ape::HashName("Weapon") || a.fireRate > 0) continue;   // (the first: the tank's TankWin is the win's)
        a.fireRate = fattr(c, "h_ba5f6fb1", 0);   // shots per second (6 for the ship, 0.8 for the gunship)
        if (const ape::XmbNode part = c.FirstChild("Part")) {
            a.projDef = attr(part, "ProjDefName");
            a.shootEffect = attr(part, "h_e3d1d420");
            const std::string gun = attr(part, "h_69acf13b");
            if (!gun.empty() && a.kind != Kind::Ship) {
                world::World& w = world::Current();
                const world::Entity* e = w.Get(a.entity);
                const agl::Level* render = w.Render();
                for (size_t i = 0; e && render && i < e->parts.size(); ++i) {
                    const world::Part& p = e->parts[i];
                    const int index = p.templ >= 0 ? p.templ : p.instance;
                    if (index >= 0 && size_t(index) < render->instances.size() && render->instances[index].name == gun) {
                        a.gunPart = int(i);
                        break;
                    }
                }
            }
            a.projSpeed = fattr(part, "SpeedOverride", 30);
            const float z[3] = {0, 0, 1.4f};
            float o[3];
            part.GetVec3(0x04849810u, o, z);   // the muzzle offset
            a.muzzle = {o[0], o[1], o[2]};
            const float zero[3] = {0, 0, 0};
            float r[3];
            part.GetVec3(0x25da775au, r, zero);   // the launch rotation (degrees; x: -30 = 30 degrees up)
            a.projPitch = -r[0] * 3.14159265f / 180.0f;
        }
    }
    if (const world::EntityDef* p = defOf(a.projDef)) {
        a.projDamage = fattr(p->node, "ImpactDamage", 1);
        a.projLife = fattr(p->node, "LifetimeMax", 5);
        a.projGravity = fattr(p->node, "GravityScalar", 0);
        if (const ape::XmbNode b = p->node.FirstChild("Blast"))
            a.projBlastRadius = fattr(b, "RadiusMax", 0), a.projBlastRadiusMin = fattr(b, "RadiusMin", 0), a.projBlastDamage = fattr(b, "Damage", 0);
    }
}
void readScoring(Actor& a, const world::EntityDef& def) {
    for (const ape::XmbNode& c : componentsOf(def)) {
        if (c.NameHash() != ape::HashName("Scoring")) continue;
        a.score = iattr(c, "Score", 0);
        constexpr V3 zero{};
        c.GetVec3(ape::HashName("EndPOS"), a.scoreMotion.target.data(), zero.data());
        a.scoreMotion.startSpeed = fattr(c, "StartVel", a.scoreMotion.startSpeed);
        a.scoreMotion.spring = fattr(c, "speed", a.scoreMotion.spring);
        a.scoreMotion.damping = fattr(c, "Damp", a.scoreMotion.damping);
        a.boost = iattr(c, "Boost", 0);
        a.boostTime = fattr(c, "BoostTime", 0);
        a.classes.clear();
        const std::string collectClass = attr(c, "CollectClass");
        if (!collectClass.empty()) a.classes.push_back(collectClass);
        for (ape::XmbNode cc = c.FirstChild("CollectClass"); cc; cc = cc.NextSibling("CollectClass"))
            a.classes.push_back(attr(cc, "class"));
    }
}

void readKind(Actor& a, const world::EntityDef& d);
void colPartBodies(Actor& a, const world::EntityDef& d);
void findGun(Actor& s);
void spawnChildren(Actor& parent, int stage);
Kind kindOfDef(const world::EntityDef* d);
world::Entity* entityOf(const Actor& a);
Actor* spawnActor(Kind kind, const std::string& defName, const Mat4& where, const std::string& name = std::string()) {
    world::World& w = world::Current();
    world::Entity* e = w.Spawn(defName, where, name);
    if (!e) return nullptr;
    auto a = std::make_unique<Actor>();
    a->kind = kind, a->entity = e->id, a->def = defName, a->name = e->name;
    a->pos = posOf(where);
    a->yaw = yawOf(colOf(where, 2));
    a->floorY = a->pos[1];
    if (const world::EntityDef* d = e->def) {
        const ape::XmbNode n = d->node;
        a->maxHealth = a->health = fattr(n, "HealthMax", 1);
        a->speed = fattr(n, "speed", 0);
        a->turnSpeed = fattr(n, "TurnSpeed", 0);
        a->touchDamage = fattr(n, "TouchDamage", 0);
        a->radius = fattr(n, "radius", 1.5f);
        a->shootRadius = fattr(n, "ShootRadius", 0);
        n.GetBool(ape::HashName("ReflectAlways"), &a->reflectAlways, false);
        // FUN_000a90a8 dispatches the spawn event on the projectile's flight update.
        a->lifeSpawnPending = e->lifetimePending && (kind == Kind::Shot || kind == Kind::EnemyShot);
        a->collectType = attr(n, "CollectType");
        a->collectValue = fattr(n, "CollectValue", 0);
        readWeapon(*a, *d);
        readScoring(*a, *d);
        readKind(*a, *d);
        colPartBodies(*a, *d);
    }
    Actor* out = a.get();
    g.actors.push_back(std::move(a));
    spawnChildren(*out, 0);
    return out;
}
// The children of an enemy-class entity (FUN_00146de0 reads every <ChildEntity Name Part Entity RotateDir RotateStyle
// PreventShoot h_1b3959cb DeleteOnParent stage> of the definition). FUN_0014e1b0, the class's spawn, spawns the stage
// 0 ones; FUN_00148fac spawns the next stage's when the last attached child has gone. Each child is an ordinary spawn
// of its own definition (FUN_00094688) named by the record's Name -- the giants' turrets, the centipede's segments
// (each segment's own Gun1 child is the next one), a boss's SystemCrackerKey (BossC_SystemCrackerKey, the name
// SYS_I_Key02Inserted's keypad accepts) -- hung on the parent (+0x260) at its Part (FUN_00148f18), riding it
// (FUN_00148618). Here a carriable child keeps its kind; the others ride as turrets (Kind::Gunship's attached path).
void spawnChildren(Actor& giant, int stage) {
    world::Entity* e = entityOf(giant);
    if (!e || !e->def) return;
    const agl::Level* L = world::Current().Render();
    for (ape::XmbNode c = e->def->node.FirstChild("ChildEntity"); c; c = c.NextSibling("ChildEntity")) {
        const std::string def = attr(c, "Entity"), part = attr(c, "Part");
        const world::EntityDef* childDef = defOf(def);
        if (!childDef || iattr(c, "stage", 0) != stage) continue;
        int pi = -1;
        for (size_t i = 0; L && i < e->parts.size(); ++i) {
            const int in = e->parts[i].instance;
            if (in < 0 || size_t(in) >= L->instances.size()) continue;
            const std::string& n = L->instances[size_t(in)].name;
            if (ape::HashName(n) == ape::HashName(part)) { pi = int(i); break; }   // (by the name hash only, as the original finds parts)
        }
        const V3 offset = pi >= 0 ? posOf(e->parts[size_t(pi)].local) : V3{};
        const std::string style = attr(c, "RotateStyle");
        const bool orbits = ape::HashName(style) != ape::HashName("linear");
        // FUN_0014e1b0 caches the authored anchor translation before the child moves.
        const V3 at = orbits ? add(posOf(e->world), offset) : e->world.point(offset);
        const Kind kind = kindOfDef(childDef) == Kind::Key ? Kind::Key : Kind::Gunship;
        Actor* t = spawnActor(kind, def, placeAt(at, orbits ? 0.0f : giant.yaw), attr(c, "Name"));
        if (!t) continue;
        t->parentEntity = giant.entity;
        t->parentOffset = offset;
        t->orbitRate = fattr(c, "RotateDir", 0);
        t->orbits = orbits;
        // FUN_00146de0 reads the firing and damage flags into separate bytes (+0x34 and +0x35).
        c.GetBool(ape::HashName("PreventShoot"), &t->preventShoot, false);
        c.GetBool(0x1b3959cb, &t->protectParent, false);
        t->floorY = giant.floorY;
        ape::TraceCall("SC_Turret", "%s %s on %s part %s (%d) %s %.1f stage %d", def.c_str(), t->name.c_str(), giant.def.c_str(), part.c_str(), pi,
                       style.c_str(), t->orbitRate, stage);
    }
    giant.childStage = stage;
}
// FUN_00148fac (a child leaves its parent's list): when none is left, the parent's next stage of children
void childLeft(int parentEntity) {
    Actor* parent = nullptr;
    for (const auto& o : g.actors)
        if (o->entity == parentEntity && !o->dead) parent = o.get();
    if (!parent) return;
    for (const auto& o : g.actors)
        if (!o->dead && o->parentEntity == parentEntity) return;
    const world::Entity* e = entityOf(*parent);
    if (!e || !e->def) return;
    const int next = parent->childStage + 1;
    for (ape::XmbNode c = e->def->node.FirstChild("ChildEntity"); c; c = c.NextSibling("ChildEntity"))
        if (iattr(c, "stage", 0) == next) {
            spawnChildren(*parent, next);
            return;
        }
}
world::Entity* entityOf(const Actor& a) { return world::Current().Get(a.entity); }
// (`hull`: the drawn hull's matrix when it is not just the actor's place and yaw: the player's ship, hullMatrix)
void placeActor(Actor& a, const Mat4* hull = nullptr) {
    if (world::Entity* e = entityOf(a)) {
        Mat4 at = hull ? *hull : placeAt(a.pos, a.yaw);
        if (a.warpCharge > 0) {
            // FUN_00224f18 contracts the pool in XZ as it rejects a recently captured ship.
            Mat4 scale;
            scale.at(0, 0) = scale.at(2, 2) = 1.0f - a.warpCharge;
            at = at * scale;
        }
        world::Current().SetTransform(*e, at);
    }
}
void actorBodyRemove(Actor& a);
void assignFirewallLinks(Spawner& sp);
void retireActor(Actor& a) {
    if (a.spawner >= 0) {
        Spawner& sp = g.spawners[size_t(a.spawner)];
        // FUN_00323974 releases the tracked spawn slot when the actor retires.
        --sp.alive;
        if (!sp.field && sp.alive == 0 && (sp.limit == 0 || sp.spawned < sp.limit)) {
            sp.timer = sp.respawnDelay;
            sp.retiredFrame = ape::Frame();
        }
        if (sp.firewall) {
            const auto link = std::find(sp.firewallLinks.begin(), sp.firewallLinks.end(), &a);
            if (link != sp.firewallLinks.end()) {
                *link = sp.firewallLinks.back();
                sp.firewallLinks.pop_back();
                assignFirewallLinks(sp);
            }
        }
        ape::TraceCall("SC_SpawnerRetire", "%s %s @%d", a.def.c_str(), sp.name.c_str(), ape::Frame());
    }
    actorBodyRemove(a);
    a.dead = true;
    const int id = a.entity;
    a.entity = -1;
    // FUN_00149894 (an enemy-class entity leaving the world): off its parent's list (FUN_00148fac, the next stage),
    // and its own children let go (+0x260 / +0x268 / +0x288 cleared; DeleteOnParent ones flagged for removal: no
    // System Cracker data sets it): they stay where they are, on their own
    if (a.parentEntity >= 0) {
        const int parent = a.parentEntity;
        a.parentEntity = -1;
        childLeft(parent);
    }
    if (id >= 0)
        for (const auto& o : g.actors)
            if (!o->dead && o->parentEntity == id) {
                o->parentEntity = -1;
                ape::TraceCall("SC_ChildFreed", "%s @%d", o->name.c_str(), ape::Frame());
            }
}

void removeActor(Actor& a) {
    if (a.dead) return;
    const int id = a.entity;
    retireActor(a);
    if (id >= 0) world::Current().Remove(id);
}

void entityRemoved(int id) {
    // Scripted Kill removes the model through World::Remove. Retire the
    // actor here so its collision ends with the entity, including deferred kills.
    for (const auto& actor : g.actors) {
        if (actor->entity != id) continue;
        ape::TraceCall("SC_EntityRemoved", "%s @%d", actor->name.c_str(), ape::Frame());
        retireActor(*actor);
        break;
    }
}

// ---------------------------------------------------------------- physics adapter
bool isTriggerName(const std::string& body, const world::EntityDef** def) {
    // the trigger definitions of the stage (TriggerFX / Trigger: objPrefix), longest prefix first
    const world::EntityDef* best = nullptr;
    size_t bestLen = 0;
    for (const LevelXmb& x : g.xmbs) {
        if (std::memcmp(x.kind, "ENTF", 4) != 0) continue;
        const ape::XmbNode ents = x.doc->FindRoot("ENTITIES");
        for (ape::XmbNode defs = ents ? ents.FirstChild("Defs") : ape::XmbNode(); defs; defs = defs.NextSibling("Defs"))
            for (ape::XmbNode d = defs.FirstChild(); d; d = d.NextSibling()) {
                const std::string prefix = attr(d, "objPrefix");
                if (prefix.empty() || body.compare(0, prefix.size(), prefix) != 0 || prefix.size() <= bestLen) continue;
                best = defOf(attr(d, "Name"));
                bestLen = prefix.size();
            }
    }
    *def = best;
    return best != nullptr;
}

#if BENTLEY_PHYSICS
// a rigid transform's rotation (the instance's basis, normalised: the kit's pieces are placed unscaled)
bphys::Quat quatOf(const Mat4& m) { return world::RigidQuat(m); }

bphys::Transform propColliderPose(const bphys::BodyCinfo& collider, const Mat4& transform) { return world::ColliderPose(collider, transform); }
#endif

#if BENTLEY_PHYSICS
void noteDroneContact(const bphys::Body* body, const bphys::Body* other, V3 normal) {
    if (!body || !other || other->id == P().body) return;
    auto* drone = static_cast<Actor*>(body->userData);
    if (!drone || drone->dying >= 0) return;
    const bool randomMove = drone->drone.state == DroneState::RandomMove;
    if (drone->kind != Kind::Drone && !randomMove) return;
    const auto* obstacle = static_cast<const Actor*>(other->userData);
    // FUN_0014e7f0 banks away from near-vertical walls and adds separation
    // between colliding drone bodies. The floor and player use other paths.
    DroneSteering& ai = drone->drone;
    if (!obstacle && std::fabs(normal[1]) < 0.1f) {
        ai.contact = add(ai.contact, norm({normal[0], 0, normal[2]}));
    } else if (obstacle && obstacle->kind == Kind::Drone) {
        V3 offset = sub(drone->pos, obstacle->pos);
        if (len(offset) > 0.1f) offset = norm(offset);
        ai.contact = add(ai.contact, add(normal, offset));
    } else {
        return;
    }
    if (len(ai.contact) > 0.001f) {
        ai.targetYaw = yawOf(ai.contact);
        drone->yaw = blendDroneYaw(drone->yaw, ai.targetYaw, drone->turnSpeed * ape::Clock_FrameDt());
    }
}
#endif

#if BENTLEY_PHYSICS
// System Cracker's collision pair filter, FUN_002c63c0: the callback FUN_002bfc30 / FUN_002c02a8 put at +0x100 of the
// physics world's filter, asked (Havok's isCollisionEnabled) when two bodies' boxes start to overlap; it reads the
// game entity on each body (the body's property 0x91c7cf5b) and decides by the entities' flags (+0xc0: 0x100 the
// ships, 0x200 the class SystemCrackerDrone, every enemy) and two definition-name hashes, EnemyGeneratorB (0x961b6157)
// and HealthDynamic (0x02d45643):
//  - a ship with anything: FUN_00145ef4: no contact with an enemy a ship carries (+0x288, set by the ship's pick-up
//    FUN_0013f930) or a carriable one (+0x28c, what that pick-up takes: the keys) hanging on a parent (+0x260);
//  - an enemy with EnemyGeneratorB: only the generator's part whose shape type (the shape's byte +8, hkcdShapeType) is
//    1, a cylinder -- COL_EnemyGeneratorHEX, the cage's floor (RPCS3 hp-audit2 scT_bodies: HEX 1, the walls B1 / B2
//    0x0b, B3 / B4 0x0a) -- goes on to FUN_0014fa28; the walls always meet it. (The original tests the second body's
//    shape, which is the generator's: Havok passes the body that was added or moved first, the enemy.)
//  - an enemy with anything else: FUN_0014fa28: with EnemyGeneratorB: met unless the enemy was born within 2 m of the
//    generator (+0x50, its spawn place) and, still within 6 m of it, is younger than 1 s or left it within the last 5
//    frames (+0x1b4; DAT_0014fa18..24 = 2, 1, 0, 6); with another enemy: met only when the first one's +0x28f is set
//    (1 from its constructor FUN_00147648; nothing clears it), neither is carriable (+0x28c) nor a mine (+0x290, what
//    the ship's touch hurts instead of pushing: FUN_0013f930) and they hang on different roots (the +0x260 chains:
//    a giant and its turrets are one); with HealthDynamic: never; with any other entity: always;
//  - HealthDynamic with EnemyGeneratorB: never; any other pair: met.
// Here the carried key / the key kind / a mine / the turret's parent stand for +0x288 / +0x28c / +0x290 / +0x260.
bool scPairFilter(const bphys::Body& x, const bphys::Body& y) {
    constexpr uint32_t kEnemyGeneratorB = 0x961b6157u, kHealthDynamic = 0x02d45643u;
    const auto actorOn = [](const bphys::Body& b) -> Actor* {
        for (Player& pl : g.players)
            if (pl.ship && b.id == pl.body) return pl.ship;
        return static_cast<Actor*>(b.userData);
    };
    Actor* a = actorOn(x);
    Actor* b = actorOn(y);
    if (!a || !b) return true;
    const auto defHash = [](const Actor& e) {
        const world::EntityDef* d = defOf(e.def);
        return d ? ape::HashName(d->name) : 0u;
    };
    const auto isShip = [](const Actor& e) { return e.kind == Kind::Ship; };
    const auto isEnemy = [](const Actor& e) {
        const world::EntityDef* d = defOf(e.def);
        return d && d->node.NameHash() == ape::HashName("SystemCrackerDrone");
    };
    const auto carried = [](const Actor& e) {
        for (const Player& pl : g.players)
            if (pl.hasKey && pl.keyEntity == e.entity) return true;
        return false;
    };
    const auto carriable = [](const Actor& e) { return e.carriable; };
    const auto mine = [](const Actor& e) { return e.kind == Kind::Mine; };
    const auto root = [](const Actor& e) {
        int id = e.entity;
        for (int guard = 0; guard < 16; ++guard) {
            const Actor* up = nullptr;
            for (const auto& o : g.actors)
                if (o->entity == id && o->parentEntity >= 0) up = o.get();
            if (!up) break;
            id = up->parentEntity;
        }
        return id;
    };
    // FUN_00145ef4 (a free key's pair is met: its contact is disabled by its own contact callback instead, scContactDisable)
    const auto shipPair = [&](const Actor& other) {
        return !(isEnemy(other) && (carried(other) || (carriable(other) && other.parentEntity >= 0)));
    };
    // FUN_0014fa28
    const auto enemyPair = [&](Actor& enemy, const Actor& other) {
        const uint32_t h = defHash(other);
        if (h == kEnemyGeneratorB) {
            if (len(sub(enemy.home, other.pos)) > 2.0f) return true;
            const V3 off = sub(enemy.home, enemy.pos);
            if ((enemy.age < 1.0f || enemy.generatorExitFrames != 0) && std::sqrt(off[0] * off[0] + off[2] * off[2]) < 6.0f) {
                enemy.generatorExitFrames = 5;
                return false;
            }
            return true;
        }
        if (!isEnemy(other)) return h != kHealthDynamic;
        if (!carriable(other) && !mine(other) && !carriable(enemy) && !mine(enemy)) return root(enemy) != root(other);
        return false;
    };
    if (isShip(*a)) return shipPair(*b);
    if (isShip(*b)) return shipPair(*a);
    const auto cylinder = [](const bphys::Body& body) { return body.shape && body.shape->type == bphys::ShapeType::Cylinder; };
    if (isEnemy(*a)) return defHash(*b) == kEnemyGeneratorB && !cylinder(y) ? true : enemyPair(*a, *b);
    if (isEnemy(*b)) return defHash(*a) == kEnemyGeneratorB && !cylinder(x) ? true : enemyPair(*b, *a);
    const uint32_t ha = defHash(*a), hb = defHash(*b);
    return !((ha == kHealthDynamic && hb == kEnemyGeneratorB) || (ha == kEnemyGeneratorB && hb == kHealthDynamic));
}

// The entities' contact-point callbacks (vf198, hkpContactListener::contactPointCallback before the solve) that disable
// a contact: hkContactPointMaterial::CONTACT_IS_DISABLED (the properties' byte +0xf |= 8): the contact is not solved
// (and takes no TOI) but stays in the manifold, so the ship's callback still lists it (P().contacts):
//  - the ship's, FUN_00143ce8: with an entity of the ItemCollect class (flag 0x40: every pickup, flags 0x63 in RPCS3
//    hp-audit7 scS_bodies7 / scC_health) and with the enemy it carries (+0x520); an enemy otherwise goes into its
//    contact list (+0x69c, 0x143f88) -- FUN_0013f930 walks it (the key's pick-up, the mines' touch);
//  - the SystemCrackerDrone class's, FUN_0014e7f0: a carriable one (+0x28c, the keys) with a ship (flag 0x100; not with
//    a 0x400000 entity), and every contact while it is carried (+0x288).
// RPCS3 hp-audit8 ref/runs/scC_key2: the ship driven west through SystemCrackerKey01: the pair met (FUN_00145ef4 1, the
// key on no parent), the key listed by the ship (0x143f88 @5453, the bodies 0.06 m apart: a contact point inside the
// tolerance), the key's callback disabling it (0x14ea6c @5453 / 5454), the pick-up (0x13fc6c @5454), no slow-down.
bool scContactDisable(const bphys::Body& x, const bphys::Body& y) {
    const auto actorOn = [](const bphys::Body& b) -> Actor* {
        for (Player& pl : g.players)
            if (pl.ship && b.id == pl.body) return pl.ship;
        return static_cast<Actor*>(b.userData);
    };
    Actor* a = actorOn(x);
    Actor* b = actorOn(y);
    if (!a || !b) return false;
    const auto classIs = [](const Actor& e, const char* name) {
        const world::EntityDef* d = defOf(e.def);
        return d && d->node.NameHash() == ape::HashName(name);
    };
    const auto carried = [](const Actor& e) {
        for (const Player& pl : g.players)
            if (pl.hasKey && pl.keyEntity == e.entity) return true;
        return false;
    };
    // FUN_00143ce8
    const auto shipSays = [&](const Actor& other) { return classIs(other, "ItemCollect") || carried(other); };
    // FUN_0014e7f0
    const auto droneSays = [&](const Actor& drone, const Actor& other) {
        return (drone.carriable && other.kind == Kind::Ship) || carried(drone);
    };
    if (a->kind == Kind::Ship && shipSays(*b)) return true;
    if (b->kind == Kind::Ship && shipSays(*a)) return true;
    if (classIs(*a, "SystemCrackerDrone") && droneSays(*a, *b)) return true;
    if (classIs(*b, "SystemCrackerDrone") && droneSays(*b, *a)) return true;
    return false;
}
#endif

void loadPhysics() {
    g.phys = Physics{};
#if BENTLEY_PHYSICS
    g.phys.world = std::make_unique<bphys::World>();
    g.phys.world->onPairFilter = scPairFilter;
    g.phys.world->onContactDisable = scContactDisable;
    g.phys.world->onContact = [](const bphys::ContactEvent& contact) {
        const bphys::Body* a = g.phys.world->body(contact.a);
        const bphys::Body* b = g.phys.world->body(contact.b);
        const V3 normal{contact.normal.x, contact.normal.y, contact.normal.z};
        noteDroneContact(a, b, normal);
        noteDroneContact(b, a, mul(normal, -1));
        for (Player& pl : g.players) {
            const bphys::Body* touched = contact.a == pl.body ? b : contact.b == pl.body ? a : nullptr;
            const auto* actor = touched ? static_cast<const Actor*>(touched->userData) : nullptr;
            if (actor && actor->entity >= 0 && std::find(pl.contacts.begin(), pl.contacts.end(), actor->entity) == pl.contacts.end())
                pl.contacts.push_back(actor->entity);
        }
        if (P().meleeHurt > 0 || P().meleeDamage > 0) return;
        const bphys::Body* other = contact.a == P().body ? b : contact.b == P().body ? a : nullptr;
        const auto* enemy = other ? static_cast<const Actor*>(other->userData) : nullptr;
        if (!enemy || enemy->dying >= 0 || enemy->health <= 0 || enemy->touchDamage <= 0) return;
        if (enemy->kind == Kind::Barrier || enemy->kind == Kind::Drone) {
            P().meleeDamage = enemy->touchDamage;
            P().meleeSource = enemy->kind == Kind::Barrier ? "firewall" : "drone";
        }
    };
    // hkpGroupFilter's live table at +0x34 (FUN_00667b88). Layers 17 and 18 select the ship and enemies respectively.
    std::copy(std::begin(kCollisionLayers), std::end(kCollisionLayers), g.phys.world->filter().layerMask);
    std::map<uint32_t, bphys::BodyCinfo> kit;   // STATIC_<piece> -> its COLSTATIC_<piece> body
    for (const Resource& r : resources(g.apeLevel, "HVK")) {
        // the stage's own files (the arena: Levels\SystemCracker\...); the props' files are per-instance shapes the
        // actors stand in for
        const bool arena = r.path.starts_with("Levels\\") || r.path.starts_with("Levels/");
        const bool effects = r.path.ends_with("SpaceShip_Effects.hkx");
        const bool prop = r.path.starts_with("iProps\\MiniGames\\") || r.path.starts_with("iProps/MiniGames/");
        const bool coins = r.path.ends_with("SlyCoin.hkx");
        if (!arena && !effects && !prop && !coins) continue;
        bphys::HkxPhysics hk;
        std::string err;
        if (!bphys::loadNativePhysics(r.data.data(), r.data.size(), hk, &err)) {
            ape::Log("systemcracker: %s: %s", r.path.c_str(), err.c_str());
            continue;
        }
        static const bool debug = std::getenv("BENTLEY_SC_PHYS_DEBUG") != nullptr;
        for (bphys::BodyCinfo b : hk.bodies) {
            if (effects) {
                if (b.name == "COL_SShipCubeA") g.phys.debris.SetTemplate(std::move(b));
                continue;
            }
            if (!arena || b.name == "COL_SCrackHealth") {
                if (debug && b.shape)
                    ape::Log("phys prop %s: %s motion %d quality %d filter 0x%x mass %.1f shape %d at (%.2f %.2f %.2f) box (%.2f %.2f %.2f)-(%.2f %.2f %.2f)",
                             r.path.c_str(), b.name.c_str(), int(b.motion), int(b.quality), b.collisionFilterInfo, b.mass, int(b.shape->type),
                             b.position.x, b.position.y, b.position.z, b.shape->aabb(bphys::Transform{}, 0).lo.x,
                             b.shape->aabb(bphys::Transform{}, 0).lo.y, b.shape->aabb(bphys::Transform{}, 0).lo.z,
                             b.shape->aabb(bphys::Transform{}, 0).hi.x, b.shape->aabb(bphys::Transform{}, 0).hi.y,
                             b.shape->aabb(bphys::Transform{}, 0).hi.z);
                if (b.name.starts_with("COL_") && b.shape)
                    g.phys.propColliders.emplace(b.name, std::move(b));
                continue;
            }
            if (b.name.starts_with("COLSTATIC_Projectile") && b.shape && b.shape->convex())
                g.phys.projectileShapes.emplace(b.name, b.shape);
            if (b.name == "COLSTATIC_ProjectileD" && b.shape && b.shape->convex()) {
                g.phys.speederProjectile = b.shape;
                g.phys.speederProjectileRestitution = b.material.restitution;
            }
            if (debug) {
                bphys::Transform x;
                x.r = b.rotation, x.t = b.position;
                const bphys::Aabb bb = b.shape->aabb(x, 0);
                ape::Log("phys %s: %s motion %d shape %d box (%.1f %.1f %.1f)-(%.1f %.1f %.1f) at (%.2f %.2f %.2f) q (%.2f %.2f %.2f %.2f)", r.path.c_str(),
                         b.name.c_str(), int(b.motion), int(b.shape->type), bb.lo.x, bb.lo.y, bb.lo.z, bb.hi.x, bb.hi.y, bb.hi.z, b.position.x,
                         b.position.y, b.position.z, b.rotation.x, b.rotation.y, b.rotation.z, b.rotation.w);
            }
            const world::EntityDef* tdef = nullptr;
            if (isTriggerName(b.name, &tdef)) {
                TriggerVol t;
                t.name = b.name, t.def = tdef, t.shape = b.shape;
                t.xf.r = b.rotation, t.xf.t = b.position;
                const bphys::Aabb box = b.shape->aabb(t.xf, 0);
                t.lo = {box.lo.x, box.lo.y, box.lo.z}, t.hi = {box.hi.x, box.hi.y, box.hi.z};
                for (ape::XmbNode cs = tdef->node.FirstChild("components"); cs; cs = cs.NextSibling("components"))
                    for (ape::XmbNode c = cs.FirstChild("component"); c; c = c.NextSibling("component")) t.component = attr(c, "Name");
                g.phys.triggers.push_back(std::move(t));
                continue;
            }
            // Unbound gameplay triggers are unused volumes, including TriggerCDroneSpawnC01b.
            if (b.name.rfind("Trigger", 0) == 0 || b.motion != bphys::MotionType::Fixed) continue;
            if (b.collisionFilterInfo == 0) b.collisionFilterInfo = 1;   // the original's static geometry layer
            // SystemCracker_Art.hkx is the arena's kit: one COLSTATIC_<piece> body per wall / edge / curve piece, at a
            // pivot of its own; the game places a copy at every instance of the piece's geometry (STATIC_<piece>)
            if (b.name.rfind("COLSTATIC_", 0) == 0) {
                kit.emplace(ape::HashName("STATIC_" + b.name.substr(10)), b);
                continue;
            }
            const bphys::BodyId id = g.phys.world->addBody(b);
            g.phys.levelBodies[ape::HashName(b.name)].emplace_back(id, b);
            ++g.phys.bodies;
        }
    }
    // the kit's pieces at the level's instances (walls and floors)
    const hp::Level& S = world::Current().Scene();
    for (const hp::Instance& in : S.instances) {
        if (in.kind != "GINS" || in.name.rfind("STATIC_", 0) == 0) continue;
        const auto k = kit.find(in.defHash);
        if (k == kit.end()) continue;
        const Mat4 w = world::Current().InstanceWorld(in);
        bphys::BodyCinfo b = k->second;
        b.name = in.name;
        b.position = {w.at(0, 3), w.at(1, 3), w.at(2, 3)};
        b.rotation = quatOf(w);
        g.phys.world->addBody(b);
        ++g.phys.bodies;
    }
#endif
    ape::Log("systemcracker: physics: %zu fixed bodies, %zu triggers", g.phys.bodies, g.phys.triggers.size());
}

// a sphere of radius r at height lift over pos, moved by delta, sliding along the walls (floors are ignored: the
// actors keep their height)
V3 slideMove(V3 pos, V3 delta, float r, float lift) {
#if BENTLEY_PHYSICS
    if (!g.phys.world || g.phys.bodies == 0) return add(pos, delta);
    const bphys::SphereShape sphere(r);
    for (int it = 0; it < 3 && len(delta) > 1e-5f; ++it) {
        bphys::Transform from;
        from.t = {pos[0], pos[1] + lift, pos[2]};
        bphys::CastHit hit;
        const bphys::Vec3 to{pos[0] + delta[0], pos[1] + lift + delta[1], pos[2] + delta[2]};
        if (!g.phys.world->linearCast(sphere, from, to, hit, 0, P().body) || std::fabs(hit.normal.y) > 0.7f) return add(pos, delta);
        const float f = std::max(0.0f, hit.fraction - 0.01f);
        pos = add(pos, mul(delta, f));
        V3 rest = mul(delta, 1.0f - f);
        V3 n = norm(V3{hit.normal.x, 0, hit.normal.z});
        const float into = dot(rest, n);
        if (into < 0) rest = sub(rest, mul(n, into));
        delta = rest;
    }
    return pos;
#else
    (void)r, (void)lift;
    return add(pos, delta);
#endif
}
// the ship's body: made at the ship's spawn, put at a point (setTransform) by the spawns and the warps; its capsule
// (from 0.5 to 4 above the body's origin, radius 1.5) is also what the triggers' phantoms meet (updatePlayerTriggers)
constexpr float kShipCapsuleBottom = 0.5f, kShipCapsuleTop = 4.0f, kShipCapsuleRadius = 1.5f;
void shipBodyPlace(V3 p, V3 vel) {
#if BENTLEY_PHYSICS
    if (!g.phys.world) return;
    if (P().body == bphys::kNoBody) {
        bphys::BodyCinfo b;
        b.name = "SystemCracker_Ship";
        b.shape = std::make_shared<bphys::CapsuleShape>(bphys::Vec3{0, kShipCapsuleBottom, 0}, bphys::Vec3{0, kShipCapsuleTop, 0},
                                                        kShipCapsuleRadius);
        b.motion = bphys::MotionType::SphereInertia;
        b.quality = bphys::Quality::Character;
        b.mass = 1;
        b.inertiaInvLocal = {2.5f, 2.5f, 2.5f};   // (the traced inertiaAndMassInv)
        b.maxAngularVelocity = 0;                 // packed 0: the ship never rotates
        b.gravityFactor = 9.75f;                  // while playing (6 in the menu)
        b.angularDamping = 0;
        b.material.friction = 0.1f, b.material.restitution = 0.4f;
        b.allowedPenetrationDepth = 0.01f;        // (traced, PHYSICS.md 6)
        b.collisionFilterInfo = 0x210008;         // layer 8, system group 0x21
        b.position = {p[0], p[1], p[2]};
        P().body = g.phys.world->addBody(b);
    }
    bphys::Transform x;
    x.t = {p[0], p[1], p[2]};
    g.phys.world->setTransform(P().body, x);
    g.phys.world->setLinearVelocity(P().body, {vel[0], vel[1], vel[2]});
#else
    (void)p, (void)vel;
#endif
}
// The ship's rigid body takes its steered velocity into the world step.
// Floor contacts support it, and gravity continues outside the arena.
bool shipBodyStep(Actor& s, float dt, float verticalImpulse = 0, std::optional<float> captureHeight = {}) {
#if BENTLEY_PHYSICS
    if (!g.phys.world || P().body == bphys::kNoBody) return false;
    bphys::World& w = *g.phys.world;
    const bphys::Body* b = w.body(P().body);
    if (!b) return false;
    const float vy = b->linVel.y + verticalImpulse;
    w.setLinearVelocity(P().body, {s.vel[0], captureHeight ? std::min(0.0f, vy) : vy, s.vel[2]});
    w.setAngularVelocity(P().body, {0, 0, 0});
    // (the world steps once a frame: with several players at player 1's update, the drones' and the others' bodies
    // with it; player 2's velocity set here moves it at the next step)
    if (!multiPlayer() || g.cur == 0) {
        for (Player& pl : g.players) pl.contacts.clear();
        w.stepFrame(dt);
    }
    b = w.body(P().body);
    // Keep wall and floor contacts during the spit-out. Slanted contacts can
    // redirect the horizontal vortex impulse upwards in the native solver.
    if (captureHeight) {
        if (b->xf.t.y > *captureHeight) {
            w.setPosition(P().body, {b->xf.t.x, *captureHeight, b->xf.t.z});
            w.recollide();
        }
        if (b->linVel.y > 0) w.setLinearVelocity(P().body, {b->linVel.x, 0, b->linVel.z});
    }
    // the body alone (PHYSICS.md 6): its position and the velocity the step (and its wall TOIs) left; the next
    // frame steers from that velocity towards the stick (updateShip), as the original keeps a wall hit's ~0.3 m/s
    static const bool dbg = std::getenv("BENTLEY_SC_SHIP_DEBUG") != nullptr;
    if (dbg) {
        std::vector<std::pair<bphys::BodyId, bphys::ContactPoint>> cps;
        w.getClosestPoints(P().body, 0.1f, cps);
        ape::Log("shipdbg f%d set (%.2f %.2f) -> pos (%.3f %.3f %.3f) vel (%.2f %.2f %.2f) contacts %zu", ape::Frame(), s.vel[0], s.vel[2],
                 b->xf.t.x, b->xf.t.y, b->xf.t.z, b->linVel.x, b->linVel.y, b->linVel.z, cps.size());
        for (auto& c : cps) {
            const bphys::Body* o = w.body(c.first);
            ape::Log("shipdbg   %s key %u n (%.3f %.3f %.3f) d %.3f at (%.2f %.2f %.2f)", o ? o->name.c_str() : "?", c.second.keyB, c.second.normal.x,
                     c.second.normal.y, c.second.normal.z, c.second.distance, c.second.position.x, c.second.position.y, c.second.position.z);
        }
    }
    s.pos = {b->xf.t.x, b->xf.t.y, b->xf.t.z};
    s.vel = {b->linVel.x, 0, b->linVel.z};
    return true;
#else
    (void)s, (void)dt, (void)verticalImpulse, (void)captureHeight;
    return false;
#endif
}

// FUN_001352a0 excludes collision layers 5, 6 and 16.
constexpr uint32_t kShipRayLayers = ~((1u << 5) | (1u << 6) | (1u << 16));

// FUN_001411d8 sets the hull one metre above the floor within its downward
// probe. The transform setter preserves momentum and a missed ray leaves
// the rigid body falling.
void placeShipOverFloor(Actor& ship) {
#if BENTLEY_PHYSICS
    if (!g.phys.world || P().body == bphys::kNoBody || dbg::Noclip()) return;
    const bphys::Vec3 start{ship.pos[0], ship.pos[1] + 0.1f, ship.pos[2]};
    constexpr float distance = 5.0f;
    const bphys::Vec3 end{start.x, start.y - distance, start.z};
    bphys::RayHit floor;
    const auto isTerrain = [](const bphys::Body& body) { return body.userData == nullptr; };
    if (g.phys.world->castRay(start, end, floor, 0, P().body, kShipRayLayers, isTerrain)) {
        const float height = start.y - distance * floor.fraction + 1.0f;
        // FUN_001411d8 publishes the grounded camera point at +0x5c0
        // before the world step. The hull springs run after physics.
        ship.groundCameraAnchor = V3{start.x, height, start.z};
        if (height == ship.pos[1]) return;
        ship.pos[1] = height;
        g.phys.world->setPosition(P().body, {ship.pos[0], ship.pos[1], ship.pos[2]});
        g.phys.world->recollide();
    }
#else
    (void)ship;
#endif
}

// FUN_001411d8 projects the drive vector along an approaching surface.
V3 shipDriveDirection(const V3& pos, V3 direction) {
#if BENTLEY_PHYSICS
    if (g.phys.world && !dbg::Noclip()) {
        const bphys::Vec3 start{pos[0], pos[1], pos[2]};
        const bphys::Vec3 drive{direction[0], direction[1], direction[2]};
        bphys::RayHit surface;
        if (g.phys.world->castRay(start, start + drive * 2.0f, surface, 0, P().body, kShipRayLayers)) {
            const float approach = bphys::dot(drive, surface.normal);
            if (approach < -0.01f)
                direction = sub(direction, mul(V3{surface.normal.x, surface.normal.y, surface.normal.z}, approach));
        }
    }
#else
    (void)pos;
#endif
    return direction;
}

bool shootableKind(const Actor& e);
// (struck: the actor whose ColPart body the ray met: a gem, a switch, a barrier ...)
bool rayWall(V3 from, V3 to, float* frac, V3* normal = nullptr, uint32_t layer = 0, Actor** struck = nullptr) {
#if BENTLEY_PHYSICS
    if (!g.phys.world || g.phys.bodies == 0) return false;
    bphys::RayHit hit;
    if (!g.phys.world->castRay({from[0], from[1], from[2]}, {to[0], to[1], to[2]}, hit, layer, P().body)) return false;
    if (std::fabs(hit.normal.y) > 0.7f) return false;
    *frac = hit.fraction;
    if (normal) *normal = {hit.normal.x, hit.normal.y, hit.normal.z};
    if (struck) {
        auto* actor = static_cast<Actor*>(g.phys.world->body(hit.body)->userData);
        if (actor && !actor->colParts.empty() && shootableKind(*actor)) *struck = actor;
    }
    return true;
#else
    (void)from, (void)to, (void)frac, (void)normal, (void)layer, (void)struck;
    return false;
#endif
}
bool insideTrigger(const TriggerVol& t, V3 p, float radius, float bottom = 0, float top = 0) {
    if (p[0] < t.lo[0] - radius || p[0] > t.hi[0] + radius ||
        p[1] + top < t.lo[1] - radius - 2 || p[1] + bottom > t.hi[1] + radius + 2 ||
        p[2] < t.lo[2] - radius || p[2] > t.hi[2] + radius)
        return false;
#if BENTLEY_PHYSICS
    if (t.shape && t.shape->convex()) {
        const bphys::SphereShape sphere(radius);
        const bphys::CapsuleShape capsule({0, bottom, 0}, {0, top, 0}, radius);
        const bphys::ConvexShape& actorShape = top > bottom ? static_cast<const bphys::ConvexShape&>(capsule) : sphere;
        bphys::Transform pose;
        pose.t = {p[0], p[1], p[2]};
        bphys::ContactPoint cp;
        return bphys::closestPoint(actorShape, pose, static_cast<const bphys::ConvexShape&>(*t.shape), t.xf, 0.0f, cp) &&
               cp.distance <= 0;
    }
#endif
    return true;
}

// ---------------------------------------------------------------- the HUD (the GUI's labels)
struct Hud {
    std::unique_ptr<gui::Widget> root;
    gui::Widget *score = nullptr, *timer = nullptr, *masks = nullptr, *message = nullptr, *health = nullptr, *center = nullptr;
    std::vector<gui::Widget*> lines;
};
Hud g_hud;
gui::Widget* addLabel(gui::Widget* parent, float x, float y, float scale, const uint8_t rgba[4], const char* align = "MC") {
    auto w = std::make_unique<gui::Widget>();
    w->kind = gui::WidgetKind::Label;
    w->font = gui::Font_Find("FontMinigames");
    w->position[0] = x, w->position[1] = y;
    w->scale[0] = w->scale[1] = scale;
    std::memcpy(w->color, rgba, 4);
    w->align = gui::detail_ParseAlign(align);
    w->anchor = gui::detail_ParseAlign("TL");
    w->leading = 0.5f;
    w->tracking = -0.35f;
    w->parent = parent;
    gui::Widget* out = w.get();
    parent->children.push_back(std::move(w));
    return out;
}
void hudBuild() {
    if (g_hud.root) return;
    g_hud.root = std::make_unique<gui::Widget>();
    g_hud.root->name = "SystemCrackerHud";
    static const uint8_t green[4] = {0x8c, 0xff, 0x32, 0xff}, white[4] = {255, 255, 255, 255};
    g_hud.score = addLabel(g_hud.root.get(), 1180, 70, 0.55f, green, "MR");
    g_hud.timer = addLabel(g_hud.root.get(), 1180, 112, 0.45f, green, "MR");
    g_hud.masks = addLabel(g_hud.root.get(), 1180, 150, 0.45f, green, "MR");
    g_hud.health = addLabel(g_hud.root.get(), 205, 150, 0.4f, green, "MC");
    g_hud.center = addLabel(g_hud.root.get(), 640, 300, 0.9f, green, "MC");
    g_hud.message = addLabel(g_hud.root.get(), 640, 380, 0.5f, white, "MC");
    for (int i = 0; i < 12; ++i) g_hud.lines.push_back(addLabel(g_hud.root.get(), 640, 120 + 46.0f * float(i), 0.5f, green, "MC"));
}
void hudClear() {
    for (gui::Widget* w : {g_hud.score, g_hud.timer, g_hud.masks, g_hud.message, g_hud.health, g_hud.center})
        if (w) w->string.clear();
    for (gui::Widget* w : g_hud.lines) w->align = gui::detail_ParseAlign("MC"), w->string.clear(), w->color[0] = 0x8c, w->color[1] = 0xff, w->color[2] = 0x32, w->color[3] = 255;
}
std::string fmtTime(float t) {
    char b[32];
    const int s = int(t);
    std::snprintf(b, sizeof b, "%d:%02d.%02d", s / 60, s % 60, int((t - float(s)) * 100));
    return b;
}
std::string fmtInt(int v) {
    char b[32];
    std::snprintf(b, sizeof b, "%d", v);
    return b;
}

// ---------------------------------------------------------------- the stage: spawners, goals, triggers
std::vector<V3> splinePath(const std::string& name);
std::map<std::string, ape::XmbNode>* g_tagOf = nullptr;   // (parseGameplay's association -> GAMEPLAY node)
// a laser's state at the stage's start: a laser in a Sly_LaserGroup takes the group's StartEnabled (the group's setup
// enables / disables its lasers with force: FUN_002b1b14(group, on, 1) -> FUN_002b1668; tags without the attribute
// start enabled: stage N's gate lasers are up from the start, SLaserGroup_ActivatedEntryGateN01 (StartEnabled 0) waits
// for SYS_N_Spawn_DroneN01's EnableLaser), else its own StartEnabled
bool laserStartEnabled(const ape::XmbNode& n, const std::string& group) {
    if (std::getenv("BENTLEY_SC_LASERS_ON")) return true;   // (developers: all on)
    if (g_tagOf && !group.empty())
        if (const auto t = g_tagOf->find(group); t != g_tagOf->end() && attr(t->second, "Type") == "Sly_LaserGroup")
            return iattr(t->second, "StartEnabled", 1) != 0;
    return iattr(n, "StartEnabled", 1) != 0;
}
void parseGameplay() {
    g.spawners.clear();
    g.groups.clear();
    for (Laser& L : g.lasers) snd::SoundMgr_Stop(L.soundHandle, true);
    g.lasers.clear();
    std::map<std::string, ape::XmbNode> tagOf;   // association -> its GAMEPLAY node
    for (const LevelXmb& x : g.xmbs) {
        if (std::memcmp(x.kind, "GMTF", 4) != 0) continue;
        const ape::XmbNode gp = x.doc->FindRoot("GAMEPLAY");
        for (ape::XmbNode n = gp ? gp.FirstChild("node") : ape::XmbNode(); n; n = n.NextSibling("node"))
            for (ape::XmbNode a = n.FirstChild("association"); a; a = a.NextSibling("association")) tagOf[attr(a, "Value")] = n;
    }
    g_tagOf = &tagOf;
    struct Unset { ~Unset() { g_tagOf = nullptr; } } unset;
    const hp::Level& S = world::Current().Scene();
    // (by name hash: the scene's names are cut at 31 characters, "SEntitySpawner_SecurityBarrier03" reads
    // "SEntitySpawner_SecurityBarrier0")
    std::map<uint32_t, std::string> tagName;
    for (const auto& [as, node] : tagOf) tagName[ape::HashName(as)] = as;
    auto fullName = [&](int idx) {   // (a parent's full name: the association's, else the scene's)
        const auto f = tagName.find(S.instances[size_t(idx)].nameHash);
        return f != tagName.end() ? f->second : S.instances[size_t(idx)].name;
    };
    for (size_t i = 0; i < S.instances.size(); ++i) {
        const hp::Instance& in = S.instances[i];
        if (in.kind != "PNTC") continue;
        const auto tn = tagName.find(in.nameHash);
        if (tn == tagName.end()) continue;
        const std::string asName = tn->second;
        const auto t = tagOf.find(asName);
        if (t == tagOf.end()) continue;
        const ape::XmbNode n = t->second;
        const std::string type = attr(n, "Type");
        if (type == "Sly_SpawnerGroup") {
            g.groups[asName];   // (its spawners: the PNTCs under it)
            continue;
        }
        if (type == "Sly_LaserFixed") {
            // FUN_002b38d8: the ends are MoveableSpline at 0 and 1, else MoveableObj1 / 2, else the point's own
            // children: a spline child (the scene's SPIS, child type 0xd) at 0 and 1 (every System Cracker laser:
            // Spline_LaserFloorD2 under SLaserFixed_FloorD2, 9.6 m), else the first child and its first child (or the
            // second child). No ray: the beam is that segment, post to post (ours cast from the point to the walls and
            // stopped at the post's own collision).
            Laser L;
            L.name = asName;
            if (in.parent >= 0) L.group = fullName(in.parent);
            std::vector<V3> path;
            if (!attr(n, "MoveableSpline").empty()) path = splinePath(attr(n, "MoveableSpline"));
            std::vector<int> kids;
            for (size_t c = 0; c < S.instances.size() && path.empty(); ++c) {
                if (S.instances[c].parent != int(i)) continue;
                if (S.instances[c].kind == "SPIS") path = splinePath(S.instances[c].name);
                else kids.push_back(int(c));
            }
            if (path.size() >= 2) {
                L.a = path.front(), L.b = path.back();
            } else if (!kids.empty()) {
                L.a = posOf(world::Current().InstanceWorld(S.instances[size_t(kids[0])]));
                int second = kids.size() > 1 ? kids[1] : -1;
                for (size_t c = 0; c < S.instances.size(); ++c)
                    if (S.instances[c].parent == kids[0]) { second = int(c); break; }
                L.b = second >= 0 ? posOf(world::Current().InstanceWorld(S.instances[size_t(second)])) : L.a;
            } else {
                ape::Log("systemcracker: laser %s has no ends", asName.c_str());
                continue;
            }
            L.pointScript[0] = attr(n, "Point1DirScript"), L.pointScript[1] = attr(n, "Point2DirScript");
            L.alwaysShow = iattr(n, "AlwaysShowEndPoints", 0) != 0;
            L.flicker = attr(n, "InitType") == "Flicker";
            L.damage = fattr(n, "LaserDamageAmount", 10);
            if (!attr(n, "LaserGeomDef").empty()) L.geom = attr(n, "LaserGeomDef");
            L.sound = attr(n, "LaserSound");
            L.on = laserStartEnabled(n, L.group);
            if (std::getenv("BENTLEY_SC_SPLINE_DEBUG"))
                ape::Log("laser %s fixed (%.1f %.1f %.1f) .. (%.1f %.1f %.1f) %.1f m on %d", L.name.c_str(), L.a[0], L.a[1], L.a[2], L.b[0], L.b[1], L.b[2],
                         len(sub(L.b, L.a)), int(L.on));
            g.lasers.push_back(L);
            continue;
        }
        if (type == "Sly_LaserSpline" || type == "Sly_LaserAnchor" || type == "Sly_LaserField") {
            Laser L;
            L.name = asName;
            if (in.parent >= 0) L.group = fullName(in.parent);
            const V3 o = posOf(world::Current().InstanceWorld(in));
            // the splines the point carries (stage K: no MoveableSpline1 / 2, its own Spline_..aN / ..bN pieces, one
            // path each in their numbers' order)
            auto carried = [&](char side) {
                std::vector<std::pair<int, std::string>> parts;
                std::vector<int> stack{int(i)};
                while (!stack.empty()) {
                    const int at = stack.back();
                    stack.pop_back();
                    for (size_t c = 0; c < S.instances.size(); ++c) {
                        if (S.instances[c].parent != at) continue;
                        stack.push_back(int(c));
                        const std::string& nm = S.instances[c].name;
                        if (S.instances[c].kind != "SPIS") continue;
                        size_t d = nm.size();
                        while (d > 0 && std::isdigit(static_cast<unsigned char>(nm[d - 1]))) --d;
                        if (d == 0 || d == nm.size() || nm[d - 1] != side) continue;
                        parts.push_back({std::atoi(nm.c_str() + d), nm});
                    }
                }
                std::sort(parts.begin(), parts.end());
                std::vector<V3> path;
                for (const auto& [num, nm] : parts) {
                    const std::vector<V3> p = splinePath(nm);
                    path.insert(path.end(), p.begin(), p.end());
                }
                return path;
            };
            auto rider = [&](Laser::Rider& r, const char* spline, const char* speed, const char* moveType, const char* offset, const char* speedType, char side) {
                r.path = attr(n, spline).empty() ? carried(side) : splinePath(attr(n, spline));
                for (size_t k = 0; k < r.path.size(); ++k) r.at.push_back(k ? r.at.back() + len(sub(r.path[k], r.path[k - 1])) : 0.0f);
                r.speed = fattr(n, speed, 0);
                // SplineSpeedType MeterPerSec (stage K), else the spline's fraction a second
                if (attr(n, speedType) == "MeterPerSec" && !r.at.empty() && r.at.back() > 0) r.speed /= r.at.back();
                r.loop = attr(n, moveType) == "Loop";
                r.t = offset ? fattr(n, offset, 0) : 0.0f;
            };
            if (type == "Sly_LaserSpline") {
                L.type = Laser::Type::Spline;
                rider(L.r1, "MoveableSpline1", "SplineMoveSpeed1", "SplineMoveType1", nullptr, "SplineSpeedType1", 'a');
                rider(L.r2, "MoveableSpline2", "SplineMoveSpeed2", "SplineMoveType2", nullptr, "SplineSpeedType2", 'b');
                if (L.r1.path.empty() || L.r2.path.empty()) continue;
                L.a = L.r1.pos(), L.b = L.r2.pos();
            } else if (type == "Sly_LaserAnchor") {
                L.type = Laser::Type::Anchor;
                rider(L.r2, "MoveableSpline", "SplineMoveSpeed", "SplineMoveType", "SplineStartOffset", "SplineSpeedType", 'a');
                if (L.r2.path.empty()) continue;
                L.a = o, L.b = L.r2.pos();
                L.a[1] = L.b[1];
            } else {
                // the field: the spline its point carries (SLaserField_FloorD7 -> Spline_LaserFloorA*), closed
                L.type = Laser::Type::Field;
                L.damage = fattr(n, "DamageAmount", 25);
                for (const hp::Instance& c : S.instances)
                    if (c.kind == "SPIS" && c.parent == int(i)) L.outline = splinePath(c.name);
                if (L.outline.size() < 3) continue;
                L.a = L.outline[0], L.b = L.outline[1];
            }
            if (!attr(n, "LaserGeomDef").empty()) L.geom = attr(n, "LaserGeomDef");
            L.sound = attr(n, "LaserSound");
            if (!attr(n, "OutlineGeomDef").empty()) L.geom = attr(n, "OutlineGeomDef");
            if (L.type == Laser::Type::Spline) L.pointScript[0] = attr(n, "PointSpline1DirScript"), L.pointScript[1] = attr(n, "PointSpline2DirScript");
            if (L.type == Laser::Type::Anchor) L.pointScript[0] = attr(n, "PointAnchorDirScript"), L.pointScript[1] = attr(n, "PointSplineDirScript");
            L.alwaysShow = iattr(n, "AlwaysShowEndPoints", 0) != 0;
            L.flicker = L.type != Laser::Type::Field && attr(n, "InitType") == "Flicker";
            if (L.type != Laser::Type::Field) L.damage = fattr(n, "LaserDamageAmount", 10);
            // (StartEnabled 0: a script's EnableLaser switches it on; the fields keep their own)
            L.on = L.type == Laser::Type::Field ? iattr(n, "StartEnabled", 1) != 0 || std::getenv("BENTLEY_SC_LASERS_ON") : laserStartEnabled(n, L.group);
            if (std::getenv("BENTLEY_SC_SPLINE_DEBUG"))
                ape::Log("laser %s type %d paths %zu / %zu (%.1f m / %.1f m) speeds %.3f %.3f at (%.1f %.1f %.1f)", L.name.c_str(), int(L.type), L.r1.path.size(),
                         L.r2.path.size(), L.r1.at.empty() ? 0.f : L.r1.at.back(), L.r2.at.empty() ? 0.f : L.r2.at.back(), L.r1.speed, L.r2.speed, L.a[0], L.a[1], L.a[2]);
            g.lasers.push_back(L);
            continue;
        }
        if (type != "Sly_EntitySpawner") continue;
        Spawner sp;
        sp.name = asName, sp.def = attr(n, "EntityDefName"), sp.type = type;
        sp.where = world::Current().InstanceWorld(in);
        sp.burst = std::max(1, iattr(n, "NumOfSpawnBurst", 1));
        sp.limit = iattr(n, "LimitSpawnCount", 1);
        const bool keepRespawning = iattr(n, "IsKeepRespawn", 0) != 0;
        // FUN_00322be8 normalizes the one-shot and continuous-spawn limits.
        if (sp.limit == 0 || sp.limit == 1) sp.limit = keepRespawning ? 0 : 1;
        if (sp.limit > 0) sp.limit = std::max(sp.limit, sp.burst);
        sp.spawnDelay = fattr(n, "SpawnDelayTime", 0);
        sp.respawnDelay = fattr(n, "RespawnDelayTime", -1);
        sp.field = iattr(n, "IsSpawnField", 0) != 0;
        sp.scripted = attr(n, "SpawnMode") == "SpawnBaseOnScript";
        sp.firewall = sp.field && sp.def == "SecurityBarrier";
        if (sp.firewall) {
            sp.respawnDelay = fattr(n, "RespawnDelayTime", 0.5f);
            sp.fieldCenterPlane = iattr(n, "UseSpawnFieldCenterPlane", 0) != 0;
            if (const auto bounds = S.points.find(in.defHash); bounds != S.points.end()) {
                sp.fieldMin = bounds->second.v3("bboxMin");
                sp.fieldMax = bounds->second.v3("bboxMax");
            }
            sp.firewallSpline = agl::LoadSceneSpline(world::Current().Scene(), ape::HashName("Spline_" + asName.substr(asName.find('_') + 1)));
        }
        if (in.parent >= 0) sp.group = fullName(in.parent);
        g.spawners.push_back(sp);
    }
    std::set<std::string> realGroups;
    for (const auto& [n, v] : g.groups) realGroups.insert(n);   // (the Sly_SpawnerGroup nodes so far)
    for (size_t i = 0; i < g.spawners.size(); ++i)
        if (!g.spawners[i].group.empty()) g.groups[g.spawners[i].group].push_back(int(i));
    // a spawner in no Sly_SpawnerGroup and not SpawnBaseOnScript runs from the start (stage C's firewalls)
    for (Spawner& sp : g.spawners)
        if (!sp.scripted && (sp.group.empty() || !realGroups.count(sp.group))) sp.enabled = true, sp.autoStart = true;
    int nl[4] = {0, 0, 0, 0};
    for (const Laser& L : g.lasers) ++nl[int(L.type)];
    ape::Log("systemcracker: %zu spawners in %zu groups; lasers: %d fixed, %d spline, %d anchor, %d fields", g.spawners.size(), g.groups.size(), nl[0], nl[1],
             nl[2], nl[3]);
}

// the def's AI component (CompAI_*: the drone class's behaviour)
std::string aiOf(const world::EntityDef* d) {
    if (!d) return "";
    for (ape::XmbNode cs = d->node.FirstChild("components"); cs; cs = cs.NextSibling("components"))
        for (ape::XmbNode c = cs.FirstChild("component"); c; c = c.NextSibling("component")) {
            const std::string n = attr(c, "Name");
            if (n.rfind("CompAI_", 0) == 0) return n;
        }
    return "";
}
// the def has this component (<components><component Name>)
bool hasComponent(const world::EntityDef& d, const char* name) {
    for (ape::XmbNode cs = d.node.FirstChild("components"); cs; cs = cs.NextSibling("components"))
        for (ape::XmbNode c = cs.FirstChild("component"); c; c = c.NextSibling("component"))
            if (attr(c, "Name") == name) return true;
    return false;
}
// the def has a component whose node is of this type (the component's element: Vortex, Scoring ...)
bool hasComponentType(const world::EntityDef& d, const char* type) {
    for (ape::XmbNode cs = d.node.FirstChild("components"); cs; cs = cs.NextSibling("components"))
        for (ape::XmbNode c = cs.FirstChild("component"); c; c = c.NextSibling("component"))
            if (const ape::XmbNode n = componentNode(attr(c, "Name")); n && n.NameHash() == ape::HashName(type)) return true;
    return false;
}
bool hasScoring(const world::EntityDef& d) { return hasComponentType(d, "Scoring"); }
Kind kindOfDef(const world::EntityDef* d) {
    if (!d) return Kind::Prop;
    if (d->cls == "Pickup" || d->node.NameHash() == ape::HashName("ItemCollect")) return Kind::Pickup;
    const std::string ai = aiOf(d);
    if (ai == "CompAI_SystemCrackerBarrier") return Kind::Barrier;
    if (ai == "CompAI_SystemCrackerMine") return Kind::Mine;
    if (ai.rfind("CompAI_GiantGunship", 0) == 0) return Kind::Giant;
    if (ai.rfind("CompAI_SystemCrackerLaser", 0) == 0) return Kind::LaserDrone;
    if (ai.rfind("CompAI_SystemCrackerGunship", 0) == 0) return Kind::Gunship;
    if (ai == "CompAI_SystemCrackerKey") return Kind::Key;
    if (d->node.NameHash() == ape::HashName("SystemCrackerDrone")) return Kind::Drone;
    // (class h_bc6fa23b: the moving obstacles with damaging <Trigger>s -- PropellerA / B here, Spark Runner's
    // boards and platforms there; their behaviour is the class's, read from the def: Trigger, DamageAmount, KnockbackImpulse)
    if (d->node.NameHash() == 0xbc6fa23bu) return Kind::Propeller;
    // (a damageable prop that scores: HealthMax and a Scoring component -- SCSwitchA / B, TankBarrier, SCEdgeAA; the
    // gems, which are that too, are told by their CompSystemCracker_Gem before this is asked)
    float health = 0;
    if (d->node.GetFloat(ape::HashName("HealthMax"), &health, 0) == 0 && hasScoring(*d)) return Kind::Target;
    if (hasComponentType(*d, "Vortex")) return Kind::WarpPool;   // (Comp_BlackHole: the warp pools' pull)
    return Kind::Prop;
}
// the kind's per-def data (spawned or adopted)
#if BENTLEY_PHYSICS
// the pickup's body where the pickup is (its colObjName's shape at the pickup's place and turn)
bphys::Transform pickupPose(const Actor& p) {
    const bphys::BodyCinfo& collider = *p.pickupCollider;
    return bphys::Transform{p.pickupRotation, {p.pos[0], p.pos[1], p.pos[2]}} * bphys::Transform{collider.rotation, collider.position};
}
#endif
// An ItemCollect's body (RPCS3 hp-audit7 scS_bodies7 / scC_health: every pickup a fixed body in the world, a system
// group of its own, layer 2 -- the item body's layer, as the fixed ColParts' -- and HealthDynamic on layer 29): the
// constructor FUN_001b6c50 moves the body to layer 29 (filter info's low half 0x1d, refiltered) when the definition's
// flag word +0x1c4 has bit 22, which the parse FUN_001b5e80 sets from h_f08e2c6e (HealthDynamic's 1; the placed
// pickups have none). The ship flies through it: its contact callback disables the contact (scContactDisable).
void pickupBodyMake(Actor& a, const world::EntityDef& d) {
#if BENTLEY_PHYSICS
    if (!g.phys.world || !a.pickupCollider || a.body != bphys::kNoBody) return;
    bphys::BodyCinfo body = *a.pickupCollider;
    const bphys::Transform pose = pickupPose(a);
    body.name = a.name;
    body.position = pose.t;
    body.rotation = pose.r;
    body.motion = bphys::MotionType::Fixed;
    body.quality = bphys::Quality::Fixed;
    const uint32_t layer = iattr(d.node, "h_f08e2c6e", 0) != 0 ? 29u : 2u;
    body.collisionFilterInfo = layer | uint32_t(g.phys.nextPropGroup++) << 16;
    a.body = g.phys.world->addBody(body);
    g.phys.world->body(a.body)->userData = &a;
#else
    (void)a, (void)d;
#endif
}
void readKind(Actor& a, const world::EntityDef& d) {
    const ape::XmbNode n = d.node;
    if (a.kind == Kind::Pickup) {
        a.life = fattr(n, "LifetimeMax", -1);
        a.noCollectTime = fattr(n, "NoCollectTime", 0.5f);
#if BENTLEY_PHYSICS
        const auto collider = g.phys.propColliders.find(attr(n, "colObjName"));
        if (collider != g.phys.propColliders.end()) {
            a.pickupCollider = &collider->second;
            a.pickupRotation = quatOf(entityOf(a)->base);
            pickupBodyMake(a, d);
        }
#endif
    }
    a.ai = aiOf(&d);
    a.radiusLimit = fattr(n, "RadiusLimit", 0);
    a.mineDef = attr(n, "Mine");
    if (a.kind == Kind::Drone) {
        a.drone.targetYaw = a.yaw;
        // FUN_001464a8 reads this flag. The roaming drone definitions enable it.
        n.GetBool(0x7883c439u, &a.drone.separates, true);
        a.drone.mineRate = fattr(n, "h_5161b474", 0);
    }
    a.home = a.pos;
    a.impactScale = fattr(n, "h_86d97bf8", 1);
    a.blastScale = fattr(n, "h_ad6099f3", 1);
    a.meleeScale = fattr(n, "h_824f3b6f", 1);
    a.carriable = a.kind == Kind::Key;
    a.fireScale = fattr(n, "h_825857b0", 1);
    if (a.kind == Kind::Target) {
        a.hits = iattr(n, "h_b981f897", 0);
        if (a.hits <= 0) a.hits = std::max(1, int(fattr(n, "HealthMax", 1)));
    }
    if (a.kind == Kind::Propeller) {
        a.touchDamage = fattr(n, "DamageAmount", 0);
        a.knockback = fattr(n, "KnockbackImpulse", 0);
        if (world::Entity* e = entityOf(a)) {
            static const ape::TuneRef defaultCullDist("Entity.CullDistDefault");
            const float authored = fattr(n, "CullDist", -1);
            const float range = authored < 0 ? defaultCullDist->f : authored;
            a.propellerCullDistSq = range * range;
            world::World& w = world::Current();
            // FUN_0008d4a0's first stage job uses the reset camera at the origin.
            const V3 camera = g.mode == Mode::Loading ? V3{} : posOf(w.Camera().world);
            const V3 offset = sub(a.pos, camera);
            if (a.propellerCullDistSq > 0 && dot(offset, offset) >= a.propellerCullDistSq)
                e->lifetimePending = false;
#if BENTLEY_PHYSICS
            // FUN_0017d018 reads the box half extents and the moving parent part.
            for (ape::XmbNode node = n.FirstChild("Trigger"); node; node = node.NextSibling("Trigger")) {
                V3 half{}, offset{}, angles{};
                const float zero[3]{};
                node.GetVec3(0x2b7b3eb4u, half.data(), zero);
                if (half[0] <= 0 || half[1] <= 0 || half[2] <= 0) continue;
                node.GetVec3(ape::HashName("OffsetPos"), offset.data(), zero);
                node.GetVec3(ape::HashName("OffsetRot"), angles.data(), zero);
                PropellerTrigger trigger;
                trigger.half = {half[0], half[1], half[2]};
                trigger.offset.t = {offset[0], offset[1], offset[2]};
                constexpr float radians = 0.017453292f;
                trigger.offset.r = bphys::axisAngle({0, 1, 0}, angles[1] * radians) *
                                   bphys::axisAngle({0, 0, 1}, angles[2] * radians) *
                                   bphys::axisAngle({1, 0, 0}, angles[0] * radians);
                uint32_t parent = 0;
                node.GetU32(0x75849cfeu, &parent, 0);
                const agl::Level* render = w.Render();
                if (parent && render) {
                    for (const world::Part& part : e->parts) {
                        if (part.instance < 0) continue;
                        const int index = part.templ >= 0 ? part.templ : part.instance;
                        if (render->instances[size_t(index)].nameHash != parent) continue;
                        trigger.instance = part.instance;
                        break;
                    }
                }
                a.propellerTriggers.push_back(trigger);
            }
#endif
        }
    }
    if (a.kind == Kind::Gunship && a.ai.rfind("CompAI_SystemCrackerGunship", 0) == 0) findGun(a);
    if (a.kind == Kind::LaserDrone) {
        a.spin = fattr(n, "TurnSpeed", 1.5f);
        a.radius = fattr(n, "radius", 3);
        a.touchDamage = fattr(n, "TouchDamage", 0);
    }
    if (a.kind == Kind::WarpPool) a.radius = 4;
    for (const ape::XmbNode& c : componentsOf(d)) {
        const bool linkedWarp = c.NameHash() == ape::HashName("Warp");
        if (linkedWarp || c.NameHash() == ape::HashName("Vortex")) {
            a.linkedWarp = linkedWarp;
            a.vortexRadius = fattr(c, "radius", 0);
            a.vortexStrength = fattr(c, "strength", 0);
        } else if (c.NameHash() == ape::HashName("Weapon")) {
            const float z[3] = {0, 0, 0};
            float sc[3];
            c.GetVec3(ape::HashName("ScatterRange"), sc, z);
            a.scatter = sc[1];
        }
    }
}

void assignFirewallLinks(Spawner& sp) {
    // FUN_00027a18 does one adjacent-swap pass, then numbers living links.
    if (sp.firewallSpline.segments.empty()) return;
    for (size_t i = 0; i < sp.firewallLinks.size(); ++i) {
        Actor* link = sp.firewallLinks[i];
        if (link->dead || link->dying >= 0 || link->health <= 0) continue;
        link->firewallParameter = sp.firewallSpline.Closest(link->pos);
        if (i > 0 && link->firewallParameter < sp.firewallLinks[i - 1]->firewallParameter)
            std::swap(sp.firewallLinks[i - 1], sp.firewallLinks[i]);
    }
    int index = 0;
    for (Actor* link : sp.firewallLinks)
        if (!link->dead && link->dying < 0 && link->health > 0) link->firewallIndex = index++;
}

void enemyBodyMake(Actor& a);

// a spline sampled along its Bezier segments (SPDP: the point, then the segment's two control points; world)
std::vector<V3> splinePath(const std::string& name) {
    std::vector<V3> out;
    const hp::Level& S = world::Current().Scene();
    const auto it = S.instanceByName.find(ape::HashName(name));
    if (it == S.instanceByName.end()) return out;
    const hp::Instance& in = S.instances[size_t(it->second)];
    const auto pts = S.splinePoints.find(in.defHash);
    if (pts == S.splinePoints.end() || pts->second.empty()) return out;
    const Mat4 w = world::Current().InstanceWorld(in);
    const auto& P = pts->second;
    out.push_back(w.point({P[0][0], P[0][1], P[0][2]}));
    for (size_t i = 0; i + 1 < P.size(); ++i)
        for (int k = 1; k <= 12; ++k) {
            const float t = float(k) / 12.0f, u = 1 - t;
            const float b0 = u * u * u, b1 = 3 * u * u * t, b2 = 3 * u * t * t, b3 = t * t * t;
            V3 p;
            for (int c = 0; c < 3; ++c) p[size_t(c)] = b0 * P[i][size_t(c)] + b1 * P[i][size_t(3 + c)] + b2 * P[i][size_t(6 + c)] + b3 * P[i + 1][size_t(c)];
            out.push_back(w.point({p[0], p[1], p[2]}));
        }
    return out;
}

void spawnFrom(int si) {
    Spawner& sp = g.spawners[size_t(si)];
    if (sp.limit > 0 && sp.spawned >= sp.limit) return;
    const world::EntityDef* d = defOf(sp.def);
    if (!d) return ape::Log("systemcracker: spawner %s: no def %s", sp.name.c_str(), sp.def.c_str());
    const Kind k = kindOfDef(d);
    if (sp.firewall) {
        if (int(sp.firewallLinks.size()) >= sp.burst) return;
        // FUN_0031f800 samples the placed spawner's box. FUN_00321160
        // starts a new delay after each individual field spawn.
        auto& rng = ape::GameRng();
        V3 offset;
        for (size_t axis = 0; axis < offset.size(); ++axis)
            offset[axis] = std::lerp(sp.fieldMin[axis], sp.fieldMax[axis], rng.Unit());
        if (sp.fieldCenterPlane) offset[1] = 0;
        Mat4 spawn = sp.where;
        const V3 position = sp.where.point(offset);
        for (int axis = 0; axis < 3; ++axis) spawn.at(axis, 3) = position[size_t(axis)];
        if (Actor* link = spawnActor(k, sp.def, spawn)) {
            link->spawner = si;
            ++sp.spawned;
            ++sp.alive;
            sp.firewallLinks.push_back(link);
            enemyBodyMake(*link);
            ape::TraceCall("SC_Spawn", "%s %s @%d", sp.def.c_str(), sp.name.c_str(), ape::Frame());
        }
        if (sp.limit == 0 || sp.spawned < sp.limit) sp.timer = sp.respawnDelay;
        return;
    }
    Actor* a = spawnActor(k, sp.def, sp.where);
    if (!a) return;
    a->spawner = si;
    a->floorY = posOf(sp.where)[1];
    ++sp.spawned, ++sp.alive;
    ape::TraceCall("SC_Spawn", "%s %s @%d", sp.def.c_str(), sp.name.c_str(), ape::Frame());
}

void enableGroup(const std::string& group, bool on) {
    ape::TraceCall("SC_SpawnerGroup", "%s %d", group.c_str(), int(on));
    const auto it = g.groups.find(group);
    if (it == g.groups.end()) return ape::Log("systemcracker: no spawner group %s", group.c_str());
    for (int si : it->second) {
        Spawner& sp = g.spawners[size_t(si)];
        sp.enabled = on;
        if (on && sp.alive == 0 && sp.timer < 0) spawnFrom(si);
    }
}

void enableSpawner(const std::string& name, bool on) {
    const uint32_t hash = ape::HashName(name);
    const auto found = std::find_if(g.spawners.begin(), g.spawners.end(), [hash](const Spawner& sp) {
        return ape::HashName(sp.name) == hash;
    });
    if (found == g.spawners.end()) return ape::Log("systemcracker: no spawner %s", name.c_str());
    Spawner& sp = *found;
    if (sp.enabled == on) return;
    sp.enabled = on;
    if (on && sp.alive == 0 && sp.timer < 0) sp.timer = std::max(0.0f, sp.spawnDelay);
    ape::TraceCall("SC_SpawnerEnable", "%s %d @%d", sp.name.c_str(), int(on), ape::Frame());
}

void startScript(const std::string& name, const std::string& state = std::string(), std::map<uint32_t, int>* params = nullptr) {
    if (name.empty()) return;
    Director_Start(name, state, nullptr, params);
}

void loadGoals() {
    g.goals.clear();
    g.goal = 0;
    // (the level definition's folder: Scripts/Levels/SystemCracker/SystemCrackerA in the Hackpack, the same
    // Scripts/Levels/MiniGames/SystemCracker01 in Sly 4)
    // (a mission's part: the host job's goals for this level, minigame_mission.h)
    std::vector<ape::XmbNode> sets;
    std::unique_ptr<ape::XmbDoc> doc;
    if (const mission::Part* part = g.mission ? mission::Current() : nullptr) {
        sets = part->goals;
    } else {
        const std::string path = "Scripts/Levels/" + (g.levelPath.empty() ? "SystemCracker/" + g.level : g.levelPath) + "/Goals.xml";
        doc = std::make_unique<ape::XmbDoc>(path);
        if (!doc->Load()) return ape::Log("systemcracker: no %s", path.c_str());
        const ape::XmbNode root = doc->Root(0);
        for (ape::XmbNode gs = root ? root.FirstChild("GoalSet") : ape::XmbNode(); gs; gs = gs.NextSibling("GoalSet")) sets.push_back(gs);
    }
    for (const ape::XmbNode& gs : sets) {
        Goal G;
        G.name = attr(gs, "Name"), G.text = attr(gs, "Text"), G.checkPoint = attr(gs, "checkPoint");
        for (int slot = 2; slot <= 9; ++slot) G.playerCheckPoints.push_back(attr(gs, ("checkPoint" + std::to_string(slot)).c_str()));
        G.final = iattr(gs, "h_0f61fbd2", 0) != 0;
        G.vehicle = attr(gs, "associatedDef");
        for (const char* a : {"CutsceneActivate", "ScriptActivate"})
            if (std::string v = attr(gs, a); !v.empty()) G.setActivate.push_back(v);
        for (const char* a : {"CutsceneComplete", "ScriptComplete"})
            if (std::string v = attr(gs, a); !v.empty()) G.setComplete.push_back(v);
        for (ape::XmbNode s = gs.FirstChild("script"); s; s = s.NextSibling("script")) {
            if (attr(s, "Type") == "onActivate") G.onActivate = attr(s, "Name");
            if (attr(s, "Type") == "onComplete") G.onComplete = attr(s, "Name");
        }
        // GoalTimer: stage S's "Survive for 3 minutes!" completes when its time is up; a nested <GoalSet Op="NOR">
        // with a GoalTimer is the time limit of the goal around it ("Reach the Gate before time runs out!": 15 s)
        if (const ape::XmbNode t = gs.FirstChild("GoalTimer")) G.timer = fattr(t, "limit", -1), G.timerWarn = fattr(t, "h_d4a5405e", 10);
        for (ape::XmbNode sub = gs.FirstChild("GoalSet"); sub; sub = sub.NextSibling("GoalSet"))
            if (attr(sub, "Op") == "NOR")
                if (const ape::XmbNode t = sub.FirstChild("GoalTimer")) G.failTimer = fattr(t, "limit", -1), G.timerWarn = fattr(t, "h_d4a5405e", 10);
        if (const ape::XmbNode w = gs.FirstChild("Wait")) G.wait = fattr(w, "time", 0);
        G.node = gs;
        for (ape::XmbNode sub = gs.FirstChild("GoalSet"); sub; sub = sub.NextSibling("GoalSet"))
            if (attr(sub, "Op") != "NOR") G.nested = true;
        if (const ape::XmbNode sc = gs.FirstChild("GoalScore")) {
            G.scoreType = attr(sc, "scoreType");
            G.custom = attr(sc, "customData");
            G.target = iattr(sc, "target", 1);
            G.scriptComplete = attr(sc, "ScriptComplete");
            for (ape::XmbNode e = sc.FirstChild("Entity"); e; e = e.NextSibling("Entity")) G.entities.push_back(attr(e, "Name"));
        }
        g.goals.push_back(G);
    }
    static std::vector<std::unique_ptr<ape::XmbDoc>> keep;   // (the nodes' document)
    if (doc) keep.push_back(std::move(doc));
    ape::Log("systemcracker: %zu goal sets", g.goals.size());
}
void activateGoal(size_t i) {
    if (i >= g.goals.size()) {
        // (a mission: the part's goals are done without a win, the job's next goal is in another part: the guest goes on)
        // (a last goal with scripts on its completion -- WinSystemCracker -- ends the part with the win)
        if (g.mission && !g.goals.empty() && g.missionState == 0 && !g.won && g.goals.back().scriptComplete.empty() &&
            g.goals.back().onComplete.empty() && g.goals.back().setComplete.empty()) {
            ape::TraceCall("SC_PartDone", "%s @%d", g.level.c_str(), ape::Frame());
            g.goal = g.goals.size();
            g.missionState = 1;
        }
        return;
    }
    g.goal = i;
    Goal& G = g.goals[i];
    G.progress = 0;
    G.elapsed = 0;
    g.goalWait = G.wait;
    if (!G.checkPoint.empty()) g.checkPoint = G.checkPoint;
    g.playerCheckPoints.resize(g.players.size() > 1 ? g.players.size() - 1 : 0);
    for (size_t k = 0; k < g.playerCheckPoints.size() && k < G.playerCheckPoints.size(); ++k)
        if (!G.playerCheckPoints[k].empty()) g.playerCheckPoints[k] = G.playerCheckPoints[k];
    // the goal's associatedDef: player 1's vehicle
    // TODO: not applied in a level of several players -- SC09Multi's goals name SystemCracker_Ship while its players
    // drive SystemCracker_P1_Ship / _P2_Ship (their own reticles and projectiles); the original's rule for a goal's
    // associatedDef with several players (and associatedPlayer%d, FUN_00322d88) is not ported yet
    if (!G.vehicle.empty() && !G.final && !multiPlayer()) P().vehicle = G.vehicle;
    ape::TraceCall("SC_Goal", "%s @%d", G.name.c_str(), ape::Frame());
    if (g.mission) mission::GoalActivated(i);   // (the host job's objective ticker)
    startScript(G.onActivate);
    for (const std::string& script : G.setActivate) startScript(script);
    g.sub.Clear();
    g.subActive = false;
    if (G.nested) {
        world::GoalHost host;
        host.startScript = [](const std::string& script, bool) -> void* {
            startScript(script);
            return nullptr;
        };
        host.running = [](void*) { return false; };
        host.stopScript = [](void*) {};
        host.enable = [](uint32_t, const std::string&, bool, const ape::XmbNode&) {};
        host.activated = [](const ape::XmbNode&) {};
        host.failed = [](const ape::XmbNode&) {};
        host.trace = [](const std::string& line) { ape::TraceCall("SC_SubGoal", "%s @%d", line.c_str(), ape::Frame()); };
        g.sub.SetHost(host);
        g.sub.Load(G.node);
        g.subActive = g.sub.Start();
        g.depletedGroups.clear();
    }
    // the custom "HighScoresDone" goal (the high score screen was shown) completes at once here
    if (G.scoreType == "custom") G.progress = G.target;
}
void winStage();
void completeGoal() {
    if (g.goal >= g.goals.size()) return;
    Goal& G = g.goals[g.goal];
    if (g.subActive) g.sub.Clear(), g.subActive = false;
    ape::TraceCall("SC_GoalDone", "%s @%d", G.name.c_str(), ape::Frame());
    if (!G.scriptComplete.empty()) startScript(G.scriptComplete);
    if (!G.onComplete.empty()) startScript(G.onComplete);
    for (const std::string& script : G.setComplete) startScript(script);
    activateGoal(g.goal + 1);
}
void goalEvent(const std::string& scoreType, const std::string& entity) {
    if (g.goal >= g.goals.size()) return;
    if (g.subActive) g.sub.Event(scoreType, entity, std::string());   // (the nested sets' scores: SC09's docking gates)
    Goal& G = g.goals[g.goal];
    if (G.scoreType != scoreType) return;
    if (!entity.empty() && !G.entities.empty() && std::find(G.entities.begin(), G.entities.end(), entity) == G.entities.end()) return;
    if (++G.progress >= G.target) completeGoal();
}

// ---------------------------------------------------------------- the ship
// The score (SystemCrackerShip::vfac on a Scoring entity's kill / collect, FUN_00138ba8 for the lasso's): every
// scoring event counts in the ship's chain (+0x680, also GameApp+0x1287d4 +0x1c0), and adds Score x (chain / 10 + 1):
// the multiplier grows by one every 10 events in a row; a hit that leaves the ship alive resets the chain
// (vf160: +0x680 = 0). The multiplier popup shows when chain / 10 grows (FUN_00226d88).
void addScore(int points, const char* why, const Actor* source = nullptr) {
    if (points <= 0) return;
    const int before = g.chain / 10;
    ++g.chain;
    const int mult = g.chain / 10;
    const int gained = points * (mult + 1);
    g.score += gained;
    if (mult > before && mult > 0) g.multTime = 1.5f;
    ape::TraceCall("SC_Score", "%d x%d %s total %d @%d", points, mult + 1, why, g.score, ape::Frame());
    if (source) g.scorePopups.Spawn(source->pos, gained, source->scoreMotion, "SC_ScorePopup");
}

void lifetimeState(Actor& a, const char* state);

void showBoost(const char* object, const char* state) {
    if (!P().ship) return;
    // FUN_001411d8 keeps each visible boost effect at the ship's transform.
    if (world::Entity* ship = entityOf(*P().ship); ship && ship->lifetime) {
        world::World& w = world::Current();
        if (world::Entity* effect = w.Get(ship->lifetime->Object(object))) w.Attach(*effect, *ship, "", "", Mat4{});
    }
    lifetimeState(*P().ship, state);
}

void scorePickup(const Actor& pickup, bool lasso = false) {
    addScore(pickup.score, pickup.def.c_str(), lasso ? &pickup : nullptr);
    // FUN_00145000 applies boosts through the Scoring component's classes.
    for (const std::string& cls : pickup.classes) {
        ++g.collected[cls];
        if (cls == "Masks") ++g.masks;
        else if (cls == "SpeedBooster") {
            P().speedBoost = pickup.boostTime;
            P().speedBoostValue = pickup.boost;
            showBoost("SpeedBoostA", "SpeedOn");
        } else if (cls == "ShotBooster") {
            P().shootBoost = pickup.boostTime;
            showBoost("ShootBoostA", "ShootOn");
        } else if (cls == "ShieldBooster") {
            P().shield = pickup.boostTime;
            P().shieldBoost = std::max(1, pickup.boost);
            showBoost("ShieldA", "ShieldOn");
        }
    }
}

// The ship's damage vfuncs scale by its definition (SystemCrackerShip, vtable 0x8d8b10; the def's damage block parsed
// by FUN_00132b14, def +0xc4 .. +0xe8): vf150 (FUN_0013ad60, "melee": the drones' and mines' touch) x MeleeDamageScalar
// h_824f3b6f (def +0xc4), vf15c (FUN_0013b620, "projectile": the enemies' rounds) x h_86d97bf8 (def +0xe8), vf158
// (FUN_0013b270, the beams, the propellers' triggers, the vortex: "laser" / "environmental") x h_825857b0 (def +0xe0),
// vf154 (FUN_0013aff0, a blast) x BlastDamageScalar h_ad6099f3 (def +0xcc); a scale of 0 deals nothing (vf160 is not
// called). Murray's ships carry 0.5 (P2 0.25), Bentley's and Sly's 1.
float shipDamageScale(const Actor& s, const char* type) {
    if (std::strcmp(type, "melee") == 0) return s.meleeScale;
    if (std::strcmp(type, "projectile") == 0) return s.impactScale;
    if (std::strcmp(type, "laser") == 0 || std::strcmp(type, "environmental") == 0) return s.fireScale;
    if (std::strcmp(type, "blast") == 0) return s.blastScale;
    return 1;
}
void shipDamage(float amount, const char* type, const char* cause = nullptr) {
    Actor* s = P().ship;
    if (!s || g.mode != Mode::Play) return;
    amount *= shipDamageScale(*s, type);
    if (amount <= 0) return;
    // the shield divides the damage by its Boost + 1 (vf160: damage / (+0x6d0 + 1); DigitalShield's Boost 2)
    // (BENTLEY_SC_AUTOPLAY: the teleport check of the goals' order does not die)
    static const bool autoplayOn = std::getenv("BENTLEY_SC_AUTOPLAY") != nullptr;
    if (autoplayOn || dbg::Autoplay() || dbg::Invincible()) return;   // (the debug menu's autoplay / invincibility too)
    if (P().shield > 0) amount /= float(P().shieldBoost + 1);
    s->health = std::max(0.0f, s->health - amount);
    g.chain = 0;
    s->hitFlash = 0.3f;
    g.damageTaken += int(amount);
    if (std::strcmp(type, "laser") == 0) g.collected["LaserDamage"]++;
    if (cause && std::strcmp(cause, "mine") == 0) g.collected["MineDamage"]++;
    ape::TraceCall("SC_ShipDamage", "%.1f %s health %.1f @%d", amount, cause ? cause : type, s->health, ape::Frame());
    // FUN_0009eff8 overwrites damageType on each hit. FUN_0009dfec consumes it once per ship update.
    s->pendingDamageType = ape::HashName(type);
    // The Sly 4 mechanic checks slot 0 for the part's loss (FUN_003e1020).
    if (s->health <= 0 && (!g.mission || g.cur == 0)) {
        ++g.deaths;
        setMode(Mode::Fail);
    }
}

void updateShipDamage() {
    Actor* s = P().ship;
    if (!s || s->pendingDamageType == 0) return;
    if (world::Entity* e = entityOf(*s); e && e->lifetime)
        e->lifetime->vars.ints[ape::HashName("damageType")] = int32_t(s->pendingDamageType);
    s->pendingDamageType = 0;
    lifetimeState(*s, "damage");
    if (s->health <= 0) {
        lifetimeState(*s, "destroy");
        if (world::Entity* e = entityOf(*s)) world::Current().SetVisible(*e, false);
    }
}

// an actor's lifetime script has this state (its Director def's <state Name>)
bool hasState(const Actor& a, const char* state) {
    world::Entity* e = world::Current().Get(a.entity);
    if (!e || !e->def) return false;
    const std::string lt = e->lifetime ? e->lifetime->name : e->def->lifetime;
    for (ape::XmbNode st = Director_Def(lt).FirstChild("state"); st; st = st.NextSibling("state"))
        if (ape::HashName(attr(st, "Name")) == ape::HashName(state)) return true;
    return false;
}
void lifetimeState(Actor& a, const char* state) {
    world::Entity* e = world::Current().Get(a.entity);
    if (e && e->lifetime && hasState(a, state)) e->lifetime->ChangeState(state);
}
// the kill counters of an enemy the ship destroyed (FUN_00145000, the ship's message handler: a killed entity with flag
// 0x200, the class SystemCrackerDrone, counts by the ship definition's name hash: SystemCracker_Ship BentleyKill,
// SystemCracker_ShipSly SlyKill, SystemCracker_ShipMurray MurrayKill; any other ship definition counts none)
const char* killClass() {
    const world::EntityDef* d = P().ship ? defOf(P().ship->def) : nullptr;
    const uint32_t h = d ? ape::HashName(d->name) : 0;
    if (h == ape::HashName("SystemCracker_Ship")) return "BentleyKill";
    if (h == ape::HashName("SystemCracker_ShipSly")) return "SlyKill";
    if (h == ape::HashName("SystemCracker_ShipMurray")) return "MurrayKill";
    return nullptr;
}

// SC_GemA's drop action reaches the HealthDynamic branch of FUN_0037aca0.
void queueGemHealth(const Actor& gem) {
    const world::Entity* entity = entityOf(gem);
    if (!P().ship || !entity || !defOf("HealthDynamic")) return;
    static const ape::TuneRef lowChance("Game.Economy.LowThreshold.ChanceHealthSpawns");
    static const ape::TuneRef highChance("Game.Economy.HighThreshold.ChanceHealthSpawns");
    static const ape::TuneRef healthThreshold("Game.Economy.HealthThreshold");
    static const ape::TuneRef cooldown("Game.Economy.HealthSpawnDelayTimeMax");
    static const ape::TuneRef offset("Game.Economy.ThrowCollectible.FromSpawnerOffset");
    static const ape::TuneRef range("Game.Economy.ThrowCollectible.SpawnRangeDistInit");
    static const ape::TuneRef delayMin("Game.Economy.ThrowCollectible.SpawnDelayTimeMin");
    static const ape::TuneRef delayMax("Game.Economy.ThrowCollectible.SpawnDelayTimeMax");
    static const ape::TuneRef angularBase("Game.Economy.ThrowCollectible.SpawnRandAngVel");
    static const ape::TuneRef angularRange("Game.Economy.ThrowCollectible.SpawnRandAngInstVel");
    static const ape::TuneRef gravityScale("Game.Economy.ThrowCollectible.GlobalGravityScalar");
    static const ape::TuneRef overshoot("Game.Economy.ThrowCollectible.OverShootOffset");

    // The economy prepares the throw directions before it checks cooldown and health.
    constexpr float pi = 3.14159265358979323846f;
    ape::Rng& rng = ape::GameRng();
    const float xAngle = rng.Unit() * pi;
    const float zAngle = rng.Unit() * (2 * pi) - pi;
    if (g.healthDropCooldown > 0 || P().ship->maxHealth <= 0 || P().ship->health >= P().ship->maxHealth) return;
    const float health = P().ship->health / P().ship->maxHealth;
    const float chance = health <= healthThreshold->f ? lowChance->f : highChance->f;
    if (rng.Unit() > chance) return;

    g.healthDropCooldown = cooldown->f;
    const float delay = std::lerp(delayMin->f, delayMax->f, rng.Unit());
    rng.Step();   // the zero-range X component of the angular velocity
    const float spin = (angularBase->v[1] + (2 * rng.Unit() - 1) * angularRange->v[1]) * pi / 180;
    rng.Step();   // the zero-range Z component
    const V3 pos = entity->world.point({offset->v[0], offset->v[1], offset->v[2]});
    float gravity = 9.8f;
#if BENTLEY_PHYSICS
    if (g.phys.world) gravity = -g.phys.world->gravity().y;
#endif
    gravity *= gravityScale->f;
    const float up = std::sqrt(2 * gravity * overshoot->f);
    const float speed = range->f * gravity / (2 * up);
    const V3 velocity{speed * std::cos(xAngle), up, speed * std::sin(zAngle)};
    g.healthDrops.push_back({pos, velocity, gem.yaw, spin, gravity, delay});
    ape::TraceCall("SC_HealthDrop", "%s health %.1f delay %.5f at (%.5f %.5f %.5f) vel (%.5f %.5f %.5f) @%d",
                   gem.name.c_str(), P().ship->health, delay, pos[0], pos[1], pos[2], velocity[0], velocity[1], velocity[2], ape::Frame());
}

void updateHealthDrops(float dt) {
    g.healthDropCooldown = std::max(0.0f, g.healthDropCooldown - dt);
    for (State::HealthDrop& drop : g.healthDrops) drop.delay -= dt;
    std::erase_if(g.healthDrops, [](const State::HealthDrop& drop) {
        if (drop.delay > 0) return false;
        if (Actor* pickup = spawnActor(Kind::Pickup, "HealthDynamic", placeAt(drop.pos, drop.yaw))) {
            static const ape::TuneRef noCollect("Game.Economy.ThrowCollectible.SpawnNoCollectTime");
            pickup->noCollectTime = noCollect->f;
            pickup->vel = drop.velocity;
            pickup->spin = drop.spin;
            pickup->gravity = drop.gravity;
            pickup->landY = drop.pos[1];
        }
        return true;
    });
}

// cause: "shot" / "lasso" / "propeller" / "warp" / "touch" / "" (not the player's)
void enemyKilled(Actor& a, bool byPlayer, const char* cause = "shot") {
    if (a.dead || a.dying >= 0) return;
    // FUN_0014a780 takes the body out of physics before the destroy state plays.
    actorBodyRemove(a);
    if (byPlayer) {
        const bool lasso = std::strcmp(cause, "lasso") == 0;
        addScore(a.score, a.def.c_str(), lasso ? &a : nullptr);
        ++g.kills;
        for (const std::string& c : a.classes) g.collected[c]++;
        if (a.kind != Kind::Gem) {
            const world::EntityDef* ad = defOf(a.def);
            if (const char* kc = killClass(); kc && ad && ad->node.NameHash() == ape::HashName("SystemCrackerDrone")) g.collected[kc]++;
            if (lasso) g.collected["LaserKill"]++;
        }
    }
    if (std::strcmp(cause, "propeller") == 0) g.collected["PropellerKill"]++;
    if (std::strcmp(cause, "warp") == 0) g.collected["WarpKill"]++;
    ape::TraceCall("SC_Kill", "%s %s %s @%d", a.def.c_str(), a.name.c_str(), cause, ape::Frame());
    if (g.subActive) g.sub.Event("destroy", a.name, a.def);   // (the nested waves' destroy scores: <Type Name> = the def)
    if (a.kind == Kind::Barrier) {
        a.health = 0;
        if (a.spawner >= 0) assignFirewallLinks(g.spawners[size_t(a.spawner)]);
    }
    if (a.kind == Kind::Gem) queueGemHealth(a);
    // its lifetime's destroy state (the explosion's particles, the debris) runs; the entity goes after it
    if (hasState(a, "destroy")) {
        if (a.kind == Kind::Giant || a.parentEntity >= 0) {
            if (world::Entity* entity = entityOf(a)) world::Current().SetVisible(*entity, false, true);
        }
        lifetimeState(a, "destroy");
        a.dying = a.kind == Kind::Barrier ? 1.0f : 1.5f;
        return;
    }
    removeActor(a);
}

// a Target (a scripted iProp the shots break): its lifetime's damage1 / damage2 ... states per hit, then destroy
// (TankBarrier_Lifetime: damage1, damage2, destroy over 3 hits) or damage (the switches: SYS_C_SCSwitchBTrigger5)
void targetHit(Actor& a, const char* cause) {
    if (a.dead || a.dying >= 0) return;
    ++a.hitCount;
    if (a.hitCount < a.hits) {
        const std::string st = "damage" + std::to_string(a.hitCount);
        lifetimeState(a, st.c_str());
        return;
    }
    actorBodyRemove(a);
    addScore(a.score, a.def.c_str(), std::strcmp(cause, "lasso") == 0 ? &a : nullptr);
    for (const std::string& c : a.classes) g.collected[c]++;
    ape::TraceCall("SC_Target", "%s %s %s @%d", a.def.c_str(), a.name.c_str(), cause, ape::Frame());
    if (hasState(a, "destroy")) lifetimeState(a, "destroy");
    else if (hasState(a, "damage")) lifetimeState(a, "damage");
    a.dying = 2.0f;   // (its script kills or hides it; the actor stops counting)
}

// the shells' gravity per GravityScalar unit (m/s^2): RPCS3 scC8 (SYSTEMCRACKER.md "Round 4"): in the open a Giga Bomb
// bursts 8 frames of 1/15 s (0.534 s) after its start, about the crosshair (14 m + the muzzle): 35 m/s at 30 degrees
// back to its launch height in 0.534 s is g = 65.5 = 9 x 7.3
constexpr float kShellG = 7.3f;
// the weapon's shoot effect (its part's h_e3d1d420 director: the muzzle flashes attached to the gun node, a light),
// started on the shooter ("This") with each shot
void shootEffect(const Actor& from) {
    if (from.shootEffect.empty() || from.entity < 0) return;
    std::map<uint32_t, int> params{{ape::HashName("This"), from.entity}};
    Director_Start(from.shootEffect, std::string(), nullptr, &params, nullptr, Director_OneShotFlag);
}
bool gunWorld(const Actor& s, Mat4* out);

void fire(Actor& from, V3 dir, bool player) {
    if (from.projDef.empty()) return;
    dir = norm(V3{dir[0], 0, dir[2]});
    if (len(dir) < 0.5f) return;
    const float yaw = yawOf(dir);
    const Mat4 m = placeAt(from.pos, yaw);
    const V3 muzzle = m.point({from.muzzle[0], 0, from.muzzle[2]});
    V3 p{muzzle[0], from.pos[1], muzzle[2]};
    if (!player) {
        // The enemy weapon's launch height includes its gun part and authored muzzle offset.
        const world::Entity* entity = entityOf(from);
        if (entity && from.gunPart >= 0 && size_t(from.gunPart) < entity->parts.size()) {
            const Mat4 gun = placeAt(from.pos, from.yaw) * entity->parts[size_t(from.gunPart)].local;
            p = placeAt(posOf(gun), yaw).point(from.muzzle);
        } else {
            p = m.point(from.muzzle);
        }
    }
    Actor* s = spawnActor(player ? Kind::Shot : Kind::EnemyShot, from.projDef, placeAt(p, yaw));
    if (!s) return;
    s->shooterEntity = from.entity;
    if (const world::EntityDef* d = defOf(from.def)) s->shooterClass = d->node.NameHash();
    if (s->reflectAlways) {
        Mat4 gun;
        // The Speeder weapon part flattens its launch rotation while keeping the gun's translation.
        if (gunWorld(from, &gun)) {
            s->pos = placeAt(posOf(gun), yaw).point(from.muzzle);
            placeActor(*s);
        }
    }
    s->vel = mul(dir, from.projSpeed);
    s->life = from.projLife;
    s->damage = from.projDamage;
    s->radius = 0.6f;
    s->floorY = from.floorY;
    if (from.projGravity > 0) {
        // the Giga Bomb: launched pitched up (h_25da775a), falling at GravityScalar x kShellG; it bursts where it comes
        // back down to its launch height (or on a wall / an enemy): its Blast hurts everything within RadiusMax
        s->vel = add(mul(dir, from.projSpeed * std::cos(from.projPitch)), V3{0, from.projSpeed * std::sin(from.projPitch), 0});
        s->gravity = from.projGravity * kShellG;
        s->landY = p[1];
        s->blastRadius = from.projBlastRadius, s->blastRadiusMin = from.projBlastRadiusMin, s->blastDamage = from.projBlastDamage;
    }
    if (player) {
        s->owner = int(g.cur);
        ++g.shots;
        if (&from == P().ship) shootEffect(from);
        // (the shot's sound is its lifetime's: SystemCracker_Projectile_Lifetime .Bentley_Missile, a shell's .Tank_Fire)
    }
}

void placeGun(Actor& s);
Mat4 axisAngle(V3 axis, float angle);

V3 cameraAimForward() {
    const V3 back = colOf(g.camRot, 2);
    V3 forward = std::fabs(back[1]) > 0.9f ? colOf(g.camRot, 1) : mul(back, -1);
    forward[1] = 0;
    return forward;
}

// FUN_0013c798 casts at ship height + 1 m. Panzer can also project the
// reticle down to the floor after an unobstructed horizontal cast.
void updateReticle(float dt, V3 ship, bool firing, bool mouseAim) {
    world::World& w = world::Current();
    world::Entity* reticle = w.Get(P().reticle);
    if (!reticle) return;

    V3 start = add(ship, {0, 1, 0});
    V3 direction = P().aim;
    float distance = P().reticleDist;
    V3 target = add(start, mul(direction, distance));
    V3 normal = P().reticleGroundProbe ? V3{0, -1, 0} : norm(mul(colOf(g.camRot, 2), -1));
    bool projectDown = P().reticleGroundProbe;
#if BENTLEY_PHYSICS
    if (g.phys.world) {
        const auto cast = [&](V3 from, V3 to, bphys::RayHit& hit) {
            return g.phys.world->castRay({from[0], from[1], from[2]}, {to[0], to[1], to[2]}, hit,
                                         0, P().body, kShipRayLayers);
        };
        bphys::RayHit hit;
        for (int ray = 0; ray < 11; ++ray) {
            if (!cast(start, add(start, mul(direction, distance)), hit)) break;
            target = add(start, mul(direction, distance * hit.fraction));
            const V3 surface{hit.normal.x, hit.normal.y, hit.normal.z};
            const float approach = dot(direction, surface);
            if (P().reticleGroundProbe) normal = surface;
            if (projectDown || std::fabs(approach) >= 0.01f || surface[1] <= 0.8f) {
                projectDown = false;
                break;
            }
            // A shallow hit along a sloped floor can continue above that surface.
            distance *= 1.0f - hit.fraction;
            if (distance < 0.1f) break;
            direction = norm(sub(direction, mul(surface, approach)));
            start = add(target, {0, 0.1f, 0});
        }
        if (projectDown && cast(target, sub(target, {0, 4, 0}), hit)) {
            target[1] -= 4 * hit.fraction;
            normal = {hit.normal.x, hit.normal.y, hit.normal.z};
            projectDown = false;
        }
    }
#endif
    if (projectDown) target[1] -= 1;
    // The original closes 20% of the remaining distance per nominal update.
    const float blend = -std::expm1(std::log(0.8f) * (dt * 59.94f));
    P().reticlePos = add(P().reticlePos, mul(sub(target, P().reticlePos), blend));
    P().reticleHold = firing ? 1.0f : std::max(0.0f, P().reticleHold - dt);
    const bool show = mouseAim || P().reticleHold > 0;
    if (show) {
        const V3 axis{normal[2], 0, -normal[0]};
        Mat4 rotation;
        if (1 + normal[1] <= 0.001f)
            rotation = axisAngle({0, 0, -1}, 3.14159265f);
        else if (len(axis) > 1e-6f)
            rotation = axisAngle(axis, std::atan2(len(axis), normal[1]));
        w.SetTransform(*reticle, world::Translate(P().reticlePos) * rotation);
        ape::TraceCall("SC_Reticle", "%d aim %.6f %.6f target %.4f %.4f %.4f at %.4f %.4f %.4f @%d",
                       int(firing), P().aim[0], P().aim[2], target[0], target[1], target[2],
                       P().reticlePos[0], P().reticlePos[1], P().reticlePos[2], ape::Frame());
    }
    if (reticle->visible != show) w.SetVisible(*reticle, show);
}

// FUN_0013bcd8 advances the key spring from the previous pose of the
// anchor, one metre behind it along its local forward axis.
void updateKeySpring(Actor& ship, float dt) {
    if (ship.keyAnchor < 0) return;
    const world::Entity* entity = entityOf(ship);
    if (!entity) return;
    const Mat4 anchor = entity->world * entity->parts[size_t(ship.keyAnchor)].local;
    const V3 target = sub(posOf(anchor), colOf(anchor, 2));
    // FUN_00135758 takes a fixed 1/60 s step with unit mass. Keep the
    // spring's clock in game time when render frames arrive more often.
    constexpr float step = 1.0f / 60.0f;
    for (ship.keySpringTime += dt; ship.keySpringTime >= step; ship.keySpringTime -= step) {
        const V3 offset = sub(ship.keySpringPos, target);
        const float distance = len(offset);
        if (distance > 3.0f) ship.keySpringPos = add(target, mul(offset, 3.0f / distance));
        const V3 force = sub(mul(sub(target, ship.keySpringPos), 200.0f), mul(ship.keySpringVel, 10.0f));
        ship.keySpringPos = add(ship.keySpringPos, mul(ship.keySpringVel, step));
        ship.keySpringVel = add(ship.keySpringVel, mul(force, step));
        const float speed = len(ship.keySpringVel);
        if (speed > 20.0f) ship.keySpringVel = mul(ship.keySpringVel, 20.0f / speed);
    }
}

// FUN_0013e4d8 (the ship's spawn, state 3): the hull's springs at the hull's matrix: the centre (0, 0, 0) k 200 damping
// 10, free in y only (+0x22c), the corners (-1, 0, -1) (-1, 0, 1) (1, 0, -1) (1, 0, 1) k 200 damping 5, mass 1;
// FUN_0054fecc puts each at its target, at rest. The same for every vehicle (the constants are in the code).
void initHullSprings(Actor& ship, const Mat4& at) {
    for (size_t i = 0; i < ship.hull.size(); ++i) {
        Actor::HullSpring& h = ship.hull[i];
        h = {};
        if (i == 0) h.damp = 10, h.lockXZ = true;
        else h.local = {i <= 2 ? -1.0f : 1.0f, 0, (i % 2) ? -1.0f : 1.0f};
        h.target = h.pos = at.point(h.local);
    }
    ship.hullFloor = {0, 1, 0};
    ship.hullTime = 0;
    ship.hullReady = true;
}

// the rotation turning +y onto the unit vector `to`, the shortest way (FUN_0013bcd8's half-way quaternions)
Mat4 arcFromUp(V3 to) {
    const V3 up{0, 1, 0};
    const V3 axis{to[2], 0, -to[0]};   // up x to
    const float s = len(axis), c = std::clamp(dot(up, to), -1.0f, 1.0f);
    if (s < 1e-6f) return Mat4{};
    return axisAngle(mul(axis, 1.0f / s), std::atan2(s, c));
}

// FUN_00135758: one 1/60 s step of a hull spring towards its point on the hull's matrix (the yaw basis at the
// body's position), then the floor under it (FUN_001352a0: 2 m down from 1 m above the point; a floor flatter than
// normal y 0.6 counts)
void stepHullSpring(Actor::HullSpring& h, const Mat4& at, float dt) {
    h.target = at.point(h.local);
    const V3 off = sub(h.pos, h.target);
    if (len(off) > 3.0f) h.pos = add(h.target, mul(off, 3.0f / len(off)));
    V3 from = h.pos;
    if (h.lockXZ) from[0] = h.target[0], from[2] = h.target[2];
    const V3 force = sub(mul(sub(h.target, from), h.k), mul(h.vel, h.damp));
    h.pos = add(h.pos, mul(h.vel, dt));
    h.vel = add(h.vel, mul(force, dt / h.mass));
    if (h.lockXZ) h.pos[0] = h.target[0], h.pos[2] = h.target[2], h.vel[0] = h.vel[2] = 0;
    if (len(h.vel) > 20.0f) h.vel = mul(h.vel, 20.0f / len(h.vel));
    h.floor = false;
#if BENTLEY_PHYSICS
    if (g.phys.world) {
        bphys::RayHit hit;
        const bphys::Vec3 start{h.target[0], h.target[1] + 1.0f, h.target[2]}, end{start.x, start.y - 2.0f, start.z};
        if (g.phys.world->castRay(start, end, hit, 0, P().body, kShipRayLayers) && hit.normal.y >= 0.6f)
            h.floor = true, h.normal = {hit.normal.x, hit.normal.y, hit.normal.z};
    }
#endif
}

// FUN_0013bcd8 (vf14, every frame after the physics): the hull's springs stepped (one fixed 1/60 s step a frame in
// the original: here as many as the game time asks), then the drawn hull: at the centre spring (the body's x / z,
// its own y), turned by the yaw, then onto the eased floor normal (0.04 of the way a step), then onto the corners'
// up: the sum of the unit vectors from the centre to each corner spring 4 m up, the corner's lag capped at 0.5 m.
// Starting, stopping, turning and bumping into things lean the hull (up to ~7 degrees) and it rocks back.
Mat4 hullMatrix(Actor& ship, float dt) {
    const Mat4 at = placeAt(ship.pos, ship.yaw);
    if (!ship.hullReady) initHullSprings(ship, at);
    constexpr float step = 1.0f / 60.0f;
    for (ship.hullTime += dt; ship.hullTime >= step; ship.hullTime -= step) {
        for (Actor::HullSpring& h : ship.hull) stepHullSpring(h, at, step);
        V3 sum{}, floor{};
        int floors = 0;
        for (size_t i = 0; i < ship.hull.size(); ++i) {
            const Actor::HullSpring& h = ship.hull[i];
            if (i > 0) {
                V3 lag = sub(h.pos, h.target);
                if (len(lag) > 0.5f) lag = mul(lag, 0.5f / len(lag));
                sum = add(sum, norm(sub(add(add(h.target, lag), V3{0, 4.0f, 0}), ship.hull[0].pos)));
            }
            if (h.floor) floor = add(floor, h.normal), ++floors;
        }
        const V3 want = floors ? norm(floor) : V3{0, 1, 0};
        ship.hullFloor = norm(add(ship.hullFloor, mul(sub(want, ship.hullFloor), 0.04f)));
        ship.hullUp = norm(sum);
    }
    Mat4 m = arcFromUp(ship.hullUp) * arcFromUp(ship.hullFloor) * world::RotateY(ship.yaw);
    // FUN_00135758 locks the centre spring to the body's XZ. Keep that lock
    // when this update advances the body without taking a spring step.
    const V3 p{ship.pos[0], ship.hull[0].pos[1], ship.pos[2]};
    m.at(0, 3) = p[0], m.at(1, 3) = p[1], m.at(2, 3) = p[2];
    static const bool dbg = std::getenv("BENTLEY_SC_SHIP_DEBUG") != nullptr;
    if (dbg)
        ape::Log("hulldbg f%d up (%.4f %.4f %.4f) fw (%.3f %.3f %.3f) pos (%.3f %.3f %.3f)", ape::Frame(), m.at(0, 1),
                 m.at(1, 1), m.at(2, 1), m.at(0, 2), m.at(1, 2), m.at(2, 2), p[0], p[1], p[2]);
    return m;
}

// the giant gunships' gun spray: three shots across the weapon's ScatterRange (degrees of yaw)
void fireSpread(Actor& from, V3 dir) {
    const float base = yawOf(dir), sc = (from.scatter > 0 ? from.scatter : 30.0f) * 3.14159265f / 180.0f;
    for (int i = -1; i <= 1; ++i) {
        const float y = base + sc * float(i);
        fire(from, V3{std::sin(y), 0, std::cos(y)}, false);
    }
}

// SystemCrackerShip vf10 state 3 (FUN_001411d8 + FUN_001409d8): the left stick moves, the right stick aims and fires
// (6 shots a second: the weapon's rate), the boosts count down (SpeedBoostA / ShootBoostA / ShieldA).
void updateShip(float dt, const ape::PadState& pad, uint32_t held) {
    Actor& s = *P().ship;
    s.groundCameraAnchor.reset();
    updateKeySpring(s, dt);
    // FUN_00142550 runs FUN_0013ff30 for 0.4 s after a vortex captures the ship.
    if (s.vortexCapture > 0) {
        s.vortexCapture -= dt;
        if (s.vortexCapture > 0) {
            const V3 force = sub(mul(s.vortexHeading, -0.001f * s.speed), mul(s.vel, 3.0f * s.damp));
            s.vel = add(s.vel, mul(force, 0.01f * dt));
        } else {
            s.vortexImmunity = 0.2f;
            if (world::Entity* e = entityOf(s)) world::Current().SetVisible(*e, true);
            ape::TraceCall("SC_VortexRelease", "%s @%d", s.def.c_str(), ape::Frame());
        }
        // The shape keeps moving while state 200 holds the ship's scene pose.
        const V3 pose = s.pos;
        if (!shipBodyStep(s, dt, 0, pose[1])) s.pos = add(s.pos, mul(s.vel, dt));
        if (s.vortexCapture > 0) s.pos = pose;
        placeActor(s);
        return;
    }
    s.vortexImmunity = std::max(0.0f, s.vortexImmunity - dt);
    // its lifetime: "spawn" (the floor tiles and hexagons lit green: SetColor on Mat_FloorTileA / Mat_ExagonA..., the
    // ground glow GroundA) and, one player, "SinglePlayer" (SystemCrackerShip::vf180: its shadow, OnBentley)
    if (s.lifeSpawnPending)
        if (world::Entity* e = entityOf(s); e && e->lifetime) {
            lifetimeState(s, "spawn");
            // (two players: "1P" / "2P" by the slot, SystemCrackerShip_Lifetime's shadows C / B: RPCS3 sc09m2's blue ring
            // under player 2)
            lifetimeState(s, !multiPlayer() ? "SinglePlayer" : g.cur == 0 ? "1P" : "2P");
            s.lifeSpawnPending = false;
        }
    // FUN_00439f68 produces equal magnitudes at the two ends of the stick.
    const auto padAxis = [](uint8_t value) {
        const int offset = int(value) - 128;
        if (offset > 10) return float(offset - 10) / 117.0f;
        if (offset < -10) return float(offset + 11) / 117.0f;
        return 0.0f;
    };
    const float mx = padAxis(pad.lx), my = padAxis(pad.ly);
    const float ax = padAxis(pad.rx), ay = padAxis(pad.ry);
    // the stick in the camera's frame (the camera looks down at the arena: screen up = the camera's -z on the floor)
    V3 right = norm(V3{g.camRot.at(0, 0), 0, g.camRot.at(2, 0)});
    V3 up = norm(V3{-g.camRot.at(0, 2), 0, -g.camRot.at(2, 2)});
    if (len(up) < 0.5f) up = norm(V3{g.camRot.at(0, 1), 0, g.camRot.at(2, 1)});
    V3 move = add(mul(right, mx), mul(up, -my));
    if (len(move) > 1) move = norm(move);
    // the mouse aims (the cursor's point on the ship's plane) and Square (the left button by default) fires
    ape::MouseState mouse = ape::Mouse();
    // (tests: BENTLEY_SC_TEST_MOUSE=x,y puts the cursor there, in the 1280x720 GUI space)
    if (const char* tm = std::getenv("BENTLEY_SC_TEST_MOUSE"))
        if (std::sscanf(tm, "%f,%f", &mouse.x, &mouse.y) == 2) mouse.inside = mouse.moved = true;
    if (mouse.moved) P().aimMouse = true;
    // FUN_001411d8 applies a square gate to the firing threshold. Keep
    // the camera axes' original lengths until after projecting onto XZ.
    const bool stickAim = std::max(std::fabs(ax), std::fabs(ay)) >= 0.1f;
    if (stickAim) P().aimMouse = false;
    const bool mouseAim = P().aimMouse && mouse.inside;
    bool firing = stickAim && !P().looping;
    if (mouseAim) {
        // unproject the cursor onto y = ship height
        world::World& w = world::Current();
        const agl::View v = w.View(16.0f / 9.0f);
        const Mat4 cam = v.view.inverse();
        const float tanY = std::tan(v.fovY * 3.14159265f / 360.0f), tanX = tanY * v.aspect;
        const float nx = (mouse.x / 1280.0f) * 2 - 1, ny = 1 - (mouse.y / 720.0f) * 2;
        const V3 dir = norm(cam.dir({nx * tanX, ny * tanY, -1}));
        const V3 eye = posOf(cam);
        if (std::fabs(dir[1]) > 1e-4f) {
            const float t = (s.pos[1] - eye[1]) / dir[1];
            if (t > 0) {
                V3 aim = sub(add(eye, mul(dir, t)), s.pos);
                aim[1] = 0;
                if (len(aim) > 1e-6f) P().aim = norm(aim);
            }
        }
        // left click fires along the crosshair (and Square: the binding the keyboard settings give it)
        GLFWwindow* win = ape::ApeCore_Window();
        firing = !P().looping && ((held & ape::Pad_Square) != 0 ||
                                (win && glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS));
    } else if (firing) {
        V3 aim = sub(mul(colOf(g.camRot, 0), ax), mul(cameraAimForward(), ay));
        aim[1] = 0;
        P().aim = norm(aim);
    }
    // the velocity: FUN_001411d8 pushes the body with hkpMotion::applyForce(dt, F) every frame (mass 1):
    //   stick >= 0.1: F = 2 (dir x speed x |stick| x (1 + boost) - Damp v) - 0.2 v
    //   at rest:      F = -2 StopDamp v - 0.2 v
    // (0x141160's constants 2.0 / 0.2; speed +0x5a8, Damp +0x5ac, StopDamp +0x5b0). Top speed 2 speed / (2 Damp + 0.2):
    // the ship 23.08 m/s (60, Damp 2.5) with a 0.19 s time constant, the speeder 41.7 m/s (25, Damp 0.5; 0.83 s), the
    // tank 21.2 m/s (18, Damp 0.75; 0.59 s): RPCS3 sc1sc / scJ follow it on their own (variable) frame times
    const float mag = std::min(1.0f, len(move));
    // (FUN_001411d8: ShipMoving when the stick leaves its rest, ShipStopped when it returns: the engine sound)
    if ((mag >= 0.1f) != s.moving) {
        s.moving = mag >= 0.1f;
        lifetimeState(s, s.moving ? "ShipMoving" : "ShipStopped");
    }
    placeShipOverFloor(s);
    V3 force;
    if (mag >= 0.1f) {
        const V3 target = mul(shipDriveDirection(s.pos, norm(move)), s.speed * mag * (P().speedBoost > 0 ? 1.5f : 1.0f));
        force = sub(mul(sub(target, mul(s.vel, s.damp)), 2.0f), mul(s.vel, 0.2f));
    } else {
        force = mul(s.vel, -(2.0f * s.stopDamp + 0.2f));
    }
    float verticalImpulse = force[1] * dt;
#if BENTLEY_PHYSICS
    if (g.phys.world)
        if (const bphys::Body* body = g.phys.world->body(P().body))
            verticalImpulse -= 0.2f * std::max(0.0f, body->linVel.y) * dt;
#endif
    s.vel = add(s.vel, mul(force, dt));
    s.vel[1] = 0;
    if (dbg::Noclip()) {
        // (the debug menu's noclip: the stick's own flight, no walls; R1 held x4, L1 x0.25)
        s.pos = add(s.pos, mul(s.vel, dt * dbg::NoclipPad().speed)), s.pos[1] = s.floorY;
        shipBodyPlace(s.pos, {0, 0, 0});
    } else if (!shipBodyStep(s, dt, verticalImpulse)) s.pos = add(s.pos, mul(s.vel, dt)), s.pos[1] = s.floorY;
    // FUN_00142550 rearms linked warps when the ship leaves the capture position by 10 m.
    if (s.poolCapturePosition && len(sub(s.pos, *s.poolCapturePosition)) > 10.0f)
        s.poolCapturePosition.reset();
    // the hull turns towards the movement only (ROTStrength 180 / ROTDamp 10: about 0.1 of the error per frame,
    // FUN_001411d8's target yaw +0x598 = the stick's; with the stick at rest the target is the current yaw)
    if (len(move) > 0.1f) s.yaw = wrapPi(s.yaw + wrapPi(yawOf(move) - s.yaw) * std::min(1.0f, s.rotRate * dt));
    // the gun turns to the aim while firing (FUN_0013d138: +0x590 set, the node at the aim's yaw +0x594), else keeps
    // its angle on the hull
    if (firing) s.gunRel = wrapPi(yawOf(P().aim) - s.yaw);
    placeGun(s);
    const Mat4 hull = hullMatrix(s, dt);
    placeActor(s, &hull);
    updateReticle(dt, s.pos, firing, mouseAim);
    // firing
    s.fireTimer -= dt;
    const float rate = s.fireRate * (P().shootBoost > 0 ? 2.0f : 1.0f);
    if (firing && rate > 0 && s.fireTimer <= 0) {
        fire(s, P().aim, true);
        s.fireTimer = 1.0f / rate;
    }
    const auto tickBoost = [&](float& remaining, const char* off) {
        if (remaining <= 0) return;
        remaining = std::max(0.0f, remaining - dt);
        if (remaining == 0) lifetimeState(s, off);
    };
    tickBoost(P().speedBoost, "SpeedOff");
    tickBoost(P().shootBoost, "ShootOff");
    tickBoost(P().shield, "ShieldOff");
    if (s.hitFlash > 0) s.hitFlash -= dt;
}


// ---------------------------------------------------------------- the win's flight (SystemCrackerShip state 7 / 8)
// vf180 at state 7 (the level's WinSystemCracker broadcasts "ChangeScriptState Win" to SystemCrackerLevelFinish, vfac):
// the body stopped, +0x670 = the ship's place, +0x660 = 0, the power-up effects off. vf10 state 7 every frame
// (0x1428a0..0x142d90, one player), with the camera's matrix (GameApp +0x1287c0: +0x60 X, +0x70 Y, +0x80 Z (the view
// direction), +0x90 its place) and the Mechanic.SystemCracker tuning (Scripts/Tuning.xml: DistanceFactor 0.85,
// UpFactor 0, SideFactor 0.5, RotFactor 0.2, LiftFactor 0.1, TiltFactor 0.2):
//   t += 2 dt; k = min(t / 2, 1)                                                  (+0x660)
//   p = start + k (DistanceFactor (cam - start) - X) + Y UpFactor + X SideFactor
//   yaw += wrap(RotFactor pi + pi - yaw) x 0.1 a frame                            (+0x5a0, in the camera's frame)
//   d = flat(Z cos yaw + X sin yaw) (Y for Z when |Z.y| > 0.9); the hull: z = d, y = up
//   M = R(axis Z, (k - 1) TiltFactor 2 pi (0: k <= 1)) R(axis X, k LiftFactor 2 pi) [hull | p]   (row vectors)
// and from k = 1 the gun turns pi a second (q(Y, dt pi) x its rotation, the node +0x52c) and its weapon fires: the
// def's second Weapon component when it has one (FUN_0008eae0: the tank's CompWeapon_..._ProjectileTankWin), else
// its first (0x504 |= 0x40000000). State 8 (behind the results, C8e18f0 vf24 state 0xd) keeps the gun turning and
// firing. Checked against RPCS3 scN_win3 (stage N): start (160, 1.25, -145.4), camera (160, 35.89, -125.4) -> the
// ship at (160.5, 30.70, -128.40) when k = 1, yaw -2.513 (= 1.2 pi - 2 pi).
ape::TuneRef s_winDist("Mechanic.SystemCracker.DistanceFactor"), s_winUp("Mechanic.SystemCracker.UpFactor"),
    s_winSide("Mechanic.SystemCracker.SideFactor"), s_winRot("Mechanic.SystemCracker.RotFactor"), s_winLift("Mechanic.SystemCracker.LiftFactor"),
    s_winTilt("Mechanic.SystemCracker.TiltFactor");
// the original camera's axes (rows +0x60 / +0x70 / +0x80) from ours (columns: x right, y up, z back): X = -right,
// Y = up, Z = -back (RPCS3 scN_win3: X (-1, 0, 0), Y (0, 0.5, -0.866), Z (0, -0.866, -0.5) for our (1, 0, 0),
// (0, 0.5, -0.866), (0, 0.866, 0.5))
void winCamAxes(V3* X, V3* Y, V3* Z) {
    *X = mul(colOf(g.camRot, 0), -1.0f), *Y = colOf(g.camRot, 1), *Z = mul(colOf(g.camRot, 2), -1.0f);
}
// FUN_0054d248 + FUN_0041de00: the rotation of a quaternion about `axis` (normalised) by `angle`, column vectors
Mat4 axisAngle(V3 axis, float angle) {
    axis = norm(axis);
    const float h = angle * 0.5f, sn = std::sin(h);
    const float x = axis[0] * sn, y = axis[1] * sn, z = axis[2] * sn, w = std::cos(h);
    Mat4 m;
    m.at(0, 0) = 1 - 2 * (y * y + z * z), m.at(0, 1) = 2 * (x * y - w * z), m.at(0, 2) = 2 * (x * z + w * y);
    m.at(1, 0) = 2 * (x * y + w * z), m.at(1, 1) = 1 - 2 * (x * x + z * z), m.at(1, 2) = 2 * (y * z - w * x);
    m.at(2, 0) = 2 * (x * z - w * y), m.at(2, 1) = 2 * (y * z + w * x), m.at(2, 2) = 1 - 2 * (x * x + y * y);
    return m;
}
// the def's Weapon component number `index` (the win's: the second when there is one)
void readWeaponAt(Actor& a, const world::EntityDef& def, int index) {
    int n = 0;
    for (const ape::XmbNode& c : componentsOf(def)) n += c.NameHash() == ape::HashName("Weapon");
    if (index >= n) index = n - 1;
    if (index <= 0) return;   // (the first is the one the ship has)
    Actor w;
    int i = 0;
    for (const ape::XmbNode& c : componentsOf(def)) {
        if (c.NameHash() != ape::HashName("Weapon")) continue;
        if (i++ != index) continue;
        w.fireRate = fattr(c, "h_ba5f6fb1", 0);
        if (const ape::XmbNode part = c.FirstChild("Part")) {
            w.projDef = attr(part, "ProjDefName");
            w.shootEffect = attr(part, "h_e3d1d420");
            w.projSpeed = fattr(part, "SpeedOverride", 30);
            const float z[3] = {0, 0, 1.4f}, zero[3] = {0, 0, 0};
            float o[3], r[3];
            part.GetVec3(0x04849810u, o, z);
            w.muzzle = {o[0], o[1], o[2]};
            part.GetVec3(0x25da775au, r, zero);
            w.projPitch = -r[0] * 3.14159265f / 180.0f;
        }
        break;
    }
    if (w.projDef.empty()) return;
    a.fireRate = w.fireRate, a.projDef = w.projDef, a.shootEffect = w.shootEffect, a.projSpeed = w.projSpeed, a.muzzle = w.muzzle, a.projPitch = w.projPitch;
    a.projGravity = a.projBlastRadius = a.projBlastRadiusMin = a.projBlastDamage = 0;
    if (const world::EntityDef* p = defOf(a.projDef)) {
        a.projDamage = fattr(p->node, "ImpactDamage", 1);
        a.projLife = fattr(p->node, "LifetimeMax", 5);
        a.projGravity = fattr(p->node, "GravityScalar", 0);
        if (const ape::XmbNode b = p->node.FirstChild("Blast"))
            a.projBlastRadius = fattr(b, "RadiusMax", 0), a.projBlastRadiusMin = fattr(b, "RadiusMin", 0), a.projBlastDamage = fattr(b, "Damage", 0);
    }
    ape::TraceCall("SC_WinWeapon", "%s %s rate %.2f @%d", a.def.c_str(), a.projDef.c_str(), a.fireRate, ape::Frame());
}

void updateCamera(float dt = 0);
void winFlyStart() {
    Actor* s = P().ship;
    if (!s) return;
    // (the camera's last placement: the mechanic placed it this frame before the win's broadcast; RPCS3 scN_win3's
    // camera is over the trigger when state 7 starts)
    updateCamera();
    g.winT = 0;
    P().winStart = s->pos;
    s->vel = {0, 0, 0};
    shipBodyPlace(s->pos, {0, 0, 0});
    // the hull's yaw in the camera's frame: d = flat(Z cos yaw + X sin yaw) is the hull's facing (s->yaw: world)
    V3 X, Y, Z;
    winCamAxes(&X, &Y, &Z);
    const V3 fz = std::fabs(Z[1]) > 0.9f ? Y : Z;
    const V3 hz = norm(V3{fz[0], 0, fz[2]}), hx = norm(V3{X[0], 0, X[2]});
    const V3 dir{std::sin(s->yaw), 0, std::cos(s->yaw)};
    P().winYaw = std::atan2(dot(dir, hx), dot(dir, hz));
    if (const world::EntityDef* d = defOf(s->def)) readWeaponAt(*s, *d, 1);
    P().winShots = 0;
    g.winFireEnd = std::numeric_limits<float>::infinity();
    // (vf10 state 7: SpeedBoostA / ShootBoostA / ShieldA and the +0x530 effect off)
    if (P().speedBoost > 0) lifetimeState(*s, "SpeedOff");
    if (P().shootBoost > 0) lifetimeState(*s, "ShootOff");
    if (P().shield > 0) lifetimeState(*s, "ShieldOff");
    P().speedBoost = P().shootBoost = P().shield = 0;
    ape::TraceCall("SC_WinFly", "start (%.2f %.2f %.2f) yaw %.3f cam (%.2f %.2f %.2f) X (%.3f %.3f %.3f) Z (%.3f %.3f %.3f) @%d", s->pos[0], s->pos[1], s->pos[2],
                   P().winYaw, g.camPos[0], g.camPos[1], g.camPos[2], X[0], X[1], X[2], Z[0], Z[1], Z[2], ape::Frame());
}

// the gun's world matrix (the ship's entity x its part's local)
bool gunWorld(const Actor& s, Mat4* out) {
    const world::Entity* e = entityOf(s);
    if (!e || s.gunPart < 0 || size_t(s.gunPart) >= e->parts.size()) return false;
    *out = e->world * e->parts[size_t(s.gunPart)].local;
    return true;
}
// the weapon fired by the win's turning gun: along the gun's facing (its z axis, the ship's tilt in it), from the
// muzzle offset (+0x04849810) in the gun's frame, pitched by the part's launch rotation (the tank's -30 degrees)
void winFire(Actor& s) {
    if (s.projDef.empty()) return;
    Mat4 gw;
    if (!gunWorld(s, &gw)) gw = entityOf(s) ? entityOf(s)->world : placeAt(s.pos, s.yaw);
    const V3 muzzle = gw.point({s.muzzle[0], s.muzzle[1], s.muzzle[2]});
    V3 fwd = norm(colOf(gw, 2)), up = norm(colOf(gw, 1));
    if (s.projPitch != 0) fwd = norm(add(mul(fwd, std::cos(s.projPitch)), mul(up, std::sin(s.projPitch))));
    // The muzzle flashes follow the gun into the freeze screen's HUD pass.
    // The weapon still launches during the freeze. FUN_000abfa4 enters the projectile's start state for its firing sound.
    shootEffect(s);
    Actor* p = spawnActor(Kind::Shot, s.projDef, placeAt(muzzle, yawOf(fwd)));
    if (!p) return;
    // (its lifetime's start state now, as FUN_000abfa4's launch: the freeze screen holds the projectile itself)
    if (!world::Current().StartPendingLifetime(p->entity)) return;
    p->vel = mul(fwd, s.projSpeed);
    p->life = s.projLife;
    p->damage = s.projDamage;
    p->radius = 0.6f;
    p->floorY = muzzle[1];
    if (s.projGravity > 0) {
        p->gravity = s.projGravity * kShellG;
        p->landY = s.floorY;
        p->blastRadius = s.projBlastRadius, p->blastRadiusMin = s.projBlastRadiusMin, p->blastDamage = s.projBlastDamage;
    } else {
        p->life = std::min(p->life, 2.0f);   // (its sound: its lifetime's, as fire()'s)
    }
}

void winFlyUpdate(float dt) {
    Actor* s = P().ship;
    if (!s) return;
    const float winTime = g.winT * 0.5f;
    const float k = std::min(winTime, 1.0f);
    const float pi = 3.1415f;   // (the code's constant, 0x142528)
    V3 X, Y, Z;
    winCamAxes(&X, &Y, &Z);
    const V3 start = P().winStart;
    V3 p = add(start, mul(sub(mul(sub(g.camPos, start), s_winDist->f), X), k));
    p = add(add(p, mul(Y, s_winUp->f)), mul(X, s_winSide->f));
    // the yaw towards RotFactor pi + pi, a tenth of the way a frame (60 Hz)
    float target = s_winRot->f * pi + pi;
    if (target < 0) target += 6.283f;
    float d = target - P().winYaw;
    if (d < 0) {
        if (d < -pi) d += 6.283f;
    } else if (d > pi) {
        d -= 6.283f;
    }
    P().winYaw += d * (1.0f - std::pow(0.9f, dt * 60.0f));
    const V3 fz = std::fabs(Z[1]) > 0.9f ? Y : Z;
    V3 dir = add(mul(fz, std::cos(P().winYaw)), mul(X, std::sin(P().winYaw)));
    dir[1] = 0;
    dir = norm(dir);
    const float lift = k * s_winLift->f * pi * 2.0f, tilt = k > 1 ? (k - 1) * s_winTilt->f * pi * 2.0f : 0.0f;
    const Mat4 m = world::Translate(p) * world::RotateY(yawOf(dir)) * axisAngle(X, lift) * axisAngle(Z, tilt);
    s->pos = p;
    s->yaw = yawOf(dir);
    if (k >= 1.0f) {
        // the gun turns (half a turn a second) and fires at its rate
        s->gunRel = wrapPi(s->gunRel + dt * 0.5f * pi * 2.0f);
        if (s->fireRate > 0 && FreezeScreen_Ended() == g.winFreezeEnded) {
            const float fireAt = 1.0f + float(P().winShots) / s->fireRate;
            if (fireAt <= winTime && fireAt < g.winFireEnd) {
                placeGun(*s);
                if (world::Entity* e = entityOf(*s)) world::Current().SetTransform(*e, m);
                winFire(*s);
                ++P().winShots;
            }
        }
    }
    placeGun(*s);
    if (world::Entity* e = entityOf(*s)) {
        world::Current().SetTransform(*e, m);
        // (drawn over the freeze screen's backdrop while it is up: RPCS3 scN_win3 has the ship in front of the swirl)
        e->hudPass = e->hudSceneLit = FreezeScreen_Active() && FreezeScreen_Runs(P().controllable());
    }
}

Mat4 beamMatrix(V3 a, V3 b);
// ---------------------------------------------------------------- the beam loop (LaserLoop, FUN_001409d8)
// R1 / R2 pressed starts a trail at the ship (+0x641 set), held extends it while the power meter lasts (-0.2 per
// frame of GameApp+0x16dc, refilled at the ship's spawn: vf180), released ends it ("BeamReleased"). When the trail
// closes (its end within 1.5 m of its start with more than 3 points, or crossing itself: FUN_00138428 /
// FUN_001389d8), FUN_00138ba8 lassos what is inside: an entity whose lifetime has "OnLasso" gets that state (warp
// pools, tank barriers, switches: and their Scoring with the Lasso class scores), any other enemy dies (LaserKill).
bool insidePoly(const std::vector<V3>& poly, V3 p) {
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const V3 &a = poly[i], &b = poly[j];
        if ((a[2] > p[2]) != (b[2] > p[2]) && p[0] < (b[0] - a[0]) * (p[2] - a[2]) / (b[2] - a[2]) + a[0]) in = !in;
    }
    return in;
}
bool segCross(V3 a, V3 b, V3 c, V3 d, V3* at) {
    const float r0 = b[0] - a[0], r1 = b[2] - a[2], s0 = d[0] - c[0], s1 = d[2] - c[2];
    const float den = r0 * s1 - r1 * s0;
    if (std::fabs(den) < 1e-6f) return false;
    const float t = ((c[0] - a[0]) * s1 - (c[2] - a[2]) * s0) / den, u = ((c[0] - a[0]) * r1 - (c[2] - a[2]) * r0) / den;
    if (t < 0 || t > 1 || u < 0 || u > 1) return false;
    *at = add(a, mul(sub(b, a), t));
    return true;
}
void lasso(const std::vector<V3>& poly, const std::vector<agl::HudVertex>& triangles) {
    ape::TraceCall("SC_Lasso", "%zu points @%d", poly.size(), ape::Frame());
    const uint32_t triggerTarget = ape::HashName("triggerTarget"), counter = ape::HashName("counter");
#if BENTLEY_PHYSICS
    // FUN_00138ba8 queries the triangulated loop as a Havok mesh with a 0.05 m radius.
    bphys::MeshShape mesh;
    mesh.radius = 0.05f;
    mesh.verts.reserve(triangles.size());
    mesh.tris.reserve(triangles.size());
    for (const auto& v : triangles) {
        mesh.tris.push_back(uint32_t(mesh.verts.size()));
        mesh.verts.emplace_back(v.x, v.y, v.z);
    }
    mesh.build();
    const auto overlapsConvex = [&](const bphys::ConvexShape& collider, const bphys::Transform& pose) {
        bool overlaps = false;
        mesh.query(collider.aabb(pose, mesh.radius), [&](uint32_t index) {
            bphys::ContactPoint hit;
            if (!overlaps && bphys::closestPoint(collider, pose, mesh.triangle(index), {}, 0, hit))
                overlaps = hit.distance < 0;
        });
        return overlaps;
    };
    const bphys::Aabb loopBounds = mesh.aabb({}, 0);
    const auto overlapsMesh = [&](const bphys::Shape& shape, const bphys::Transform& pose) {
        if (shape.convex()) return overlapsConvex(static_cast<const bphys::ConvexShape&>(shape), pose);
        if (shape.type != bphys::ShapeType::Mesh || !shape.aabb(pose, 0).overlaps(loopBounds)) return false;
        const auto& prop = static_cast<const bphys::MeshShape&>(shape);
        bool overlaps = false;
        prop.query(mesh.aabb(pose.inverse(), prop.radius), [&](uint32_t index) {
            if (!overlaps) overlaps = overlapsConvex(prop.triangle(index), pose);
        });
        return overlaps;
    };
#else
    (void)triangles;
#endif
    std::vector<Actor*> closedTargets;
    for (size_t i = 0; i < g.actors.size(); ++i) {
        Actor& a = *g.actors[i];
        if (a.dead || a.dying >= 0 || a.kind == Kind::Ship || a.kind == Kind::Shot || a.kind == Kind::EnemyShot) continue;
        bool enclosed = P().ship && std::fabs(a.pos[1] - P().ship->pos[1]) <= 4 && insidePoly(poly, a.pos);
#if BENTLEY_PHYSICS
        const bphys::Body* body = g.phys.world ? g.phys.world->body(a.body) : nullptr;
        if (!a.colParts.empty()) {
            // (an entity with ColParts: any of its bodies inside the loop)
            enclosed = false;
            for (const ColPartBody& part : a.colParts)
                if (const bphys::Body* pb = g.phys.world->body(part.body); pb && pb->shape && overlapsMesh(*pb->shape, pb->xf)) enclosed = true;
        } else if (body && body->shape) {
            enclosed = overlapsMesh(*body->shape, body->xf);
        } else if (const world::Entity* e = entityOf(a); e && e->def) {
            bool hasCollider = false, overlaps = false;
            const auto testPart = [&](const ape::XmbNode& part) {
                const auto prop = g.phys.propColliders.find(attr(part, "colObjName"));
                if (prop == g.phys.propColliders.end()) return;
                hasCollider = true;
                Mat4 parent = e->world;
                const uint32_t partName = ape::HashName(attr(part, "PartName"));
                if (partName && e->skeleton) {
                    const size_t bones = std::min({e->skeleton->bones.size(), e->model.size(), e->invBind.size()});
                    for (size_t bone = 0; bone < bones; ++bone) {
                        if (ape::HashName(e->skeleton->bones[bone]) != partName) continue;
                        parent = parent * e->model[bone] * e->invBind[bone];
                        break;
                    }
                }
                const bphys::BodyCinfo& collider = prop->second;
                overlaps = overlapsMesh(*collider.shape, propColliderPose(collider, parent));
            };
            testPart(e->def->node);
            for (ape::XmbNode part = e->def->node.FirstChild("ColPart"); part && !overlaps; part = part.NextSibling("ColPart")) {
                testPart(part);
            }
            if (hasCollider) enclosed = overlaps;
        }
#endif
        if (!enclosed) continue;
        if (hasState(a, "OnLasso")) {
            lifetimeState(a, "OnLasso");
            ape::TraceCall("SC_OnLasso", "%s %s", a.def.c_str(), a.name.c_str());
            // FUN_00138ba8 counts each enclosed switch on the entity named by its triggerTarget.
            const world::Entity* e = entityOf(a);
            if (!e || !e->lifetime) continue;
            const auto route = e->lifetime->vars.ints.find(triggerTarget);
            if (route == e->lifetime->vars.ints.end()) continue;
            for (const auto& candidate : g.actors) {
                if (candidate->dead || ape::HashName(candidate->name) != uint32_t(route->second)) continue;
                world::Entity* dest = entityOf(*candidate);
                if (!dest || !dest->lifetime) break;
                const auto count = dest->lifetime->vars.ints.find(counter);
                if (count != dest->lifetime->vars.ints.end()) ++count->second;
                if (std::find(closedTargets.begin(), closedTargets.end(), candidate.get()) == closedTargets.end())
                    closedTargets.push_back(candidate.get());
                break;
            }
            continue;
        }
        if (a.kind == Kind::Drone || a.kind == Kind::Gunship || a.kind == Kind::Giant || a.kind == Kind::Mine ||
            a.kind == Kind::Barrier || a.kind == Kind::Gem)
            enemyKilled(a, true, "lasso");
        else if (a.kind == Kind::Target)   // (FUN_00138ba8: vf160 with its HealthMax, unscaled, for every live non-enemy)
            while (a.dying < 0) targetHit(a, "lasso");
        else if (a.kind == Kind::Pickup) {
            // FUN_00138ba8 hides these pickups and delivers damage. The Scoring
            // component still runs, including its boosts and challenge credits.
            constexpr uint32_t destroyable[] = {
                ape::HashName("DigitalBooster"), ape::HashName("DigitalHealth"), ape::HashName("DigitalPowerShot"),
                ape::HashName("DigitalShield"), ape::HashName("DigitalSlyMaskB"), 0x831d53af, 0xeb748f14,
            };
            if (std::find(std::begin(destroyable), std::end(destroyable), ape::HashName(a.def)) == std::end(destroyable)) continue;
            scorePickup(a, true);
            ape::TraceCall("SC_LoopPickup", "%s %s @%d", a.def.c_str(), a.name.c_str(), ape::Frame());
            world::Entity* e = entityOf(a);
            if (e && e->lifetime && hasState(a, "destroy")) {
                world::Current().SetVisible(*e, false);
                lifetimeState(a, "destroy");
                a.dying = e->lifetime->endTime;
            } else {
                removeActor(a);
            }
        }
    }
    for (Actor* target : closedTargets) {
        if (!target->lassoScored && std::find(target->classes.begin(), target->classes.end(), "Lasso") != target->classes.end()) {
            addScore(target->score, target->def.c_str(), target);
            ++g.collected["Lasso"];
            target->lassoScored = true;
        }
        lifetimeState(*target, "OnLassoClosed");
    }
}
float areaXZ(const V3& a, const V3& b, const V3& c) {
    return (b[0] - a[0]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[0] - a[0]);
}

// The original closes the endpoint, removes repeated knots, then clips ears in XZ (FUN_003732c8).
void closeLoop(std::vector<V3> polygon) {
    if (polygon.size() < 4) return;
    polygon.pop_back();
    polygon.erase(std::unique(polygon.begin(), polygon.end(), [](V3 a, V3 b) {
        return len(sub(a, b)) <= 0.01f;
    }), polygon.end());
    if (polygon.size() < 3) return;
    float area = 0;
    V3 lo = polygon.front(), hi = lo;
    for (size_t i = 0; i < polygon.size(); ++i) {
        area += areaXZ(polygon[0], polygon[i], polygon[(i + 1) % polygon.size()]);
        for (int axis : {0, 2}) {
            lo[axis] = std::min(lo[axis], polygon[i][axis]);
            hi[axis] = std::max(hi[axis], polygon[i][axis]);
        }
    }
    if (area == 0) return;
    std::vector<size_t> indices;
    for (size_t i = 0; i < polygon.size(); ++i) indices.push_back(area > 0 ? i : polygon.size() - 1 - i);
    ClosedLoop grid;
    grid.grid.reserve((polygon.size() - 2) * 3);
    size_t i = indices.size() - 1;
    size_t attempts = indices.size() * 2;
    while (indices.size() >= 3 && attempts > 0) {
        --attempts;
        if (i >= indices.size()) i = 0;
        const size_t j = (i + 1) % indices.size(), k = (j + 1) % indices.size();
        const V3 &a = polygon[indices[i]], &b = polygon[indices[j]], &c = polygon[indices[k]];
        if (areaXZ(a, b, c) >= 1e-6f) {
            const bool occupied = std::any_of(indices.begin(), indices.end(), [&](size_t m) {
                const V3& pt = polygon[m];
                return m != indices[i] && m != indices[j] && m != indices[k] &&
                       areaXZ(a, b, pt) >= 0 && areaXZ(b, c, pt) >= 0 && areaXZ(c, a, pt) >= 0;
            });
            if (!occupied) {
                for (const V3& p : {a, b, c})
                    grid.grid.push_back({p[0], p[1], p[2], (p[0] - lo[0]) / (hi[0] - lo[0]),
                                         (p[2] - lo[2]) / (hi[2] - lo[2]), 102, 102, 255, 128});
                indices.erase(indices.begin() + j);
                attempts = indices.size() * 2;
            }
        }
        i = j;
    }
    if (grid.grid.empty()) return;
    ape::TraceCall("SC_LaserLoop", "closed %zu triangles @%d", grid.grid.size() / 3, ape::Frame());
    lasso(polygon, grid.grid);
    polygon.push_back(polygon.front());
    grid.border = std::move(polygon);
    grid.age = P().loopAge;
    P().loopGrids.push_back(std::move(grid));
}

void loopSound(const char* state) {
    Director* director = Director_Find("LaserLoop");
    if (!director || !P().ship) return;
    director->objects[ape::HashName("This")] = P().ship->entity;
    director->ChangeState(state);
}

// FUN_001352a0 ignores layers 5, 6 and 16, and the casting ship's own body.
bool loopImpact(V3 from, V3 to) {
#if BENTLEY_PHYSICS
    if (!g.phys.world) return false;
    bphys::RayHit hit;
    constexpr uint32_t layers = ~((1u << 5) | (1u << 6) | (1u << 16));
    const bphys::Vec3 start{from[0], from[1], from[2]}, end{to[0], to[1], to[2]};
    const bool worldHit = g.phys.world->castRay(start, end, hit, 0, P().body, layers);
    const bphys::Body* body = g.phys.world->body(hit.body);
    Actor* target = body ? static_cast<Actor*>(body->userData) : nullptr;
    if (target && (target->kind == Kind::Drone || target->kind == Kind::Gunship || target->kind == Kind::Giant ||
                   target->kind == Kind::Gem))
        enemyKilled(*target, true, "lasso");
    return worldHit || target;
#else
    (void)from, (void)to;
    return false;
#endif
}

// FUN_00135e08 advances the cut by one knot on each side per simulation update.
void retractLoop(size_t left, size_t right, bool broken = false) {
    P().loopRemnants.push_back({std::move(P().loop), left, right, P().loopAge, broken ? 0.0f : -1.0f});
    P().loop.clear();
    P().looping = false;
}

void updateLasso(float dt, uint32_t pressed, uint32_t held) {
    Actor* s = P().ship;
    if (!s || !P().canLoop) return;
    const uint32_t trig = ape::Pad_R1 | ape::Pad_R2;
    const bool starting = (pressed & trig) && (held & trig) && !P().looping;
    const bool usingPower = P().looping && (held & trig);
    const float before = P().power;
    // FUN_0033243c recharges on updates where FUN_001409d8 did not set the power-used bit.
    if (!usingPower) P().power = std::min(s_powerMax->f, P().power + s_powerRecharge->f * dt);
    if (starting) {
        loopSound("BeamOn");
        P().looping = true;
        P().loop = {s->pos, s->pos};
        P().loopAge = 0;
        ape::TraceCall("SC_LaserLoop", "start @%d", ape::Frame());
    } else if (P().looping) {
        if (usingPower) {
            // FUN_001409d8 spends 0.2 per update. Keep the PS3's nominal 59.94 Hz drain in game time.
            const float nominalUpdates = dt / (1.0f / 59.94f);
            P().power = std::max(0.0f, P().power - 0.2f * nominalUpdates);
        }
        if (!usingPower || P().power <= 0) {
            const size_t end = P().loop.size() - 1;
            retractLoop(end, end);
            loopSound("BeamReleased");
            ape::TraceCall("SC_LaserLoop", "released @%d", ape::Frame());
        } else {
            // FUN_00138428 tests the stored trail before FUN_00135b58 advances its moving tip.
            const size_t count = P().loop.size();
            for (size_t i = 1; i < count; ++i) {
                const V3 from = P().loop[i - 1], to = P().loop[i];
                if (len(sub(to, from)) < 0.01f) continue;
                if (!loopImpact(from, to)) continue;
                // The cut starts at the hit segment. The retraction pass moves both ends
                // out by a knot before drawing and collapses each interpolated endpoint.
                retractLoop(i - 1, i, true);
                loopSound("BeamBroken");
                ape::TraceCall("SC_LaserLoop", "impact @%d", ape::Frame());
                break;
            }
            if (P().looping && count > 3 && len(sub(P().loop.front(), P().loop.back())) < 1.5f) {
                closeLoop(std::move(P().loop));
                loopSound("BeamClosed");
                P().looping = false;
                P().loop.clear();
            }
            for (size_t i = 0; P().looping && i + 3 < count; ++i) {
                if (len(sub(P().loop[i + 1], P().loop[i])) <= 0.01f) continue;
                for (size_t j = i + 2; j + 1 < count; ++j) {
                    if (len(sub(P().loop[j + 1], P().loop[j])) <= 0.01f) continue;
                    V3 cross;
                    if (!segCross(P().loop[i], P().loop[i + 1], P().loop[j], P().loop[j + 1], &cross)) continue;
                    std::vector<V3> poly{cross};
                    poly.insert(poly.end(), P().loop.begin() + i + 1, P().loop.begin() + j + 1);
                    poly.push_back(cross);
                    closeLoop(std::move(poly));
                    loopSound("BeamClosed");
                    P().loop.resize(i + 1);
                    P().loop.push_back(cross);
                    const size_t end = P().loop.size();
                    retractLoop(end, end);
                    break;
                }
            }
            if (P().looping) {
                P().loop.back() = s->pos;
                if (len(sub(P().loop[count - 2], s->pos)) > 1.0f) P().loop.push_back(s->pos);
                for (size_t i = 1; i + 1 < P().loop.size();) {
                    if (len(sub(P().loop[i], P().loop[i - 1])) <= 0.01f) P().loop.erase(P().loop.begin() + i);
                    else ++i;
                }
            }
        }
    }
    if (P().power != before) ape::TraceCall("SC_LaserPower", "%.3f @%d", P().power, ape::Frame());
    if (P().looping) P().loopAge += dt;
    for (auto& trail : P().loopRemnants) {
        if (trail.left) --trail.left;
        if (trail.right < trail.points.size()) ++trail.right;
        trail.age += dt;
        if (trail.brokenTime >= 0.0f) trail.brokenTime += dt;
    }
    std::erase_if(P().loopRemnants, [](const RetractingLoop& trail) {
        return trail.left < 2 && trail.right + 1 >= trail.points.size();
    });
    for (auto& loop : P().loopGrids) {
        loop.age += dt;
        loop.remaining -= dt;
        loop.visible = !loop.visible;
    }
    std::erase_if(P().loopGrids, [](const ClosedLoop& loop) { return loop.remaining <= 0; });
    if (!P().looping && P().loopRemnants.empty() && P().loopGrids.empty()) P().loopPhase = 0;
}

// FUN_00135fc0 draws a pair of 0.55 m strips along each segment's horizontal normal.
void queueLoopRibbon(const agl::Level& level, const V3* points, size_t count, float age, bool cutStart, bool cutEnd,
                     float brokenTime = -1.0f) {
    if (count < 2) return;
    constexpr int frames[] = {0, 1, 2, 3, 2, 1};
    static const std::string textures[] = {"#3d7bd876", "#726213b7", "#a7484ef8", "#dc2e8a39"};
    const int frame = std::min(5, int(std::fmod(age, 1.2f) / 0.2f));
    auto& rng = ape::GameRng();
    P().loopPhase += 1.0f / 30.0f + rng.Unit() / 60.0f;
    using Color = std::array<uint8_t, 4>;
    auto cutColor = [&]() { return Color{uint8_t(rng.Mod(256)), uint8_t(rng.Mod(256)), uint8_t(rng.Mod(256)), 192}; };
    const Color start = cutColor(), end = cutColor(), white{255, 255, 255, 255};
    std::vector<agl::HudVertex> vertices;
    vertices.reserve((count - 1) * 12);
    auto vert = [&](const V3& p, float u, float v, const Color& color) {
        vertices.push_back({p[0], p[1], p[2], u, v, color[0], color[1], color[2], color[3]});
    };
    // FUN_00137c4c includes the collapsed endpoint when calculating UVs and
    // the cut wave. Its zero-length segment has no visible triangles.
    const size_t knotCount = count + size_t(cutStart) + size_t(cutEnd);
    float phase = cutStart ? rng.Unit() : 0;
    V3 previousNormal{};
    float previous = 0;
    bool first = true;
    for (size_t i = 0; i + 1 < count; ++i) {
        const size_t knot = i + size_t(cutStart);
        phase += rng.Unit();
        const V3 delta = sub(points[i + 1], points[i]);
        const V3 normal = norm(V3{-delta[2], 0, delta[0]});
        if (normal == V3{}) continue;
        const float wave = P().loopPhase * 3.1415f * 4 + phase * 0.2f;
        const float u0 = float(knot) / float(knotCount);
        const float u1 = float(knot + 1) / float(knotCount);
        const float amplitude = brokenTime >= 0.0f ? 1.4f : 0.7f;
        float current = amplitude * 0.3f * u0 * std::sin(wave + float(knot) / 3);
        float next = amplitude * 0.3f * u1 * std::sin(wave + float(knot + 1) / 3);
        if (brokenTime >= 0.0f) {
            // FUN_00136cc0 applies these waves to the two retracting ends after a collision.
            const float rate = 8.0f * 3.1415f;
            const float distance = cutStart ? (5.0f - float(knot)) / 5.0f : (float(knot + 1) - float(knotCount) + 5.0f) * 0.5f;
            const float influence = std::max(0.0f, distance);
            const float weight = influence * influence;
            if (cutStart) current += weight * 0.5f;
            if (cutEnd) next += weight * 0.5f + std::sin(brokenTime * rate);
            if (weight > 0.0f) {
                current += 2.0f * std::sin((brokenTime + weight) * rate);
                const float phaseShift = cutStart ? -0.2f : 0.2f;
                next += 2.0f * std::sin((brokenTime + weight + phaseShift) * rate);
            }
        }
        if (first) {
            previousNormal = normal;
            previous = current;
            first = false;
        }
        const Color& tint = cutStart && knot < 5 ? start : cutEnd && knot + 6 >= knotCount ? end : white;
        const V3 mid0 = add(points[i], mul(previousNormal, previous));
        const V3 mid1 = add(points[i + 1], mul(normal, next));
        for (float edge : {1.0f, -1.0f}) {
            const float v = edge > 0 ? 1.0f : 0.0f;
            const V3 side0 = add(mid0, mul(previousNormal, edge * 0.55f));
            const V3 side1 = add(mid1, mul(normal, edge * 0.55f));
            vert(side0, u0, v, tint), vert(side1, u1, v, tint), vert(mid1, u1, 0.5f, tint);
            vert(side0, u0, v, tint), vert(mid1, u1, 0.5f, tint), vert(mid0, u0, 0.5f, tint);
        }
        previousNormal = normal;
        previous = next;
    }
    if (cutEnd) rng.Unit();
    if (!vertices.empty())
        agl::WorldTriangles(level, textures[frames[frame]], vertices.data(), int(vertices.size()), false, true);
}

float powerFraction() {
    const float maximum = s_powerMax->f;
    return maximum > 0 ? std::clamp(P().power / maximum, 0.0f, 1.0f) : 0.0f;
}

void pickUp(Actor& p) {
    scorePickup(p);
    if (p.collectType == "health" && P().ship) P().ship->health = std::min(P().ship->maxHealth, P().ship->health + p.collectValue);
    lifetimeState(p, "collect");   // (the pickups' lifetimes: .MaskCollect, .HealthPickups_Collect, .DigitalBoostPickup ...)
    ape::TraceCall("SC_Pickup", "%s @%d", p.def.c_str(), ape::Frame());
    if (world::Entity* e = entityOf(p); e && e->lifetime && hasState(p, "collect")) {
        // Keep the hidden owner alive so the collect state's timed emitter stops run.
        world::Current().SetVisible(*e, false);
        p.dying = 0;
        return;
    }
    removeActor(p);
}


// ---------------------------------------------------------------- the enemies' bodies (PHYSICS.md 6)
// C8d8d58::vf180 (0x14c240) builds the body of every SystemCrackerDrone-class entity (the drones, firewalls, gunships,
// giants, their turrets, the mines and the keys) from its definition: a capsule (0, radius - height + 0.3, 0) ..
// (0, 4, 0) of the entity's radius (+0x210; height +0x214, default 1), keyframed (motion 4, restitution 1.0) when its
// speed (+0x1f4) is 0, else dynamic (SphereInertia, quality CHARACTER, restitution 0.2), mass 1, inverse inertia
// 2.5, gravity factor GravityScalar (+0x228), friction 0.5, linear damping 0.1, allowed penetration 0.05, layer 9 and
// a system group of its own (+0x19c: the world's counter) unless the firewall shares one. RPCS3 (hp-audit7
// ref/runs/scS_bodies7, scH_bodies7; hp-audit2 scC_bodies): EnemyMine keyframed r 1 (0, 0.3, 0); SystemCrackerKey
// keyframed r 2 (0, 1.3, 0); GiantGunshipA dynamic r 4 (0, 4.3, 0); GiantGunshipTurretA keyframed r 4; the drones
// dynamic r 2 (0, 1.3, 0); SecurityBarrier dynamic r 0.7 (0, 0, 0).
// The AI sets the dynamic drones' velocity; vf54 (0x14bbf0) places the others where the AI moved the entity.
// the current player's ship touched this actor's body in this frame's step (FUN_0013f930 walks the ship's contacts;
// a key's contact is listed although disabled: scContactDisable)
bool shipTouched(const Actor& a) {
#if BENTLEY_PHYSICS
    return a.entity >= 0 && std::find(P().contacts.begin(), P().contacts.end(), a.entity) != P().contacts.end();
#else
    (void)a;
    return false;
#endif
}
bool droneClass(const Actor& a) {
    const world::EntityDef* d = defOf(a.def);
    return d && d->node.NameHash() == ape::HashName("SystemCrackerDrone");
}
void enemyBodyMake(Actor& a) {
#if BENTLEY_PHYSICS
    if (!g.phys.world || a.body != bphys::kNoBody || !droneClass(a)) return;
    static uint32_t group = 0x23;
    const world::EntityDef* definition = defOf(a.def);
    const ape::XmbNode node = definition->node;
    const float height = fattr(node, "height", 1);
    const float speed = fattr(node, "speed", 0);
    bphys::BodyCinfo b;
    b.name = a.def;
    b.position = {a.pos[0], a.pos[1] + height, a.pos[2]};
    b.rotation = quatOf(placeAt({}, a.yaw));
    b.shape = std::make_shared<bphys::CapsuleShape>(bphys::Vec3{0, a.radius - height + 0.3f, 0}, bphys::Vec3{0, 4, 0}, a.radius);
    b.mass = 1, b.inertiaInvLocal = {2.5f, 2.5f, 2.5f};
    b.maxAngularVelocity = 0, b.angularDamping = 0, b.linearDamping = 0.1f;
    b.gravityFactor = fattr(node, "GravityScalar", 6);
    b.material.friction = 0.5f;
    b.allowedPenetrationDepth = 0.05f;
    // TODO: giants without a ported movement state still use the scripted
    // keyframed path. RandomMove uses the class's dynamic capsule and force.
    const bool keyframed = speed == 0 || (a.kind == Kind::Giant && a.drone.state != DroneState::RandomMove);
    if (keyframed) {
        b.motion = bphys::MotionType::Keyframed;
        b.quality = bphys::Quality::Keyframed;
        b.material.restitution = 1;
    } else {
        b.motion = bphys::MotionType::SphereInertia;
        b.quality = bphys::Quality::Character;
        b.material.restitution = 0.2f;
    }
    if (a.kind == Kind::Barrier) {
        b.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(9, g.phys.nextFirewallGroup++);
    } else {
        b.collisionFilterInfo = (group << 16) | 9;
        group = group >= 0x6a ? 0x23 : group + 1;
    }
    a.bodyLift = height;
    a.body = g.phys.world->addBody(b);
    g.phys.world->body(a.body)->userData = &a;
#else
    (void)a;
#endif
}
void actorBodyRemove(Actor& a) {
#if BENTLEY_PHYSICS
    if (g.phys.world) {
        if (a.body != bphys::kNoBody) g.phys.world->removeBody(a.body);
        // (FUN_000a0930's states 3 / 4: every ColPart body out of the world)
        for (const ColPartBody& part : a.colParts)
            if (part.body != a.body) g.phys.world->removeBody(part.body);
        a.colParts.clear();
    }
#endif
    a.body = 0xFFFFFFFFu;
}
// A drone's actor follows its rigid body. The AI supplies horizontal velocity for the next step.
bool droneBodyStep(Actor& a, V3 vel) {
#if BENTLEY_PHYSICS
    if (!g.phys.world || a.body == bphys::kNoBody) return false;
    bphys::World& w = *g.phys.world;
    const bphys::Body* b = w.body(a.body);
    if (!b) return false;
    w.setLinearVelocity(a.body, {vel[0], b->linVel.y, vel[2]});
    w.setAngularVelocity(a.body, {0, 0, 0});
    return true;
#else
    (void)a, (void)vel;
    return false;
#endif
}
// Read back the physics step before asking the brain for its next heading.
void syncDroneBody(Actor& a) {
#if BENTLEY_PHYSICS
    if (g.phys.world && a.body != bphys::kNoBody) {
        if (const bphys::Body* b = g.phys.world->body(a.body)) {
            a.pos = {b->xf.t.x, b->xf.t.y, b->xf.t.z};
            a.vel = {b->linVel.x, 0, b->linVel.z};
        }
    }
#else
    (void)a;
#endif
}
void keyframedBodyPlace(Actor& a) {
#if BENTLEY_PHYSICS
    if (!g.phys.world || a.body == bphys::kNoBody) return;
    bphys::Transform x;
    x.t = {a.pos[0], a.pos[1] + a.bodyLift, a.pos[2]};
    g.phys.world->setTransform(a.body, x);
#else
    (void)a;
#endif
}

#if BENTLEY_PHYSICS
// the frame a ColPart's body is placed in (FUN_000a0bb8; world/colparts.h)
Mat4 colPartFrame(const world::Entity& e, uint32_t partName) { return world::ColPartFrame(e, partName, world::Current().Render()); }
#endif

// FUN_000a0f70 (the set-up of an entity with ColParts) clones a body for every <ColPart> of its definition (the
// colObjName's COL_ body, renamed after the entity), puts it at the entity or at its PartName's node (FUN_000a0bb8),
// and FUN_000a0930 adds them all to the world with the entity's own system group: filter info = group << 16 | the
// template body's layer (its low 5 bits). IsKeyframed parts are keyframed (the record's flag, +0x7c bit 31: the
// entity's collision state 7) on layer 3, the others fixed on layer 2 (the templates the records hold at +0x20 carry
// them: the COL_ file's own body is layer 1). No class or name test: every entity whose definition has ColParts.
// RPCS3 (hp-audit2 build/ref/scC_bodies.txt, scT_bodies.txt, every hkpRigidBody in memory): SC_GemA, SCEdgeAA,
// EnemyGeneratorB's five, the switches' and the propellers' bases fixed on layer 2, their screens / spinners and
// TankBarrier keyframed on layer 3, a new system group per entity (Sly 4's ColParts, the same 2 / 3).
void colPartBodies(Actor& a, const world::EntityDef& d) {
#if BENTLEY_PHYSICS
    const world::Entity* e = entityOf(a);
    if (!g.phys.world || !e) return;
    uint32_t group = 0;
    for (ape::XmbNode node = d.node.FirstChild("ColPart"); node; node = node.NextSibling("ColPart")) {
        const auto shape = g.phys.propColliders.find(attr(node, "colObjName"));
        if (shape == g.phys.propColliders.end()) continue;
        if (!group) group = g.phys.nextPropGroup++;
        ColPartBody part;
        part.partName = ape::HashName(attr(node, "PartName"));
        part.local = bphys::Transform{shape->second.rotation, shape->second.position};
        part.keyframed = iattr(node, "IsKeyframed", 0) != 0;
        bphys::BodyCinfo body = shape->second;
        const bphys::Transform pose = propColliderPose(body, colPartFrame(*e, part.partName));
        body.name = a.name;
        body.position = pose.t;
        body.rotation = pose.r;
        body.motion = part.keyframed ? bphys::MotionType::Keyframed : bphys::MotionType::Fixed;
        body.quality = part.keyframed ? bphys::Quality::Keyframed : bphys::Quality::Fixed;
        body.collisionFilterInfo = uint32_t(part.keyframed ? world::kColPartKeyframedLayer : world::kColPartFixedLayer) | group << 16;
        part.body = g.phys.world->addBody(body);
        g.phys.world->body(part.body)->userData = &a;
        static const bool debug = std::getenv("BENTLEY_SC_PHYS_DEBUG") != nullptr;
        if (debug)
            ape::Log("colpart %s %s layer %u group 0x%x %s at (%.2f %.2f %.2f)", a.name.c_str(), attr(node, "colObjName").c_str(),
                     body.collisionFilterInfo & 31u, group, part.keyframed ? "keyframed" : "fixed", pose.t.x, pose.t.y, pose.t.z);
        if (a.body == bphys::kNoBody) a.body = part.body;
        a.colParts.push_back(part);
    }
#else
    (void)a, (void)d;
#endif
}
// the keyframed ColParts follow their nodes (the switches' screens, the propellers' spinners) into the next step
void colPartsFollow(float dt) {
#if BENTLEY_PHYSICS
    if (!g.phys.world || dt <= 0) return;
    for (const auto& actor : g.actors) {
        if (actor->dead) continue;
        const world::Entity* e = nullptr;
        for (const ColPartBody& part : actor->colParts) {
            if (!part.keyframed) continue;
            if (!e && !(e = entityOf(*actor))) break;
            world::ColPartFollow(*g.phys.world, part, colPartFrame(*e, part.partName), dt);   // (a node at rest: left alone)
        }
    }
#else
    (void)dt;
#endif
}

// ---------------------------------------------------------------- enemies (CompAI_SystemCrackerDrone & co.)
void fireSpread(Actor& from, V3 dir);

// an entity's own geometry (its first geometry part's GeomDef: the instance's scene record, or the one it was cloned from)
const hp::GeomDef* entityGeometry(const world::Entity& e) {
    world::World& w = world::Current();
    const hp::Level& S = w.Scene();
    const agl::Level* L = w.Render();
    for (const world::Part& p : e.parts) {
        if (p.emitter >= 0 || p.light >= 0) continue;
        const int src = p.templ >= 0 ? p.templ : p.instance;
        if (!L || src < 0 || size_t(src) >= L->instances.size()) continue;
        const int sc = L->instances[size_t(src)].sceneIndex;
        if (sc < 0 || size_t(sc) >= S.instances.size()) continue;
        const auto it = S.geoms.find(S.instances[size_t(sc)].defHash);
        if (it != S.geoms.end()) return &it->second;
    }
    return nullptr;
}

void updateLaserDrone(Actor& drone, float dt) {
    drone.yaw = wrapPi(drone.yaw + drone.spin * dt);
    const world::Entity* body = entityOf(drone);
    if (!body || !body->lifetime) return;
    world::World& w = world::Current();
    // FUN_0002afd8 looks up the lifetime's objects LazerA .. LazerG (name hashes 0x856e3d8f + i) and traces each one
    // along its negative Y axis as far as its own geometry reaches (the object's GeomDef +0x14: -bboxMin.y), scaling
    // that beam to the first contact and moving the lifetime's matrix EndPointA + i to it
    static const std::string beams[] = {"LazerA", "LazerB", "LazerC", "LazerD", "LazerE", "LazerF", "LazerG"};
    static const uint32_t endpoints[] = {ape::HashName("EndPointA"), ape::HashName("EndPointB"), ape::HashName("EndPointC"),
                                         ape::HashName("EndPointD"), ape::HashName("EndPointE"), ape::HashName("EndPointF"),
                                         ape::HashName("EndPointG")};
    const Mat4 root = placeAt(drone.pos, drone.yaw);
    bool hitShip = false;
    for (size_t i = 0; i < std::size(beams); ++i) {
        world::Entity* beam = w.Get(body->lifetime->Object(beams[i]));
        if (!beam || beam->attachTo != body->id) continue;
        const hp::GeomDef* geometry = entityGeometry(*beam);
        const float reach = geometry ? -geometry->bboxMin[1] : 0.0f;
        if (reach <= 0) continue;
        Mat4 pose = root;
        if (beam->attachBone >= 0 && size_t(beam->attachBone) < body->model.size())
            pose = pose * body->model[size_t(beam->attachBone)];
        else if (beam->attachPart >= 0 && size_t(beam->attachPart) < body->parts.size())
            pose = pose * body->parts[size_t(beam->attachPart)].local;
        pose = pose * beam->attachLocal;
        const V3 start = add(posOf(pose), {0, 1, 0});
        const V3 ray = mul(colOf(pose, 1), -reach);
        float fraction = 1;
#if BENTLEY_PHYSICS
        const V3 end = add(start, ray);
        bphys::RayHit hit;
        if (g.phys.world && g.phys.world->castRay({start[0], start[1], start[2]}, {end[0], end[1], end[2]}, hit,
                                                  0, drone.body)) {
            fraction = hit.fraction;
            hitShip |= hit.body == P().body;
        }
#endif
        beam->attachOrient.at(1, 1) = fraction;
        const V3 point = add(start, mul(ray, fraction));
        const Mat4 endpoint = world::Translate(point) * world::RotateY(drone.yaw);
        body->lifetime->vars.matrices[endpoints[i]] = endpoint.m;
    }
    if (hitShip && P().triggerHurt <= 0) {
        shipDamage(drone.touchDamage, "laser");
        P().triggerHurt = 0.25f;
    }
}


void updateFirewalls(float dt) {
    static const bool trace = std::getenv("BENTLEY_SC_FW_DEBUG") != nullptr;
    for (Spawner& sp : g.spawners) {
        const agl::SceneSpline& spline = sp.firewallSpline;
        if (sp.firewallLinks.empty() || spline.segments.empty()) continue;
        // (the ship of the player nearest the spline: the firewall guards against it)
        V3 ship = P().ship->pos;
        float nearestToSpline = len(sub(ship, spline.Sample(spline.Closest(ship))));
        for (size_t k = 1; k < g.players.size(); ++k)
            if (const Actor* other = g.players[k].ship) {
                const float d = len(sub(other->pos, spline.Sample(spline.Closest(other->pos))));
                if (d < nearestToSpline) nearestToSpline = d, ship = other->pos;
            }
        float center = spline.Closest(ship);
        const bool attracted = len(sub(ship, spline.Sample(center))) < 30.0f;
        const float count = float(sp.firewallLinks.size());
        const float spacing = count < 8 ? 0.089999996f : 0.9f / (count + 2.0f);
        const float span = (count - 1.0f) * 0.5f * spacing;
        const bool closed = spline.Closed();
        // FUN_002c3878 sets the center from the ship's nearest parameter.
        // FUN_0002a728 limits the span at the ends and supplies the drive input.
        center = std::clamp(center, 0.151f, 0.849f);
        if (!closed) {
            center -= std::max(0.0f, center + span - 0.97f);
            center += std::max(0.0f, 0.01f - (center - span));
        }
        int regroup = 0;
        for (Actor* link : sp.firewallLinks) {
            Actor& a = *link;
            if (a.dead || a.dying >= 0) continue;
            syncDroneBody(a);
            if (a.firewallWaiting && std::fabs(a.pos[1] - ship[1]) < 4.0f) {
                // GUARD_WAIT becomes GUARD on the player's floor. All GUARD
                // bodies share the system group from FUN_002bcc7c.
                a.firewallWaiting = false;
                a.firewallGuarding = true;
                ++regroup;
                ape::GameRng().Step();   // C8d31e8::vfe0 consumes a draw on state entry.
#if BENTLEY_PHYSICS
                if (g.phys.world && a.body != bphys::kNoBody)
                    g.phys.world->setFilterInfo(a.body, bphys::GroupFilter::calcFilterInfo(9, 0x6b));
#endif
            }
        }
        for (int i = 0; i < regroup; ++i) assignFirewallLinks(sp);
        for (Actor* link : sp.firewallLinks) {
            Actor& a = *link;
            if (a.dead || a.dying >= 0) continue;
            if (!a.firewallGuarding) {
                placeActor(a);
                continue;
            }
            float parameter = (float(a.firewallIndex) + 1.0f) / (count + 2.0f);
            if (attracted) {
                parameter = center + float(a.firewallIndex) * spacing - span;
                if (closed) {
                    if (parameter < 0) parameter += 1;
                    else if (parameter > 1) parameter -= 1;
                } else {
                    parameter = std::clamp(parameter, 0.01f, 0.99f);
                }
            }
            V3 delta = sub(spline.Sample(parameter), a.pos);
            delta[1] = 0;
            const float distance = len(delta);
            if (distance > 0.001f) {
                a.drone.targetYaw = yawOf(delta);
                a.drone.thrust = distance > 10.0f ? 0.3f : std::min(distance, 1.0f);
            }
            a.yaw = blendDroneYaw(a.yaw, a.drone.targetYaw, a.turnSpeed);
            const V3 targetVelocity = mul(facing(a.yaw), a.speed * a.drone.thrust);
            const V3 force = mul(sub(targetVelocity, mul(a.vel, 2.0f)), 2.0f);
#if BENTLEY_PHYSICS
            if (g.phys.world) {
                if (const bphys::Body* body = g.phys.world->body(a.body))
                    g.phys.world->applyForce(a.body, dt, {force[0], -4.8f * body->linVel.y, force[2]});
            } else
#endif
            {
                a.vel = add(a.vel, mul(force, dt));
                a.pos = add(a.pos, mul(a.vel, dt));
            }
            placeActor(a);
            if (trace)
                ape::TraceCall("SC_Firewall", "%s %d/%d %.6f %.6f at (%.4f %.4f %.4f) @%d", sp.name.c_str(),
                               a.firewallIndex, int(count), parameter, a.drone.thrust, a.pos[0], a.pos[1], a.pos[2], ape::Frame());
        }
    }
}

// FUN_0002ab40 is shared by free drones and attached drones on Follow.
void updateDroneFollow(Actor& a, V3 to, float dt) {
    DroneSteering& ai = a.drone;
    const float distance = std::hypot(to[0], to[2]);
    if (distance > 0.001f) {
        ai.targetYaw = yawOf(to);
        if (distance < 5.0f) ai.targetYaw += std::sin(ai.followPhase * kDroneTurn) * kDronePi * 0.25f;
        else ai.followPhase = 0;
        ai.thrust = 1;
    }
    ai.followPhase += dt;
    if (ai.followPhase > 4.0f) ai.followPhase -= 4.0f;
}

// FUN_00029638 varies thrust and keeps the heading clear of the first-child
// chain. A wall contact reflects the heading if it points into the wall.
void updateDroneRandomMove(Actor& a, float contactLength) {
    DroneSteering& ai = a.drone;
    ai.thrust = 0.8f + ape::GameRng().Unit() * 0.40000004f;
    V3 heading = facing(ai.targetYaw);
    if (a.parentEntity < 0) {
        const Actor* link = &a;
        for (;;) {
            const auto child = std::find_if(g.actors.begin(), g.actors.end(), [link](const auto& actor) {
                return !actor->dead && actor->parentEntity == link->entity;
            });
            if (child == g.actors.end()) break;
            link = child->get();
            const V3 offset = sub(a.pos, link->pos);
            const float distance = len(offset);
            if (distance >= 0.001f && dot(offset, heading) < 0)
                heading = norm(add(heading, mul(offset, 0.2f / distance)));
        }
        ai.targetYaw = yawOf(heading);
    }
    if (contactLength > 0.001f) {
        const V3 normal = mul(ai.contact, 1.0f / contactLength);
        const float inward = dot(normal, facing(ai.targetYaw));
        if (inward < 0)
            ai.targetYaw = yawOf(sub(facing(ai.targetYaw), mul(normal, 2.0f * inward)));
    }
}

// FUN_0014cd34 measures RadiusLimit to the furthest point of the entire
// attached group, in world space relative to the spawn origin.
V3 furthestDroneOffset(const Actor& a, V3 origin) {
    V3 furthest = sub(a.pos, origin);
    for (const auto& child : g.actors) {
        if (child->dead || child->parentEntity != a.entity) continue;
        const V3 offset = furthestDroneOffset(*child, origin);
        if (dot(offset, offset) > dot(furthest, furthest)) furthest = offset;
    }
    return furthest;
}

void updateDrone(Actor& a, const Actor& ship, float dt, bool allowFire = true) {
    DroneSteering& ai = a.drone;
    const auto state = ai.state;
    syncDroneBody(a);
    const V3 to = sub(ship.pos, a.pos);
    const float contactLength = len(ai.contact);
    if (state == DroneState::MineDropRotate) {
        ai.targetYaw = droneAngle(ai.targetYaw + ape::GameRng().Unit() * 0.6283f - 0.31415f);
        if (contactLength > 0.001f) {
            const V3 normal = mul(ai.contact, 1.0f / contactLength);
            auto& rng = ape::GameRng();
            const V3 noise{2.0f * rng.Unit() - 1.0f, 2.0f * rng.Unit() - 1.0f, 2.0f * rng.Unit() - 1.0f};
            ai.targetYaw = yawOf(add(normal, mul(norm(noise), 0.1f)));
        }
    }
    switch (state) {
    case DroneState::Forward:
        // FUN_0002a630 follows the current forward basis.
        ai.targetYaw = a.yaw;
        ai.thrust = 1;
        break;
    case DroneState::Follow:
        updateDroneFollow(a, to, dt);
        break;
    case DroneState::RandomMove:
        updateDroneRandomMove(a, contactLength);
        break;
    case DroneState::MineDropMove:
        // FUN_00029c18 varies thrust and drops a mine at the current pose.
        ai.thrust = 0.8f + ape::GameRng().Unit() * 0.40000004f;
        if (ai.mineRate > 0 && a.mineTimer > 1.0f / ai.mineRate && !a.mineDef.empty()) {
            if (Actor* mine = spawnActor(Kind::Mine, a.mineDef, placeAt(a.pos, a.yaw))) {
                mine->floorY = a.floorY;
                mine->life = 20;
            }
            a.mineTimer = 0;
        }
        a.mineTimer += dt;
        break;
    case DroneState::MineDropRotate:
    case DroneState::Idle:
        break;
    }
    ai.contact = {};
    // FUN_002bc408 averages nearby positions from the previous update.
    // FUN_0014cf60 blends the normalized separation vector with the drive heading.
    if (ai.separates && state != DroneState::Idle) {
        V3 away{};
        unsigned neighbors = 0;
        for (const V3& position : g.droneNeighbors[g.droneNeighborRead]) {
            const V3 offset = sub(a.pos, position);
            const float distance = len(offset);
            if (distance >= 5.0f || distance <= 0.0001f) continue;
            away = add(away, mul(offset, (5.0f - distance) * 0.6f / distance));
            ++neighbors;
        }
        if (neighbors != 0 && dot(away, away) > 0.00001f * float(neighbors * neighbors)) {
            const V3 heading = add(mul(norm(away), 0.7f), mul(facing(ai.targetYaw), 0.3f));
            if (len(heading) > 0.001f) ai.targetYaw = yawOf(heading);
        }
        g.droneNeighbors[g.droneNeighborRead ^ 1u].push_back(a.pos);
    }
    // The authored TurnSpeed is an angular blend per update. Contact velocity
    // affects the force, while steering keeps its own yaw across physics steps.
    static const bool trace = std::getenv("BENTLEY_SC_DRONE_DEBUG") != nullptr;
    if (trace)
        ape::TraceCall("SC_Drone", "%d %s %d %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f @%d",
                       a.entity, a.def.c_str(), int(state), a.pos[0], a.pos[1], a.pos[2], a.vel[0], a.vel[2],
                       a.yaw, ai.targetYaw, contactLength, ape::Frame());
    a.yaw = blendDroneYaw(a.yaw, ai.targetYaw, a.turnSpeed);
    V3 desired = mul(facing(a.yaw), a.speed * ai.thrust);
    if (state == DroneState::RandomMove && a.radiusLimit > 0) {
        // FUN_0014cf60 reflects the outward component beyond RadiusLimit.
        const V3 offset = furthestDroneOffset(a, a.home);
        const float distance = len(offset);
        if (distance > a.radiusLimit) {
            const V3 normal = mul(offset, 1.0f / distance);
            const float outward = dot(desired, normal);
            if (outward > 0) desired = sub(desired, mul(normal, 1.4f * outward));
        }
    }
    a.vel = add(a.vel, mul(sub(desired, mul(a.vel, 2.0f)), 2.0f * dt));
    enemyBodyMake(a);
    if (!droneBodyStep(a, a.vel)) {
        const float radius = std::min(a.radius, 1.5f);
        a.pos = slideMove(a.pos, mul(a.vel, dt), radius, radius + 0.1f);
        a.pos[1] = a.floorY + 0.25f;
    }
    if (allowFire && a.fireRate > 0 && a.shootRadius > 0) {
        a.fireTimer -= dt;
        if (std::hypot(to[0], to[2]) < a.shootRadius && a.fireTimer <= 0)
            fire(a, to, false), a.fireTimer = 1.0f / a.fireRate;
    }
}

void updatePropeller(Actor& a, Actor& ship) {
#if BENTLEY_PHYSICS
    const world::Entity* entity = entityOf(a);
    const agl::Level* render = world::Current().Render();
    if (!entity || !render || !g.phys.world) return;
    bphys::World& physics = *g.phys.world;
    for (const PropellerTrigger& trigger : a.propellerTriggers) {
        // FUN_0017dd5c composes the trigger with the spinner's animated matrix.
        // FUN_0017e0a0 installs a box phantom whose overlap applies damage without blocking movement.
        const Mat4& part = trigger.instance >= 0 ? render->instances[size_t(trigger.instance)].world : entity->world;
        const V3 center = posOf(part);
        const bphys::Transform pose = bphys::Transform{quatOf(part), {center[0], center[1], center[2]}} * trigger.offset;
        const bphys::BoxShape box(trigger.half, 0.05f);
        const bphys::Aabb bounds = box.aabb(pose, 0);
        const auto contacts = [&](const bphys::Body* body) {
            if (!body || !body->shape || !body->shape->convex() || !bounds.overlaps(body->aabb)) return false;
            bphys::ContactPoint contact;
            return bphys::closestPoint(static_cast<const bphys::ConvexShape&>(*body->shape), body->xf, box, pose, 0, contact);
        };
        if (const bphys::Body* body = physics.body(P().body); contacts(body)) {
            // FUN_001d26c8 supplies the trigger's forward direction. The ship applies the impulse at
            // each contact and gates the health loss with the same timer as the laser damage callback.
            const bphys::Vec3 direction = bphys::rotate(pose.r, {0, 0, 1});
            physics.applyLinearImpulse(body->id, direction * a.knockback);
            ship.vel = {body->linVel.x, 0, body->linVel.z};
            if (P().triggerHurt <= 0) {
                shipDamage(a.touchDamage, "environmental", "propeller");
                P().triggerHurt = 0.25f;
            }
        }
        for (auto& actor : g.actors) {
            Actor& drone = *actor;
            if (drone.kind != Kind::Drone || drone.dead || drone.dying >= 0 || !contacts(physics.body(drone.body))) continue;
            drone.health -= a.touchDamage;
            if (drone.health <= 0) enemyKilled(drone, true, "propeller");
        }
    }
#else
    (void)a;
    (void)ship;
#endif
}

// FUN_00148618 solves the linear attachment from the child's previous
// position and the parent's current origin. Constant rotation advances
// RotateDir per game second (FUN_0014cf60).
bool rideParent(Actor& a, V3 to, bool alive, float dt) {
    const world::Entity* parent = world::Current().Get(a.parentEntity);
    if (!parent) return false;
    const V3 origin = posOf(parent->world);
    if (a.orbits) {
        // FUN_0014cf60 advances phase at RotateDir radians per game second.
        // FUN_00148618 rotates the offset in world axes about the hull's translation.
        a.orbitPhase = droneAngle(std::fma(dt, a.orbitRate, a.orbitPhase));
        a.pos = add(origin, world::RotateY(a.orbitPhase).point(a.parentOffset));
        if (alive) a.yaw = blendDroneYaw(a.yaw, yawOf(to), a.turnSpeed);
    } else {
        if (alive && a.drone.state == DroneState::Follow) {
            updateDroneFollow(a, to, dt);
            a.yaw = blendDroneYaw(a.yaw, a.drone.targetYaw, a.turnSpeed);
        }
        V3 offset = sub(a.pos, origin);
        offset[1] = 0;
        const float distance = len(offset);
        if (distance > 0.01f)
            a.pos = add(origin, mul(offset, len(a.parentOffset) / distance));
    }
    return true;
}

// FUN_000293e0 sets the aim and fire flag. FUN_0014ac70 turns the
// weapon independently of the hull and suppresses fire across floors.
void updateAimedDroneWeapon(Actor& a, V3 to, float dt) {
    a.fireTimer -= dt;
    const float distance = len(to);
    if (distance <= 0.001f || distance >= a.shootRadius || std::fabs(to[1]) > 15.0f) return;
    a.gunRel = wrapPi(yawOf(to) - a.yaw);
    placeGun(a);
    if (a.fireRate > 0 && a.fireTimer <= 0) {
        fire(a, to, false);
        a.fireTimer = 1.0f / a.fireRate;
    }
}

void updateEnemy(Actor& a, float dt) {
    Actor* s = P().ship;
    const bool alive = s && g.mode == Mode::Play;
    const V3 to = alive ? sub(s->pos, a.pos) : V3{0, 0, 0};
    const float dist = std::hypot(to[0], to[2]);
    a.hurt = std::max(0.0f, a.hurt - dt);
#if BENTLEY_PHYSICS
    if (a.body != bphys::kNoBody) {
        a.age += dt;
        a.generatorExitFrames = std::max(0, a.generatorExitFrames - 1);
    }
#endif
    switch (a.kind) {
    case Kind::Drone:
        if (alive && std::fabs(to[1]) <= 15.0f) updateDrone(a, *s, dt);
        break;
    case Kind::Giant: {
        // FUN_0014afd8 skips the parent's weapon update for PreventShoot children.
        // FUN_0014a780 uses the separate protection flag to gate hull damage.
        bool preventShoot = false;
        bool shield = false;
        for (const auto& child : g.actors) {
            if (child->parentEntity != a.entity || child->dead ||
                (!child->preventShoot && !child->protectParent)) continue;
            // The original keeps the child attached until its destroy state finishes.
            if (child->dying >= 0) {
                const world::Entity* entity = entityOf(*child);
                if (!entity || !entity->lifetime || entity->lifetime->Finished()) continue;
            }
            preventShoot |= child->preventShoot;
            shield |= child->protectParent;
        }
        if (shield != a.shielded) {
            a.shielded = shield;
            if (hasState(a, shield ? "ShieldOn" : "ShieldOff")) lifetimeState(a, shield ? "ShieldOn" : "ShieldOff");
        }
        if (!alive) break;
        if (a.drone.state == DroneState::RandomMove) {
            updateDrone(a, *s, dt, false);
            if (!preventShoot) updateAimedDroneWeapon(a, sub(s->pos, a.pos), dt);
            break;
        }
        a.yaw = wrapPi(a.yaw + wrapPi(yawOf(to) - a.yaw) * std::min(1.0f, a.turnSpeed * 60.0f * dt));
        if (dist > a.radius + 6) {
            V3 next = add(a.pos, mul(norm(V3{to[0], 0, to[2]}), a.speed * 0.5f * dt));
            if (a.radiusLimit > 0 && flatDist(next, a.home) > a.radiusLimit) next = a.pos;
            a.pos = slideMove(a.pos, sub(next, a.pos), std::min(a.radius, 3.0f), 2.0f);
        }
        if (!preventShoot) {
            a.fireTimer -= dt;
            if (dist < a.shootRadius && a.fireRate > 0 && a.fireTimer <= 0)
                fireSpread(a, to), a.fireTimer = 1.0f / a.fireRate;
        }
        enemyBodyMake(a);
        keyframedBodyPlace(a);
        break;
    }
    case Kind::Gunship:
        if (a.parentEntity >= 0) {
            if (!rideParent(a, to, alive, dt)) break;
            // (FUN_0014afd8: no fire while a PreventShoot child of its own hangs on it: the centipede's segments)
            bool held = false;
            for (const auto& child : g.actors)
                held |= child->parentEntity == a.entity && !child->dead && child->preventShoot;
            if (!a.orbits && a.drone.state == DroneState::Follow) {
                if (alive && !held) updateAimedDroneWeapon(a, sub(s->pos, a.pos), dt);
                break;
            }
            a.fireTimer -= dt;
            if (alive && !held && dist < a.shootRadius && a.fireRate > 0 && a.fireTimer <= 0) {
                fire(a, V3{std::sin(a.yaw), 0, std::cos(a.yaw)}, false);
                a.fireTimer = 1.0f / a.fireRate;
            }
            break;
        }
        enemyBodyMake(a);
        if (!alive) break;
        a.fireTimer -= dt;
        if (dist < a.shootRadius && std::fabs(to[1]) <= 15.0f) {
            // FUN_0014ac70 changes the GunObject's basis and keeps both its pivot and the hull fixed.
            a.gunRel = wrapPi(yawOf(to) - a.yaw);
            placeGun(a);
            if (a.fireRate > 0 && a.fireTimer <= 0) {
                fire(a, to, false);
                a.fireTimer = 1.0f / a.fireRate;
            }
        }
        break;
    case Kind::Mine:
        if (a.life > 0 && (a.age += dt) > a.life) {
            removeActor(a);
            return;
        }
        enemyBodyMake(a);
        keyframedBodyPlace(a);
        break;
    case Kind::Key:
        // (a boss's key rides it until the boss leaves the world: FUN_00149894 lets it go)
        if (a.parentEntity >= 0) rideParent(a, to, false, dt);
        else a.yaw += dt * 1.5f;
        enemyBodyMake(a);
        keyframedBodyPlace(a);
        break;
    case Kind::Propeller:
        if (alive) updatePropeller(a, *s);
        break;
    case Kind::LaserDrone:
        updateLaserDrone(a, dt);
        break;
    case Kind::Barrier:
        return;   // updateFirewalls drives the field's individual rigid bodies.
    // (the gems, the switches, TankBarrier, SCEdgeAA: solid through their ColPart bodies, colPartBodies)
    default:
        break;
    }
    if (a.hitFlash > 0) a.hitFlash -= dt;
    if (a.kind != Kind::Propeller) placeActor(a);
#if BENTLEY_PHYSICS
    if (a.kind == Kind::Drone && g.phys.world) return;   // drone melee comes from the ship's body contact
#endif
    // touching the ship (a mine: its body in the ship's contact list, FUN_0013f930's mine branch (+0x290))
    const bool touching = a.kind == Kind::Mine && a.body != bphys::kNoBody
                              ? shipTouched(a)
                              : flatDist(a.pos, s->pos) < a.radius + 1.4f && std::fabs(a.pos[1] - s->pos[1]) < 4;
    if (alive && a.touchDamage > 0 && a.kind != Kind::Propeller && a.kind != Kind::LaserDrone && a.hurt <= 0 && touching) {
        const bool drone = a.kind == Kind::Drone;
        if (drone && P().meleeHurt > 0) return;
        if (drone) P().meleeHurt = 0.25f;
        ape::TraceCall("SC_Touch", "%s at (%.1f %.1f) from (%.1f %.1f) spawner %d", a.def.c_str(), a.pos[0], a.pos[2], a.home[0], a.home[2], a.spawner);
        shipDamage(a.touchDamage, "melee", a.kind == Kind::Mine ? "mine" : drone ? "drone" : "touch");
        if (a.kind == Kind::Mine) enemyKilled(a, false, "touch");
        else if (!drone) {
            a.hurt = 0.5f;
            // pushed back
            const V3 away = norm(V3{-to[0], 0, -to[2]});
            s->vel = add(s->vel, mul(away, -12));
        }
    }
}

// a player's shot reaching an enemy / a target (the direct hit, and each one inside a shell's blast): damage already
// scaled by the definition (impactScale / blastScale); none (a scale of 0) does nothing (vf160 is not called: RPCS3
// scC_crystal / scC_crystal2: Bentley's shots meet TankBarrier / SCEdgeAA through vf15c and never reach vf160, their
// def +0x114 is 0; the Panzer's blasts step TankBarrier through vf154 -> vf160 BLAST)
void shotDamage(Actor& e, const Actor& p, float damage) {
    (void)p;
    e.hitFlash = 0.15f;
    if (damage <= 0) return;
    if (e.kind == Kind::Target) {
        targetHit(e, "shot");
    } else if (e.shielded) {
        // (a giant behind its turrets' shield: no damage)
    } else {
        e.health -= damage;
        if (e.health <= 0) enemyKilled(e, true);
        else {
            lifetimeState(e, "damage");
        }
    }
}
bool shootableKind(const Actor& e) {
    return e.kind == Kind::Drone || e.kind == Kind::Gunship || e.kind == Kind::Barrier || e.kind == Kind::Gem || e.kind == Kind::Mine ||
           e.kind == Kind::Giant || e.kind == Kind::Target;
}
// a shot's hit into its lifetime (FUN_000ad588): "hitEntity" 1 when it hit an entity, the <Hash> "entityType" = the
// hit entity's def name (def +0x34); the projectile lifetimes' destroy plays its impact sound by it
// (.CrystalBarrier_Ricochet on a TankBarrier, .Impact_Switch, .Electrical_Dmg on a PropellerA, .LaserDrone_Hit)
void shotHitVars(Actor& p, const Actor* direct) {
    world::Entity* e = world::Current().Get(p.entity);
    if (!e || !e->lifetime) return;
    e->lifetime->vars.ints[ape::HashName("hitEntity")] = direct ? 1 : 0;
    if (direct) e->lifetime->vars.ints[ape::HashName("entityType")] = int32_t(ape::HashName(direct->def));
}
// FUN_000a90a8 runs the blast after the contact's impact damage.
// FUN_0009f568 queries the blast radius independently of the impact target.
void shellBurst(Actor& p, const Actor* direct) {
    ape::TraceCall("SC_Shell", "burst (%.1f %.1f %.1f) age %.3f @%d", p.pos[0], p.pos[1], p.pos[2], p.age, ape::Frame());
    for (auto& oe : g.actors) {
        Actor& e = *oe;
        if (e.dead || e.dying >= 0 || &e == &p || !shootableKind(e)) continue;
        // FUN_0009f568 uses the body's origin and the authored radius. The Panzer
        // projectiles set IgnoreHeight, so this test is in the XZ plane.
        V3 center = e.pos;
#if BENTLEY_PHYSICS
        if (g.phys.world)
            if (const bphys::Body* body = g.phys.world->body(e.body))
                center = {body->xf.t.x, body->xf.t.y, body->xf.t.z};
#endif
        const float d = flatDist(center, p.pos);
        if (d > p.blastRadius) continue;
        // vf154 (FUN_000a5018 / FUN_0014a210): Damage x (RadiusMax - d) / (RadiusMax - RadiusMin) past RadiusMin, x the
        // target's BlastDamageScalar
        const float falloff = p.blastRadiusMin < d && p.blastRadiusMin < p.blastRadius ? (p.blastRadius - d) / (p.blastRadius - p.blastRadiusMin) : 1.0f;
        shotDamage(e, p, p.blastDamage * falloff * e.blastScale);
    }
    p.vel = {0, 0, 0};
    p.gravity = 0;
    if (hasState(p, "destroy")) {
        shotHitVars(p, direct);
        lifetimeState(p, "destroy");
        p.dying = 1.0f;
    } else {
        removeActor(p);
    }
}

bool shotWall(const Actor& shot, V3 from, V3 to, bool launching, float& fraction, V3& normal, float& restitution, Actor*& struck) {
    constexpr uint32_t projectileLayer = 6;
#if BENTLEY_PHYSICS
    if (shot.reflectAlways && g.phys.world && g.phys.speederProjectile) {
        // Every ReflectAlways Speeder projectile names this sphere in its definition.
        const auto& shape = static_cast<const bphys::ConvexShape&>(*g.phys.speederProjectile);
        bphys::Transform start;
        start.t = {from[0], from[1], from[2]};
        bphys::CastHit hit;
        const bphys::Vec3 end{to[0], to[1], to[2]};
        // A shot that starts across a face can leave that overlap on its launch step.
        // Speeder's Havok TOI callback reports a quarter of its 0.1 m allowed penetration.
        constexpr float contactDepth = -0.025f;
        if (!g.phys.world->linearCast(shape, start, end, hit, projectileLayer, P().body, contactDepth, launching) ||
            std::fabs(hit.normal.y) > 0.7f || bphys::dot(end - start.t, hit.normal) >= 0.0f)
            return false;
        fraction = hit.fraction;
        normal = {hit.normal.x, hit.normal.y, hit.normal.z};
        const bphys::Body& body = *g.phys.world->body(hit.body);
        if (auto* actor = static_cast<Actor*>(body.userData); actor && !actor->colParts.empty() && shootableKind(*actor)) struck = actor;
        float surfaceRestitution = body.material.restitution;
        if (body.shape->type == bphys::ShapeType::Mesh) {
            const auto& mesh = static_cast<const bphys::MeshShape&>(*body.shape);
            if (hit.shapeKey < mesh.triMaterial.size()) {
                const uint16_t material = mesh.triMaterial[hit.shapeKey];
                if (material < mesh.materials.size()) surfaceRestitution = mesh.materials[material].restitution;
            }
        }
        const float combined = std::sqrt(g.phys.speederProjectileRestitution * surfaceRestitution);
        restitution = std::min(std::floor(combined * 128.0f), 255.0f) / 128.0f;
        return true;
    }
#endif
    (void)launching;
    (void)restitution;
    // The shell still tests walls at launch height.
    const float height = shot.reflectAlways ? 0.0f : 0.75f;
    from[1] = (shot.gravity > 0 ? shot.landY : from[1]) + height;
    to[1] = (shot.gravity > 0 ? shot.landY : to[1]) + height;
#if BENTLEY_PHYSICS
    // the projectile's own body: the COLSTATIC_Projectile* sphere its definition names (colObjName), swept along the
    // step (the original's projectile is that Havok body; FUN_000ad888 takes its contacts). ad888 lets it pass: its
    // shooter's bodies, the entities of its team (the projectile's +0x25c is a bit of the target's flags +0xc0: every
    // SystemCrackerDrone, the enemies' class, carries 0x200 and their rounds team 9 -- RPCS3 scT_bodies; ents.py) and, for
    // a definition with IgnorePickups (bit 17 of its flags +0x174: every SC projectile), the pickups (ItemCollect, 0x40).
    // An enemy's round meets the ships (team 9 hurts only flag 0x100: the ships' 0x103) and stops at any other body.
    const_cast<Actor&>(shot).shipStruck = -1;
    if ((shot.kind == Kind::Shot || shot.kind == Kind::EnemyShot) && g.phys.world && g.phys.bodies != 0)
        if (const world::EntityDef* d = defOf(shot.def)) {
            const auto shape = g.phys.projectileShapes.find(attr(d->node, "colObjName"));
            if (shape != g.phys.projectileShapes.end()) {
                bphys::Transform start;
                start.t = {from[0], from[1], from[2]};
                bphys::CastHit hit;
                const int shooter = shot.shooterEntity;
                const uint32_t team = shot.shooterClass;
                const bool ignorePickups = iattr(d->node, "IgnorePickups", 0) != 0;
                const auto accept = [&](const bphys::Body& b) {
                    const auto* actor = static_cast<const Actor*>(b.userData);
                    if (!actor) return true;
                    if (shooter >= 0 && actor->entity == shooter) return false;
                    if (ignorePickups && actor->kind == Kind::Pickup) return false;
                    const world::EntityDef* ad = team ? defOf(actor->def) : nullptr;
                    return !(ad && ad->node.NameHash() == team && actor->kind != Kind::Ship);
                };
                const bool enemy = shot.kind == Kind::EnemyShot;
                if (!g.phys.world->linearCast(static_cast<const bphys::ConvexShape&>(*shape->second), start, {to[0], to[1], to[2]}, hit,
                                              projectileLayer, enemy ? bphys::kNoBody : P().body, 0, false, accept) ||
                    std::fabs(hit.normal.y) > 0.7f)
                    return false;
                fraction = hit.fraction;
                normal = {hit.normal.x, hit.normal.y, hit.normal.z};
                for (size_t i = 0; i < g.players.size(); ++i)
                    if (hit.body == g.players[i].body) const_cast<Actor&>(shot).shipStruck = int(i);
                auto* actor = static_cast<Actor*>(g.phys.world->body(hit.body)->userData);
                if (actor && !actor->colParts.empty() && (enemy || shootableKind(*actor))) struck = actor;
                static const bool hitDbg = std::getenv("BENTLEY_SC_HIT_DEBUG") != nullptr;
                if (hitDbg)
                    ape::TraceCall("SC_ShotWall", "%s %s at %.3f n (%.2f %.2f %.2f) @%d", shot.def.c_str(), g.phys.world->body(hit.body)->name.c_str(),
                                   hit.fraction, hit.normal.x, hit.normal.y, hit.normal.z, ape::Frame());
                return true;
            }
        }
#endif
    return rayWall(from, to, &fraction, &normal, projectileLayer, &struck);
}

#if BENTLEY_PHYSICS
Actor* shotFirewall(const Actor& shot, V3 from, V3 to, float& fraction) {
    if (!g.phys.world) return nullptr;
    const world::EntityDef* definition = defOf(shot.def);
    if (!definition) return nullptr;
    const auto shape = g.phys.projectileShapes.find(attr(definition->node, "colObjName"));
    if (shape == g.phys.projectileShapes.end()) return nullptr;
    const auto& projectile = static_cast<const bphys::ConvexShape&>(*shape->second);
    bphys::Transform start{{}, {from[0], from[1], from[2]}};
    const bphys::Vec3 delta{to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    Actor* hit = nullptr;
    for (const Spawner& sp : g.spawners)
        for (Actor* link : sp.firewallLinks) {
            if (link->dying >= 0 || link->dead) continue;
            const bphys::Body* body = g.phys.world->body(link->body);
            if (!body) continue;
            bphys::ContactPoint contact;
            float time = fraction;
            if (bphys::linearCastConvex(projectile, start, delta, static_cast<const bphys::ConvexShape&>(*body->shape),
                                       body->xf, 0, time, contact) && time <= fraction) {
                fraction = time;
                hit = link;
            }
        }
    return hit;
}

#endif

void updateShots(float dt) {
    for (auto& up : g.actors) {
        Actor& p = *up;
        if (p.dead || (p.kind != Kind::Shot && p.kind != Kind::EnemyShot)) continue;
        if (!world::Current().Runs(p.entity)) continue;   // (held by a freeze screen: GameApp state 8)
        ForPlayer shooter(p.kind == Kind::Shot && size_t(p.owner) < g.players.size() ? size_t(p.owner) : g.cur);
        if (p.dying >= 0) {   // (a shell's burst playing)
            if ((p.dying -= dt) < 0) removeActor(p);
            continue;
        }
        p.age += dt;
        if (p.life >= 0 && p.age >= p.life) {
            removeActor(p);
            continue;
        }
        if (p.lifeSpawnPending)
            if (world::Entity* e = entityOf(p); e && e->lifetime) lifetimeState(p, "spawn"), p.lifeSpawnPending = false;
        if (p.reflectAlways) p.yaw = yawOf(p.vel);
        if (p.gravity > 0) p.vel[1] -= p.gravity * dt;
        const V3 from = p.pos;
        V3 to = add(p.pos, mul(p.vel, dt));
        bool landed = false;
        if (p.gravity > 0 && p.vel[1] < 0 && to[1] <= p.landY) {
            // back down to its launch height: where on this step
            const float f = (from[1] - p.landY) / std::max(1e-4f, from[1] - to[1]);
            to = add(from, mul(sub(to, from), std::clamp(f, 0.0f, 1.0f)));
            landed = true;
        }
        float frac = 1;
        V3 normal{};
        float restitution = -1;
        // (an entity's ColPart body the shot reached: the projectile's body meets it, FUN_000ad888)
        Actor* struck = nullptr;
        const bool wall = shotWall(p, from, to, p.age <= dt, frac, normal, restitution, struck);
        const Actor* direct = nullptr;
#if BENTLEY_PHYSICS
        Actor* firewall = nullptr;
        if (p.kind == Kind::EnemyShot) direct = struck;
        else firewall = shotFirewall(p, from, to, frac);
#endif
        p.pos = add(from, mul(sub(to, from), frac));
        bool hit = wall || landed || direct;
        if (p.kind == Kind::Shot) {
            for (auto& oe : g.actors) {
                Actor& e = *oe;
                if (e.dead || e.dying >= 0 || &e == &p || !shootableKind(e)) continue;
                if (&e == struck || !e.colParts.empty()) continue;   // (reached through its bodies)
#if BENTLEY_PHYSICS
                if (e.kind == Kind::Barrier && e.body != bphys::kNoBody) continue;
#endif
                if (std::fabs(e.pos[1] - (p.gravity > 0 ? p.landY : p.pos[1])) > 4) continue;
                // swept test on the segment from -> p.pos
                const V3 seg = sub(p.pos, from);
                const float l2 = dot(seg, seg);
                float t = l2 > 0 ? std::clamp(dot(sub(e.pos, from), seg) / l2, 0.0f, 1.0f) : 0;
                const V3 c = add(from, mul(seg, t));
                if (flatDist(c, e.pos) > e.radius + p.radius) continue;
                // (a shielded giant gives way to its turret when the shot reaches that too: they sit on its hull)
                if (e.shielded) {
                    bool turret = false;
                    for (const auto& ot : g.actors)
                        if (ot->parentEntity == e.entity && !ot->dead && ot->dying < 0) {
                            const float tt = l2 > 0 ? std::clamp(dot(sub(ot->pos, from), seg) / l2, 0.0f, 1.0f) : 0;
                            if (flatDist(add(from, mul(seg, tt)), ot->pos) <= ot->radius + p.radius) turret = true;
                        }
                    if (turret) continue;
                }
                static const bool hitDbg = std::getenv("BENTLEY_SC_HIT_DEBUG") != nullptr;
                if (hitDbg) ape::TraceCall("SC_Hit", "%s health %.1f shielded %d @%d", e.def.c_str(), e.health, int(e.shielded), ape::Frame());
                shotDamage(e, p, p.damage * e.impactScale);
                direct = &e;
                hit = true;
                break;
            }
#if BENTLEY_PHYSICS
            if (!direct && firewall) {
                if (std::getenv("BENTLEY_SC_HIT_DEBUG"))
                    ape::TraceCall("SC_Hit", "%s health %.1f shielded 0 @%d", firewall->def.c_str(), firewall->health, ape::Frame());
                shotDamage(*firewall, p, p.damage * firewall->impactScale);
                direct = firewall;
                hit = true;
            }
#endif
            if (!direct && struck) {
                shotDamage(*struck, p, p.damage * struck->impactScale);
                direct = struck;
            }
        } else if (direct) {
            if (std::getenv("BENTLEY_SC_HIT_DEBUG"))
                ape::TraceCall(direct->kind == Kind::Gem ? "SC_GemShot" : "SC_CrystalShot", "%s %s (%.4f %.4f %.4f) @%d",
                               p.def.c_str(), direct->name.c_str(), p.pos[0], p.pos[1], p.pos[2], ape::Frame());
        } else if (g.mode == Mode::Play) {
            // (an enemy's shot: the ship body its sweep met)
            if (p.shipStruck >= 0) {
                ForPlayer scope(size_t(p.shipStruck));
                shipDamage(p.damage, "projectile", "shot");
                hit = true;
            }
        }
        if (wall && p.reflectAlways && !direct && p.kind == Kind::Shot) {
            const float approach = -dot(p.vel, normal);
            // FUN_00867c74 uses a frictionless TOI response for the rest of this physics step.
            // FUN_000ad888 queues the full reflection for the next update.
            if (restitution >= 0) {
                const V3 tangent = add(p.vel, mul(normal, approach));
                const float separating = restitution * approach + 0.1f + 0.2f * len(tangent);
                p.pos = add(p.pos, mul(add(tangent, mul(normal, separating)), dt * (1.0f - frac)));
            } else {
                for (size_t axis = 0; axis < p.pos.size(); ++axis)
                    p.pos[axis] = std::nextafter(p.pos[axis], from[axis]);
            }
            p.vel = add(p.vel, mul(normal, 2.0f * approach));
            // FUN_000a90a8's reflect state applies the new velocity.
            // FUN_000ae8c8 updates the model pose on the next flight update.
            shotHitVars(p, nullptr);
            lifetimeState(p, "reflect");
            ape::TraceCall("SC_Ricochet", "%s (%.2f %.2f %.2f) vel (%.2f %.2f %.2f) age %.3f @%d", p.name.c_str(),
                           p.pos[0], p.pos[1], p.pos[2], p.vel[0], p.vel[1], p.vel[2], p.age, ape::Frame());
        } else if (hit && p.blastRadius > 0) shellBurst(p, direct);
        else if (hit && p.kind == Kind::Shot && hasState(p, "destroy")) {
            // (the player's shot: its lifetime's destroy, SystemCracker_Projectile_Lifetime: hidden, SpaceShipImpactA's
            // burst at it, the impact sound by what it hit; held where it hit while that plays, as a shell's)
            placeActor(p);
            p.vel = {0, 0, 0};
            shotHitVars(p, direct);
            lifetimeState(p, "destroy");
            p.dying = 1.0f;
        } else if (hit) removeActor(p);
        else placeActor(p);
    }
}

void keypadState(const char* state) {
    for (const auto& actor : g.actors)
        if (!actor->dead && actor->def == "SystemCrackerKeypad") lifetimeState(*actor, state);
}

bool touchesPickup(const Actor& pickup) {
#if BENTLEY_PHYSICS
    // ItemCollect's contact callback (vf178, FUN_001b5508) runs when a contact point with its body is added -- inside the
    // collision tolerance, before the bodies touch -- and latches the toucher (vf14c, FUN_001b9ce8); FUN_001b8ab8
    // collects on the next item update. RPCS3 hp-audit8 ref/runs/scC_mask2: the latch with the ship's capsule 0.084 m
    // short of DigitalSlyMaskB's box. Ours: the pickup's body in the ship's contact report (the contact itself disabled:
    // scContactDisable).
    if (pickup.body != bphys::kNoBody) return shipTouched(pickup);
    const bphys::Body* ship = g.phys.world ? g.phys.world->body(P().body) : nullptr;
    if (ship && pickup.pickupCollider) {
        const bphys::BodyCinfo& collider = *pickup.pickupCollider;
        const bphys::Shape& shape = *collider.shape;
        const bphys::Transform pose = pickupPose(pickup);
        if (!ship->aabb.overlaps(shape.aabb(pose, 0))) return false;
        const auto& hull = static_cast<const bphys::ConvexShape&>(*ship->shape);
        bphys::ContactPoint contact;
        if (shape.convex())
            return bphys::closestPoint(hull, ship->xf, static_cast<const bphys::ConvexShape&>(shape), pose, 0, contact);

        const auto& mesh = static_cast<const bphys::MeshShape&>(shape);
        const bphys::Transform localShip = pose.inverse() * ship->xf;
        bool overlaps = false;
        mesh.query(hull.aabb(localShip, mesh.radius), [&](uint32_t triangle) {
            if (!overlaps) overlaps = bphys::closestPoint(hull, localShip, mesh.triangle(triangle), {}, 0, contact);
        });
        return overlaps;
    }
#endif
    // Fall back to FUN_001b7360's direct-collection distance when collision data is unavailable.
    const V3 delta = sub(pickup.pos, P().ship->pos);
    const float safetyDistance = s_pickupSafetyDist->f;
    return dot(delta, delta) <= safetyDistance * safetyDistance;
}

void updatePickups(float dt) {
    if (!P().ship || g.mode != Mode::Play) return;
    for (auto& up : g.actors) {
        Actor& p = *up;
        if (p.dead) continue;
        if (p.kind == Kind::Pickup) {
            if (p.dying >= 0) {
                const world::Entity* e = entityOf(p);
                if (!e || !e->lifetime || e->lifetime->Finished()) removeActor(p);
                continue;
            }
            p.age += dt;
            if (p.life > 0 && p.age > p.life) {
                removeActor(p);
                continue;
            }
            if (p.gravity > 0) {
                p.pos = add(p.pos, mul(p.vel, dt));
                p.pos[1] -= 0.5f * p.gravity * dt * dt;
                p.vel[1] -= p.gravity * dt;
                if (p.vel[1] <= 0 && p.pos[1] <= p.landY) {
                    p.pos[1] = p.landY;
                    p.gravity = 0;
                    p.vel = {};
                }
            }
            p.yaw += dt * (p.def == "HealthDynamic" ? p.spin : 2.0f);
            placeActor(p);
#if BENTLEY_PHYSICS
            // Dropped health spins with the throw. Placed pickups animate their models over a fixed collider.
            if (p.spin != 0 && p.pickupCollider) p.pickupRotation = quatOf(entityOf(p)->base);
            // (its body with it: the thrown HealthDynamic)
            if (p.body != bphys::kNoBody && g.phys.world)
                if (const bphys::Body* body = g.phys.world->body(p.body)) {
                    const bphys::Transform pose = pickupPose(p);
                    const bphys::Quat& q = body->xf.r;
                    if (!(body->xf.t == pose.t) || q.x != pose.r.x || q.y != pose.r.y || q.z != pose.r.z || q.w != pose.r.w)
                        g.phys.world->setTransform(p.body, pose);
                }
#endif
            // (whichever player's ship touches it first, in slot order)
            if (p.age >= p.noCollectTime)
                for (size_t i = 0; i < g.players.size(); ++i) {
                    ForPlayer scope(i);
                    if (P().ship && touchesPickup(p)) {
                        pickUp(p);
                        break;
                    }
                }
        } else if (p.kind == Kind::Key) {
            for (size_t i = 0; i < g.players.size() && p.kind == Kind::Key; ++i) {
            ForPlayer scope(i);
            if (!P().ship || P().ship->keyAnchor < 0 || P().hasKey) continue;
            // FUN_0013f930: a carriable (+0x28c) enemy-class entity in the ship's contact list, on no parent and not
            // carried, while the ship carries none (+0x520) and has its anchor: picked up (0x13fc6c)
            const bool touching = p.parentEntity >= 0 ? false : p.body != bphys::kNoBody ? shipTouched(p)
                                                          : flatDist(p.pos, P().ship->pos) < p.radius + 1.4f && std::fabs(p.pos[1] - P().ship->pos[1]) < 4;
            if (touching) {
                // the key docks on the ship (AllowAttach Static_KeyAnchor): "OnKey" to the level's SystemCracker group
                P().hasKey = true;
                P().keyEntity = p.entity;
                const world::EntityDef* def = defOf(p.def);
                P().keyLift = p.radius - fattr(def ? def->node : ape::XmbNode{}, "height", 1.0f);
                addScore(p.score, p.def.c_str());
                lifetimeState(p, "OnPickup");   // (SystemCrackerKey_Lifetime: .DataKeyGrab)
                // FUN_0013f930 broadcasts OnKey to the SystemCracker components.
                keypadState("OnKey");
                ape::TraceCall("SC_KeyPickup", "%s @%d", p.name.c_str(), ape::Frame());
                p.kind = Kind::Prop;
            }
            }
        }
    }
    // (each carried key on its ship's tether)
    for (size_t i = 0; i < g.players.size(); ++i) {
    ForPlayer scope(i);
    if (!P().ship) continue;
    const Actor& ship = *P().ship;
    if (!P().hasKey || ship.keyAnchor < 0) continue;
    world::World& w = world::Current();
    world::Entity* key = w.Get(P().keyEntity);
    const world::Entity* hull = entityOf(ship);
    if (!key || !hull) continue;
    // FUN_0013d6a0 copies the current anchor's basis. Project the spring
    // endpoint behind the anchor when it crosses the gun's forward plane.
    Mat4 pose = hull->world * hull->parts[size_t(ship.keyAnchor)].local;
    const V3 forward = colOf(pose, 2);
    const float ahead = std::max(0.0f, dot(sub(ship.keySpringPos, posOf(pose)), forward));
    const V3 position = sub(ship.keySpringPos, mul(forward, ahead));
    pose.at(0, 3) = position[0];
    pose.at(1, 3) = ship.pos[1] + P().keyLift;
    pose.at(2, 3) = position[2];
    w.SetTransform(*key, pose);
    // (its body with it: vf54 places the carried key's keyframed body where the tether put the entity)
    for (const auto& o : g.actors)
        if (o->entity == P().keyEntity && !o->dead) {
            o->pos = posOf(pose);
            keyframedBodyPlace(*o);
        }
    }
}

bool keypadAccepts(const TriggerVol& keypad, const std::string& keyName) {
    const uint32_t name = ape::HashName(keyName);
    for (ape::XmbNode event = keypad.keyEvents; event; event = event.NextSibling("Event"))
        if (ape::HashName(attr(event, "Name")) == name) return true;
    return false;
}

void swapVehicleHere();
// the current player's ship against the triggers (each player's own contacts: P().inTrigger)
void updatePlayerTriggers() {
    if (!P().ship || g.mode != Mode::Play) return;
    P().inTrigger.resize(g.phys.triggers.size());
    for (size_t ti = 0; ti < g.phys.triggers.size(); ++ti) {
        TriggerVol& t = g.phys.triggers[ti];
        // the trigger's phantom against the ship's own body (its capsule): the original's enter callback is the ship's
        // contact with the phantom (Sly 4 FUN_0018e384, the ship's vfunc that lists the trigger at +0xfc and picks the
        // keypad's NoKey / NoSpaceship state). (a 1 m sphere 1 m above the body's origin stood in for it, and
        // missed the low TriggerKeyError boxes over the keys (0.65 m above SC01's floor): no "switch ship" cue there)
        const bool in = insideTrigger(t, P().ship->pos, kShipCapsuleRadius, kShipCapsuleBottom, kShipCapsuleTop);
        const bool entered = in && !P().inTrigger[ti];
        P().inTrigger[ti] = in;
        // allPlayersEnter (SC09Multi's "(2P)" goals, Alter Ego's portals): the trigger holds every player's ship now
        if (entered) {
            bool all = true;
            for (const Player& pl : g.players) all = all && pl.ship && ti < pl.inTrigger.size() && pl.inTrigger[ti];
            if (all) goalEvent("allPlayersEnter", t.name);
        }
        bool insertKey = false;
        if (t.keyEvents && t.activated) continue;
        if (t.keyEvents && P().hasKey && P().ship->keyAnchor >= 0) {
            const world::Entity* key = world::Current().Get(P().keyEntity);
            // SystemCrackerKey's Havok capsule spans y = 1.3 to 4 above the carried pose.
            // FUN_0014be80 looks for the key's placed name in the trigger's OnEnter events.
            insertKey = key && key->def &&
                        insideTrigger(t, posOf(key->world), fattr(key->def->node, "radius", 2.0f), 1.3f, 4.0f) &&
                        keypadAccepts(t, key->name);
        }
        // FUN_00145880 selects NoSpaceship for ships without AllowAttach when the keypad defines it.
        // Key insertion comes from the key's own contact.
        if (insertKey || (entered && (!t.keyEvents || !P().hasKey))) {
            ++t.enters;
            ape::TraceCall("SC_TriggerEnter", "%s @%d", t.name.c_str(), ape::Frame());
            const bool wrongVehicle = t.hasNoSpaceship && P().ship->keyAnchor < 0 && !P().hasKey;
            const bool rejected = wrongVehicle || (t.keyEvents && !insertKey);
            // FUN_001d6f28 gates the lifetime after its first accepted activation.
            // Rejection feedback runs in the filter first. Unfiltered triggers still notify goals on overlap.
            if (!rejected && t.activated && t.def && t.def->triggerOnce) {
                bool filterEntities;
                t.def->node.GetBool(ape::HashName("FilterEntities"), &filterEntities, false);
                if (!filterEntities) goalEvent("triggerEnter", t.name);
                continue;
            }
            // (the garages' triggers, TriggerTank / TriggerSpeeder / TriggerSpaceship: their lifetimes SetPlayerAsTank /
            // Speeder / Spaceship switch the entering player's vehicle with h_df62e746 by its playerIndex, Action)
            std::string state = "OnEnter";
            if (wrongVehicle) state = "NoSpaceship";
            else if (rejected) state = "NoKey";
            if (t.def && !t.def->lifetime.empty()) {
                std::map<uint32_t, int> params{{ape::HashName("This"), t.entity}, {ape::HashName("ThisTrigger"), t.entity},
                                               {ape::HashName("LocalMatrix"), t.entity}};
                // its playerIndex (FUN_0021fb38, a TriggerFX's entry): 1 for player 1's controllable, 2 for player 2's,
                // 0 when there is no second player
                const std::map<uint32_t, int> ints{{ape::HashName("playerIndex"), multiPlayer() ? int(g.cur) + 1 : 0}};
                if (!Director_Def(t.def->lifetime).FirstChild("state")) state.clear();
                bool hasState = false;
                for (ape::XmbNode st = Director_Def(t.def->lifetime).FirstChild("state"); st; st = st.NextSibling("state"))
                    if (ape::HashName(attr(st, "Name")) == ape::HashName(state)) hasState = true;
                // (fire-and-forget: every entry started another instance that never ended, and kept the objects it
                // spawned: a warp's 26 glows / discs / ripples per use)
                if (hasState) Director_Start(t.def->lifetime, state, nullptr, &params, nullptr, Director_OneShotFlag, &ints);
            }
            if (insertKey) {
                ape::TraceCall("SC_KeyInserted", "%s @%d", t.name.c_str(), ape::Frame());
                const int key = P().keyEntity;
                P().hasKey = false;
                P().keyEntity = -1;
                keypadState("OnKeyDropped");
                world::World& w = world::Current();
                if (world::Entity* entity = w.Get(key); entity && entity->lifetime)
                    entity->lifetime->ChangeState("OnKeyDropped");
                w.Remove(key);
            }
            if (!rejected) {
                t.activated = true;
                goalEvent("triggerEnter", t.name);
            }
        }
    }
}

void updateTriggers() {
    for (size_t i = 0; i < g.players.size(); ++i) {
        ForPlayer scope(i);
        updatePlayerTriggers();
    }
}

Mat4 beamMatrix(V3 a, V3 b) {
    const V3 d = sub(b, a);
    const float l = std::max(0.01f, std::hypot(d[0], d[2]));
    Mat4 m = placeAt(mul(add(a, b), 0.5f), yawOf(d));
    for (int r = 0; r < 3; ++r) m.at(r, 2) *= l;   // the beam's geometry is one unit long along z
    return m;
}
void laserStartPoints(Laser& L);
void laserEnable(Laser& L, bool on, bool force);
void showLasers() {
    world::World& w = world::Current();
    for (Laser& L : g.lasers) {
        if (L.type == Laser::Type::Field) {
            // the outline (OutlineGeomDef) along the field's spline, a beam per Bezier third
            if (L.outlineEntities.empty()) {
                const size_t n = L.outline.size();
                for (size_t i = 0; i < n; i += 4) {
                    const size_t j = i + 4 < n ? i + 4 : 0;   // (closed: the last piece back to the start)
                    if (len(sub(L.outline[j], L.outline[i])) < 0.05f) continue;
                    if (world::Entity* e = w.SpawnGeom(L.geom, beamMatrix(L.outline[i], L.outline[j]))) L.outlineEntities.push_back(e->id);
                }
            }
            for (int id : L.outlineEntities)
                if (world::Entity* e = w.Get(id)) w.SetVisible(*e, L.on);
            continue;
        }
        if (L.entity < 0)
            if (world::Entity* e = w.SpawnGeom(L.geom, beamMatrix(L.a, L.b))) L.entity = e->id;
        if (!L.pointsStarted) laserStartPoints(L);
        if (!L.started) laserEnable(L, L.on, true);
    }
}
// the ends' scripts (FUN_002b2100, at the laser's setup): an instance of the script, updated once (FUN_0039bad8 1/60 s:
// its start state's time-0 SpawnObjects), the "enable" event, then its "This" object (the end's STATICParticle_LaserCPoint
// for LaserBCPoint; the sparks, bolts, STATICLIGHT_LaserCBolts and STATIC_LaserCGlow attached to it) put at the end
void laserPlacePoints(Laser& L) {
    world::World& w = world::Current();
    for (int k = 0; k < 2; ++k)
        if (world::Entity* e = w.Get(L.pointThis[k])) w.SetTransform(*e, world::Translate(k ? L.b : L.a));
}
void laserStartPoints(Laser& L) {
    static ape::TuneRef s_pt1("Entity.Laser.DefaultDirScriptPt1"), s_pt2("Entity.Laser.DefaultDirScriptPt2");
    L.pointsStarted = true;
    for (int k = 0; k < 2; ++k) {
        std::string name = L.pointScript[k];
        if (name.empty()) name = (k ? s_pt2 : s_pt1)->s;
        if (name.empty() || !Director_Def(name)) continue;
        Director* d = Director_Start(name);
        if (!d) continue;
        d->Update(1.0f / 60);
        d->Event("enable");
        L.pointThis[k] = d->Object("This");
        if (L.pointThis[k] >= 0) L.pointObjects[k].push_back(L.pointThis[k]);
        for (const auto& [h, id] : d->objects)
            if (id >= 0 && id != L.pointThis[k]) L.pointObjects[k].push_back(id);
        if (std::getenv("BENTLEY_SC_SPLINE_DEBUG"))
            ape::Log("laser %s end %d: %s This %d, %zu objects", L.name.c_str(), k, name.c_str(), L.pointThis[k], L.pointObjects[k].size());
    }
    laserPlacePoints(L);
}
// the beam and its ends shown (the geometry: vf28 on +0x120; the ends: on each script's "This", ours on every object of
// the script: the attached light would stay lit otherwise)
void laserShow(Laser& L) {
    world::World& w = world::Current();
    if (world::Entity* e = w.Get(L.entity)) w.SetVisible(*e, L.visible);
    for (int k = 0; k < 2; ++k)
        for (int id : L.pointObjects[k])
            if (world::Entity* e = w.Get(id)) w.SetVisible(*e, L.visible || L.alwaysShow);
}
// FUN_002b1668 (EnableLaser: FUN_002b1b14 for a group, param_4 0): a Flicker laser whose state changes goes dark, waits
// Entity.Laser.FlickerDelayTimeMax (0.67 s), then flickers for FlickerTimeMax (2 s) and settles (FUN_002b46d8); the
// others are shown / hidden at once
void laserSound(Laser& L) {
    if (L.sound.empty()) return;
    const V3 mid = mul(add(L.a, L.b), 0.5f);
    L.soundHandle = snd::SoundMgr_Play(L.sound.c_str(), mid.data());
}
void laserEnable(Laser& L, bool on, bool force) {
    if (!force && L.started && L.on == on) return;
    const bool changed = !L.started ? on : L.on != on;   // (a new slot starts disabled: +0x144 bit 27 clear)
    L.started = true;
    L.on = on;
    if (L.type == Laser::Type::Field) return;
    if (L.flicker) {
        if (changed) {
            // (FUN_002b1668: the laser's sound stops; the flicker's end starts it again, FUN_002b46d8)
            snd::SoundMgr_Stop(L.soundHandle, true), L.soundHandle = 0;
            static ape::TuneRef s_delay("Entity.Laser.FlickerDelayTimeMax"), s_time("Entity.Laser.FlickerTimeMax");
            L.flickDelay = s_delay->f, L.flickTime = s_time->f, L.flickToggle = 0;
            L.visible = false;
        }
    } else {
        L.visible = on;
        // (FUN_002b1668: the sound restarted at the laser, ~Laser_Arm's arming buzz, when it is on)
        snd::SoundMgr_Stop(L.soundHandle, true), L.soundHandle = 0;
        if (on) laserSound(L);
    }
    laserShow(L);
}
void enableLasers(const std::string& group, bool on) {
    for (Laser& L : g.lasers)
        if (L.group == group || L.name == group) {
            if (L.type == Laser::Type::Field) {
                L.on = on;
                showLasers();
            } else {
                laserEnable(L, on, false);
            }
        }
}
// EnableCollision worldRB (the action FUN_00045174 / FUN_000452f0): the level's rigid body by that name
// (FUN_0026c48c over the level's physics) leaves the world when Enable is 0 and it is in one (FUN_007128b8, the
// removal), and is added back when Enable is 1 and it is out (FUN_00711b98). Stage M's COL_PortalGateM01 (the key's
// gate) and COL_DockingGateM01, stage N's side gates and stage S's laser gates are such bodies: the lasers
// (EnableLaser) are only their look.
bool enableLevelBody(const std::string& name, bool on) {
#if BENTLEY_PHYSICS
    if (!g.phys.world) return false;
    const auto it = g.phys.levelBodies.find(ape::HashName(name));
    if (it == g.phys.levelBodies.end()) return false;
    for (auto& [id, cinfo] : it->second) {
        if (!on && id != bphys::kNoBody) {
            g.phys.world->removeBody(id);
            id = bphys::kNoBody;
        } else if (on && id == bphys::kNoBody) {
            id = g.phys.world->addBody(cinfo);
        }
    }
    return true;
#else
    (void)name, (void)on;
    return false;
#endif
}
// FUN_002b46d8's flicker: after the delay the beam toggles every FlickerMinToggleTime .. FlickerMaxToggleTime (0.2 ..
// 0.5 s, the game's RNG) until the flicker time is over, then shows its enabled state
void laserFlicker(Laser& L, float dt) {
    if (!L.flicker || L.flickTime <= 0) return;
    L.flickDelay -= dt;
    if (L.flickDelay > 0) return;
    L.flickDelay = 0;
    L.flickTime -= dt;
    L.flickToggle -= dt;
    if (L.flickTime <= 0) {
        L.flickTime = L.flickToggle = 0;
        L.visible = L.on;
        snd::SoundMgr_Stop(L.soundHandle, true), L.soundHandle = 0;
        if (L.on) laserSound(L);
        laserShow(L);
    } else if (L.flickToggle <= 0) {
        static ape::TuneRef s_min("Entity.Laser.FlickerMinToggleTime"), s_max("Entity.Laser.FlickerMaxToggleTime");
        L.flickToggle = (s_max->f - s_min->f) * ape::GameRng().Unit() + s_min->f;
        L.visible = !L.visible;
        laserShow(L);
    }
}
void updateLasers(float dt) {
    if (!P().ship) return;
    for (Laser& L : g.lasers) {
        L.hurt = std::max(0.0f, L.hurt - dt);
        laserFlicker(L, dt);
        // the moving ones ride their splines (their points move while switched off too), their ends' scripts with them
        if (L.type == Laser::Type::Spline || L.type == Laser::Type::Anchor) {
            if (L.type == Laser::Type::Spline) L.r1.step(dt), L.a = L.r1.pos();
            L.r2.step(dt), L.b = L.r2.pos();
            if (world::Entity* e = world::Current().Get(L.entity)) world::Current().SetTransform(*e, beamMatrix(L.a, L.b));
            laserPlacePoints(L);
        }
        // (every player's ship against it: the laser system tests each controllable, FUN_002b8ca0)
        for (size_t i = 0; i < g.players.size(); ++i) {
        ForPlayer scope(i);
        if (!P().ship) continue;
        Actor& s = *P().ship;
        if (L.type == Laser::Type::Field) {
            // the field hurts the ship inside its outline (DamageAmount)
            if (L.on && std::fabs(s.pos[1] - L.outline[0][1]) < 4 && insidePoly(L.outline, s.pos) && L.hurt <= 0) {
                shipDamage(L.damage, "laser");
                L.hurt = 0.5f;
            }
            continue;
        }
        // FUN_002b8ca0 (the laser system against an entity): every enabled, shown beam (+0x144 bits 27 and 28) as the
        // segment between its ends; a hit calls the entity's vf158 with the beam's normal towards it, LaserDamageAmount
        // and the laser flag
        if (!L.on || !L.visible || std::fabs(s.pos[1] - L.a[1]) > 4) continue;
        // the ship's distance to the beam (flat)
        const V3 ab = sub(L.b, L.a), ap = sub(s.pos, L.a);
        const float l2 = ab[0] * ab[0] + ab[2] * ab[2];
        const float t = l2 > 0 ? std::clamp((ap[0] * ab[0] + ap[2] * ab[2]) / l2, 0.0f, 1.0f) : 0;
        const V3 c = add(L.a, mul(ab, t));
        const V3 away{s.pos[0] - c[0], 0, s.pos[2] - c[2]};
        const float d = std::hypot(away[0], away[2]);
        if (d >= 1.6f) continue;
        // SystemCrackerShip::vf158: every frame of contact a kick of 20 x (1 + the speed booster's Boost) along the
        // normal (hkpMotion::applyLinearImpulse, motion vtable +0x54; the body's mass is 1: round 3's push law); the
        // damage at most every 0.25 s for all lasers together (+0x668, counted down in vf10), LaserDamageType Electric,
        // counted for the "no laser damage" challenge
        const V3 n = d > 1e-3f ? mul(away, 1.0f / d) : norm(V3{-ab[2], 0, ab[0]});
        const float kick = 20.0f * (1.0f + (P().speedBoost > 0 ? float(P().speedBoostValue) : 0.0f));
        s.vel = add(s.vel, mul(n, kick));
        shipBodyPlace(s.pos, s.vel);
        if (P().triggerHurt <= 0) {
            shipDamage(L.damage, "laser");
            P().triggerHurt = 0.25f;
        }
        }
    }
}

void updateSpawners(float dt, bool firewallsOnly = false) {
    for (size_t i = 0; i < g.spawners.size(); ++i) {
        Spawner& sp = g.spawners[i];
        if (!sp.enabled || sp.timer < 0 || sp.retiredFrame == ape::Frame() || (firewallsOnly && !sp.firewall)) continue;
        // FUN_00321160 only attempts a spawn on an update that starts with an expired delay.
        if (sp.timer > 0) {
            sp.timer = std::max(0.0f, sp.timer - dt);
            continue;
        }
        sp.timer = -1;
        spawnFrom(int(i));
    }
}

// SystemCrackerShip's warp state 2 (FUN_00140388). The entry zeroes velocity and the trigger sends its center.
void updateWarp(float dt) {
    if (!P().ship) return;
    Actor& ship = *P().ship;
    ship.groundCameraAnchor.reset();
    Player::Warp& warp = P().warp;
    V3 to = sub(warp.center, ship.pos);
    to[1] = 0;
    const float distance = len(to), pull = std::min(1.0f, distance);
    const bool aiming = pull >= 0.1f;
    const V3 dir = aiming ? mul(to, 1.0f / distance) : mul(to, -1.0f);
    const float speed = len(ship.vel), speedFraction = std::min(1.0f, speed / 10.0f);
    ship.yaw = wrapPi(ship.yaw + warp.angularSpeed * dt);
    if (aiming) warp.targetYaw = yawOf(dir);
    const float yawError = wrapPi(warp.targetYaw - ship.yaw);

    warp.heading = add(mul(warp.heading, 0.6f), mul(dir, 0.4f));
    const float alignment = pull > 0.1f && len(warp.heading) > 0.01f ? (1.0f - dot(norm(warp.heading), dir)) * (0.5f * pull) : 0.0f;
    if (pull <= 0.1f) {
        warp.angularSpeed = 0;
        warp.targetYaw = ship.yaw;
    }
    const bool turning = pull > 0.1f || speed > 3.0f;
    if (turning) warp.angularSpeed += dt * (yawError * ship.rotStrength - warp.angularSpeed * ship.rotDamp * (1.0f - alignment));
    const float speedWeight = !turning ? 0.8f : pull > 0.1f && speed > 7.0f ? 0.2f : 0.4f;
    warp.angularSpeed = std::clamp(warp.angularSpeed * (1.0f - speedWeight + speedWeight * speedFraction), -6.283f, 6.283f);

    const V3 force = sub(mul(dir, aiming ? 2.0f * ship.speed * pull : 0.0f), mul(ship.vel, 6.0f * ship.damp));
    ship.vel = add(ship.vel, mul(force, dt));
    if (!shipBodyStep(ship, dt)) ship.pos = add(ship.pos, mul(ship.vel, dt));
    placeActor(ship);
    ape::TraceCall("SC_WarpPull", "(%.3f %.3f %.3f) toward (%.3f %.3f %.3f) yaw %.3f @%d",
                   ship.pos[0], ship.pos[1], ship.pos[2], warp.center[0], warp.center[1], warp.center[2], ship.yaw, ape::Frame());
}

// ---------------------------------------------------------------- the camera (C8e18f0 FUN_002c1480, one player)
// The camera keeps the level camera's rotation (LevelParams Mechanic Camera="Camera_001") and sits
// Mechanic.SystemCracker.CameraDist (40) behind the ship along its back axis.
// the players' camera (FUN_003e0720 in Sly 4; one player: C8e18f0's FUN_002c1480 in the Hackpack): the level camera's
// rotation, CameraDist back from the ship. Two or more ships (each slot whose pad is connected, FUN_0045b840): the
// distance x the zoom factor, which grows 0.07 x max(0.1, k^2) a frame while the ships' largest on-screen distance d
// (0..1 of the picture) is >= 0.5 (k = 2 (d - 0.5), at most 1), shrinks 0.07 x (1 - d / 0.4)^2 while d <= 0.4, kept in
// 0.87 .. 1.1; the point it looks at moves towards the point under the ships' on-screen midpoint on their mean height.
// The original's frame (30 a second) steps: the lerp 0.02 a frame was measured in RPCS3 (build/ref/sc09m4: both ships
// steered, the camera matrix at controllable +0x540: the look point within 1.1 m rms of it; the decompiled vector code
// of the target is not legible), the zoom steps and limits are the decompiled ones (cam height 30.14 / 38.11 over the
// ships at 0.87 / 1.1 in RPCS3)
V3 screenOf(V3 p, float tanY) {
    const V3 d = sub(p, g.camPos);
    const float x = dot(d, colOf(g.camRot, 0)), y = dot(d, colOf(g.camRot, 1)), z = std::max(0.01f, -dot(d, colOf(g.camRot, 2)));
    constexpr float aspect = 16.0f / 9.0f;   // (the original's 720p picture)
    return {0.5f + x / (z * tanY * aspect) * 0.5f, 0.5f - y / (z * tanY) * 0.5f, 0};
}
V3 floorUnder(V3 screen, float planeY, float tanY) {
    constexpr float aspect = 16.0f / 9.0f;
    const V3 dir = sub(add(mul(colOf(g.camRot, 0), (screen[0] - 0.5f) * 2 * tanY * aspect), mul(colOf(g.camRot, 1), -(screen[1] - 0.5f) * 2 * tanY)),
                       colOf(g.camRot, 2));
    if (std::fabs(dir[1]) < 1e-4f) return {g.camPos[0], planeY, g.camPos[2]};
    return add(g.camPos, mul(dir, (planeY - g.camPos[1]) / dir[1]));
}
V3 cameraAnchor(const Actor& ship) {
    // FUN_002c1480 and FUN_003e0720 use the last successful floor
    // probe (+0x5c0, enabled at +0x5d0) or the entity transform.
    if (ship.groundCameraAnchor) return *ship.groundCameraAnchor;
    if (const world::Entity* entity = entityOf(ship)) return posOf(entity->world);
    return ship.pos;
}
void updateSharedCamera(float dt) {
    std::vector<V3> ships;
    for (const Player& pl : g.players)
        if (pl.ship) ships.push_back(cameraAnchor(*pl.ship));
    if (ships.empty()) return;
    const V3 back = colOf(g.camRot, 2);
    const float dist = s_cameraDist->f > 1 ? s_cameraDist->f : 40.0f;
    if (ships.size() == 1) {
        g.shared.look = ships[0], g.shared.zoom = 1, g.shared.on = true;
    } else if (!g.shared.on) {
        V3 mid{};
        for (const V3& p : ships) mid = add(mid, mul(p, 1.0f / float(ships.size())));
        g.shared.look = mid, g.shared.zoom = 1, g.shared.on = true;
        g.camPos = add(mid, mul(back, dist));
    } else if (dt > 0) {
        const float tanY = std::tan(g.fov * 3.14159265f / 360.0f);
        const float frames = dt * 30.0f;
        std::vector<V3> screen;
        V3 mean{};
        float meanY = 0;
        for (const V3& p : ships) {
            screen.push_back(screenOf(p, tanY));
            mean = add(mean, mul(screen.back(), 1.0f / float(ships.size())));
            meanY += p[1] / float(ships.size());
        }
        float spread = 0;
        for (size_t i = 0; i < screen.size(); ++i)
            for (size_t j = i + 1; j < screen.size(); ++j) spread = std::max(spread, len(sub(screen[i], screen[j])));
        float& zoom = g.shared.zoom;
        if (spread >= 0.5f) {
            const float k = std::clamp((spread - 0.5f) * 2.0f, 0.0f, 1.0f);
            zoom += std::max(0.1f, k * k) * 0.07f * frames;
        }
        if (spread <= 0.4f) {
            const float k = std::clamp(spread / 0.4f, 0.0f, 1.0f);
            zoom -= (1.0f - k) * (1.0f - k) * 0.07f * frames;
        }
        zoom = std::clamp(zoom, 0.87f, 1.1f);
        const V3 target = floorUnder(mean, meanY, tanY);
        g.shared.look = add(g.shared.look, mul(sub(target, g.shared.look), 1.0f - std::pow(1.0f - 0.02f, frames)));
    }
    g.camPos = add(g.shared.look, mul(back, dist * g.shared.zoom));
}
void updateCamera(float dt) {
    if (!P().ship) return;
    const V3 back = colOf(g.camRot, 2);
    if (multiPlayer()) updateSharedCamera(dt);
    else g.camPos = add(cameraAnchor(*P().ship), mul(back, s_cameraDist->f > 1 ? s_cameraDist->f : 40.0f));
    Mat4 cam = g.camRot;
    cam.at(0, 3) = g.camPos[0], cam.at(1, 3) = g.camPos[1], cam.at(2, 3) = g.camPos[2];
    world::Current().SetCamera(cam, g.fov);
    static const bool dbg = std::getenv("BENTLEY_SC_SHIP_DEBUG") != nullptr;
    if (dbg)
        ape::Log("camdbg f%d t %.4f pos (%.3f %.3f %.3f)", ape::Frame(), g.time, g.camPos[0], g.camPos[1], g.camPos[2]);
}

void queuePropellerLifetimes() {
    // Entity view job 0xa26580 activates a culled propeller within its authored camera range.
    // FUN_00167058 leaves its lifetime's attached voice in the slot. SoundMgr virtualizes it by listener distance.
    const V3 camera = posOf(world::Current().Camera().world);
    for (const auto& a : g.actors) {
        if (a->kind != Kind::Propeller || a->dead) continue;
        const V3 offset = sub(a->pos, camera);
        if (dot(offset, offset) >= a->propellerCullDistSq) continue;
        if (world::Entity* e = entityOf(*a); e && !e->lifetime && !e->lifetimePending && e->def && !e->def->lifetime.empty()) {
            e->lifetimePending = true;
            ape::TraceCall("SC_PropellerActive", "%s %.3f @%d", e->name.c_str(), len(offset), ape::Frame());
        }
    }
}

// ---------------------------------------------------------------- stages
std::string g_countdown;   // the Timer HUD's text (a goal's time left, m:ss; empty: none)
void hudMeterForget();
void hudMeterHide();
void hudWinHide();
void trailsClear();
void trailsUpdate(float dt);
void clearStage() {
    hudMeterForget();
    g.resultsBackdrop = false;
    trailsClear();
    g.scorePopups.Clear();
    g.healthDrops.clear();
    g.healthDropCooldown = 0;
    g.actors.clear();
    for (Player& pl : g.players) {
        pl.loop.clear(), pl.looping = false;
        pl.loopRemnants.clear();
        pl.loopGrids.clear();
        pl.loopPhase = 0;
        pl.ship = nullptr;
        pl.reticle = -1;
        pl.inTrigger.clear();
#if BENTLEY_PHYSICS
        pl.body = bphys::kNoBody;   // (the physics world goes below)
#endif
    }
    g.warpOpen = -1;
    g.spawners.clear();
    g.groups.clear();
    g.sub.Clear();
    g.subActive = false;
    g.goals.clear();
    g.phys = Physics{};
}

bool loadLevel(const std::string& levelName) {
    snd::SoundMgr_SetCulling(true);   // (the minigames: 3D sounds past their cut-off stop, PTR_DAT_00d059dc)
    snd::SoundMgr_StopLevelSounds();  // (the level before's sounds end with it)
    ape::ApeLevelDef* def = ape::ApeLevelDef_Find(ape::HashName(levelName));
    if (!def) return ape::Log("systemcracker: no level %s", levelName.c_str()), false;
    clearStage();
    g_arcade.Reset();
    auto& w = world::Current();
    w.Unload();
    ape::TraceCall("World_EnterLevel", "%s", levelName.c_str());
    ape::ApeLevelDef_LoadLevelXml(*def);
    g.apeLevel = ape::ApeLevel{};
    snd::SoundMgr_Pause(true);   // (the original pauses every group but the UI's while it loads)
    if (!ape::ApeLevel_Load(*def, g.apeLevel)) return false;
    g.xmbs = Level_LoadXmbs(g.apeLevel);
    Director_Clear();
    Director_Load(g.xmbs);
    // (the last stage's HUDs point into its XMBs, freed above, and Hud_Load keeps a HUD whose name is already there:
    // without this, stage -> stage read the old stage's freed nodes (found by the headless BENTLEY_SC_CYCLE loop: a crash
    // in hudMeterUpdate's DamageDuration on the 2nd-3rd reload), as Spark Runner's loadLevel does)
    Hud_Clear();
    FreezeScreen_Clear();
    // (the HUD prefabs' text frames are GUI_InGame's: the freeze screen's InGame.3DElements.FreezeScreen.HackComplete
    // Pre / Post, as Spark Runner's and Alter Ego's; loaded before the HUDs bind them)
    if (!gui::GuiSys_Find("InGame") && !gui::GuiSys_LoadScene("InGame")) ape::Log("systemcracker: no InGame GUI scene");
    Hud_Load(g.xmbs);
    std::string error;
    if (!w.Load(g.apeLevel, g.xmbs, &error)) return ape::Log("systemcracker: %s: %s", levelName.c_str(), error.c_str()), false;
    w.onEntityRemoved = entityRemoved;
    world::Actions_Install();
    Director_SetActionHandler([](Director& d, const ape::XmbNode& a) { return Action(d, a) || world::Actions_Run(d, a); });
    g.level = levelName;
    g.levelPath = def->path;
    // the level's sound banks (SBKF: SFX_SystemCracker, VO, MUS_HPack ...)
    for (Resource& r : resources(g.apeLevel, "SBK")) snd::SoundMgr_LoadBankData(r.path, std::move(r.data));
    snd::SoundMgr_Pause(false);
    snd::SoundMgr_SetSoundZone("SystemCracker");
    // The level's camera and DoScoring flag (FUN_0034fc3c).
    std::string cam = "Camera_001";
    g.doScoring = false;
    for (const LevelXmb& x : g.xmbs) {
        if (std::memcmp(x.kind, "LVLF", 4) != 0) continue;
        const ape::XmbNode lp = x.doc->Root(0);
        if (!lp) continue;
        g.doScoring = iattr(lp, "DoScoring", g.doScoring) != 0;
        if (const ape::XmbNode m = lp.FirstChild("Mechanic"))
            if (const char* c = m.GetString("Camera")) cam = c;
    }
    const agl::Level* L = w.Render();
    const agl::CameraState* c = L->camera(cam);
    if (!c && !L->cameras.empty()) c = &L->cameras.front();
    g.camRot = c ? c->world : Mat4{};
    g.camRot.at(0, 3) = g.camRot.at(1, 3) = g.camRot.at(2, 3) = 0;
    g.fov = c ? c->fovY : 55;
    ape::TraceCall("SC_Camera", "%s fov %.2f", cam.c_str(), g.fov);
    if (c) w.SetStaticCamera(c->world, c->fovY);
    g.camPos = c ? posOf(c->world) : V3{0, 0, 0};
    return true;
}

// the level's entity-owned iProps (flag 0x400 INST_*): an entity of the definition whose geometry / prefab the
// instance is (the gems, the enemy generators, the keys, the locks, the docking gates)
void adoptProps() {
    world::World& w = world::Current();
    const hp::Level& S = w.Scene();
    std::map<uint32_t, const world::EntityDef*> byGeom;
    for (const LevelXmb& x : g.xmbs) {
        if (std::memcmp(x.kind, "ENTF", 4) != 0) continue;
        const ape::XmbNode ents = x.doc->FindRoot("ENTITIES");
        for (ape::XmbNode defs = ents ? ents.FirstChild("Defs") : ape::XmbNode(); defs; defs = defs.NextSibling("Defs"))
            for (ape::XmbNode d = defs.FirstChild(); d; d = d.NextSibling()) {
                const world::EntityDef* ed = w.Def(attr(d, "Name"));
                if (!ed) continue;
                if (!ed->objInstName.empty()) byGeom.emplace(ape::HashName(ed->objInstName), ed);
                if (!ed->objDefName.empty()) byGeom.emplace(ape::HashName(ed->objDefName), ed);
            }
    }
    std::map<std::string, std::string> instanceLifetime;
    for (const LevelXmb& x : g.xmbs) {
        if (std::memcmp(x.kind, "ENTF", 4) != 0) continue;
        const ape::XmbNode ents = x.doc->FindRoot("ENTITIES");
        for (ape::XmbNode is = ents ? ents.FirstChild("instances") : ape::XmbNode(); is; is = is.NextSibling("instances"))
            for (ape::XmbNode i = is.FirstChild(); i; i = i.NextSibling()) {
                const std::string on = attr(i, "objInstName"), lt = attr(i, "ScriptLifetime");
                if (!on.empty() && !lt.empty()) instanceLifetime[on] = lt;
            }
    }
    int n = 0;
    for (const hp::Instance& in : S.instances) {
        if (in.kind != "GINS" || !(in.flags & 0x400) || in.name.rfind("INST_", 0) != 0 || in.parent >= 0) continue;
        const auto it = byGeom.find(in.defHash);
        const world::EntityDef* d = it == byGeom.end() ? nullptr : it->second;
        world::Entity* e = w.Adopt(in.name, d ? d->name : std::string());
        if (!e) continue;
        ++n;
        // (its parts' procedural motion: World::Adopt registers it for every entity)
        auto a = std::make_unique<Actor>();
        a->entity = e->id, a->name = in.name, a->def = d ? d->name : in.name;
        a->pos = posOf(e->base), a->yaw = yawOf(colOf(e->base, 2)), a->floorY = a->pos[1];
        a->kind = Kind::Prop;
        if (d) {
            a->maxHealth = a->health = fattr(d->node, "HealthMax", 1);
            a->radius = fattr(d->node, "radius", 2.0f);
            readScoring(*a, *d);
            // (the gems: their CompSystemCracker_Gem component)
            // (EnemyGeneratorB is a plain prop: what it does is its lifetime's and the pair filter's, scPairFilter)
            if (hasComponent(*d, "CompSystemCracker_Gem")) a->kind = Kind::Gem, ++g.gemsTotal;
            else {
                a->kind = kindOfDef(d);
                if (a->kind == Kind::Pickup) a->collectType = attr(d->node, "CollectType"), a->collectValue = fattr(d->node, "CollectValue", 0);
                if (a->kind == Kind::Gunship || a->kind == Kind::Drone || a->kind == Kind::Giant) {
                    a->speed = fattr(d->node, "speed", 0), a->turnSpeed = fattr(d->node, "TurnSpeed", 0);
                    a->touchDamage = fattr(d->node, "TouchDamage", 0), a->shootRadius = fattr(d->node, "ShootRadius", 0);
                    readWeapon(*a, *d);
                }
            }
            readKind(*a, *d);
            colPartBodies(*a, *d);
        }
        // a per-instance lifetime (Entities.xmb <instances>: objInstName -> ScriptLifetime, e.g. the switches' own)
        if (const auto li = instanceLifetime.find(in.name); li != instanceLifetime.end()) {
            e->lifetimePending = false;
            std::map<uint32_t, int> params{{ape::HashName("This"), e->id}};
            e->lifetime = Director_Start(li->second, std::string(), nullptr, &params, nullptr, Director_OwnEffectsFlag);
        }
        g.actors.push_back(std::move(a));
    }
    // the triggers' entities (their transforms: the scripts' LocalMatrix)
    for (TriggerVol& t : g.phys.triggers) {
        if (t.component == "CompSystemCracker_TriggerKeypad") {
            for (ape::XmbNode st = Director_Def(t.def->lifetime).FirstChild("state"); st; st = st.NextSibling("state")) {
                const std::string name = attr(st, "Name");
                if (name == "OnEnter") t.keyEvents = st.FirstChild("Event");
                else if (name == "NoSpaceship") t.hasNoSpaceship = true;
            }
        }
        V3 at = mul(add(t.lo, t.hi), 0.5f);
        // The key-slot director's LocalMatrix is at the pad inside its tall collision volume.
        if (!t.keyEvents) at[1] = t.lo[1];
        if (world::Entity* e = w.SpawnGeom("__trigger", placeAt(at, 0))) t.entity = e->id;
    }
    ape::Log("systemcracker: %d iProps adopted", n);
}

// The ship's gun (its def's GunObj: STATIC_SpaceShipGun / STATIC_TankTurret / STATIC_SpeederGun) is a node of the
// ship's model the game turns on its own (FUN_0013d138, from vf14: while firing (+0x590) the node's matrix gets the
// aim's yaw (+0x594, FUN_001411d8: atan2 of the right stick in the camera's frame); when not firing it keeps its
// last matrix and turns with the hull). Ours: the entity's part whose instance is the GunObj geometry.
void findGun(Actor& s) {
    world::Entity* e = entityOf(s);
    const world::EntityDef* d = defOf(s.def);
    if (!e || !d) return;
    const char* gun = d->node.GetString(s.kind == Kind::Ship ? "GunObj" : "GunObject");
    if (!gun) return;
    s.gunPart = -1;
    s.keyAnchor = -1;
    const std::string want = gun;
    const agl::Level* L = world::Current().Render();
    for (size_t i = 0; i < e->parts.size(); ++i) {
        const world::Part& p = e->parts[i];
        if (p.instance < 0 || size_t(p.instance) >= L->instances.size()) continue;
        const std::string& n = L->instances[size_t(p.instance)].name;
        if (n == want || ape::HashName(n) == ape::HashName(want) || n.find(want.substr(want.find('_') + 1)) != std::string::npos) {
            s.gunPart = int(i);
            s.gunLocal = p.local;
            s.gunRel = 0;
            break;
        }
    }
    // the gun node's subtree in the prefab (FUN_0013d138 sets the node's matrix: what hangs under it turns along), by
    // the scene records' parents (the part's instance, or the one it was copied from)
    s.gunKids.clear();
    if (s.gunPart >= 0) {
        uint32_t anchor = 0;
        // FUN_0013f930 looks for AllowAttach among the gun's descendants.
        d->node.GetU32(ape::HashName("AllowAttach"), &anchor, 0);
        const hp::Level& S = world::Current().Scene();
        auto sceneOf = [&](const world::Part& p) {
            int src = p.instance;
            if (p.templ >= 0) src = p.templ;
            if (src < 0 || size_t(src) >= L->instances.size()) return -1;
            return L->instances[size_t(src)].sceneIndex;
        };
        const int gunScene = sceneOf(e->parts[size_t(s.gunPart)]);
        for (size_t i = 0; i < e->parts.size(); ++i) {
            const world::Part& p = e->parts[i];
            if (int(i) == s.gunPart || p.instance < 0 || p.emitter >= 0 || p.light >= 0) continue;
            bool under = false;
            const int sc = sceneOf(p);
            // (only by the scene records' parents: every gun part and its kids have them, the instance's or its
            // template's; the old name fallback (Glow / Cannon / Turret) never ran in the 20 stages: hp-audit6 N7)
            if (gunScene >= 0 && sc >= 0)
                for (int q = S.instances[size_t(sc)].parent, guard = 0; q >= 0 && guard < 64; q = S.instances[size_t(q)].parent, ++guard)
                    if (q == gunScene) under = true;
            if (under) {
                s.gunKids.push_back({int(i), p.local});
                if (anchor && L->instances[size_t(p.instance)].nameHash == anchor) s.keyAnchor = int(i);
            }
        }
    }
    ape::TraceCall("SC_Gun", "%s %s part %d of %zu", s.def.c_str(), want.c_str(), s.gunPart, e->parts.size());
    if (std::getenv("BENTLEY_SC_GUN_DEBUG"))
        for (size_t i = 0; i < e->parts.size(); ++i) {
            const world::Part& p = e->parts[i];
            const agl::InstanceState* in = p.instance >= 0 && size_t(p.instance) < L->instances.size() ? &L->instances[size_t(p.instance)] : nullptr;
            bool kid = false;
            for (const auto& k : s.gunKids) kid = kid || k.first == int(i);
            ape::Log("sc gun: part %zu %s bone %d emitter %d at (%.3f %.3f %.3f)%s", i, in ? in->name.c_str() : "-", p.bone, p.emitter, p.local.at(0, 3), p.local.at(1, 3),
                     p.local.at(2, 3), kid ? " turns with the gun" : int(i) == s.gunPart ? " the gun" : "");
        }
}
// the gun's local matrix: its rest transform turned about its own pivot by `rel` (the aim's yaw minus the hull's)
void placeGun(Actor& s) {
    world::Entity* e = entityOf(s);
    if (!e || s.gunPart < 0 || size_t(s.gunPart) >= e->parts.size()) return;
    const V3 t = posOf(s.gunLocal);
    Mat4 r = s.gunLocal;
    r.at(0, 3) = r.at(1, 3) = r.at(2, 3) = 0;
    e->parts[size_t(s.gunPart)].local = world::Translate(t) * world::RotateY(s.gunRel) * r;
    // its subtree turns about the gun's pivot with it (the glow outline, the tank's cannon)
    const Mat4 turn = world::Translate(t) * world::RotateY(s.gunRel) * world::Translate(mul(t, -1.0f));
    for (const auto& [i, rest] : s.gunKids)
        if (size_t(i) < e->parts.size()) e->parts[size_t(i)].local = turn * rest;
}

void spawnShipAt(const std::string& point, Mat4 at);
void spawnShip(const std::string& point) {
    Mat4 at;
    if (!world::Current().PointWorld(point, &at)) {
        ape::Log("systemcracker: no spawn point %s", point.c_str());
        return;
    }
    // (developers: BENTLEY_SC_START=x,y,z puts the stage's first spawn there: y the floor's height, e.g. a stage's
    // lower floors)
    static bool started = false;
    if (const char* st = std::getenv("BENTLEY_SC_START"); st && !started) {
        float x, y, z;
        if (std::sscanf(st, "%f,%f,%f", &x, &y, &z) == 3) at = placeAt({x, y, z}, 0);
    }
    const bool first = !started;
    started = true;
    spawnShipAt(point, at);
    // (developers: BENTLEY_SC_TEST_SPAWN=Def[,degrees] spawns one 25 m from the first spawn, screen up (0) or turned
    // clockwise by the degrees (90: screen right), e.g. GiantGunshipA,90)
    if (const char* ts = std::getenv("BENTLEY_SC_TEST_SPAWN"); ts && first && P().ship) {
        std::string def = ts;
        float deg = 0;
        if (const size_t c = def.find(','); c != std::string::npos) deg = float(std::atof(def.c_str() + c + 1)), def.resize(c);
        const V3 up = norm(V3{-g.camRot.at(0, 2), 0, -g.camRot.at(2, 2)}), right = norm(V3{g.camRot.at(0, 0), 0, g.camRot.at(2, 0)});
        const float r = deg * 3.14159265f / 180.0f;
        const V3 dir = add(mul(up, std::cos(r)), mul(right, std::sin(r)));
        if (const world::EntityDef* d = defOf(def)) {
            Actor* a = spawnActor(kindOfDef(d), def, placeAt(add(P().ship->pos, mul(dir, 25)), yawOf(mul(dir, -1))));
            if (a) a->floorY = P().ship->floorY;
        }
    }
}
void swapVehicleHere() {
    if (!P().ship) return;
    const V3 p = sub(P().ship->pos, V3{0, 0.25f, 0});
    const float yaw = P().ship->yaw;
    const bool key = P().hasKey;
    spawnShipAt("(garage)", placeAt(p, yaw));
    P().hasKey = key;
}
void spawnShipAt(const std::string& point, Mat4 at) {
    world::World& w = world::Current();
    const V3 p = posOf(at);
    // the vehicle: the active goal's associatedDef (SystemCracker_Ship / _ShipMurray the tank / _ShipSly the speeder);
    // a different one replaces the ship at this spawn (its own model, gun, reticle, weapon, speed and meters)
    const std::string vehicle = !P().vehicle.empty() ? P().vehicle : !P().def.empty() ? P().def : std::string("SystemCracker_Ship");
    float keepHealth = -1;
    if (P().looping) loopSound("BeamOff");
    if (P().ship && P().ship->def != vehicle) {
        keepHealth = P().ship->health / std::max(1.0f, P().ship->maxHealth);
        removeActor(*P().ship);
        P().ship->kind = Kind::Prop;   // (cleaned up with the dead)
        P().ship = nullptr;
        if (world::Entity* r = w.Get(P().reticle)) w.Remove(r->id);
        P().reticle = -1;
        ape::TraceCall("SC_Vehicle", "%s @%d", vehicle.c_str(), ape::Frame());
    }
    if (!P().ship) {
        P().ship = spawnActor(Kind::Ship, vehicle, placeAt(add(p, V3{0, 0.25f, 0}), yawOf(colOf(at, 2))), P().controllable());
        if (!P().ship) return;
        std::string ret = "STATIC_CrosshairSpaceship";
        P().reticleDist = 18;
        P().reticleGroundProbe = false;
        if (const world::EntityDef* d = defOf(vehicle)) {
            if (const char* r = d->node.GetString("Reticle")) ret = r;
            P().reticleDist = fattr(d->node, "ReticleDistance", 18);
            // FUN_00132b14 reads the flag copied to ship +0x61c.
            d->node.GetBool(0x07248538u, &P().reticleGroundProbe, false);
            P().ship->damp = fattr(d->node, "Damp", 2.5f);
            P().ship->stopDamp = fattr(d->node, "StopDamp", P().ship->damp);
            P().ship->rotStrength = fattr(d->node, "ROTStrength", 180);
            P().ship->rotDamp = fattr(d->node, "ROTDamp", 10);
            P().ship->rotRate = P().ship->rotStrength / std::max(0.1f, P().ship->rotDamp) / 1.8f;
        }
        // (the beam loop's gate: FUN_001409d8 returns at once while ship +0x628 is 0; the ship's ctor FUN_00133b80 copies
        // it from its definition's h_b8a0f299 (FUN_00132b14, default false))
        P().canLoop = false;
        if (const world::EntityDef* d = defOf(vehicle)) {
            bool b = false;
            d->node.GetBool(0xb8a0f299u, &b, false);
            P().canLoop = b;
        }
        ape::TraceCall("SC_CanLoop", "%s %d", vehicle.c_str(), int(P().canLoop));
        if (keepHealth >= 0) P().ship->health = P().ship->maxHealth * keepHealth;
        P().ship->lifeSpawnPending = true;
        P().aim = norm(cameraAimForward());
        if (world::Entity* r = w.SpawnGeom(ret, placeAt(p, 0))) P().reticle = r->id, w.SetVisible(*r, false);
        findGun(*P().ship);
    }
    Actor& s = *P().ship;
    s.pos = add(p, V3{0, 0.25f, 0});   // (the original's ship rests at the point + 0.25: y 1.25 over the floor)
    P().reticlePos = s.pos;
    P().reticleHold = 0;
    s.floorY = s.pos[1];
    s.yaw = yawOf(colOf(at, 2));
    s.vel = {0, 0, 0};
    s.fireTimer = 0;
    s.vortexCapture = 0;
    s.vortexImmunity = 0.2f;  // FUN_0013e4d8 enters ship state 3.
    s.poolCapturePosition.reset();
    s.groundCameraAnchor.reset();
    P().power = s_powerMax->f;   // (vf180: the power meter refilled at the spawn)
    P().looping = false, P().loop.clear();
    P().loopRemnants.clear();
    P().loopGrids.clear();
    P().loopPhase = 0;
    shipBodyPlace(s.pos, s.vel);
    if (world::Entity* e = entityOf(s)) {
        w.SetVisible(*e, true);
        w.SetTransform(*e, placeAt(s.pos, s.yaw));
        initHullSprings(s, e->world);
        if (s.keyAnchor >= 0) {
            s.keySpringPos = posOf(e->world * e->parts[size_t(s.keyAnchor)].local);
            s.keySpringVel = {};
            s.keySpringTime = 0;
        }
    }
    if (multiPlayer()) g.shared.on = false;   // (the players' camera placed afresh over them: a floor's warp)
    else g.camPos = add(s.pos, mul(colOf(g.camRot, 2), s_cameraDist->f));
    ape::TraceCall("SC_ShipSpawn", "%s (%.2f %.2f %.2f) @%d", point.c_str(), s.pos[0], s.pos[1], s.pos[2], ape::Frame());
}

// GameApp's default spawn point (Game.PlayerSpawnPointName: a name hash) as the level's point name
std::string tunedSpawnPoint() {
    static ape::TuneRef point("Game.PlayerSpawnPointName");
    const uint32_t h = point->h ? point->h : ape::HashName("Spawn_Player_Default");
    const hp::Level& scene = world::Current().Scene();
    if (const auto it = scene.instanceByName.find(h); it != scene.instanceByName.end()) return scene.instances[size_t(it->second)].name;
    return "Spawn_Player_Default";
}
bool loadStage(int gameIndex) {
    g.game = gameIndex;
    // (a mission: its level, outside the arcade)
    const std::string stageLevel = gameIndex < 0 ? g.missionLevel : g_arcade.games[size_t(gameIndex)].level;
    if (gameIndex >= 0) g_arcade.game = gameIndex;
    g_arcade.SetMenu(arcade::Menu::None);
    g_arcade.HideMenu();
    g_arcade.ClearPrompts();
    setMode(Mode::Loading);
    if (!loadLevel(stageLevel)) {
        g_arcade.SetMenu(arcade::Menu::Grid);
        setMode(Mode::Menu);
        return false;
    }
    // the run's counters
    g.score = g.masks = g.gems = g.gemsTotal = g.kills = g.deaths = g.damageTaken = g.shots = 0;
    g.lastHudScore = 0;
    g.time = 0;
    P().hasKey = false, P().keyEntity = -1;
    P().speedBoost = P().shootBoost = P().shield = 0, P().speedBoostValue = 0, P().triggerHurt = P().meleeHurt = 0;
    g.collected.clear();
    g.won = false;
    g.message.clear();
    loadPhysics();
    parseGameplay();
    world::Current().ExpandPrefabs();   // the arena's walls: their neon strips and inner walls (prefab parts)
    adoptProps();
    showLasers();
    for (size_t i = 0; i < g.spawners.size(); ++i)
        if (g.spawners[i].autoStart && g.spawners[i].alive == 0) spawnFrom(int(i));
    loadGoals();
    // the player: LevelParams <Player playerControllableDefName="SystemCracker_Ship">, at the first goal's checkpoint;
    // Sly 4's levels, a goal without a checkPoint (SC04/05/07/09): GameApp's spawn point, the tuning's
    // Game.PlayerSpawnPointName (a hash; Sly 4 FUN_0049b5e8 registers it with HashName("Spawn_Player_Default")):
    // the level's point of that name
    std::string first = g.mission ? tunedSpawnPoint() : "Spawn_Player_A01";
    // the players: one per LevelParams <Player playerControllableDefName> (FUN_00487690: each slot's controllable, made
    // from that definition and named Player%02d_Controllable); SC09Multi: SystemCracker_P1_Ship and SystemCracker_P2_Ship
    {
        std::vector<std::string> defs;
        size_t slots = 1;
        for (const LevelXmb& x : g.xmbs)
            if (std::memcmp(x.kind, "LVLF", 4) == 0)
                if (const ape::XmbNode lp = x.doc->Root(0)) {
                    for (ape::XmbNode n = lp.FirstChild("Player"); n; n = n.NextSibling("Player")) defs.push_back(attr(n, "playerControllableDefName"));
                    slots = std::max(slots, LevelPlayerSlots(lp));
                }
        // (the story levels list their vehicles as more <Player>s, SC01: SystemCracker_Ship + SystemCracker_ShipMurray;
        // only the game's slots are players)
        if (defs.size() > slots) defs.resize(slots);
        if (defs.empty()) defs.emplace_back();
        g.players.resize(defs.size());
        for (size_t i = 0; i < defs.size(); ++i) {
            if (i > 0) g.players[i] = Player{};
            g.players[i].def = defs[i];
            g.players[i].port = int(i);
        }
        g.cur = 0;
        if (defs.size() > 1) ape::TraceCall("SC_Players", "%zu %s %s @%d", defs.size(), defs[0].c_str(), defs[1].c_str(), ape::Frame());
    }
    P().vehicle.clear();
    // (a mission's part may start at a later goal: a jump into it)
    const size_t startGoal = g.mission && mission::Current() ? std::min(mission::Current()->first, g.goals.size()) : 0;
    std::vector<std::string> others(g.players.size() > 1 ? g.players.size() - 1 : 0);
    for (size_t i = startGoal; i < g.goals.size(); ++i)
        if (const Goal& G2 = g.goals[i]; !G2.checkPoint.empty()) {
            first = G2.checkPoint;
            P().vehicle = G2.vehicle;
            for (size_t k = 0; k < others.size() && k < G2.playerCheckPoints.size(); ++k) others[k] = G2.playerCheckPoints[k];
            break;
        }
    g.checkPoint = first;
    g.playerCheckPoints = others;
    spawnShip(first);
    for (size_t k = 0; k < others.size(); ++k) {
        ForPlayer scope(k + 1);
        spawnShip(others[k].empty() ? first : others[k]);
    }
    // the level's start script (LevelParams h_040da3ad: StartLevel_SystemCrackerA), then the goals
    for (const LevelXmb& x : g.xmbs)
        if (std::memcmp(x.kind, "LVLF", 4) == 0)
            if (const ape::XmbNode lp = x.doc->Root(0)) startScript(attr(lp, "h_040da3ad"));
    activateGoal(startGoal);
    if (g.goal < g.goals.size() && g.goals[startGoal].scoreType == "custom") completeGoal();
    return true;
}
void startStage(int gameIndex) {
    if (loadStage(gameIndex)) setMode(Mode::Intro);
}

// Back to the standalone grid from the pause menu or wipe.
void backToGrid() {
    if (g.level != "SystemCrackerA" && !loadLevel("SystemCrackerA")) return;
    g.resultsBackdrop = false;
    g_arcade.SetMenu(arcade::Menu::Grid);
    setMode(Mode::Menu);
}
}  // namespace
void LeaveToArcade(GameApp& app);
namespace {
// leaving a stage: from the cabinet's grid back to the arcade (the original, RPCS3 gui4_a "exit": the stage's LevelWipe,
// the FrontEnd level behind it, the cabinet's view; LeaveToArcade), from the developers' grid level (--level
// SystemCrackerGrid) to that grid
void toGrid() {
    if (g_arcade.fromCabinet && g.app) return LeaveToArcade(*g.app);
    backToGrid();
}

void winStage() {
    if (g.won) return;
    g.won = true;
    // C8e18f0 vf24 at "Win": the challenges (Win, Damage, Health, time 0x2c3668 .. 0x2c316c), the final score with
    // the bonuses (0x2c2e54), the save (the arcade's Win; a Collect of every gem counts the stage's gems)
    arcade::RunStats run;
    run.won = true;
    run.score = g.score;
    run.time = g.time;
    run.health = P().ship ? P().ship->health : 0;
    run.maxHealth = P().ship ? P().ship->maxHealth : 1;
    run.collected = g.collected;
    run.totals["SC_GemA"] = g.gemsTotal;
    if (!g.mission) g_arcade.Win(g.game, run);   // (a mission has no arcade records)
    ape::TraceCall("SC_Win", "%s score %d final %d time %.2f kills %d masks %d bits %x @%d", g.level.c_str(), g.score, g_arcade.finalScore, g.time, g.kills,
                   g.masks, g_arcade.resultsBits, ape::Frame());
    // (the HACK COMPLETE text is the freeze screen's, from the director's h_661993c7 0.3 s later: game/freezescreen)
    g.winResults = false;
    g.winFreezeEnded = FreezeScreen_Ended();
    // (the play HUD goes at once, no outro: RPCS3 scN_win3 / scK_win5 have no meter dish and no Timer lozenge 0.1 s
    // after the trigger, before the freeze screen's swirl)
    hudWinHide();
    for (size_t i = 0; i < g.players.size(); ++i) {
        ForPlayer scope(i);
        winFlyStart();
    }
    setMode(Mode::Win);
}


// ---------------------------------------------------------------- the vehicle's meter (the HUD's <hud> entry)
// Entities.xmb <hud><h_d22f2156 Name=<vehicle def> h_2911aa63=<the meter prefab: STATIC_ShipHealthMeter /
// STATIC_TankHealthMeter / STATIC_BikeHealthMeter> MeterHealth MeterPower LifetimeScript=<ShipHM_Lifetime ...>>: a
// HUD of the level (game::Hud_Find(def)), drawn by the HUD layer (world/hud3d.cpp, the HUD camera); the game fills
// its bars as FUN_00286d90 does: the bar material's u offset 0.5 + 0.5 x the value (world::Hud3D_SetMeter). The
// vehicle's meter shows when it becomes the ship (the garages swap it), the old one goes. Its LifetimeScript
// (TankHM_Lifetime ...: Scripts/Levels/UI/Meters/Director.xmb, a loose script loaded with the stage) only spawns the
// dish's damage sparks (STATICParticle_TankHMDamage on the handle, onDamage: 2 / s for 1 s): HUD drawing (open).
// BENTLEY_SC_3D_METER=0: the 2D bars instead.
struct HudMeter {
    std::string shown;   // the HUD shown (the vehicle def's name)
    float last = 1;      // the fraction it showed (+0x110)
    float clock = 0;
    float from = 1, to = 1, timer = 0, duration = 0.5f;   // a drop slides over DamageDuration (+0x100 .. +0x10c)
} g_meter;
void hudMeterHide() {
    if (!g_meter.shown.empty()) Hud_Hide(g_meter.shown);
    g_meter = HudMeter{};
}
void hudMeterForget() { g_meter = HudMeter{}; }   // (a new level: its HUDs are new)
void hudWinHide() {
    const std::string meter = g_meter.shown;
    hudMeterHide();
    if (!meter.empty()) world::Hud3D_HideNow(meter);
    Hud_Hide("Timer");
    world::Hud3D_HideNow("Timer");
    Hud_Hide("PointCounter");
    world::Hud3D_HideNow("PointCounter");
}
bool hudMeterUpdate() {
    static const bool on = [] { const char* v = std::getenv("BENTLEY_SC_3D_METER"); return !v || std::atoi(v) != 0; }();
    if (!P().ship || !on) return false;
    if (g_meter.shown != P().ship->def) {
        hudMeterHide();
        if (!Hud_Find(P().ship->def)) return false;
        Hud_Show(P().ship->def);
        g_meter.shown = P().ship->def;
        if (const game::Hud* hd = Hud_Find(P().ship->def)) hd->node.GetFloat(ape::HashName("DamageDuration"), &g_meter.duration, 0.5f);
        g_meter.last = g_meter.from = g_meter.to = std::clamp(P().ship->health / std::max(1.0f, P().ship->maxHealth), 0.0f, 1.0f);
        g_meter.timer = 0;
        ape::TraceCall("SC_Meter", "%s", P().ship->def.c_str());
        if (std::getenv("BENTLEY_SC_METER_DEBUG"))
            for (const std::string& n : world::Current().Anims().Names())
                if (n.find("Meter") != std::string::npos) ape::Log("meter clip %s", n.c_str());
    }
    float h = std::clamp(P().ship->health / std::max(1.0f, P().ship->maxHealth), 0.0f, 1.0f);
    if (const char* th = std::getenv("BENTLEY_SC_TEST_METER")) h = float(std::atof(th));   // (developers: the fill shown)
    // C8e0e48::vf08: a drop slides from the old fraction to the new over DamageDuration (a rise is at once)
    if (h != g_meter.last) {
        if (h < g_meter.last && g_meter.duration > 0) g_meter.from = g_meter.timer > 0 ? g_meter.to : g_meter.last, g_meter.to = h, g_meter.timer = g_meter.duration;
        else g_meter.timer = 0, g_meter.to = h;
        g_meter.last = h;
    }
    float shown = g_meter.to;   // (Draw has no dt: the stage clock's step, paused with it)
    if (g_meter.timer > 0) {
        g_meter.timer = std::max(0.0f, g_meter.timer - std::clamp(float(g.time) - g_meter.clock, 0.0f, 0.1f));
        shown = (g_meter.from - g_meter.to) * (g_meter.timer / g_meter.duration) + g_meter.to;
    }
    g_meter.clock = float(g.time);
    world::Hud3D_SetMeter(P().ship->def, shown, powerFraction());
    return true;
}
// ---------------------------------------------------------------- per mode
const ape::PadState& pad() { return ape::Pad(0); }

// BENTLEY_SC_AUTOPLAY=1 (tests): every 2 s the ship is put into the current goal's trigger (the key first when the
// goal's trigger is a keypad and the ship has none), so a stage's scripts, warps, goals and the win run end to end
void autoplay(float dt) {
    static const bool on = std::getenv("BENTLEY_SC_AUTOPLAY") != nullptr;
    static float t = 0;
    if ((!on && !dbg::Autoplay()) || !P().ship || g.goal >= g.goals.size()) return;
    if ((t += dt) < 2.0f) return;
    t = 0;
    const Goal& G = g.goals[g.goal];
    if (G.entities.empty()) return;
    // TEST AID (autoplay only, never in normal play): (a mission, Sly 4's stages: a goal the teleports have not completed after 12 tries (24 s) -- keys behind a
    // vehicle swap, a gate on another floor -- is completed for the autoplay, traced as SC_AutoplayAssist; the
    // Hackpack's stages never take this path)
    static size_t triesGoal = size_t(-1);
    static int tries = 0;
    if (triesGoal != g.goal) triesGoal = g.goal, tries = 0;
    if (g.mission && !(g.subActive && !g.sub.Done()) && ++tries > 12) {
        ape::TraceCall("SC_AutoplayAssist", "%s completed @%d", G.name.c_str(), ape::Frame());
        tries = 0;
        completeGoal();
        return;
    }
    // (the nested sets first, SC09's waves: TEST AID, the enemies a wave waits for destroyed; its docking gate's trigger)
    std::string wantTrigger = G.entities.front();
    if (g.subActive && !g.sub.Done()) {
        const auto wanted = g.sub.Wanted();
        if (!wanted.empty()) {
            const std::string& type = wanted.front().first;
            if (type == "destroy" || type == "spawnerGroupDepleted") {
                int killed = 0;
                for (size_t i = 0; i < g.actors.size(); ++i) {
                    Actor& a = *g.actors[i];
                    if (!a.dead && a.dying < 0 && (a.kind == Kind::Drone || a.kind == Kind::Mine || a.kind == Kind::Giant || a.kind == Kind::Gunship))
                        enemyKilled(a, true, "autoplay"), ++killed;
                }
                // (nothing left to destroy three times running while the wave still counts -- SC09's field spawners do not
                // respawn in this port, see notes/PROGRESS.md: the wave's score counted for the autoplay)
                static int dry = 0;
                dry = killed ? 0 : dry + 1;
                if (dry >= 3) {
                    const std::string& what = wanted.front().second;
                    if (type == "destroy" && what.rfind("type:", 0) == 0) g.sub.Event("destroy", std::string(), what.substr(5));
                    else g.sub.Event(type, what, std::string());
                    ape::TraceCall("SC_AutoplayAssist", "%s: counted @%d", what.c_str(), ape::Frame());
                    return;
                }
                ape::TraceCall("SC_AutoplayAssist", "%s: %d destroyed @%d", wanted.front().second.c_str(), killed, ape::Frame());
                return;
            }
            if (type == "triggerEnter") wantTrigger = wanted.front().second;
        }
    }
    for (const TriggerVol& tv : g.phys.triggers) {
        if (tv.name != wantTrigger) continue;
        V3 target = mul(add(tv.lo, tv.hi), 0.5f);
        // a keypad on the way (the goal's gate is shut by lasers until a key is in): the key, then its lock
        for (const TriggerVol& kp : g.phys.triggers)
            if (kp.keyEvents && !kp.activated &&
                std::fabs(kp.lo[1] - tv.lo[1]) < 20) {
                if (P().hasKey) {
                    const world::Entity* key = world::Current().Get(P().keyEntity);
                    const world::Entity* hull = entityOf(*P().ship);
                    if (!key || !keypadAccepts(kp, key->name) || !hull || P().ship->keyAnchor < 0) continue;
                    // Centre the tether's rest position on the slot so the key reaches narrow volumes.
                    const Mat4 anchor = hull->world * hull->parts[size_t(P().ship->keyAnchor)].local;
                    const V3 rest = sub(posOf(anchor), colOf(anchor, 2));
                    target = add(mul(add(kp.lo, kp.hi), 0.5f), sub(P().ship->pos, rest));
                    break;
                }
                const Actor* key = nullptr;
                for (const auto& a : g.actors)
                    if (!a->dead && a->kind == Kind::Key && keypadAccepts(kp, a->name)) {
                        key = a.get();
                        break;
                    }
                if (!key) continue;
                target = key->pos;
                if (P().ship->keyAnchor < 0) {
                    // Use the nearest Shell garage on this floor before approaching its key.
                    float nearest = std::numeric_limits<float>::infinity();
                    for (const TriggerVol& garage : g.phys.triggers) {
                        if (garage.name.rfind("TriggerSpaceship_", 0) != 0 || std::fabs(garage.lo[1] - tv.lo[1]) >= 20) continue;
                        const V3 centre = mul(add(garage.lo, garage.hi), 0.5f);
                        const float distance = flatDist(P().ship->pos, centre);
                        if (distance >= nearest) continue;
                        nearest = distance;
                        target = centre;
                    }
                }
                break;
            }
        // BENTLEY_SC_AUTOPLAY_APPROACH="dx,dz[;dx,dz...]": the last gate from points that far off first, 4 s each (the
        // camera settles; the RPCS3 win recordings do the same: routes/scK_win3.json)
        static const char* approach = std::getenv("BENTLEY_SC_AUTOPLAY_APPROACH");
        static size_t approachGoal = size_t(-1), approachStep = 0;
        bool last = true;   // (the last goal with a place: the stage's win gate)
        for (size_t k = g.goal + 1; k < g.goals.size(); ++k) last = last && g.goals[k].entities.empty();
        // (BENTLEY_SC_AUTOPLAY_LAST=0: the last gate is left to the player / --input: drive-in tests)
        static const bool leaveLast = [] { const char* v = std::getenv("BENTLEY_SC_AUTOPLAY_LAST"); return v && *v == '0'; }();
        if (leaveLast && last) return;
        if (approach && last) {
            if (approachGoal != g.goal) approachGoal = g.goal, approachStep = 0;
            const char* p = approach;
            for (size_t k = 0; k < approachStep && p; ++k) p = std::strchr(p, ';'), p = p ? p + 1 : nullptr;
            float dx = 0, dz = 0;
            if (p && std::sscanf(p, "%f,%f", &dx, &dz) == 2) {
                ++approachStep;
                target[0] += dx, target[2] += dz;
                t = -2.0f;
            }
        }
        P().ship->pos = {target[0], P().ship->floorY, target[2]};
        shipBodyPlace(P().ship->pos, {0, 0, 0});
        ape::TraceCall("SC_Autoplay", "%s (%.1f %.1f)", G.name.c_str(), target[0], target[2]);
        // TEST AID (autoplay only): the other players' ships to the same place (allPlayersEnter goals), 1.5 m apart
        for (size_t i = 1; i < g.players.size(); ++i) {
            ForPlayer scope(i);
            if (!P().ship) continue;
            P().ship->pos = {target[0] + 1.5f * float(i), P().ship->floorY, target[2]};
            shipBodyPlace(P().ship->pos, {0, 0, 0});
        }
        return;
    }
}

// The Vortex and Warp updates query the strip from the pool's floor to 4 m above it.
// FUN_00223e60 and FUN_00224f18 apply an XZ impulse per PS3 update.
void updateVortices(float dt) {
#if BENTLEY_PHYSICS
    if (!g.phys.world || !P().ship || g.mode != Mode::Play || dbg::Noclip()) return;
    const float nominalUpdates = dt / (1.0f / 59.94f);
    bphys::World& physics = *g.phys.world;
    const agl::View view = world::Current().View(16.0f / 9.0f);
    const float tanY = std::tan(view.fovY * 3.14159265f / 360.0f);
    const auto project = [&](const bphys::Vec3& corner) {
        const V3 p = view.view.point({corner.x, corner.y, corner.z});
        return V3{0.5f - p[0] / (2.0f * p[2] * tanY * view.aspect),
                  0.5f + p[1] / (2.0f * p[2] * tanY), 0};
    };
    std::vector<bphys::BodyId> bodies;
    const size_t actorCount = g.actors.size();
    for (size_t i = 0; i < actorCount; ++i) {
        Actor& pool = *g.actors[i];
        const float radius = pool.vortexRadius;
        if (pool.dead || radius <= 0) continue;
        pool.vortexCooldown = std::max(0.0f, pool.vortexCooldown - dt);
        pool.warpCharge -= dt;
        const V3& center = pool.pos;
        const bphys::Aabb bounds{{center[0] - radius, center[1], center[2] - radius},
                                 {center[0] + radius, center[1] + 4.0f, center[2] + radius}};
        const V3 a = project(bounds.lo), b = project(bounds.hi);
        if ((a[0] < 0 && b[0] < 0) || (a[0] > 1 && b[0] > 1) ||
            (a[1] < 0 && b[1] < 0) || (a[1] > 1 && b[1] > 1)) continue;
        physics.queryAabb(bounds, bodies);
        for (bphys::BodyId id : bodies) {
            const bphys::Body* body = physics.body(id);
            if (!body || !body->isDynamic()) continue;
            // (a player's ship: that player's own state below)
            size_t owner = g.players.size();
            for (size_t k = 0; k < g.players.size(); ++k)
                if (g.players[k].ship && id == g.players[k].body) owner = k;
            const bool ship = owner < g.players.size();
            ForPlayer scope(ship ? owner : g.cur);
            if (pool.linkedWarp && !ship) continue;
            Actor* target = ship ? P().ship : static_cast<Actor*>(body->userData);
            if (!target || target->dead || target->dying >= 0 || target->health <= 0) continue;
            const bool captured = ship && target->vortexCapture > 0;
            if (pool.linkedWarp) {
                if (captured) continue;
                if (target->poolCapturePosition) {
                    pool.warpCharge += 2.0f * dt;
                    continue;
                }
            } else if (ship && !captured && (pool.vortexCooldown > 0 || target->vortexImmunity > 0)) continue;

            const float x = center[0] - target->pos[0], z = center[2] - target->pos[2];
            const float distance = std::sqrt(x * x + z * z);
            if (distance > 0.01f && distance < radius) {
                const float falloff = (radius - distance) / radius;
                const float pull = falloff * falloff * pool.vortexStrength;
                const bphys::Vec3 inward{x / distance, 0, z / distance};
                const bphys::Vec3 tangent{-inward.z, 0, inward.x};
                bphys::Vec3 impulse;
                if (captured) impulse = tangent * (0.2f * pull * pool.vortexStrength);
                else if (falloff >= 0.5f) impulse = inward * (pull * pool.vortexStrength);
                else impulse = inward * pull + tangent * (0.2f * (1.0f - falloff) * falloff * pool.vortexStrength);
                impulse = impulse * nominalUpdates;
                physics.applyLinearImpulse(id, impulse);
                if (ship) target->vel = {body->linVel.x, 0, body->linVel.z};
                ape::TraceCall("SC_VortexImpulse", "%s %s %.6f %.6f %.6f from %.6f %.6f toward %.6f %.6f @%d",
                               pool.name.c_str(), target->def.c_str(), distance, impulse.x, impulse.z,
                               target->pos[0], target->pos[2], center[0], center[2], ape::Frame());
            }
            if (distance >= 1.0f || captured) continue;
            if (ship) {
                if (pool.linkedWarp) {
                    // FUN_00224f18 resolves Spawn_<instance> and replaces only X and Z.
                    const std::string destination = "Spawn_" + pool.name;
                    Mat4 at;
                    if (world::Current().PointWorld(destination, &at)) {
                        target->pos[0] = at.at(0, 3);
                        target->pos[2] = at.at(2, 3);
                        shipBodyPlace(target->pos, {});
                    }
                    ape::TraceCall("SC_LinkedWarp", "%s to %s (%.3f %.3f %.3f) @%d",
                                   pool.name.c_str(), destination.c_str(), target->pos[0], target->pos[1],
                                   target->pos[2], ape::Frame());
                }
                target->poolCapturePosition = target->pos;
                target->vortexCapture = 0.4f;
                target->vortexHeading = facing(6.283f * ape::GameRng().Unit());
                target->vel = {};
                physics.setLinearVelocity(id, {});
                if (pool.linkedWarp) {
                    lifetimeState(pool, "OnSuckedIn");
                } else {
                    pool.vortexCooldown = 1.0f;
                    if (P().triggerHurt <= 0) {
                        shipDamage(5.0f, "environmental", "vortex");
                        P().triggerHurt = 0.25f;
                    }
                }
                lifetimeState(pool, "OnSpitOut");
                if (world::Entity* e = entityOf(*target)) world::Current().SetVisible(*e, false);
                if (world::Entity* reticle = world::Current().Get(P().reticle)) world::Current().SetVisible(*reticle, false);
                ape::TraceCall("SC_VortexCapture", "%s %s @%d", pool.name.c_str(), target->def.c_str(), ape::Frame());
            } else if (target->kind == Kind::Drone) {
                enemyKilled(*target, true, "warp");
            }
        }
        pool.warpCharge = std::clamp(pool.warpCharge, 0.0f, 0.5f);
    }
#else
    (void)dt;
#endif
}

void updatePlay(float dt, uint32_t pressed, uint32_t held) {
    g.time += dt;
    autoplay(dt);
    updateVortices(dt);
    if (g.mode != Mode::Play) return;
    // Developer health poke for the loss route. BENTLEY_SC_LOSE_AT=FRAME[:SEAT], with seat 1 as the default.
    static bool lost = false;
    if (static const char* lose = std::getenv("BENTLEY_SC_LOSE_AT"); lose && !lost) {
        int frame = 0, seat = 1;
        if (std::sscanf(lose, "%d:%d", &frame, &seat) >= 1 && ape::Frame() >= frame &&
            seat >= 1 && size_t(seat) <= g.players.size()) {
            ForPlayer scope(size_t(seat - 1));
            if (P().ship && P().ship->health > 0) {
                lost = true;
                shipDamage(P().ship->health, "test", "test");
            }
        }
    }
    colPartsFollow(dt);
    // every player's ship (SystemCrackerShip::vf10 for each slot's controllable), each with its own pad: player 1 the
    // frame's pad (port 0, the keyboard), player 2 port 1
    for (size_t i = 0; i < g.players.size(); ++i) {
        ForPlayer scope(i);
        if (!P().ship) continue;
        const ape::PadState& playerPad = i == 0 ? pad() : ape::Pad(P().port);
        const uint32_t playerPressed = i == 0 ? pressed : playerPad.pressed, playerHeld = i == 0 ? held : playerPad.buttons;
        const bool captured = P().ship->vortexCapture > 0;
        P().meleeHurt = std::max(0.0f, P().meleeHurt - dt);
        P().meleeDamage = 0;
        updateShip(dt, playerPad, playerHeld);
        if (P().meleeDamage > 0) {
            // FUN_0013ad60 gates melee for the ship. The attacker remains active.
            P().meleeHurt = 0.25f;
            shipDamage(P().meleeDamage, "melee", P().meleeSource);
            if (g.mode != Mode::Play) return;
        }
        if (!captured) {
            P().triggerHurt = std::max(0.0f, P().triggerHurt - dt);
            updateLasso(dt, playerPressed, playerHeld);
        }
        // (the comparison with the original's SystemCrackerShip::vf10: position, health, score, yaw per frame)
        if (i == 0)
            ape::TraceCall("SC_Ship", "%.4f %.3f %.3f %.3f %.1f %d %.3f @%d", dt, P().ship->pos[0], P().ship->pos[1], P().ship->pos[2], P().ship->health, g.score,
                           P().ship->yaw, ape::Frame());
        else
            ape::TraceCall("SC_Ship2", "%zu %.3f %.3f %.3f %.1f %.3f @%d", i + 1, P().ship->pos[0], P().ship->pos[1], P().ship->pos[2], P().ship->health,
                           P().ship->yaw, ape::Frame());
    }
    g.droneNeighbors[g.droneNeighborRead ^ 1u].clear();
    for (size_t i = 0; i < g.actors.size(); ++i) {
        Actor& a = *g.actors[i];
        if (a.dead || a.kind == Kind::Ship || a.kind == Kind::Shot || a.kind == Kind::EnemyShot || a.kind == Kind::Pickup ||
            (P().hasKey && a.entity == P().keyEntity)) continue;
        if (a.dying >= 0) {
            // its destroy state runs; then the actor goes (a Target's entity stays: its script hides or kills it)
            const bool scriptedRetirement = (a.kind == Kind::Drone && a.spawner >= 0) || a.kind == Kind::Giant || a.parentEntity >= 0;
            const world::Entity* e = scriptedRetirement ? entityOf(a) : nullptr;
            if (e && e->lifetime) {
                // FUN_0014afd8 keeps the drone until its authored destroy state finishes.
                if (e->lifetime->Finished()) removeActor(a);
            } else if ((a.dying -= dt) < 0) {
                if (a.kind == Kind::Target) a.dead = true, a.entity = -1;
                else removeActor(a);
            }
            continue;
        }
        // (its target: the nearest player's ship, the original's AI rule; that player's damage and state)
        const Player* target = nearestPlayer(a.pos);
        ForPlayer scope(target ? size_t(target - g.players.data()) : g.cur);
        updateEnemy(a, dt);
    }
    g.droneNeighborRead ^= 1u;
    updateFirewalls(dt);
    updateShots(dt);
    updatePickups(dt);
    updateTriggers();
    updateLasers(dt);
    updateSpawners(dt);
    // the nested goal sets (SC09's waves): a spawner group whose spawners have all spawned their limit and lost them
    // is depleted (spawnerGroupDepleted), and the tree's waits
    if (g.subActive) {
        for (const auto& [group, list] : g.groups) {
            bool any = false, done = !list.empty();
            for (int si : list) {
                const Spawner& sp = g.spawners[size_t(si)];
                any = any || sp.spawned > 0;
                done = done && sp.limit > 0 && sp.spawned >= sp.limit && sp.alive == 0;
            }
            if (any && done && g.depletedGroups.insert(group).second) g.sub.Event("spawnerGroupDepleted", group, std::string());
        }
        g.sub.Update(dt);
    }
    // the goals' timers (GoalTimer: a survival goal completes; a nested NOR timer fails the stage); the level's
    // "Timer" HUD (Scripts/Levels/UI/Timer: STATIC_Timer, its 3D text) counts the time left down as m:ss while one
    // runs (RPCS3 stage N: "2:57" in the green lozenge under the ship), hidden otherwise
    {
        static std::string shown;
        static int shownLeft = -1;
        std::string& want = g_countdown;
        want.clear();
        int left = -1;
        float warn = 10;
        if (g.goal < g.goals.size() && !g.goals[g.goal].final) {
            const Goal& G = g.goals[g.goal];
            const float limit = G.failTimer > 0 ? G.failTimer : G.timer;
            warn = G.timerWarn;
            if (limit > 0) {
                left = std::max(0, int(std::ceil(limit - G.elapsed - dt)));
                char b[16];
                std::snprintf(b, sizeof b, "%d:%02d", left / 60, left % 60);
                want = b;
            }
        }
        if (want != shown) {
            if (want.empty()) Hud_Hide("Timer");
            else {
                const bool tick = !shown.empty() && shownLeft > 0 && left >= 1 && float(shownLeft - 1) <= warn;
                Hud_Show("Timer", want);
                // (C8e07c0::vf10: the last seconds show it again with a trigger: the lifetime's onUpdate, .Scroll; as
                // Spark Runner's hudTimer)
                if (tick) Hud_Retrigger("Timer");
            }
            shown = want;
        }
        shownLeft = left;
    }
    if (g.goal < g.goals.size() && !g.goals[g.goal].final) {
        Goal& G = g.goals[g.goal];
        G.elapsed += dt;
        if (G.timer > 0 && G.elapsed >= G.timer) completeGoal();
        else if (G.failTimer > 0 && G.elapsed >= G.failTimer && !std::getenv("BENTLEY_SC_AUTOPLAY")) {
            ape::TraceCall("SC_GoalTimeOut", "%s @%d", G.name.c_str(), ape::Frame());
            setMode(Mode::Fail);
        }
    }
    // the final goal's wait: the goal completes (its CutsceneComplete win script: Sly 4's missions); a final goal
    // without one is the stage's end itself
    if (g.goal < g.goals.size() && g.goals[g.goal].final) {
        if (g.goalWait >= 0 && (g.goalWait -= dt) < 0) {
            if (g.goals[g.goal].setComplete.empty()) winStage();
            else completeGoal();
        }
    }
    if (pressed & ape::Pad_Start) {
        // the shared pause menu (game/pausemenu.cpp), its Challenges page with the stage's challenges
        setMode(Mode::Pause), PauseMenu_Open(g.mission ? PauseChallenges{} : PauseMenu_Challenges(g_arcade, g.game, "SC"));
    }
}

// GameApp's restart of the stage (the pause menu's Restart, a destroyed ship): the level reloaded (FUN_00356f40, state
// 6) behind the restart page -- the hacking code in, the black page with the Sly mask only (FUN_0028d46c on
// DeathWipe), the code out -- and the new mechanic starts at its challenges (FUN_002beb18), as Spark Runner's and Alter
// Ego's: the same GameApp path for every minigame
void restartStage() {
    setMode(Mode::Loading);
    LevelWipe_Start([] { return loadStage(g.game); }, [] {
        if (g.mode != Mode::Loading) return;
        if (g.mission) return setMode(Mode::Intro);
        g_arcade.game = g_arcade.cursor = g.game;
        g.stageChallenges = true;
        g_arcade.SetMenu(arcade::Menu::Challenges);
        setMode(Mode::Menu);
    }, true);
}

void cleanupDead() {
    const auto isShip = [](const Actor* a) {
        for (const Player& pl : g.players)
            if (a == pl.ship) return true;
        return false;
    };
    g.actors.erase(std::remove_if(g.actors.begin(), g.actors.end(), [&](const std::unique_ptr<Actor>& a) { return a->dead && !isShip(a.get()); }),
                   g.actors.end());
}


} // namespace

// ---------------------------------------------------------------- public
bool Active() { return g.mode != Mode::Off; }

void Save_Load() { g_arcade.Load(); }

void EnterFromCabinet(GameApp& app) {
    g.app = &app;
    g_arcade.fromCabinet = false;
    Save_Load();
    hudBuild();
    if (!loadLevel("SystemCrackerA")) return;
    g_arcade.cursor = 0;
    // the grid's background: the arcade's level seen from its camera, nothing spawned
    g_arcade.SetMenu(arcade::Menu::Grid);
    setMode(Mode::Menu);
}

// back to the arcade behind the LevelWipe (game/levelwipe.cpp, hp-gui4): the grid's ○, the cabinet challenges' ○, the
// stage's exit when it came from the cabinet, --leak-loads
void LeaveToArcade(GameApp& app) {
    g_arcade.SetMenu(arcade::Menu::None);
    g_arcade.ClearPrompts();
    setMode(Mode::Loading);
    GameApp* a = &app;
    LevelWipe_Start([a] {
        setMode(Mode::Off);
        g_arcade.HideMenu();
        g_arcade.fromCabinet = false;
        clearStage();
        world::Current().Unload();
        snd::SoundMgr_StopMusic();
        Hud_Clear();   // (FrontEnd_Resume loads the arcade's HUDs again; the stage's point into its XMBs)
        FrontEnd_Resume(*a, "SystemCracker");
        return true;
    });
}

void EnterStageFromCabinet(GameApp& app, int cell) {
    Save_Load();
    hudBuild();
    g.app = &app;
    g_arcade.fromCabinet = true;   // (○ on its challenges: back to the arcade)
    g_arcade.cursor = std::clamp(cell, 0, std::max(0, int(g_arcade.games.size()) - 1));
    setMode(Mode::Loading);
    ape::TraceCall("SC_FromCabinet", "%d", g_arcade.cursor);
    // the FrontEnd's LevelWipe; the stage loads behind it; its own wipe's outro shows its challenges
    LevelWipe_Start([] { return loadStage(g_arcade.cursor); }, [] {
        if (g.mode == Mode::Loading) g_arcade.SetMenu(arcade::Menu::Challenges), setMode(Mode::Menu);
    });
}

void StartMission(GameApp& app, const std::string& levelName) {
    g.app = &app;
    g.mission = true;
    g.missionLevel = levelName;
    g.missionState = 0;
    g_arcade.fromCabinet = false;
    hudBuild();
    ape::TraceCall("SC_Mission", "%s", levelName.c_str());
    if (loadStage(-1) && P().ship) setMode(Mode::Intro), g.score = mission::CarriedScore();
    else g.missionState = 2, ape::Log("systemcracker: mission %s could not start (no level or no ship)", levelName.c_str());
}

int MissionState() { return g.mission ? g.missionState : 0; }
int MissionScore() { return g.mission ? g.score : 0; }
int Players() { return g.mode == Mode::Off ? 1 : int(g.players.size()); }

void EndMission() {
    if (!g.mission) return;
    setMode(Mode::Off);
    clearStage();
    world::Current().Unload();
    snd::SoundMgr_StopMusic();
    Hud_Clear();
    FreezeScreen_Clear();
    g.mission = false;
    g.missionState = 0;
}

void StartLevel(GameApp& app, const std::string& levelName) {
    // (developers: --level SystemCrackerGrid opens the cabinet's stage grid)
    if (levelName == "SystemCrackerGrid") return EnterFromCabinet(app);
    Save_Load();
    hudBuild();
    for (size_t i = 0; i < g_arcade.games.size(); ++i)
        if (g_arcade.games[i].level == levelName) {
            // (BENTLEY_SC_FROMCABINET=1: as from the cabinet's grid: the LevelWipe, the stage's challenges)
            if (std::getenv("BENTLEY_SC_FROMCABINET") || std::getenv("BENTLEY_FROMCABINET")) return EnterStageFromCabinet(app, int(i));
            g_arcade.cursor = int(i);
            startStage(int(i));
            return;
        }
    ape::Log("systemcracker: %s is not a stage of the arcade", levelName.c_str());
}

namespace {
// FXTrail (FUN_0004c648, FUN_00254c68). The ring holds up to Length
// seconds of paired endpoints and leaves one slot open for the write cursor.
struct Trail {
    struct Sample {
        std::array<V3, 2> points{};
        std::array<float, 2> alpha{};
    };

    int entity = -1;
    std::array<V3, 2> offsets{};
    V3 previousPosition{};
    float previousYaw = 0;
    std::array<float, 2> pointStep{};
    uint8_t colour[4]{};
    float sampleTime = 0, remainder = 0, remaining = 0;
    float distanceToAlpha = 0, maxStepChange = 0, fadeTime = 0, uvScale = 1;
    bool additive = false;
    std::string texture;
    std::vector<Sample> samples;
    size_t next = 0, count = 0, detachedSteps = 0;

    const Sample& recent(size_t offset) const {
        return samples[(next + samples.size() - 1 - offset) % samples.size()];
    }
    void append(const Sample& sample) {
        samples[next] = sample;
        next = (next + 1) % samples.size();
        count = std::min(count + 1, samples.size() - 1);
    }
};
std::vector<Trail> g_trails;
void trailsClear() { g_trails.clear(); }
// the stage's counters (--leak-check)
const bool g_leakCounters = [] {
    leak::Provide("sc.actors", [] { return double(g.actors.size()); });
    leak::Provide("sc.trails", [] {
        size_t n = 0;
        for (const Trail& t : g_trails) n += 1 + t.count;
        return double(n);
    });
#if BENTLEY_PHYSICS
    leak::Provide("sc.bodies", [] { return g.phys.world ? double(g.phys.world->bodyCount()) : 0.0; });
#endif
    return true;
}();
void trailStart(Director& d, const ape::XmbNode& n) {
    static const ape::TuneRef defaultRate("FX.Trail.FrameRate");
    static const ape::TuneRef defaultAcceleration("FX.Trail.PointAccelMax");
    Trail t;
    t.entity = d.Object(attr(n, "object"));
    const world::Entity* e = world::Current().Get(t.entity);
    if (!e) return;

    const float zero[3] = {0, 0, 0};
    n.GetVec3(0xce80b9ffu, t.offsets[0].data(), zero);
    n.GetVec3(0xce80b9feu, t.offsets[1].data(), zero);
    Trail::Sample initial;
    n.GetVec3(0x8cb0b050u, initial.points[0].data(), zero);
    n.GetVec3(0x8cb0b04fu, initial.points[1].data(), zero);
    for (V3& point : initial.points) point = e->world.point(point);
    t.previousPosition = posOf(e->world);
    t.previousYaw = yawOf(colOf(e->world, 2));

    const uint8_t white[4] = {255, 255, 255, 255};
    n.GetColour(ape::HashName("color"), t.colour, white);
    float rate = fattr(n, "FrameRate", -1);
    if (rate <= 0) rate = defaultRate->f;
    if (!(rate > 0) || !std::isfinite(rate)) return;
    t.sampleTime = 1.0f / rate;
    const float length = fattr(n, "Length", 0.5f);
    const size_t capacity = length < 0 ? 576 : size_t(std::clamp(length / t.sampleTime, 2.0f, 576.0f));
    t.remaining = fattr(n, "lifetime", 1.0f);
    if (t.remaining < 0) t.remaining = std::numeric_limits<float>::max();
    t.fadeTime = std::clamp(fattr(n, "FadeTime", 0.05f), 0.0f, t.remaining);
    t.uvScale = fattr(n, "h_0028c84a", 1);
    const float alphaSpeed = fattr(n, "AlphaSpeed", 75);
    t.distanceToAlpha = (alphaSpeed >= 1e-5f ? 1.0f / alphaSpeed : 1e6f) / t.sampleTime;
    const float acceleration = fattr(n, "h_c1c61801", -1);
    t.maxStepChange = (acceleration < 0 ? defaultAcceleration->f : acceleration) * t.sampleTime;
    t.additive = ape::HashName(attr(n, "blendmode")) == ape::HashName("additive");
    t.texture = attr(n, "Texture");
    t.samples.resize(capacity);
    t.append(initial);
    ape::TraceCall("SC_Trail", "%s %s", e->name.c_str(), t.texture.c_str());
    g_trails.push_back(std::move(t));
}

void trailsUpdate(float dt) {
    world::World& w = world::Current();
    for (Trail& t : g_trails) {
        t.remainder += dt;
        const size_t steps = size_t(t.remainder / t.sampleTime);
        t.remainder -= float(steps) * t.sampleTime;
        if (t.remaining <= 0) {
            t.count -= std::min(steps, t.count);
            continue;
        }

        const world::Entity* e = w.Get(t.entity);
        if (t.entity >= 0 && (!e || !e->visible)) {
            // FUN_002570e8 pins the head at the last pose on detach. The
            // degenerate samples pull the remaining ribbon through that point.
            t.entity = -1;
            t.remaining = float(t.samples.size()) * t.sampleTime;
        }
        if (t.entity < 0) {
            Trail::Sample pinned = t.recent(0);
            pinned.alpha = {1, 1};
            for (size_t i = 0; i < steps; ++i) t.append(pinned);
            t.detachedSteps += steps;
            t.remaining -= dt;
            continue;
        }

        // FUN_002573e8 interpolates the endpoint poses at the trail's own
        // rate. Alpha is proportional to sample distance with acceleration
        // limited independently for each edge.
        const V3 position = posOf(e->world);
        const V3 displacement = sub(position, t.previousPosition);
        const float turn = wrapPi(yawOf(colOf(e->world, 2)) - t.previousYaw);
        for (size_t i = 1; i <= steps; ++i) {
            const float fraction = float(i) / float(steps);
            const Mat4 pose = placeAt(add(t.previousPosition, mul(displacement, fraction)), t.previousYaw + fraction * turn);
            const float fade = t.fadeTime > 0 ? std::clamp((t.remaining - dt * fraction) / t.fadeTime, 0.0f, 1.0f) : 1.0f;
            Trail::Sample sample;
            for (size_t edge = 0; edge < sample.points.size(); ++edge) {
                sample.points[edge] = pose.point(t.offsets[edge]);
                const float distance = len(sub(sample.points[edge], t.recent(0).points[edge]));
                float& step = t.pointStep[edge];
                step += std::clamp(distance - step, -t.maxStepChange, t.maxStepChange);
                sample.alpha[edge] = std::min(step * t.distanceToAlpha, 1.0f) * fade;
            }
            t.append(sample);
        }
        t.previousPosition = position;
        t.previousYaw = wrapPi(t.previousYaw + turn);
        t.remaining -= dt;
    }
    std::erase_if(g_trails, [](const Trail& t) { return t.count == 0; });
}

void queueTrails(const agl::Level& level) {
    std::vector<agl::HudVertex> vertices;
    for (const Trail& t : g_trails) {
        if (t.count < 2) continue;
        vertices.clear();
        vertices.reserve(2 * t.count);
        const float capacity = float(t.samples.size());
        // FUN_00258878 maps U across the strip and V down the entire ring.
        const float alphaHead = t.remaining < 0 ? float(t.count) / capacity : 1.0f;
        for (size_t i = 0; i < t.count; ++i) {
            const Trail::Sample& sample = t.recent(i);
            const float v = (float(i) * t.uvScale - float(t.detachedSteps)) / capacity;
            const float taper = std::max(0.0f, alphaHead - float(i) / (capacity - 1));
            for (size_t edge = 0; edge < sample.points.size(); ++edge) {
                const V3& p = sample.points[edge];
                vertices.push_back({p[0], p[1], p[2], float(edge), v, t.colour[0], t.colour[1], t.colour[2],
                                    uint8_t(taper * sample.alpha[edge] * t.colour[3])});
            }
        }
        agl::WorldTrailStrip(level, t.texture, vertices.data(), int(vertices.size()), t.additive);
    }
}
}  // namespace

namespace {
void queueKeyTether(const agl::Level& level) {
    const Actor* ship = P().ship;
    if (!P().hasKey || !ship || ship->keyAnchor < 0 || ship->gunPart < 0) return;
    const world::Entity* hull = entityOf(*ship);
    const world::Entity* key = world::Current().Get(P().keyEntity);
    if (!hull || !key || !hull->visible || !key->visible) return;

    // FUN_001440d0 uses the gun and spring as endpoints. The control
    // points are the midpoints from the anchor to those endpoints.
    const V3 start = posOf(hull->world * hull->parts[size_t(ship->gunPart)].local);
    const V3 anchor = posOf(hull->world * hull->parts[size_t(ship->keyAnchor)].local);
    const V3 end = ship->keySpringPos;
    const V3 control1 = mul(add(start, anchor), 0.5f);
    const V3 control2 = mul(add(anchor, end), 0.5f);
    constexpr int segments = 9;
    std::array<V3, segments + 1> points, normals;
    for (int i = 0; i <= segments; ++i) {
        const float t = float(i) / segments, u = 1.0f - t;
        points[i] = add(add(mul(start, u * u * u), mul(control1, 3.0f * u * u * t)),
                        add(mul(control2, 3.0f * u * t * t), mul(end, t * t * t)));
        const float tangentT = std::clamp(t, 0.0001f, 0.9999f);
        const float tangentU = 1.0f - tangentT;
        const V3 tangent = norm(add(add(mul(sub(control1, start), 3.0f * tangentU * tangentU),
                                        mul(sub(control2, control1), 6.0f * tangentU * tangentT)),
                                    mul(sub(end, control2), 3.0f * tangentT * tangentT)));
        V3 normal{-tangent[2], 0, tangent[0]};
        const float length = len(normal);
        if (length >= 0.001f) normal = mul(normal, 1.0f / length);
        const float taper = 1.0f - float(std::max(0, i - 5)) / 5.0f;
        normals[i] = mul(normal, taper * (i == segments ? 0.5f : 1.0f));
    }

    // Two strips on each side, with a translucent centre and a faded last knot.
    constexpr float widths[] = {0.75f, 0.65f, 0.0f};
    using Color = std::array<uint8_t, 4>;
    constexpr Color colors[] = {{102, 255, 51, 192}, {153, 255, 102, 192}, {255, 255, 0, 16}};
    std::array<agl::HudVertex, segments * 24> vertices;
    size_t count = 0;
    for (float side : {1.0f, -1.0f}) {
        for (int strip = 0; strip < 2; ++strip) {
            const auto emit = [&](int knot, int edge) {
                const V3 p = add(points[knot], mul(normals[knot], side * widths[edge]));
                const Color& c = colors[edge];
                vertices[count++] = {p[0], p[1], p[2], 0, 0, c[0], c[1], c[2], knot == segments ? uint8_t(0) : c[3]};
            };
            for (int i = 0; i < segments; ++i) {
                emit(i, strip);
                emit(i + 1, strip);
                emit(i + 1, strip + 1);
                emit(i, strip);
                emit(i + 1, strip + 1);
                emit(i, strip + 1);
            }
        }
    }
    agl::WorldTriangles(level, {}, vertices.data(), int(vertices.size()), false, true);
}
}  // namespace

void QueueWorldEffects() {
    if (!Active()) return;
    const agl::Level* level = world::Current().Render();
    if (!level) return;
    queueTrails(*level);
    // (each player's key tether and beam loop)
    for (size_t i = 0; i < g.players.size(); ++i) {
    ForPlayer scope(i);
    queueKeyTether(*level);
    if (!P().canLoop || (!P().looping && P().loopRemnants.empty() && P().loopGrids.empty())) continue;
    for (const auto& trail : P().loopRemnants) {
        queueLoopRibbon(*level, trail.points.data(), trail.left, trail.age, false, true, trail.brokenTime);
        queueLoopRibbon(*level, trail.points.data() + trail.right, trail.points.size() - trail.right, trail.age, true, false, trail.brokenTime);
    }
    for (const auto& loop : P().loopGrids) {
        if (loop.visible) agl::WorldTriangles(*level, "#1b7db8c2", loop.grid.data(), int(loop.grid.size()), false);
        // FUN_00137c4c draws the closed outline on every update, even when the grid is hidden.
        queueLoopRibbon(*level, loop.border.data(), loop.border.size(), loop.age, false, false);
    }
    queueLoopRibbon(*level, P().loop.data(), P().loop.size(), P().loopAge, false, false);
    }
}

bool Action(Director& d, const ape::XmbNode& a) {
    if (!Active()) return false;
    const uint32_t k = a.NameHash();
#if BENTLEY_PHYSICS
    if (k == ape::HashName("SpawnDebris")) {
        if (g.phys.world) g.phys.debris.Spawn(*g.phys.world, d, a, "SC_Debris");
        return true;
    }
#endif
    if (k == ape::HashName("SetAistate")) {
        const int entity = d.Object(attr(a, "object"));
        const uint32_t state = ape::HashName(attr(a, "state"));
        const auto actor = std::find_if(g.actors.begin(), g.actors.end(), [entity](const auto& item) {
            return !item->dead && item->entity == entity;
        });
        if (actor == g.actors.end()) return false;
        Actor& target = **actor;
        if (target.kind == Kind::Barrier) {
            if (state != ape::HashName("GUARD_WAIT")) return false;
            target.firewallWaiting = true;
            target.firewallGuarding = false;
            ape::GameRng().Step();
            return true;
        }
        DroneSteering& ai = target.drone;
        if (state == ape::HashName("RandomMove") && droneClass(target)) {
            // C8d31e8::vfe0 seeds three brain parameters after state entry.
            auto& rng = ape::GameRng();
            rng.Step();
            rng.Step();
            rng.Step();
            rng.Step();
#if BENTLEY_PHYSICS
            if (target.kind == Kind::Giant && ai.state != DroneState::RandomMove && g.phys.world) {
                g.phys.world->removeBody(target.body);
                target.body = bphys::kNoBody;
            }
#endif
            ai.state = DroneState::RandomMove;
            ai.targetYaw = target.yaw;
            findGun(target);
            return true;
        }
        const bool followsParent = target.kind == Kind::Gunship && target.parentEntity >= 0 && !target.orbits &&
                                   state == ape::HashName("Follow");
        if (target.kind != Kind::Drone && !followsParent) return false;
        if (followsParent) {
            ai.targetYaw = target.yaw;
            findGun(target);
        }
        // FUN_000594ac dispatches the authored brain state; C8d31e8::vfe0 initializes it.
        if (state == ape::HashName("Forward")) {
            ai.state = DroneState::Forward;
            ape::GameRng().Step();
        } else if (state == ape::HashName("Follow")) {
            ai.state = DroneState::Follow;
            ai.followPhase = 0;
            ape::GameRng().Step();
        } else if (state == ape::HashName("MineDropRandomMove")) {
            ai.state = DroneState::MineDropMove;
            auto& rng = ape::GameRng();
            rng.Step();   // C8d31e8's general state entry
            rng.Unit();   // the move state's unused starting angle
            rng.Unit();
            if (ai.mineRate > 0) (*actor)->mineTimer = rng.Unit() / ai.mineRate;
            rng.Unit();
        } else if (state == ape::HashName("MineDropRandomRotate")) {
            ai.state = DroneState::MineDropRotate;
            ape::GameRng().Step();
        } else {
            return false;
        }
        return true;
    }
    if (k == 0x3f74df1au) {   // EnableSpawnerGroup: Enable, SpawnerGroup
        bool on = true;
        a.GetBool(ape::HashName("Enable"), &on, true);
        enableGroup(attr(a, "SpawnerGroup"), on);
        return true;
    }
    if (k == ape::HashName("EnableSpawner")) {
        bool on;
        a.GetBool(ape::HashName("Enable"), &on, true);
        enableSpawner(attr(a, "Spawner"), on);
        return true;
    }
    if (k == 0x53017fa7u) {   // an entity's state ("activate": the enemy generators open)
        const std::string ent = attr(a, "Entity"), state = attr(a, "state");
        ape::TraceCall("SC_EntityState", "%s %s", ent.c_str(), state.c_str());
        if (world::Entity* e = world::Current().Find(ent)) {
            if (e->lifetime) e->lifetime->ChangeState(state);
            world::Current().PlayAnim(*e, state, 1, 0.1f, world::EndState::Hold, false);
        }
        return true;
    }
    if (k == 0x80e15258u) {   // a player to a spawn point (the warps' end): playerIndex 0 / 1 (SC09's floors move both)
        const int index = numattr(a, "playerIndex", 0);
        if (index >= 0 && size_t(index) < g.players.size()) {   // (no such player: nothing, SC09 alone)
            ForPlayer scope{size_t(index)};
            spawnShip(attr(a, "SpawnPt"));
        }
        if (g.mode == Mode::Teleport) setMode(Mode::Play);
        return true;
    }
    if (k == 0xdf62e746u) {   // a player's controllable becomes EntityDef (SetPlayerAsSpaceship / Tank / Speeder: the garages)
        const int index = numattr(a, "playerIndex", 0);
        const std::string def = attr(a, "EntityDef");
        if (index >= 0 && size_t(index) < g.players.size() && !def.empty()) {
            ForPlayer scope{size_t(index)};
            if (P().ship && P().ship->def != def) {
                P().vehicle = def;
                swapVehicleHere();
            }
        }
        return true;
    }
    if (k == ape::HashName("FXTrail")) {
        trailStart(d, a);
        return true;
    }
    if (k == ape::HashName("EnableCollision")) {
        bool on = true;
        a.GetBool(ape::HashName("Enable"), &on, true);
        const std::string body = attr(a, "worldRB");
        if (!body.empty()) {
            ape::TraceCall("SC_Collision", "%s %d%s", body.c_str(), int(on), enableLevelBody(body, on) ? "" : " (no body)");
        } else {
            // (the Entity / part form, FUN_000452f0's other branch: the entity's own collision through its vf5c; no
            // System Cracker stage uses it)
            ape::TraceCall("SC_Collision", "entity %s %d (not handled)", attr(a, "Entity").c_str(), int(on));
        }
        return true;
    }
    if (k == ape::HashName("EnableLaser") ||
        k == ape::HashName("CameraShake") || k == 0xefe548e4u ||
        k == ape::HashName("SetEntity") || k == ape::HashName("FreezeEntity") || k == 0xe61291feu || k == 0xec00cc0fu ||
        k == ape::HashName("StartSequence") || k == ape::HashName("EndSequence") || k == ape::HashName("SyncSequence") ||
        k == ape::HashName("Wait")) {
        // These effects and sequence actions are counted in the trace.
        if (k == ape::HashName("EnableLaser")) {
            // The original EnableLaser reader (Sly 4 FUN_00072ea8) defaults Enable to false.
            bool on = false;
            a.GetBool(ape::HashName("Enable"), &on, false);
            // LaserGroup (a group's lasers) or LaserInst (one laser: stage T's sequences switch them one by one)
            std::string which = attr(a, "LaserGroup").empty() ? attr(a, "LaserInst") : attr(a, "LaserGroup");
            if (which.empty()) which = attr(a, "LaserFieldInst");   // (h_6e6a93d5: stages F / H switch fields off)
            ape::TraceCall("SC_Laser", "%s %d", which.c_str(), int(on));
            enableLasers(which, on);
        }
        return true;
    }
    if (k == 0x661993c7u) {   // the freeze screen (HACK COMPLETE: game/freezescreen.h); its sequence waits for it
        const float duration = FreezeScreen_Start(a);
        if (duration > 0) {
            // WinSystemCracker starts HackComplete at its 0.3 s TimeEvent.
            // Use the clip's end on that timeline even if a frame crosses it.
            if (g.mode == Mode::Win && attr(a, "FreezeScreenType") == "HackComplete")
                g.winFireEnd = 0.3f + duration;
            d.WaitFor(duration);
        } else g.message = attr(a, "message"), g.messageTime = 3;   // (a level without the HUD: the text alone)
        return true;
    }
    return false;
}

bool Broadcast(const std::string& group, const std::string& event, const ape::XmbNode& action, int sender) {
    if (!Active()) return false;
    ape::TraceCall("SC_Broadcast", "%s %s @%d", group.c_str(), event.c_str(), ape::Frame());
    // the SystemCracker components (CompSystemCracker_SwitchTrigger1 / 2: FUN_001e0180) listen on the group
    // "SystemCracker" (FUN_0035c0d4); their handler (FUN_00225ce8) puts the entity's lifetime into the state named by
    // the event when it has one (SYS_*_SCSwitchATrigger*'s EndTrigger1 .. 6)
    if (group == "SystemCracker")
        for (const auto& actor : g.actors) {
            if (actor->dead || !hasState(*actor, event.c_str())) continue;
            const world::EntityDef* d = defOf(actor->def);
            if (d && hasComponentType(*d, "SystemCracker")) lifetimeState(*actor, event.c_str());
        }
    if (event == "Teleport") {
        // FUN_00145000 takes the destination of the pull from the broadcast's trigger sender.
        const world::Entity* trigger = world::Current().Get(sender);
        if (!trigger || !P().ship) return true;
        // (a broadcast: every player's ship takes the pull towards the trigger)
        for (size_t i = 0; i < g.players.size(); ++i) {
            ForPlayer scope(i);
            if (!P().ship) continue;
            P().warp = {};
            P().warp.center = posOf(trigger->world);
            P().warp.targetYaw = P().ship->yaw;
            P().ship->vel = {};
            shipBodyPlace(P().ship->pos, P().ship->vel);
            if (world::Entity* reticle = world::Current().Get(P().reticle)) world::Current().SetVisible(*reticle, false);
        }
        setMode(Mode::Teleport);
        return true;
    }
    if (event == "ChangeScriptState") {
        const char* data = action.GetString("Data");
        if (data && std::strcmp(data, "Win") == 0) winStage();
        return true;
    }
    return group == "SystemCracker" || group == "SystemCrackerLevelFinish";
}

void Update(GameApp& app, float dt, uint32_t pressed, uint32_t held) {
    (void)app;
    // (developers: BENTLEY_SC_CYCLE=K: every K frames in a stage the next stage starts (A..T, wrapping), through the
    // game's own path (loadLevel: the world, directors, HUD, sounds, physics): a leak check over repeated level loads;
    // each start logs "SC_Cycle n stage: RSS / heap" (notes/ENGINE.md "Headless test mode"). K,same: the same stage
    // again each time (the memory of identical loads must stay flat)
    static const int cycle = [] { const char* e = std::getenv("BENTLEY_SC_CYCLE"); return e ? std::atoi(e) : 0; }();
    static const bool cycleSame = [] { const char* e = std::getenv("BENTLEY_SC_CYCLE"); return e && std::strstr(e, "same"); }();
    if (cycle > 0 && g.mode != Mode::Off && g.mode != Mode::Loading && g.mode != Mode::Menu && !g_arcade.games.empty()) {
        static int frames = 0, starts = 0;
        if (++frames >= cycle) {
            frames = 0;
            size_t next = size_t(std::max(0, g.game));
            for (size_t k = 0; k < g_arcade.games.size() && !cycleSame; ++k) {
                next = (next + 1) % g_arcade.games.size();
                if (!g_arcade.games[next].secret) break;
            }
            startStage(int(next));
            ++starts;
            std::printf("SC_Cycle %d %s: RSS %.1f MB, heap %.1f MB\n", starts, g_arcade.games[next].level.c_str(),
                        double(ape::Mem_RssBytes()) / 1048576.0, double(ape::Mem_HeapBytes()) / 1048576.0);
            std::fflush(stdout);
            return;
        }
    }
    syncLayers();
    g.modeTime += dt;
    if (g.messageTime > 0) g.messageTime -= dt;
    if (g.multTime > 0) g.multTime -= dt;
    switch (g.mode) {
    case Mode::Off:
        return;
    case Mode::Menu: {
        // (BENTLEY_SC_AUTOPLAY: the run ends at the results)
        if (std::getenv("BENTLEY_SC_AUTOPLAY") && g_arcade.menu == arcade::Menu::Results &&
            g.modeTime > 1.0f && !LevelWipe_Active()) return leak::AutoplayEnd(app);
        // (the cabinet's challenges over the stage: its camera on the ship's start behind the menu, as RPCS3)
        const bool cabinetChallenges = (g_arcade.fromCabinet || g.stageChallenges) && g_arcade.menu == arcade::Menu::Challenges;
        if (cabinetChallenges) {
            updateSpawners(dt, true);
            updateCamera();
        }
        const arcade::MenuAction act = g_arcade.Update(dt, pressed);
        if (cabinetChallenges && act != arcade::MenuAction::None) g_arcade.ChallengeHudHide();
        if (act == arcade::MenuAction::Play) {
            // (from the cabinet the stage is loaded already: × plays it)
            if ((g_arcade.fromCabinet || g.stageChallenges) && g.level == g_arcade.games[size_t(g_arcade.game)].level) g_arcade.SetMenu(arcade::Menu::None), setMode(Mode::Intro);
            else startStage(g_arcade.game);
            g.stageChallenges = false;
        } else if (act == arcade::MenuAction::BackToGrid) {
            // FUN_002c3878 enters the grid over the reloaded stage and holds the results camera.
            g_arcade.SetMenu(arcade::Menu::Grid);
        } else if (act == arcade::MenuAction::Leave) {
            // back to the arcade (the FrontEnd level); a restart outside the cabinet's flow (--level): the grid
            const bool dev = g.stageChallenges && !g_arcade.fromCabinet;
            g.stageChallenges = false;
            if (dev) return backToGrid();
            LeaveToArcade(app);
            return;
        }
        break;
    }
    case Mode::Intro:
        // (the original's hacking wipe and the ship's spawn: SystemCrackerShip states 0 -> 1 -> 4 -> 3)
        updateSpawners(dt, true);
        updateCamera();
        if (g.mission && mission::BoardHold()) g.modeTime = 0;   // (an arcade level's high-score board: the play after X)
        if (g.modeTime > 1.0f) setMode(Mode::Play);
        break;
    case Mode::Play:
        // The mechanic reads the last ship update's probe before this
        // update advances the body and publishes the new hull transform.
        updateCamera(dt);
        updatePlay(dt, pressed, held);
        for (size_t i = 0; i < g.players.size(); ++i) {
            ForPlayer scope(i);
            updateShipDamage();
        }
        // C8e18f0::vf24 shows the authored three-second counter when the score changes.
        if (g.doScoring && g.lastHudScore != g.score && Hud_Find("PointCounter")) {
            char score[16];
            std::snprintf(score, sizeof score, "%05d", g.score);
            Hud_Show("PointCounter", score);
        }
        g.lastHudScore = g.score;
        g.scorePopups.Update(dt);
        break;
    case Mode::Teleport:
        for (size_t i = 0; i < g.players.size(); ++i) {
            ForPlayer scope(i);
            updateWarp(dt);
        }
        g.scorePopups.Update(dt);
        updateSpawners(dt);
        updateCamera(dt);
        break;
    case Mode::Win:
        // C8e18f0 vf24 states 0xf / 0xe: the camera is no longer placed (FUN_002c1480 not called: it stays where the
        // win found it), the ship flies up to it (state 7, winFlyUpdate) and its shots go on; the rest of the stage
        // holds. GameApp's freeze screen (HACK COMPLETE, from the director 0.3 s after the win) runs its HUD's intro
        // (4.0 s); state 0xe waits for the ship's +0x660 > 2 (1 s); then GameApp reloads the stage behind the hacking
        // wipe (RPCS3 scN_win3: app 01 06 right after the freeze, the green code, the black page with the mask, the
        // code out) and the stage's ChallengeMenu shows the results. A level without the freeze HUD: after 3 s.
        // (every ship's flight: the "Win" broadcast reaches each player's SystemCrackerShip)
        if (P().ship) g.winT += dt * 2.0f;
        for (size_t i = 0; i < g.players.size(); ++i) {
            ForPlayer scope(i);
            winFlyUpdate(dt);
        }
        updateShots(dt);
        g.scorePopups.Update(dt);
        if (!g.winResults && g.winT > 2.0f && !FreezeScreen_Active() &&
            (FreezeScreen_Ended() != g.winFreezeEnded || (g.messageTime > 0 && g.modeTime > 3.0f) || g.modeTime > 8.0f)) {
            g.winResults = true;
            if (g.mission) {
                // (a mission ends here: the host game goes on from the job's next goal)
                ape::TraceCall("SC_MissionWon", "%s @%d", g.level.c_str(), ape::Frame());
                g.missionState = 1;
                break;
            }
            ape::TraceCall("SC_WinResults", "%.2f s @%d", g.modeTime, ape::Frame());
            const int stage = g.game;
            auto results = [] {
                updateCamera();   // FUN_002c3878 state 8 uses the ship-follow camera before opening GameMenu.
                g.resultsBackdrop = true;
                setMode(Mode::Menu);
                g_arcade.SetMenu(arcade::Menu::Results);
            };
            if (LevelWipe_Start([stage] { return loadStage(stage); }, [results] {
                    if (g.mode == Mode::Loading) results();
                }, true)) {
                setMode(Mode::Loading);
            } else {
                results();
            }
        }
        break;
    case Mode::Fail:
        updateCamera();
        // the ship destroyed (FUN_002c3878, System Cracker's update): the goal's failure puts the mechanic in state 0xf,
        // which sets the ship's state 7 (its lifetime's destroy: the explosion) and waits until the ship has been in it
        // 2 s (ship +0x660 > DAT_002c3854); state 0xe then waits 0.1 s (DAT_002c3870) and, with no checkpoint saved
        // (GameApp +0x541c0 / +0x541c4 0: always in the Hackpack), asks GameApp for the restart (FUN_00335a08(.., 1,
        // 5)): the level reloaded behind the restart page and the stage's challenges, as the pause menu's Restart. RPCS3
        // hp-audit4 scJ_fail: the code in, the black page with the Sly mask, the code out, the challenges (no FailMenu,
        // no menu of the ship's own).
        // Sly 4's mechanic (FUN_003e1020) outside the arcade (LevelParams flag bit 21 clear): player 1's health at 0 puts
        // it in state 3 (it idles) and asks GameApp for its level state 5 at once, the death, which reloads the level at
        // the job's checkpoint (RPCS3 sc01die): a mission hands that to the guest (mission::kLost) and holds
        if (g.mission) {
            if (g.missionState == 0) {
                ape::TraceCall("SC_MissionLost", "%s @%d", g.level.c_str(), ape::Frame());
                g.missionState = mission::kLost;
                hudWinHide();   // (RPCS3 sc01die: the meter and the ticker gone from the first frame of the death)
            }
            break;
        }
        if (g.modeTime > 2.0f + 0.1f) restartStage();
        break;
    case Mode::Pause:
        // the pause menu (game/pausemenu.cpp: the level's PauseMenu HUD over the pause blur)
        switch (PauseMenu_Update(dt, pressed, held)) {
        case PauseAction::Resume:
            PauseMenu_Close();
            setMode(Mode::Play);
            break;
        case PauseAction::Restart:   // ($STR_RESTART_CHECKPOINT, confirmed: GameApp's restart)
            // (the prompt's FUN_003576a4 sets GameApp +0x2c bit 6, vf24 reloads the level (FUN_00356f40, state 6))
            PauseMenu_Close();
            if (g.mission) g.missionState = mission::kRestartCheckpoint;
            else restartStage();
            break;
        case PauseAction::Exit:
            PauseMenu_Close();
            if (g.mission) g.missionState = mission::kReturnToTitle;
            else toGrid();
            break;
        case PauseAction::None:
            break;
        }
        break;
    case Mode::Loading:
        break;
    }
    if (g.mode != Mode::Pause) {
        trailsUpdate(dt);
        updateHealthDrops(dt);
    }
    cleanupDead();
#if BENTLEY_PHYSICS
    if (g.mode != Mode::Pause) {
        if (g.phys.world) g.phys.debris.Update(*g.phys.world, dt);
    }
#endif
    queuePropellerLifetimes();
    world::Current().Update(dt, 0, 0, P().ship ? &P().ship->pos : nullptr);
}

namespace {
// a string table entry (GUI/Strings_<language>.str) as text, its first number placeholder filled
std::string str(const std::string& key, long number = -1) {
    std::string k = key[0] == '$' ? key.substr(1) : key;
    const char* t = gui::Strings_Get(ape::HashName(k));
    std::string out = t ? t : k;
    if (number >= 0)
        for (const char* ph : {"%d", "%i", "%u", "%s", "%ld"})
            if (const size_t at = out.find(ph); at != std::string::npos) {
                out.replace(at, std::strlen(ph), std::to_string(number));
                break;
            }
    return out;
}
void setLine(size_t i, const std::string& text, uint8_t alpha = 255, float x = 640, float y = -1, float scale = 0.5f) {
    if (i >= g_hud.lines.size()) return;
    gui::Widget* w = g_hud.lines[i];
    w->string = text, w->color[3] = alpha;
    w->position[0] = x, w->position[1] = y >= 0 ? y : 120 + 46.0f * float(i);
    w->scale[0] = w->scale[1] = scale;
}
} // namespace

void Draw() {
    if (!Active() || !g_hud.root) return;
    hudClear();
    if (g.mode == Mode::Menu) {
        // The vehicle meter returns when the post-results GameMenu is visible.
        if (g.resultsBackdrop && g_arcade.menu == arcade::Menu::Grid) hudMeterUpdate();
        else hudMeterHide();
        if ((g_arcade.fromCabinet || g.stageChallenges) && g_arcade.menu == arcade::Menu::Challenges && g_arcade.ChallengeHud(g_arcade.cursor, false)) {
            g_arcade.Prompts("$STR_EXIT $BUTTON_CIRCLE", nullptr, "$BUTTON_X $STR_PLAY");
            gui::Gui_Draw(g_hud.root.get());
            return;
        }
        g_arcade.Draw();
        return;
    }
    switch (g.mode) {
    case Mode::Intro:
    case Mode::Play:
    case Mode::Teleport:
    case Mode::Win:
    case Mode::Pause:
    case Mode::Fail: {
        g_arcade.HideMenu();
        // (the pause menu covers the play HUD: RPCS3 gui3_b "pause_*" has no meter or counters)
        // (and the win takes the play HUD away at once: RPCS3 scN_win3 / scK_win5 have no meter dish and no Timer
        // lozenge from the first frame after the trigger, 0.1 s, before the freeze screen's swirl comes in)
        // (Sly 4's arcade board, the mechanic's state 5, keeps the play HUD away too: RPCS3 sc08peek has no dish
        // under the board, the dish comes in with X)
        if (g.mode == Mode::Pause || g.mode == Mode::Win || (g.mode == Mode::Fail && g.mission) || (g.mission && mission::BoardHold())) {
            hudMeterHide();
            g_hud.score->string.clear(), g_hud.timer->string.clear(), g_hud.masks->string.clear();
            break;
        }
        // (the arcade's own corner prompts go every frame; the stage's prompts (its directors' Since_Where on the Common
        // corner buttons RightButtonPrimary / RightButtonSecondary, e.g. "Move") stay while it plays, as in the original
        // (RPCS3: Sly 4 SR01's "Move", the Hackpack's System Cracker stage A "Move"), and go with the win / fail screens)
        if (g.mode == Mode::Fail) g_arcade.ClearPrompts();
        else g_arcade.Prompts(nullptr, nullptr, nullptr);
        if (P().ship && hudMeterUpdate()) {
            // (the vehicle's 3D meter: hudMeterUpdate)
        } else if (P().ship) {
            // the health meter (the original's is the ship's 3D dish, top left)
            const float h = std::clamp(P().ship->health / std::max(1.0f, P().ship->maxHealth), 0.0f, 1.0f);
            const uint8_t back[4] = {10, 40, 10, 200}, fill[4] = {140, 255, 50, 230}, shield[4] = {80, 160, 255, 230};
            gui::DrawRect(0, 110, 70, 300, 92, back);
            gui::DrawRect(0, 114, 74, 114 + 182 * h, 88, P().shield > 0 ? shield : fill);
            // the power meter (MeterPower: the beam loop's, GameApp+0x16dc / +0x16d4)
            const uint8_t pback[4] = {10, 20, 40, 200}, pfill[4] = {90, 170, 255, 230};
            gui::DrawRect(0, 110, 96, 300, 106, pback);
            gui::DrawRect(0, 114, 98, 114 + 182 * powerFraction(), 104, pfill);
        }
        // the Timer HUD's count (its 3D text frame InGame.3DElements.Timer is not in our GUI scenes yet: the time left
        // drawn in its lozenge, as RPCS3's stage N)
        if (!g_countdown.empty()) {
            const game::Hud* th = Hud_Find("Timer");
            bool framed = false;
            if (th)
                for (const game::HudText& t : th->texts) framed = framed || t.frame;
            if (!framed) setLine(7, g_countdown, 255, 640, 616, 0.55f);
        }
        // the multiplier (chain / 10 + 1), flashing when it grows
        if (g.chain >= 10) setLine(9, "x" + std::to_string(g.chain / 10 + 1), g.multTime > 0 && std::fmod(g.multTime, 0.3f) < 0.15f ? 120 : 255, 1180, 190, 0.5f);
        // The debug column stays up between scoring events. The gameplay PointCounter times out.
        static const bool debugHud = std::getenv("BENTLEY_SC_DEBUG_HUD") != nullptr;
        if (debugHud) {
            g_hud.score->string = std::to_string(g.score);
            g_hud.timer->string = fmtTime(g.time);
            g_hud.masks->string = std::to_string(g.masks);
        } else {
            g_hud.score->string.clear(), g_hud.timer->string.clear(), g_hud.masks->string.clear();
        }
        if (g.messageTime > 0 && !g.message.empty()) g_hud.center->string = str(g.message);
        break;
    }
    default:
        g_arcade.ClearPrompts();
        break;
    }
    gui::Gui_Draw(g_hud.root.get());
}

void Dump(const char* path) {
    FILE* f = std::fopen(path, "w");
    if (!f) return;
    std::fprintf(f, "mode %s level %s goal %zu/%zu score %d time %.2f kills %d masks %d deaths %d shots %d\n", modeName(g.mode), g.level.c_str(), g.goal,
                 g.goals.size(), g.score, g.time, g.kills, g.masks, g.deaths, g.shots);
    if (P().ship)
        std::fprintf(f, "ship (%.3f %.3f %.3f) vel (%.3f %.3f %.3f) yaw %.3f health %.1f\n", P().ship->pos[0], P().ship->pos[1], P().ship->pos[2], P().ship->vel[0],
                     P().ship->vel[1], P().ship->vel[2], P().ship->yaw, P().ship->health);
    std::map<std::string, int> alive;
    for (const auto& a : g.actors)
        if (!a->dead) alive[a->def]++;
    for (const auto& [d, n] : alive) std::fprintf(f, "alive %s %d\n", d.c_str(), n);
    for (const TriggerVol& t : g.phys.triggers)
        std::fprintf(f, "trigger %s %s box (%.1f %.1f %.1f)-(%.1f %.1f %.1f) enters %d\n", t.name.c_str(), t.component.c_str(), t.lo[0], t.lo[1], t.lo[2], t.hi[0],
                     t.hi[1], t.hi[2], t.enters);
    for (const Spawner& s : g.spawners)
        std::fprintf(f, "spawner %s %s group %s enabled %d spawned %d alive %d\n", s.name.c_str(), s.def.c_str(), s.group.c_str(), int(s.enabled), s.spawned, s.alive);
    std::fclose(f);
}

// ---------------------------------------------------------------- the debug menu (game/debugmenu.cpp)
bool Debug_Info(dbg::MinigameInfo& out) {
    if (g.mode == Mode::Off) return false;
    out.level = g.level, out.mode = modeName(g.mode);
    out.playing = g.mode == Mode::Play || g.mode == Mode::Teleport;
    out.score = g.score;
    if (P().ship) {
        out.hasPos = true;
        for (int i = 0; i < 3; ++i) out.pos[i] = P().ship->pos[size_t(i)];
        out.health = P().ship->health, out.maxHealth = P().ship->maxHealth;
        // (the Laser Loop: the vehicle def's h_b8a0f299, canLoop: the Speeder's; notes/HACKPACK_TOUCH_LEFTOVERS.md)
        if (P().canLoop) out.special = 1, out.specialPower = powerFraction();
    }
    return true;
}
bool Debug_Win() {
    if ((g.mode != Mode::Play && g.mode != Mode::Teleport) || g.won) return false;
    // the stage's own win: the goal whose ScriptComplete is the level's win script (WinSystemCracker: the "Win"
    // broadcast -> winStage, the ship's flight, the freeze screen, the results), completed as if its trigger was entered
    auto wins = [](const std::string& script) { return script.rfind("WinSystemCracker", 0) == 0; };
    for (size_t i = g.goal; i < g.goals.size(); ++i)
        if (wins(g.goals[i].scriptComplete) || std::any_of(g.goals[i].setComplete.begin(), g.goals[i].setComplete.end(), wins)) {
            g.goal = i;
            completeGoal();
            return true;
        }
    if (Director_Start("WinSystemCracker")) return true;
    winStage();   // (a level without the script: the challenges by this run's numbers, the results)
    return true;
}
void Debug_Refill() {
    for (Player& pl : g.players)
        if (pl.ship) pl.ship->health = pl.ship->maxHealth;
}

bool Pilot_View(PilotView& out) {
    out = PilotView{};
    if ((g.mode != Mode::Play && g.mode != Mode::Teleport) || !P().ship || g.won) return false;
    out.playing = true;
    for (int i = 0; i < 3; ++i) out.ship[i] = P().ship->pos[size_t(i)];
#if BENTLEY_PHYSICS
    out.clear = [r = P().ship->radius](const float a[3], const float b[3]) {
        if (!g.phys.world || g.phys.bodies == 0) return true;
        const bphys::SphereShape sphere(r);
        bphys::Transform from;
        from.t = {a[0], a[1] + r, a[2]};
        bphys::CastHit hit;
        return !g.phys.world->linearCast(sphere, from, {b[0], b[1] + r, b[2]}, hit, 0, P().body) || std::fabs(hit.normal.y) > 0.7f;
    };
#endif
    // (updateShip's stick frame)
    V3 right = norm(V3{g.camRot.at(0, 0), 0, g.camRot.at(2, 0)});
    V3 up = norm(V3{-g.camRot.at(0, 2), 0, -g.camRot.at(2, 2)});
    if (len(up) < 0.5f) up = norm(V3{g.camRot.at(0, 1), 0, g.camRot.at(2, 1)});
    for (int i = 0; i < 3; ++i) out.right[i] = right[size_t(i)], out.up[i] = up[size_t(i)];
    for (const auto& a : g.actors)
        if (!a->dead && a->dying < 0 && (a->kind == Kind::Drone || a->kind == Kind::Gunship || a->kind == Kind::Giant || a->kind == Kind::Mine ||
                                         ape::HashName(a->def) == 0x961b6157u))   // (and the EnemyGeneratorBs)
            out.foes.push_back({a->pos[0], a->pos[1], a->pos[2]});
    if (g.goal >= g.goals.size() || g.goals[g.goal].entities.empty()) return true;
    const Goal& G = g.goals[g.goal];
    // (the goal's place as autoplay() finds it, without its teleport)
    for (const TriggerVol& tv : g.phys.triggers) {
        if (tv.name != G.entities.front()) continue;
        V3 target = mul(add(tv.lo, tv.hi), 0.5f);
        for (const TriggerVol& kp : g.phys.triggers)
            if (kp.keyEvents && !kp.activated && std::fabs(kp.lo[1] - tv.lo[1]) < 20) {
                if (P().hasKey) {
                    target = mul(add(kp.lo, kp.hi), 0.5f);
                    break;
                }
                const Actor* key = nullptr;
                for (const auto& a : g.actors)
                    if (!a->dead && a->kind == Kind::Key && keypadAccepts(kp, a->name)) {
                        key = a.get();
                        break;
                    }
                if (!key) continue;
                target = key->pos;
                if (P().ship->keyAnchor < 0) {
                    float nearest = std::numeric_limits<float>::infinity();
                    for (const TriggerVol& garage : g.phys.triggers) {
                        if (garage.name.rfind("TriggerSpaceship_", 0) != 0 || std::fabs(garage.lo[1] - tv.lo[1]) >= 20) continue;
                        const V3 centre = mul(add(garage.lo, garage.hi), 0.5f);
                        const float distance = flatDist(P().ship->pos, centre);
                        if (distance >= nearest) continue;
                        nearest = distance;
                        target = centre;
                    }
                }
                break;
            }
        for (int i = 0; i < 3; ++i) out.target[i] = target[size_t(i)];
        out.hasTarget = true;
        break;
    }
#if BENTLEY_PHYSICS
    // the way there over the floor (a pilot steering straight at a goal behind a wall stays on the wall): a 1.5 m grid
    // around the ship and the goal, a step open when the stage's terrain has no wall between the cells (at the ship's
    // height, its width either side) and a floor under the next one; the farthest cell of the way in plain sight is
    // the place to steer at (searched again every 0.5 s or when the goal's place moves)
    if (out.hasTarget && g.phys.world) {
        static V3 lastTarget{1e9f, 0, 0};
        static int lastFrame = -1000;
        static std::vector<V3> way;
        const V3 ship = P().ship->pos, goal{out.target[0], out.target[1], out.target[2]};
        const auto terrain = [](const bphys::Body& body) { return body.userData == nullptr; };
        const float y = ship[1];
        auto wall = [&](float ax, float az, float bx, float bz) {
            const float dx = bx - ax, dz = bz - az, l = std::hypot(dx, dz);
            if (l < 1e-4f) return false;
            const float px = -dz / l * 0.7f, pz = dx / l * 0.7f;
            for (float side : {-1.0f, 0.0f, 1.0f}) {
                bphys::RayHit hit;
                const bphys::Vec3 a{ax + px * side, y, az + pz * side}, b{bx + px * side + dx / l * 0.7f, y, bz + pz * side + dz / l * 0.7f};
                if (g.phys.world->castRay(a, b, hit, 0, P().body, kShipRayLayers, terrain) && std::fabs(hit.normal.y) <= 0.7f) return true;
            }
            return false;
        };
        if (flatDist(lastTarget, goal) > 0.5f || ape::Frame() - lastFrame >= 30) {
            lastTarget = goal, lastFrame = ape::Frame();
            way.clear();
            constexpr float cell = 1.5f;
            const float x0 = std::min(ship[0], goal[0]) - 30, z0 = std::min(ship[2], goal[2]) - 30;
            const int nx = std::min(140, int((std::fabs(ship[0] - goal[0]) + 60) / cell) + 1);
            const int nz = std::min(140, int((std::fabs(ship[2] - goal[2]) + 60) / cell) + 1);
            auto cellOf = [&](const V3& p) {
                return std::pair<int, int>{std::clamp(int((p[0] - x0) / cell), 0, nx - 1), std::clamp(int((p[2] - z0) / cell), 0, nz - 1)};
            };
            auto centre = [&](int i, int k) { return V3{x0 + (float(i) + 0.5f) * cell, y, z0 + (float(k) + 0.5f) * cell}; };
            std::vector<int> parent(size_t(nx * nz), -2);
            std::vector<int8_t> floorAt(size_t(nx * nz), -1);
            auto floorOk = [&](int i, int k) {
                int8_t& f = floorAt[size_t(k * nx + i)];
                if (f < 0) {
                    const V3 c = centre(i, k);
                    bphys::RayHit hit;
                    f = g.phys.world->castRay({c[0], y + 4.0f, c[2]}, {c[0], y - 6.0f, c[2]}, hit, 0, P().body, kShipRayLayers, terrain) ? 1 : 0;
                }
                return f == 1;
            };
            const auto [gi, gk] = cellOf(goal);
            const auto [si, sk] = cellOf(ship);
            std::vector<int> queue{gk * nx + gi};
            parent[size_t(gk * nx + gi)] = -1;
            for (size_t q = 0; q < queue.size() && parent[size_t(sk * nx + si)] == -2; ++q) {
                const int i = queue[q] % nx, k = queue[q] / nx;
                const V3 a = centre(i, k);
                const int step[4][2]{{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (const auto& d : step) {
                    const int ni = i + d[0], nk = k + d[1];
                    if (ni < 0 || nk < 0 || ni >= nx || nk >= nz || parent[size_t(nk * nx + ni)] != -2) continue;
                    const V3 b = centre(ni, nk);
                    const bool start = ni == si && nk == sk;
                    if (!start && !floorOk(ni, nk)) continue;
                    // (the goal's own cell is left freely: its trigger's centre can sit inside its gate's walls)
                    if (q > 0 && wall(a[0], a[2], b[0], b[2])) continue;
                    parent[size_t(nk * nx + ni)] = queue[q];
                    queue.push_back(nk * nx + ni);
                }
            }
            for (int c = parent[size_t(sk * nx + si)] == -2 ? -1 : sk * nx + si; c >= 0; c = parent[size_t(c)]) way.push_back(centre(c % nx, c / nx));
            if (!way.empty()) way.back() = goal;
        }
        // (the farthest point of the way in plain sight, up to 12 cells on)
        for (size_t n = std::min<size_t>(way.size(), 13); n-- > 0;) {
            if (n > 0 && wall(ship[0], ship[2], way[n][0], way[n][2])) continue;
            out.target[0] = way[n][0], out.target[2] = way[n][2];
            break;
        }
    }
#endif
    return true;
}

} // namespace sc
} // namespace game

#else   // no render layer: no minigame

namespace game::sc {
bool Active() { return false; }
void EnterFromCabinet(GameApp&) {}
void EnterStageFromCabinet(GameApp&, int) {}
void StartLevel(GameApp&, const std::string&) {}
void StartMission(GameApp&, const std::string&) {}
int MissionState() { return 2; }
int MissionScore() { return 0; }
int Players() { return 1; }
void EndMission() {}
void LeaveToArcade(GameApp&) {}
void Update(GameApp&, float, uint32_t, uint32_t) {}
void QueueWorldEffects() {}
void Draw() {}
bool Action(Director&, const ape::XmbNode&) { return false; }
bool Broadcast(const std::string&, const std::string&, const ape::XmbNode&, int) { return false; }
void Save_Load() {}
void Dump(const char*) {}
bool Debug_Info(dbg::MinigameInfo&) { return false; }
bool Debug_Win() { return false; }
void Debug_Refill() {}
bool Pilot_View(PilotView& out) { out = PilotView{}; return false; }
} // namespace game::sc

#endif
