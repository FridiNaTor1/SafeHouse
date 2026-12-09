// Alter Ego: the cabinet's stages (notes/ALTEREGO.md). Ported from the executable:
//  - the game mode C8e1ac8 (vf5c 0x2e1300 the stage's start: the players, the shooter camera on the Mechanic's
//    spline, the respawn points, the challenge totals; vf24 0x2e2ad0 the per-frame state machine: the camera speed
//    smoothed towards the active wave's SpeedMult, the waves started when the camera passes their trigger points
//    (FUN_002e2850), their spawn slots (FUN_002dcbd0 / FUN_002dd560), the death and the win);
//  - the Mechanic's parser (FUN_0034f900 type AlterEgo, FUN_002dedd8 the WAVEs and Respawns, FUN_002de950 a Spawn);
//  - the shooter camera C8d7ea8 (vf10 0x0c97a0: the level camera's rotation, the spline's point at the progress t
//    plus the camera's depth, t advancing at speed x SpeedMult m/s, the rewind to a respawn point at -5x);
//  - the player BentleyRambo, class C8d86a8 (ctor 0x120ef0: the ten level components; vf10 0x128e60: the screen
//    position driven by the left stick within OffsetMin..OffsetMax, the body following it, the right stick's aim and
//    fire, R1's smart bomb, the hits and the level downs; vf14 0x126320: the states, the pinch / off-screen crush;
//    FUN_0012af5c: the POW bits and the level ups; vfac 0x12b310: the score x (level + 1); vf160: the damage);
//  - the level components C8d8588 (fire rate, shoot effect), C8d85b8 (speed x 1.25), C8d85e8 (homing missiles),
//    C8d8618 (the railgun's spray +3), C8d8648 (the orbs), C8d8678 (the shield);
//  - the enemies, class C8d88e0 (AlterEgoEnemy: FUN_001301b0 the events their navigation / attack scripts get:
//    OnAxis, OnPlayerTargetable), the CPU boss's patterns (CompAI_CPUBoss AECPUBoss1, C8d30b0);
// driven by the stage's data (LevelParams' Mechanic, Entities.xmb defs, Goals.xmb, the directors).
#include "alterego.h"

#if BENTLEY_AGL
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

#include <GLFW/glfw3.h>

#include "agl/agl_internal.h"
#include "../ape/ape.h"
#include "../ape/core.h"
#include "../ape/leveldef.h"
#include "../ape/tune.h"
#include "../middleware/sound.h"
#include "../../physics/bphys_math.h"
#include "../ui/gui_widget.h"
#include "../world/hud3d.h"
#include "../world/world.h"
#include "arcade.h"
#include "collision_layers.h"
#include "minigame_mission.h"
#include "director.h"
#include "debris.h"
#include "freezescreen.h"
#include "leakcheck.h"
#include "game.h"
#include "gui.h"
#include "hackpack/hp_install.h"
#if BENTLEY_PHYSICS
#include "bphys.h"
#include "bphys_native.h"
#endif

namespace game {
namespace ae {

namespace {

using world::Mat4;
using V3 = std::array<float, 3>;

V3 add(V3 a, V3 b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 sub(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 mul(V3 a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float len(V3 a) { return std::sqrt(dot(a, a)); }
V3 norm(V3 a) {
    const float l = len(a);
    return l > 1e-6f ? mul(a, 1.0f / l) : V3{0, 0, 0};
}
V3 lerp(V3 a, V3 b, float t) { return add(a, mul(sub(b, a), t)); }
V3 posOf(const Mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }
V3 colOf(const Mat4& m, int c) { return {m.at(0, c), m.at(1, c), m.at(2, c)}; }
constexpr float kPi = 3.14159265f;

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
bool battr(const ape::XmbNode& n, const char* a, bool def) {
    bool v = def;
    if (n) n.GetBool(key(a), &v, def);
    return v;
}

// the tuning (Game.AlterEgo.*: the TuneVar values the code reads at DAT_00ded5xx..)
ape::TuneRef s_camSpeedMult("Game.AlterEgo.CamSpeedMultiplier"), s_powBitMult("Game.AlterEgo.PowBitMultiplier"),
    s_levelUpCheat("Game.AlterEgo.LevelUpCheat"), s_sonicStrength("Game.AlterEgo.SonicBitStrength"),
    s_sonicMin("Game.AlterEgo.SonicBitCountMin"), s_sonicMax("Game.AlterEgo.SonicBitCountMax"), s_rbRadius("Game.AlterEgo.RBRadius"),
    s_rbPenetration("Game.AlterEgo.RBPenetration"), s_laserHit("Game.AlterEgo.LaserHitDuration"),
    s_pinchUp("Game.AlterEgo.BentleyPinchUp"), s_pinchDown("Game.AlterEgo.BentleyPinchDown"), s_pinchLeft("Game.AlterEgo.BentleyPinchLeft"),
    s_pinchRight("Game.AlterEgo.BentleyPinchRight");

// the level-up scripts of the POW meter (DAT_00cde964[level]: BenRamboPM_LevelUp00..10)
std::string levelUpScript(int level) {
    char b[32];
    std::snprintf(b, sizeof b, "BenRamboPM_LevelUp%02d", std::clamp(level, 0, 10));
    return b;
}

// ---------------------------------------------------------------- the game RNG (0xf95690: the engine's generator)
uint32_t g_rngState = 0x12345678u;
float rnd01(uint32_t& state = g_rngState) {
    // (the original's: x = rot(x, 4) + rot(x, 16) ^ 0x87654321, the low 16 bits / 65536)
    const uint64_t x = state;
    const uint64_t v = ((((x & 0xfffffffull) << 4) | (x >> 28)) + (((x & 0xffffull) << 16) | (x >> 16))) ^ 0xffffffff87654321ull;
    state = uint32_t(((v & 0xffffffffull) << 16) | ((v >> 16) & 0xffff));
    return float(v & 0xffff) * 1.5259022e-05f;
}

// ---------------------------------------------------------------- splines (SPDS: positions + two controls each)
// The runtime spline (0x40-byte records, +0x30 the parameter) is a dense polyline with an arc-length parameter in
// 0..1: the camera advances it at metres per second (C8d7ea8 vf10 divides by the segment's length), the waves sit at
// their trigger points' closest parameter (FUN_0045cd9c).
struct Spline {
    std::vector<V3> pts;
    std::vector<float> s;   // 0..1
    float length = 0;
    bool ok() const { return pts.size() >= 2; }
    V3 at(float t) const {
        if (pts.empty()) return {0, 0, 0};
        if (t <= 0) return pts.front();
        if (t >= 1) return pts.back();
        const size_t i = size_t(std::upper_bound(s.begin(), s.end(), t) - s.begin());
        const size_t a = i == 0 ? 0 : i - 1, b = std::min(i, pts.size() - 1);
        const float d = s[b] - s[a];
        return lerp(pts[a], pts[b], d > 0 ? (t - s[a]) / d : 0);
    }
    V3 tangent(float t) const {
        const float e = length > 0 ? 0.5f / length : 0.01f;
        return norm(sub(at(std::min(1.0f, t + e)), at(std::max(0.0f, t - e))));
    }
    float closest(V3 p) const {
        float best = 1e30f, bt = 0;
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const V3 ab = sub(pts[i + 1], pts[i]);
            const float l2 = dot(ab, ab);
            const float u = l2 > 0 ? std::clamp(dot(sub(p, pts[i]), ab) / l2, 0.0f, 1.0f) : 0;
            const V3 c = add(pts[i], mul(ab, u));
            const float d = len(sub(p, c));
            if (d < best) best = d, bt = s[i] + (s[i + 1] - s[i]) * u;
        }
        return bt;
    }
};
Spline loadSpline(const std::string& name) {
    Spline sp;
    const hp::Level& S = world::Current().Scene();
    const auto it = S.instanceByName.find(ape::HashName(name));
    if (it == S.instanceByName.end()) return sp;
    const hp::Instance& in = S.instances[size_t(it->second)];
    const auto pts = S.splinePoints.find(in.defHash);
    if (pts == S.splinePoints.end() || pts->second.empty()) return sp;
    const Mat4 w = world::Current().InstanceWorld(in);
    const auto& P = pts->second;
    auto pos = [&](size_t i) { return w.point({P[i][0], P[i][1], P[i][2]}); };
    auto c1 = [&](size_t i) { return w.point({P[i][3], P[i][4], P[i][5]}); };
    auto c2 = [&](size_t i) { return w.point({P[i][6], P[i][7], P[i][8]}); };
    sp.pts.push_back(pos(0));
    for (size_t i = 0; i + 1 < P.size(); ++i) {
        // a cubic Bezier from point i through its two controls to point i + 1 (the SPDP record holds the segment's
        // controls: Spline_Camera002's point 0 at x -157 has them at -234 / -312, its next point at -389)
        const V3 p0 = pos(i), p3 = pos(i + 1), o = c1(i), n = c2(i);
        const int steps = 16;
        for (int k = 1; k <= steps; ++k) {
            const float t = float(k) / steps, u = 1 - t;
            sp.pts.push_back(add(add(mul(p0, u * u * u), mul(o, 3 * u * u * t)), add(mul(n, 3 * u * t * t), mul(p3, t * t * t))));
        }
    }
    sp.s.assign(sp.pts.size(), 0);
    for (size_t i = 1; i < sp.pts.size(); ++i) sp.s[i] = sp.s[i - 1] + len(sub(sp.pts[i], sp.pts[i - 1]));
    sp.length = sp.s.back();
    if (sp.length > 0)
        for (float& v : sp.s) v /= sp.length;
    return sp;
}
std::map<std::string, Spline> g_splines;
const Spline& splineNamed(const std::string& name) {
    auto it = g_splines.find(name);
    if (it == g_splines.end()) it = g_splines.emplace(name, loadSpline(name)).first;
    return it->second;
}

// ---------------------------------------------------------------- level data
struct Resource {
    std::string path;
    ape::Bytes data;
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

// the Mechanic's waves (FUN_002dedd8 / FUN_002de950)
struct SpawnDef {
    std::string point, entity, motion, spline, bonus;
    float time = 0, delay = 0, percentage = 1, speedMin = 0, speedMax = 0;
    int maxSpawns = 0;
    bool respawn = false;
};
struct BlobWall {
    std::vector<std::string> entities;
    float regrow = 0.0005f;   // h_82e9aea6 (FUN_002dedd8's default 0.0005): health per frame
};
struct WaveDef {
    std::string name, trigger;
    float speedMult = 1, pos = -1;
    std::vector<SpawnDef> spawns;
    std::vector<BlobWall> blobs;
    bool started = false;
};
// a respawn point (FUN_002de528: the camera progress when it first and last showed it)
struct RespawnPt {
    std::string name;
    V3 pos{};
    float t = 0, firstSeen = -1, lastSeen = -1;
    bool passed = false;
    // its point found (the Mechanic names the point by hash: stage D's "Spawn_Player_12" is no point of the level,
    // whose is Spawn_Player_012; the original's record then has no point and FUN_002de528 never counts it shown)
    bool found = false;
};

// a started wave's blob wall (FUN_002dcbd0 -> FUN_002da0c8: a 0x60-byte group of 0x11c-byte blob records): the
// MetaBlobs' meshes are hidden (render flag 0x100) and each blob is drawn as three fans (FUN_002dbe98) whose 25 radii
// lean towards its live neighbours (FUN_002da610): the walls' merged purple bubbles of the original
struct BlobRec {
    std::string name;               // the MetaBlob instance (its actor)
    int nb[8] = {-1, -1, -1, -1, -1, -1, -1, -1};   // +0xe8.. up, down, left, right, up-left, up-right, down-left, down-right
    float radius[25]{}, smooth[25]{};               // +0x04 the radii, +0x68 smoothed (the fans')
    float base = 1;                 // +0xcc
    float health = 0;               // +0xd0 the health last seen
    float phaseA = 0, phaseB = 0;   // +0xd4 (0..3 s), +0xd8 (0..1 s)
    float wobble = 0;               // +0xe0 (a hit kicks the neighbours by 0.1; it flows to them and decays)
    float flash = 0;                // +0xe4 (0.1 s white on the whole connected wall when one blob is hit)
    bool popped = false;            // +0x10c bit 30 (ours: the blob destroyed)
};
struct BlobGroup {
    int wave = -1;
    float regrow = 0.0005f;   // +0x54
    std::vector<BlobRec> recs;
};

// ---------------------------------------------------------------- actors
enum class Kind { Player, Enemy, Boss, Blob, BombBlock, PointBox, Switch, Pickup, Shot, EnemyShot, Missile, Orb, Prop };
struct Actor {
    Kind kind = Kind::Prop;
    int entity = -1;
    std::string def, name;
    V3 pos{}, vel{}, fwd{1, 0, 0};
    float radius = 1, health = 1, maxHealth = 1;
    int score = 0;
    bool scoring = false;               // a Scoring component (FUN_0012b310 counts the collect by its classes and def name)
    world::PointPickupMotion scoreMotion;
    std::vector<std::string> classes;   // its Scoring's CollectClasses (the challenges' counters)
    // the weapon (Weapon component: rate h_ba5f6fb1 shots / s, the part's projectile, SpeedOverride, spray)
    float fireRate = 0, fireTimer = 0, projSpeed = 10, projDamage = 1, projLife = 3;
    std::string projDef, shootEffect;
    float muzzleReach = 0;
    uint32_t cannonMuzzle = 0;
    bool cannonTracks = false;
    std::vector<std::pair<size_t, Mat4>> cannonParts;
    float sprayMin = 0, sprayMax = 0;
    int sprayCount = 0;
    bool shooting = false;
    std::string switchScript;
    ape::XmbNode switchDef, switchState;
    Director* switchLifetime = nullptr;
    float switchDamage = 0;
    float aimMin = -180, aimMax = 180;   // h_28672fc6 / h_bbc90058: the gun's turn range (degrees)
    V3 baseFwd{1, 0, 0};
    // its motion (a wave's Spawn: motion "spline" along Spline at SpeedMin..SpeedMax, or FreeMove)
    std::string spline;
    float splineT = 0, speed = 0;
    bool onSpline = false, splineEnded = false, charging = false;
    // its scripts (C8d88e0 +0x1a0 the navigation, +0x1a4 the attack) and its lifetime
    Director *nav = nullptr, *attack = nullptr;
    // shots / missiles / pickups
    float life = -1, age = 0, damage = 0, turnRate = 0;
    float projectileRightZ = 0;
    int target = -1;
    std::string collectType;
    float collectValue = 0, noCollect = 0;
    bool sonic = false;
    // book-keeping
    int wave = -1, spawnIndex = -1;
    bool seen = false, dead = false, killedByPlayer = false;
    bool blobInWall = false, blobPopped = false;   // (a MetaBlob of a started blob wall: pops at 1, regrows: FUN_002dafc0)
    bool pointBoxDamagePending = false;
    float pointBoxHitInterval = 0, pointBoxCooldown = 0;
    float dying = -1, hitFlash = 0, touch = 0;
    uint32_t body = 0xFFFFFFFFu;
    // its definition's collision shape (colObjName or its ColPart's: actorBody), on its PartName's node, moving with it
#if BENTLEY_PHYSICS
    bphys::ShapeRef colShape;
#endif
    uint32_t colPart = 0;
    bool colMoves = false;
    // the boss (CompAI_CPUBoss: its level's pattern of states)
    std::vector<std::string> pattern;
    size_t step = 0;
    float stepTime = 0;
    V3 home{};
    float bombOnly = 0;   // EgoBombBlock: DamageTypes Bomb only
    int beam = -1;        // the boss's eye beam (an entry of g.lasers)
    int ghosts = 0;       // the ghosts it sent (C8d30b0 +0x168: at most 5)
    // the boss's state machine (C8d30b0 +0x04 the state, +0x24 its time, +0x150 the hits in an idle state, +0x123
    // the heavy hit's flag, +0x154 the shield's script, +0x15c / +0x160 the pattern and its place, entity +0xb8
    // bit 0x20000 invulnerable (C8d6728::vf144), +0x144 the beam's width)
    int bstate = 0, bhits = 0;
    size_t bpat = 0;
    bool bheavy = false, binvuln = true, bforceShield = false;
    float bwidth = 0;
    float bossBombScale = 1;
    float meterFrom = 1;
    double meterHit = -1;
    Director* bshield = nullptr;
    Mat4 beamOffset;            // LaserABeam's attachment (POSZ -2, ROTX 90 on "Beam") before the per-frame scale
    bool beamOffsetSet = false;
    V3 eyePos{}, eyeDir{1, 0, 0};   // the "Beam" node (the eye) in the world, its z axis
    int ghostId = -1;               // the ghost alive (FUN_00094568: one at a time)
    // a spline relative to a spawn point (the ghosts' Spline_GhostN from the boss's eye: +0xe0, flag 0x20000000;
    // mirrored, 0x80000, for a boss facing +x)
    bool splineRel = false, splineMirror = false;
    V3 splineOrigin{};
};

enum class Mode { Off, Menu, Loading, Intro, Play, Rewind, Dead, Win, Pause, Start };
struct IntroCam {
    const world::AnimClip* clip = nullptr;
    float t = 0, fov = 33;
    bool loop = false, active = false;
    Mat4 cam;
};
const char* modeName(Mode m) {
    static const char* n[] = {"Off", "Menu", "Loading", "Intro", "Play", "Rewind", "Dead", "Win", "Pause", "Start"};
    return n[int(m)];
}

struct Goal {
    std::string name, checkPoint, scriptComplete, scoreType, custom;
    float wait = -1;
    int target = 1, progress = 0;
    std::vector<std::string> entities, activationScripts;
    std::string onComplete;   // (a mission's goals: <script Type="onComplete">, the teleports between its levels)
    // the GoalSet's own script attributes (the goal parser FUN_00322d88 makes a script entry of each, as System
    // Cracker's goals): CutsceneActivate / ScriptActivate when it activates, CutsceneComplete when it completes (with
    // ScriptComplete above). The win is the final goal's CutsceneComplete="AlterEgoWin" (Bentley's Victory, HACK
    // COMPLETE) in every Hackpack stage and Sly 4 story hack; Sly 4's Minigame_AlterEgo08 leaves it empty, so its Alter
    // Ego part ends without a win and the job goes on to its Spark Runner07 part (WinSparkRunner_NoHackComplete), then
    // System Cracker07 (WinSystemCracker)
    std::vector<std::string> setActivate, setComplete;
};

struct TriggerVol {
    std::string name;
    const world::EntityDef* def = nullptr;
#if BENTLEY_PHYSICS
    bphys::ShapeRef shape;
    bphys::Transform xf;
#endif
    V3 lo{}, hi{};
    bool inside = false;
    int enters = 0;
};

struct Laser {
    std::string name, group, geom;
    V3 a{}, b{};
    bool on = true;
    bool alwaysShow = false;
    float damage = 10;
    struct Rider {
        const Spline* path = nullptr;
        float t = 0, rate = 0;
        bool loop = false;
    } motion[2];
    int entity = -1;   // its beam (the node's LaserGeomDef STATIC_LaserBC, a quad along its y: beamMatrix)
    bool boss = false; // the boss's eye beam (its own width and hurting: updateBoss)
    // the end points' effects: the node's Point1DirScript / Point2DirScript (stage A: LaserBCPoint, the point sprite,
    // its sparks, the GeoParticle bolts, their light and STATIC_LaserCGlow), run on an object at each end
    std::string pointScript[2];
    Director* point[2]{};
    bool pointPlaced[2]{}, pointShown[2]{};
    std::string sound;            // the node's LaserSound (~Laser_Arm), started at the beam's middle while it is on
    uint32_t soundHandle = 0;     // (the shared laser code, FUN_002b46d8 / FUN_002b1668: RPCS3 sfx_aeD 7 plays)
};
// a laser's sound on / off with the laser (the boss's beam has none)
void laserSound(Laser& L, bool on) {
    if (L.soundHandle) snd::SoundMgr_Stop(L.soundHandle, true), L.soundHandle = 0;
    if (on && !L.sound.empty()) {
        const V3 mid = mul(add(L.a, L.b), 0.5f);
        L.soundHandle = snd::SoundMgr_Play(L.sound.c_str(), mid.data());
    }
}
void lasersClear();

struct WaveRun {
    int wave = -1;
    float time = 0;
    struct Slot {
        int spawn = -1;
        float time = 0;
        bool done = false;
        int actor = -1;   // (its entity id)
    };
    std::vector<Slot> slots;
    std::map<int, int> total, killed;   // per spawn entry: the slots, the player's kills (the BonusScript)
};

// the player's level components (the ctor's table at +0x214: C8d8558, 8588, 85b8, 85e8, 8618, 8648, 85b8, 85e8,
// 8588, 8648, 8678): what each level adds
enum class Comp { None, Rate, Speed, Missile, Spray, Orb, Shield };
constexpr Comp kLevels[11] = {Comp::None, Comp::Rate, Comp::Speed, Comp::Missile, Comp::Spray, Comp::Orb,
                              Comp::Speed, Comp::Missile, Comp::Rate, Comp::Orb, Comp::Shield};

// a player (a LevelParams <Player>: AlterEgo_Bentley, and AlterEgo_BentleyBlue in the Multi levels; the original's
// player slots, GameApp +0x1280f0, each controllable named Player%02d_Controllable): its Bentley, pad and state
struct Player {
    std::string def;            // its playerControllableDefName
    int port = 0;               // the pad port it reads (ape::Pad)
#if BENTLEY_PHYSICS
    bphys::BodyId body = bphys::kNoBody;   // its Bentley's rigid body
#endif
    Actor* a = nullptr;
    V3 screen{0.5f, 0.5f, 0};   // +0x1b0: the target's screen position (0..1, y down)
    V3 screenVel{};             // +0x1c0
    float speed = 0.25f;        // +0x2ec: MaxCharacterSpeed (x 1.25 per speed level)
    int level = 0;              // +0x2dc
    int bits = 0;               // +0x2d4: the POW bits
    int bitsPerLevel = 5;       // +0x2d8
    int bombs = 1;              // +0x314 (max 3)
    int shootEffect = 0;        // +0x318 (C8d8588: the railgun's fire level)
    int missiles = 0;           // +0x310 / +0x310: the homing missiles' level (0: none)
    int orbs = 0;               // +0x2e8: the orb components on (their next index n)
    int shield = 0;             // the shield's hits left (C8d8678)
    bool facingLeft = false;
    V3 aim{1, 0, 0};
    float invuln = 0;           // +0x348 (1 s after a projectile hit)
    float knock = 0;            // +0x270: the laser's push (LaserHitDuration)
    V3 knockDir{};
    float missileTimer = 0;
    // C8d8648, one per orb level (FUN_00120ef0 makes two: period 3 s, direction +1): its index n (+8, Bentley's +0x2e8
    // then), its time (+0x14, wrapping at the period), radius (n x 0.4 + 1) x 2.2 (+0xc), direction (-1 for an odd n, +0x18)
    // and its orb (BentleyRambo_OrbLifetime's STATIC_AlterEgoOrb)
    struct Orb { int n = 0; float t = 0, radius = 2.2f, dir = 1; Director* life = nullptr; };
    std::vector<Orb> orbList;
    Director* shieldDirector = nullptr;
    std::string anim;
    int bombKills = 0;          // +0x354
    int kills = 0;              // +0x32c
    bool aimMouse = false;
    float mouseX = -1, mouseY = -1;   // the cursor (GUI space) while it aims: our crosshair
    float gapV = 99, gapH = 99;       // +0x240 / +0x244: the pinch rays' room up + down, left + right (last frame)
    std::vector<bool> inTrigger;      // the triggers its Bentley is in (TriggerVol index; allPlayersEnter)
};

struct CameraShake {
    float elapsed = 0;
    float duration = 1;
    float magnitude = 1;
    float falloffStart = 0;
    uint32_t falloff = 0;
    V3 axes{1, 0, 1};
    V3 frequency{4, 6.5f, 2.5f};

    float strength() const {
        if (elapsed <= falloffStart) return magnitude;
        const float phase = (elapsed - falloffStart) / (duration - falloffStart);
        static const uint32_t smooth = ape::HashName("Smooth");
        static const uint32_t linear = ape::HashName("Linear");
        // FUN_00253098 evaluates the authored falloff before selecting the strongest active shake.
        if (falloff == smooth) return magnitude * (1.0f - std::clamp(std::sin(kPi * phase), 0.0f, 1.0f));
        if (falloff == linear) return magnitude * (1.0f - phase);
        return magnitude;
    }
};

struct State {
    Mode mode = Mode::Off;
    float modeTime = 0;
    std::string level;
    ape::ApeLevel apeLevel;
    std::vector<LevelXmb> xmbs;
    std::vector<std::unique_ptr<Actor>> actors;
    // the players (LevelParams <Player>s in order) and the one the code being run is for (the per-player passes)
    std::vector<Player> players = std::vector<Player>(1);
    size_t cur = 0;
    // the Mechanic
    std::string camName = "Camera_001", splineName;
    float speedMin = 5, speedMax = 5, offMin = 0.02f, offMax = 0.98f, maxCharSpeed = 0.25f;
    std::vector<WaveDef> waves;
    std::vector<RespawnPt> respawns;
    std::vector<WaveRun> running;
    std::vector<struct BlobGroup> blobGroups;   // the started waves' blob walls (drawn as metaballs)
    // the shooter camera (C8d7ea8)
    Spline cam;
    float camT = 0, camLastT = -1, camSpeed = 5, mult = 1, multTarget = 1, rampTime = 0;
    bool rewinding = false;
    float rewindTo = 0;
    IntroCam introCam;
    bool introDone = false, introScript = false, introShotPending = false;
    // Bentley's entrance clip (AlterEgoBegin's "Start") still running, and the clip the script asked for after it: the
    // script does not wait for it (below), the play starts when it ends (the player's state 1 -> 2 -> 5 -> 6)
    float introAnimLeft = 0;
    std::string introAnimNext;
    float shooterFov = 0;   // the shooter camera's field of view as drawn (cameraPlace: 4:3 -> Camera.Shooter.43FOV)   // AlterEgoBegin gave the controls back / was found
    int respawnAt = -1;
    size_t rewindPlayer = 0;   // the player whose crush, pinch or death started the rewind (its respawn is the fresh one)
    Mat4 camRot;
    float camDepth = 0, fov = 55, planeZ = 0;
    V3 camPos{};
    // physics
#if BENTLEY_PHYSICS
    std::unique_ptr<bphys::World> world;
    Debris debris;
#endif
    size_t fixedBodies = 0;
    std::vector<TriggerVol> triggers;
#if BENTLEY_PHYSICS
    std::map<std::string, bphys::BodyCinfo> colShapes;   // the props' COL_ bodies (their shapes, by name)
    uint32_t nextGroup = 0x200;                          // a new system group for every actor body (actorBody)
    uint32_t enemyGroup = 0;                             // the enemies' one system group
#endif
    std::vector<Laser> lasers;
    // goals
    std::vector<Goal> goals;
    size_t goal = 0;
    float goalWait = -1;
    // the run
    int score = 0;
    world::PointPickups scorePopups;
    float time = 0;
    std::map<std::string, int> collected, totals;
    int deaths = 0;
    bool won = false;
    bool winResults = false;          // the wipe to the results started
    int winFreezeEnded = -1;          // FreezeScreen_Ended() at the win
    float winFreezeEndedAt = -1.0f;
    std::string message;
    float messageTime = 0;
    float levelUpTime = 0;
    // DAT_00e2ac14: the POW meter's time up (C8e1ac8::vf24 state 2: shown while < 2.5 s, MainMenu tune 0x40200000;
    // 0 again at the stage's start (vf5c), every POW bit (FUN_0012af5c) and hit (vf160))
    float powTime = 0;
    bool played = false;   // the play has started (vf10 state 2 makes the POW meter: FUN_0028a844 / FUN_00286a80)
    int gameIndex = 0;
    bool fromGrid = false;
    std::vector<CameraShake> cameraShakes;
    // a mission of another game (Sly 4's hacking, StartMission): the level by name with the host job's goals
    // (minigame_mission.h), no arcade; 1 the part ended (won, or a goal of another part asked for), 2 left
    bool mission = false;
    std::string missionLevel;
    int missionState = 0;
};
State g;
Player& P() { return g.players[g.cur]; }
bool multiPlayer() { return g.players.size() > 1; }
// player i's controllable name (FUN_00487690: Player%02d_Controllable, the slot + 1)
std::string controllableName(size_t i) {
    char b[32];
    std::snprintf(b, sizeof b, "Player%02d_Controllable", int(i) + 1);
    return b;
}
// the code after it runs for player i (its Bentley's update, its hits and pick-ups), then the one before
struct ForPlayer {
    size_t was;
    explicit ForPlayer(size_t i) : was(g.cur) { g.cur = i; }
    ~ForPlayer() { g.cur = was; }
    ForPlayer(const ForPlayer&) = delete;
    ForPlayer& operator=(const ForPlayer&) = delete;
};
// the player slot a scripts' entity name is (Player01_Controllable -> 0 ...); -1: none of the players
int slotOf(const std::string& entity) {
    for (size_t i = 0; i < g.players.size(); ++i)
        if (entity == controllableName(i)) return int(i);
    return -1;
}
// the player whose Bentley is nearest to p, the earlier slot on a tie (the original's AI target, FUN_0002dc20)
size_t nearestPlayer(V3 p) {
    size_t best = g.cur;
    float bestDist = 0;
    bool any = false;
    for (size_t i = 0; i < g.players.size(); ++i) {
        if (!g.players[i].a) continue;
        const float d = len(sub(g.players[i].a->pos, p));
        if (!any || d < bestDist) best = i, bestDist = d, any = true;
    }
    return best;
}
// the stage's counters (--leak-check)
const bool g_leakCounters = [] {
    leak::Provide("ae.actors", [] { return double(g.actors.size()); });
    leak::Provide("ae.waves", [] { return double(g.running.size()); });
#if BENTLEY_PHYSICS
    leak::Provide("ae.bodies", [] { return g.world ? double(g.world->bodyCount()) : 0.0; });
#endif
    return true;
}();
arcade::Arcade g_arcade("AlterEgo", "AE", "AE");

// the intro's camera clip (AlterEgoBegin: Camera_Default's animation), drawn instead of the shooter camera while it runs
void introCamUpdate(float dt) {
    IntroCam& c = g.introCam;
    if (!c.active || !c.clip) return;
    c.t += dt;
    if (c.t >= c.clip->duration) {
        if (c.loop && c.clip->duration > 0) c.t = std::fmod(c.t, c.clip->duration);
        else {
            c.active = false;
            return;
        }
    }
    std::vector<world::Qs> tracks;
    std::vector<float> floats;
    c.clip->Sample(c.t, tracks, &floats);
    Mat4 w;
    for (const world::Qs& q : tracks) w = w * world::FromQs(q);
    c.cam = w;
    const float fov = c.clip->Float(floats, "FOV", 0);
    if (fov > 1) c.fov = fov;
}
void setMode(Mode m) {
    ape::TraceCall("AE_Mode", "%s @%d", modeName(m), ape::Frame());
    // (the stage's ChallengeMenu HUD and its blur go with the menus: FUN_002d230c when the state changes)
    if (m != Mode::Menu) g_arcade.ChallengeHudHide();
    g.mode = m;
    g.modeTime = 0;
}

// ---------------------------------------------------------------- entity defs
const world::EntityDef* defOf(const std::string& name) { return world::Current().Def(name); }
ape::XmbNode componentNode(const std::string& compName) {
    for (const LevelXmb& x : g.xmbs) {
        if (std::memcmp(x.kind, "ENTF", 4) != 0) continue;
        const ape::XmbNode ents = x.doc->FindRoot("ENTITIES");
        for (ape::XmbNode cs = ents ? ents.FirstChild("components") : ape::XmbNode(); cs; cs = cs.NextSibling("components"))
            for (ape::XmbNode c = cs.FirstChild(); c; c = c.NextSibling())
                if (attr(c, "Name") == compName) return c;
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
void readWeapon(Actor& a, const ape::XmbNode& c) {
    a.fireRate = fattr(c, "h_ba5f6fb1", 0);
    if (const ape::XmbNode part = c.FirstChild("Part")) {
        a.projDef = attr(part, "ProjDefName");
        a.projSpeed = fattr(part, "SpeedOverride", 10);
        a.sprayMin = fattr(part, "SprayMin", 0), a.sprayMax = fattr(part, "SprayMax", 0);
        a.sprayCount = iattr(part, "SprayCount", 0);
        a.shootEffect = attr(part, "h_e3d1d420");
        if (a.projDef == "NanoCannon_Projectile") {
            const std::string tip = attr(part, "h_69acf13b");
            if (const hp::Instance* muzzle = world::Current().Instance(tip)) {
                a.muzzleReach = posOf(world::Current().InstanceWorld(*muzzle))[2];
                a.cannonMuzzle = muzzle->nameHash;
            }
        }
    }
    if (const world::EntityDef* p = defOf(a.projDef)) {
        a.projDamage = fattr(p->node, "ImpactDamage", 1);
        a.projLife = fattr(p->node, "LifetimeMax", 3);
    }
}
void readDef(Actor& a, const world::EntityDef& d) {
    const ape::XmbNode n = d.node;
    a.maxHealth = a.health = fattr(n, "HealthMax", 1);
    if (a.kind == Kind::PointBox) a.pointBoxHitInterval = fattr(n, "h_c7348451", 0);
    a.collectType = attr(n, "CollectType");
    a.collectValue = fattr(n, "CollectValue", 0);
    a.aimMin = fattr(n, "h_28672fc6", -180), a.aimMax = fattr(n, "h_bbc90058", 180);
    bool weapon = false;
    for (const ape::XmbNode& c : componentsOf(d)) {
        if (c.NameHash() == ape::HashName("Weapon") && !weapon) readWeapon(a, c), weapon = true;
        if (c.NameHash() == ape::HashName("Switch")) a.switchDef = c;
        if (c.NameHash() == ape::HashName("Scoring")) {
            a.scoring = true;
            a.score = iattr(c, "Score", 0);
            const V3 zero{};
            c.GetVec3(ape::HashName("EndPOS"), a.scoreMotion.target.data(), zero.data());
            a.scoreMotion.startSpeed = fattr(c, "StartVel", a.scoreMotion.startSpeed);
            a.scoreMotion.spring = fattr(c, "speed", a.scoreMotion.spring);
            a.scoreMotion.damping = fattr(c, "Damp", a.scoreMotion.damping);
            a.classes.clear();
            if (!attr(c, "CollectClass").empty()) a.classes.push_back(attr(c, "CollectClass"));
            for (ape::XmbNode cc = c.FirstChild("CollectClass"); cc; cc = cc.NextSibling("CollectClass")) a.classes.push_back(attr(cc, "class"));
        }
    }
    if (const ape::XmbNode dt = n.FirstChild("DamageTypes")) a.bombOnly = battr(dt, "Bomb", false) ? 1.0f : 0.0f;
}
world::Entity* entityOf(const Actor& a) { return world::Current().Get(a.entity); }
// the side view: the model faces +z; placed facing along fwd in the gameplay plane (yaw about y)
Mat4 placeFacing(V3 p, V3 fwd) { return world::Translate(p) * world::RotateY(std::atan2(fwd[0], fwd[2])); }
Mat4 projectilePose(V3 pos, V3 forward, float rightZ) {
    // FUN_0021a4f0 carries the weapon's side into the launch basis.
    // FUN_000ae8c8 aligns the projectile's +Z with its velocity in flight.
    Mat4 pose = world::Translate(pos);
    pose.at(0, 0) = pose.at(1, 0) = 0.0f;
    pose.at(2, 0) = rightZ;
    pose.at(0, 1) = forward[1] * rightZ;
    pose.at(1, 1) = -forward[0] * rightZ;
    pose.at(0, 2) = forward[0];
    pose.at(1, 2) = forward[1];
    pose.at(2, 2) = 0.0f;
    return pose;
}
void bodyFollow(Actor& a);
void placeActor(Actor& a) {
    if (world::Entity* e = entityOf(a)) {
        Mat4 placement = a.cannonMuzzle ? e->base : a.projectileRightZ != 0
            ? projectilePose(a.pos, a.fwd, a.projectileRightZ) : placeFacing(a.pos, a.fwd);
        for (int i = 0; i < 3; ++i) placement.at(i, 3) = a.pos[i];
        world::Current().SetTransform(*e, placement);
    }
    bodyFollow(a);
}
void bodyRemove(Actor& a);
void releaseObjects(Director* d);
void actorBody(Actor& a);
void removeActor(Actor& a) {
    if (a.dead) return;
    bodyRemove(a);
    a.dead = true;
    if (a.nav) Director_Stop(a.nav), a.nav = nullptr;
    if (a.attack) Director_Stop(a.attack), a.attack = nullptr;
    if (a.switchLifetime) Director_Stop(a.switchLifetime), a.switchLifetime = nullptr;
    if (world::Entity* e = world::Current().Get(a.entity)) releaseObjects(e->lifetime);   // (its destroy state's explosion ...)
    if (a.entity >= 0) world::Current().Remove(a.entity);
    a.entity = -1;
}
Actor* actorOfEntity(int id) {
    if (id < 0) return nullptr;
    for (auto& a : g.actors)
        if (!a->dead && a->entity == id) return a.get();
    return nullptr;
}
Actor* spawnActor(Kind kind, const std::string& defName, V3 pos, V3 fwd, const std::string& name = std::string(),
                  float projectileRightZ = 0) {
    world::World& w = world::Current();
    const Mat4 placement = projectileRightZ != 0 ? projectilePose(pos, fwd, projectileRightZ) : placeFacing(pos, fwd);
    world::Entity* e = w.Spawn(defName, placement, name);
    if (!e) return nullptr;
    auto a = std::make_unique<Actor>();
    a->kind = kind, a->entity = e->id, a->def = defName, a->name = e->name;
    a->pos = pos, a->fwd = fwd, a->baseFwd = fwd;
    a->projectileRightZ = projectileRightZ;
    if (e->def) readDef(*a, *e->def);
    Actor* out = a.get();
    g.actors.push_back(std::move(a));
    // (the enemies and items carry their definition's body; the projectiles' shapes sweep: shotSweep)
    if (kind != Kind::Shot && kind != Kind::EnemyShot && kind != Kind::Missile && kind != Kind::Player && kind != Kind::Orb) actorBody(*out);
    return out;
}
// a script on an actor ("This" = its entity)
Director* startOn(const Actor& a, const std::string& script, const std::string& state = std::string()) {
    if (script.empty()) return nullptr;
    std::map<uint32_t, int> params{{ape::HashName("This"), a.entity}};
    return Director_Start(script, state, nullptr, &params);
}

ape::XmbNode switchState(const Actor& a, const std::string& name) {
    if (!name.empty())
        for (ape::XmbNode state = a.switchDef.FirstChild("state"); state; state = state.NextSibling("state"))
            if (ape::HashName(attr(state, "Name")) == ape::HashName(name)) return state;
    return {};
}

void startSwitch(Actor& a) {
    const std::string beginning = attr(a.switchDef, "BeginningState");
    a.switchState = switchState(a, beginning);
    if (a.switchState) a.switchLifetime = startOn(a, attr(a.switchDef, "ScriptLifetime"), beginning);
}

// The objects a script instance spawned (SpawnObject: muzzle flashes, sparks, explosions; every binding but "This")
// go with it: the original's instances end with their last TimeEvent and take their objects along; ours kept both,
// and a stage's thousands of shots piled up entities and emitters (hp-alterego 2026-11-25)
void releaseObjects(Director* d) {
    if (!d) return;
    const uint32_t self = ape::HashName("This");
    for (auto& [h, id] : d->objects)
        if (h != self && id >= 0) {
            world::Current().Remove(id);
            id = -1;
        }
}
// fire-and-forget instances (shoot effects, the level sounds, bombs, bonuses, triggers): ended when finished
std::vector<Director*> g_oneShots;
Director* oneShot(Director* d) {
    if (d) g_oneShots.push_back(d);
    return d;
}
void reapOneShots() {
    const std::vector<Director*> live = Director_All();
    g_oneShots.erase(std::remove_if(g_oneShots.begin(), g_oneShots.end(),
                                    [&](Director* d) {
                                        if (std::find(live.begin(), live.end(), d) == live.end()) return true;   // (gone)
                                        if (!d->Finished()) return false;
                                        releaseObjects(d);
                                        Director_Stop(d);
                                        return true;
                                    }),
                     g_oneShots.end());
}
void lifetimeState(Actor& a, const char* state) {
    world::Entity* e = entityOf(a);
    if (e && e->lifetime) e->lifetime->ChangeState(state);
}

// ---------------------------------------------------------------- the camera (C8d7ea8::vf10)
void startCameraShake(const ape::XmbNode& action) {
    // FUN_00256d50 queues at most 16 shakes. Bentley's hit and smart bomb directors both use this action.
    if (g.cameraShakes.size() >= 16) return;
    CameraShake shake;
    shake.duration = fattr(action, "Duration", shake.duration);
    if (shake.duration <= 0) return;
    shake.magnitude = fattr(action, "Magnitude", shake.magnitude);
    shake.falloffStart = fattr(action, "FalloffStartTime", shake.falloffStart);
    shake.falloff = ape::HashName(attr(action, "FalloffMode"));
    if (shake.falloff == 0) shake.falloff = ape::HashName("Linear");
    shake.axes = {fattr(action, "Pitch", 1), fattr(action, "Yaw", 0), fattr(action, "Roll", 1)};
    shake.frequency = {fattr(action, "PitchFrequency", 4), fattr(action, "YawFrequency", 6.5f), fattr(action, "RollFrequency", 2.5f)};
    g.cameraShakes.push_back(shake);
}

Mat4 shakeAxisRotation(int axis, float angle) {
    // FUN_00434758 uses a parabola for the axis rotation's sine and cosine.
    const auto sinFit = [](float x) {
        const float y = x * 1.2732395f - x * 0.4052847f * std::fabs(x);
        return (y * std::fabs(y) - y) * 0.225f + y;
    };
    const float phase = std::remainder(angle, 2 * kPi);
    const float s = sinFit(phase);
    const float c = sinFit(std::remainder(phase + kPi / 2, 2 * kPi));
    Mat4 rotation;
    const int u = (axis + 1) % 3;
    const int v = (axis + 2) % 3;
    rotation.at(u, u) = rotation.at(v, v) = c;
    rotation.at(v, u) = s;
    rotation.at(u, v) = -s;
    return rotation;
}

void applyCameraShake(float dt) {
    if (g.cameraShakes.empty()) return;
    const CameraShake* strongest = nullptr;
    float strength = 0;
    for (const CameraShake& shake : g.cameraShakes) {
        const float s = shake.strength();
        if (s > strength) {
            strongest = &shake;
            strength = s;
        }
    }
    if (strongest) {
        // FUN_002533e0 left-multiplies the view matrix by the shake rotation.
        // The port stores the inverse view, so apply the inverse on the right.
        const CameraShake& shake = *strongest;
        V3 angles;
        for (int axis = 0; axis < 3; ++axis)
            angles[axis] = (kPi / 180.0f) * shake.axes[axis] * std::sin(2 * kPi * shake.frequency[axis] * shake.elapsed) * strength;
        const Mat4 rotation = shakeAxisRotation(2, angles[2]) *
                              shakeAxisRotation(1, angles[1]) *
                              shakeAxisRotation(0, angles[0]);
        world::CameraRig& camera = world::Current().Camera();
        camera.world = camera.world * rotation.inverseAffine();
        ape::TraceCall("AE_CameraShake", "%.6f %.6f %.6f %.6f %.6f @%d",
                       shake.elapsed, strength, angles[0], angles[1], angles[2], ape::Frame());
    }
    for (size_t i = 0; i < g.cameraShakes.size();) {
        CameraShake& shake = g.cameraShakes[i];
        shake.elapsed += dt;
        if (shake.elapsed >= shake.duration) {
            shake = g.cameraShakes.back();
            g.cameraShakes.pop_back();
        } else {
            ++i;
        }
    }
}

void cameraPlace() {
    if (g.mode == Mode::Win && P().a) {
        // C8d7ea8::vf10's close-up branch approaches this eye by 10% per update.
        const V3& p = P().a->pos;
        g.camPos = lerp(g.camPos, {p[0] - 2.0f, p[1], 6.0f}, 0.1f);
    } else {
        const V3 p = g.cam.ok() ? g.cam.at(g.camT) : g.camPos;
        g.camPos = {p[0], p[1], p[2] + g.camDepth};
    }
    Mat4 m = g.camRot;
    m.at(0, 3) = g.camPos[0], m.at(1, 3) = g.camPos[1], m.at(2, 3) = g.camPos[2];
    // (4:3: C8d7ea8 vf10 takes Camera.Shooter.43FOV (67) instead of the camera's own field of view when FUN_0033b55c
    // says the screen is 4:3; ours goes there in proportion between 16:9 and 4:3, as the HUDs' 43Offset)
    static ape::TuneRef fov43("Camera.Shooter.43FOV");
    const float k = std::clamp((16.0f / 9.0f - world::Hud3D_Aspect()) / (16.0f / 9.0f - 4.0f / 3.0f), 0.0f, 1.0f);
    const float f43 = fov43->f > 1 ? fov43->f : 67.0f;
    g.shooterFov = g.fov + (f43 - g.fov) * k;
    if (g.mode != Mode::Win && g.introCam.active) world::Current().SetCamera(g.introCam.cam, g.introCam.fov);
    else world::Current().SetCamera(m, g.shooterFov);
}
// The shooter's 16:9 gameplay frame. The intro projectiles use the cutscene camera.
agl::View playView() {
    agl::View v = world::Current().View(16.0f / 9.0f);
    Mat4 m = g.camRot;
    m.at(0, 3) = g.camPos[0], m.at(1, 3) = g.camPos[1], m.at(2, 3) = g.camPos[2];
    v.view = m.inverse(), v.fovY = g.shooterFov > 1 ? g.shooterFov : g.fov;
    return v;
}
// a world point -> the screen (0..1, y down); false behind the camera
bool toScreen(const agl::View& v, V3 p, float* sx, float* sy) {
    const V3 c = v.view.point({p[0], p[1], p[2]});
    if (c[2] > -0.01f) return false;
    const float ty = std::tan(v.fovY * kPi / 360.0f), tx = ty * v.aspect;
    *sx = 0.5f + 0.5f * (c[0] / -c[2]) / tx;
    *sy = 0.5f - 0.5f * (c[1] / -c[2]) / ty;
    return true;
}
bool toScreen(V3 p, float* sx, float* sy) { return toScreen(playView(), p, sx, sy); }
// the screen -> the gameplay plane (z = the player's spawn depth)
V3 fromScreen(float sx, float sy) {
    const agl::View v = playView();
    const Mat4 cam = v.view.inverse();
    const float ty = std::tan(v.fovY * kPi / 360.0f), tx = ty * v.aspect;
    const V3 dir = norm(cam.dir({(sx * 2 - 1) * tx, (1 - sy * 2) * ty, -1}));
    const V3 eye = posOf(cam);
    const float t = std::fabs(dir[2]) > 1e-5f ? (g.planeZ - eye[2]) / dir[2] : 0;
    return add(eye, mul(dir, t));
}
bool onScreen(const agl::View& v, V3 p, float margin) {
    float x, y;
    return toScreen(v, p, &x, &y) && x > -margin && x < 1 + margin && y > -margin && y < 1 + margin;
}
bool onScreen(V3 p, float margin = 0) { return onScreen(playView(), p, margin); }
// vf24's camera speed: smoothed towards the active wave's SpeedMult (0.9 / 0.1 a frame), the rewind at -5x and the
// ramp back (+0x60 / +0x64: 5 s)
void updateCamera(float dt) {
    g.mult = g.mult * 0.9f + g.multTarget * 0.1f;
    if (!g.cam.ok()) return cameraPlace();
    const float camMult = s_camSpeedMult->f > 0 ? s_camSpeedMult->f : 1.0f;
    float step = dt * g.camSpeed * g.mult * camMult / std::max(1.0f, g.cam.length);
    if (g.rewinding) {
        step = dt * g.camSpeed * camMult / std::max(1.0f, g.cam.length) * -5.0f;
        g.rampTime = 5.0f;
    } else if (g.rampTime > 0) {
        g.rampTime = std::max(0.0f, g.rampTime - dt);
        step *= 1.0f - g.rampTime / 5.0f;
    }
    g.camLastT = g.camT;
    g.camT = std::clamp(g.camT + step, 0.0f, 1.0f);
    if (g.rewinding && (g.camT <= g.rewindTo || g.camT <= 0)) g.rewinding = false;
    cameraPlace();
}

// ---------------------------------------------------------------- physics (ape-physics)
bphys::Quat quatOf(const Mat4& m) {
    V3 x = norm(colOf(m, 0)), y = norm(colOf(m, 1)), z = norm(colOf(m, 2));
    const float tr = x[0] + y[1] + z[2];
    bphys::Quat q;
    if (tr > 0) {
        const float s = std::sqrt(tr + 1.0f) * 2;
        q.w = 0.25f * s, q.x = (y[2] - z[1]) / s, q.y = (z[0] - x[2]) / s, q.z = (x[1] - y[0]) / s;
    } else if (x[0] > y[1] && x[0] > z[2]) {
        const float s = std::sqrt(1.0f + x[0] - y[1] - z[2]) * 2;
        q.w = (y[2] - z[1]) / s, q.x = 0.25f * s, q.y = (y[0] + x[1]) / s, q.z = (z[0] + x[2]) / s;
    } else if (y[1] > z[2]) {
        const float s = std::sqrt(1.0f + y[1] - x[0] - z[2]) * 2;
        q.w = (z[0] - x[2]) / s, q.x = (y[0] + x[1]) / s, q.y = 0.25f * s, q.z = (z[1] + y[2]) / s;
    } else {
        const float s = std::sqrt(1.0f + z[2] - x[0] - y[1]) * 2;
        q.w = (x[1] - y[0]) / s, q.x = (z[0] + x[2]) / s, q.y = (z[1] + y[2]) / s, q.z = 0.25f * s;
    }
    return q;
}
bool triggerDef(const std::string& body, const world::EntityDef** def) {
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
// The stage's fixed bodies: the block kit (COLSTATIC_<piece> placed at every INST_<piece> whose geometry is
// STATIC_<piece>: BasicBlock, SmallBlock, TriangleBlock and their colours, EnemyBlock), the stage file's own bodies
// and its triggers (Trigger_WarpNode*, Trigger_BossFight, TriggerTutorialNN_*, TriggerCPUNN_*).
// the collision layers of our queries: the projectiles' rays (shots, beams, flung bits) and the gameplay blockers
// (the blockers' layer is the original's: RPCS3 hp-audit8 ref/runs/aeL_bodies, stage L's col_blocker01-03 fixed on layer
// 23, system group 0; the live table's layer 23 meets neither 6, the projectiles, nor 29, our shot rays)
constexpr int kShotLayer = 29, kBlockerLayer = 23;
// the original's layers of the actors' bodies (collision_layers.h, actorBody)
constexpr int kItemLayer = 2, kKeyframedPartLayer = 3, kProjectileLayer = 6, kPlayerLayer = 8, kEnemyLayer = 9;
#if BENTLEY_PHYSICS
const uint32_t kShotFilter = bphys::GroupFilter::calcFilterInfo(kShotLayer);
constexpr uint32_t kGameplayRayLayers = ~(1u << Debris::CollisionLayer);
#else
const uint32_t kShotFilter = kShotLayer;
#endif
bool rayWall(V3 from, V3 to, float* frac, uint32_t filter = kShotFilter);
// where the hit that is being dealt met its target (a shot's place; unset for bombs): the boss's eye test
V3 g_hitAt{};
bool g_hitAtSet = false;
bool bossEyeHit(const Actor& e, V3 p);
void bossEnter(Actor& e, int st);
void loadPhysics() {
    g.triggers.clear();
#if BENTLEY_PHYSICS
    g.colShapes.clear();
    g.enemyGroup = 0;
#endif
    g.fixedBodies = 0;
#if BENTLEY_PHYSICS
    g.world = std::make_unique<bphys::World>();
    // the engine's collision layers (the projectiles 6, Bentley 8, the enemies 9, the items 2 ...: collision_layers.h)
    std::copy(std::begin(kCollisionLayers), std::end(kCollisionLayers), g.world->filter().layerMask);
    // Bentley's body does not meet the enemies' and the pickups' bodies in the solver: their contacts are his update's
    // (FUN_00128e60 walks his body's contact list: an enemy's touch costs him a Melee of 5 and kills the enemy the same
    // frame, a pickup is collected; playerTouches). RPCS3 ref/runs/aeA_push2 / aeA_push3 (hp-audit4): no push at the
    // touches (the Melee carries no impulse, DAT_00128e14 0; the enemy is gone at once), so the solver's part is moot
    g.world->onPairFilter = [](const bphys::Body& x, const bphys::Body& y) {
        const auto actorKind = [](const bphys::Body& b) { return b.userData ? static_cast<const Actor*>(b.userData)->kind : Kind::Prop; };
        const auto player = [](const bphys::Body& b) { return (b.filterInfo & 31u) == uint32_t(kPlayerLayer); };
        for (const auto& [p, o] : {std::pair{&x, &y}, std::pair{&y, &x}})
            if (player(*p) && (actorKind(*o) == Kind::Enemy || actorKind(*o) == Kind::Pickup)) return false;
        return true;
    };
    P().body = bphys::kNoBody;
    g.debris = Debris{};
    // The original Item debris layer collides with the arena but excludes Bentley and projectiles.
    for (int layer = 0; layer < 32; ++layer)
        if (!(Debris::CollisionMask & (1u << layer)))
            g.world->filter().disableCollisionsBetween(Debris::CollisionLayer, layer);
    std::map<uint32_t, bphys::BodyCinfo> kit;
    for (const Resource& r : resources(g.apeLevel, "HVK")) {
        bphys::HkxPhysics hk;
        std::string err;
        if (!bphys::loadNativePhysics(r.data.data(), r.data.size(), hk, &err)) continue;
        for (const bphys::BodyCinfo& b : hk.bodies) {
            if (b.name == "COL_BBombCubeA") {
                g.debris.SetTemplate(b);
                continue;
            }
            const world::EntityDef* tdef = nullptr;
            if (b.name.rfind("Trigger", 0) == 0 && triggerDef(b.name, &tdef)) {
                TriggerVol t;
                t.name = b.name, t.def = tdef, t.shape = b.shape;
                t.xf.r = b.rotation, t.xf.t = b.position;
                const bphys::Aabb box = b.shape->aabb(t.xf, 0);
                t.lo = {box.lo.x, box.lo.y, box.lo.z}, t.hi = {box.hi.x, box.hi.y, box.hi.z};
                g.triggers.push_back(std::move(t));
                continue;
            }
            if (b.motion == bphys::MotionType::Fixed && b.name.rfind("COLSTATIC_", 0) == 0) {
                kit.emplace(ape::HashName("STATIC_" + b.name.substr(10)), b);
                continue;
            }
            // (the props' own COL_ shapes are per-instance: the kit file parks them at arbitrary places, COL_MetaBlob
            // at x 20; the actors stand in for them)
            if (b.name.rfind("COL_", 0) == 0) {
                if (std::getenv("BENTLEY_AE_PHYSDEBUG") && b.shape) {
                    const bphys::Aabb bb = b.shape->aabb(bphys::Transform{}, 0);
                    ape::Log("col %s shape %d at (%.3f %.3f %.3f) box (%.3f %.3f %.3f)-(%.3f %.3f %.3f)", b.name.c_str(), int(b.shape->type),
                             b.position.x, b.position.y, b.position.z, bb.lo.x, bb.lo.y, bb.lo.z, bb.hi.x, bb.hi.y, bb.hi.z);
                }
                g.colShapes.emplace(b.name, b);
                continue;
            }
            if (b.motion != bphys::MotionType::Fixed) continue;
            if (r.path.find("Levels\\") != 0 && r.path.find("Levels/") != 0) continue;
            if (std::getenv("BENTLEY_AE_PHYSDEBUG")) {
                bphys::Transform xf;
                xf.r = b.rotation, xf.t = b.position;
                const bphys::Aabb bb = b.shape->aabb(xf, 0);
                ape::Log("level body %s filter %08x box (%.2f %.2f %.2f)-(%.2f %.2f %.2f) (%s)", b.name.c_str(), b.collisionFilterInfo, bb.lo.x, bb.lo.y, bb.lo.z, bb.hi.x,
                         bb.hi.y, bb.hi.z, r.path.c_str());
            }
            // the stage's gameplay blockers (ALT_L / ALT_M_Gameplay.hkx col_blocker*: boxes around the boss's corner
            // that keep Bentley away from it): the projectiles go through them (the boss inside is shot through
            // col_blocker01; with the shots stopped L and M could not be won). The original's: layer 23, group 0, set
            // by the constructor of the class 0xbc13b5bc (FUN_00083318, built by the factory FUN_00087a68) when its
            // flag h_644ab625 (the cinfo's +0x17a, parse FUN_00082f98) is set: filter info = 0x17.
            // TODO: the bodies are chosen by name -- where the level gives them that class and flag is not found
            // yet (no dumped XMB carries the hash); queued in docs/HACKPACK_AUDIT.md (N15)
            bphys::BodyCinfo bb = b;
            if (bb.name.rfind("col_blocker", 0) == 0) bb.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(kBlockerLayer);
            g.world->addBody(bb);
            ++g.fixedBodies;
        }
    }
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
        g.world->addBody(b);
        ++g.fixedBodies;
        if (std::getenv("BENTLEY_AE_PHYSDEBUG")) {
            bphys::Transform xf;
            xf.r = b.rotation, xf.t = b.position;
            const bphys::Aabb bb = b.shape->aabb(xf, 0);
            ape::Log("kit %s %s at (%.2f %.2f %.2f) box (%.2f %.2f %.2f)-(%.2f %.2f %.2f) shape %d", in.name.c_str(), k->second.name.c_str(), w.at(0, 3), w.at(1, 3),
                     w.at(2, 3), bb.lo.x, bb.lo.y, bb.lo.z, bb.hi.x, bb.hi.y, bb.hi.z, int(b.shape->type));
        }
    }
#endif
    ape::Log("alterego: physics: %zu fixed bodies, %zu triggers", g.fixedBodies, g.triggers.size());
}
// FUN_000a0f70 / FUN_000a0930 for Alter Ego's actors: a body of the definition's collision shape -- its colObjName
// (Item, ItemCollect, AlterEgoEnemy) or its <ColPart>'s (EgoPointBox, EgoLogicSwitch: a fixed part; CPUBoss: a
// keyframed part on its "Body" bone) -- the COL_ file's shape at the entity (or its part's node), with a new system
// group per actor and the layer the original's templates carry (RPCS3 hp-audit3 build/ref/runs/aeD_bodies.txt, every
// hkpRigidBody in memory: AlterEgoBit / Bomb / Health / MegaBit / DigitalSlyMaskC, MetaBlob and EgoPointBox in the world
// fixed on layer 2, COL_CPUBoss keyframed on 3, the AlterEgoEnemy shapes' templates (COL_NanoBot, COL_NanoCannon,
// COL_GiantNanoBot, COL_EnemyTurret) on 9; the COL_ files' own bodies are layer 1, parked anywhere). No name test: every
// actor whose definition names a shape; the shots and touches test against it (shotSweep, actorTouches).
#if BENTLEY_PHYSICS
// the node a ColPart sits on (its PartName: a skeleton bone, as the boss's "Body"), else the entity
Mat4 actorFrame(const world::Entity& e, uint32_t part) {
    if (part && e.skeleton) {
        const size_t bones = std::min({e.skeleton->bones.size(), e.model.size(), e.invBind.size()});
        for (size_t bone = 0; bone < bones; ++bone)
            if (ape::HashName(e.skeleton->bones[bone]) == part) return e.world * e.model[bone] * e.invBind[bone];
    }
    return e.world;
}
bphys::Transform actorPose(const Actor& a) {
    const world::Entity* e = entityOf(a);
    Mat4 m = e ? actorFrame(*e, a.colPart) : world::Translate(a.pos);
    if (!e || !a.colPart)
        for (int i = 0; i < 3; ++i) m.at(i, 3) = a.pos[i];
    return bphys::Transform{quatOf(m), {m.at(0, 3), m.at(1, 3), m.at(2, 3)}};
}
#endif
void bodyRemove(Actor& a);
void actorBody(Actor& a) {
#if BENTLEY_PHYSICS
    bodyRemove(a);
    const world::Entity* e = entityOf(a);
    if (!g.world || !e || !e->def) return;
    const ape::XmbNode n = e->def->node;
    std::string col = attr(n, "colObjName");
    a.colPart = 0;
    bool keyframed = false;
    if (col.empty())
        if (const ape::XmbNode part = n.FirstChild("ColPart")) {
            col = attr(part, "colObjName");
            const std::string node = attr(part, "PartName");
            if (!node.empty()) a.colPart = ape::HashName(node);
            keyframed = battr(part, "IsKeyframed", false);
        }
    const auto cs = g.colShapes.find(col);
    if (cs == g.colShapes.end() || !cs->second.shape) return;
    const bool enemy = n.NameHash() == ape::HashName("AlterEgoEnemy");
    a.colShape = cs->second.shape;
    a.colMoves = enemy || keyframed || a.kind == Kind::Pickup;
    bphys::BodyCinfo b;
    b.name = a.name;
    b.shape = a.colShape;
    // (RPCS3 aeA_enemies2: the live NanoBots are fixed bodies on layer 9 placed where they go, all in one system group;
    // a keyframed ColPart is keyframed)
    b.motion = keyframed ? bphys::MotionType::Keyframed : bphys::MotionType::Fixed;
    b.quality = keyframed ? bphys::Quality::Keyframed : bphys::Quality::Fixed;
    b.mass = 0;
    if (enemy && !g.enemyGroup) g.enemyGroup = g.nextGroup++;
    b.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(enemy ? kEnemyLayer : keyframed ? kKeyframedPartLayer : kItemLayer,
                                                               int(enemy ? g.enemyGroup : g.nextGroup++));
    const bphys::Transform pose = actorPose(a);
    b.position = pose.t, b.rotation = pose.r;
    a.body = g.world->addBody(b);
    g.world->body(a.body)->userData = &a;
    if (std::getenv("BENTLEY_AE_PHYSDEBUG"))
        ape::Log("actor body %s %s layer %u %s at (%.2f %.2f %.2f)", a.name.c_str(), col.c_str(), b.collisionFilterInfo & 31u,
                 a.colMoves ? "keyframed" : "fixed", pose.t.x, pose.t.y, pose.t.z);
#else
    (void)a;
#endif
}
// a moving actor's body goes where it is drawn (the enemies' motion, the boss's Body bone, a flung bit)
void bodyFollow(Actor& a) {
#if BENTLEY_PHYSICS
    if (!g.world || !a.colMoves || a.body == bphys::kNoBody) return;
    g.world->setTransform(a.body, actorPose(a));
#else
    (void)a;
#endif
}
#if BENTLEY_PHYSICS
// a convex shape at a pose against the actor's shape (its convex shape, or its mesh's triangles): touching
bool actorTouches(const Actor& a, const bphys::ConvexShape& shape, const bphys::Transform& xf) {
    if (!a.colShape || a.body == bphys::kNoBody || !g.world) return false;
    const bphys::Body* body = g.world->body(a.body);
    if (!body) return false;
    bphys::ContactPoint cp;
    if (a.colShape->convex())
        return bphys::closestPoint(shape, xf, static_cast<const bphys::ConvexShape&>(*a.colShape), body->xf, 0, cp) && cp.distance <= 0;
    const auto& mesh = static_cast<const bphys::MeshShape&>(*a.colShape);
    const bphys::Transform local = body->xf.inverse() * xf;
    bool touching = false;
    mesh.query(shape.aabb(local, 0), [&](uint32_t t) {
        if (!touching) touching = bphys::closestPoint(shape, local, mesh.triangle(t), {}, 0, cp) && cp.distance <= 0;
    });
    return touching;
}
// the player's body touches the actor's (C8d86a8's contacts: an enemy's Melee, a pickup's collect)
bool playerTouches(const Actor& a) {
    if (!P().a || !g.world || P().body == bphys::kNoBody) return false;
    const bphys::Body* me = g.world->body(P().body);
    if (!me || !me->shape || !me->shape->convex()) return false;
    bphys::Transform at;
    at.t = {P().a->pos[0], P().a->pos[1], P().a->pos[2]};
    return actorTouches(a, static_cast<const bphys::ConvexShape&>(*me->shape), at);
}
// a projectile (its definition's body at its place) touching a convex shape at a pose
bool shotTouches(const Actor& shot, const bphys::ConvexShape& shape, const bphys::Transform& xf) {
    const world::EntityDef* d = defOf(shot.def);
    const auto cs = d ? g.colShapes.find(attr(d->node, "colObjName")) : g.colShapes.end();
    if (cs == g.colShapes.end() || !cs->second.shape || !cs->second.shape->convex()) return false;
    bphys::Transform at;
    at.t = {shot.pos[0], shot.pos[1], shot.pos[2]};
    bphys::ContactPoint cp;
    return bphys::closestPoint(static_cast<const bphys::ConvexShape&>(*cs->second.shape), at, shape, xf, 0, cp) && cp.distance <= 0;
}
#endif
#if BENTLEY_PHYSICS
// the broadphase test of an orb's box (C8d8648): the actor's body's box (a projectile: its definition's shape at its place)
bool actorAabb(const Actor& a, const bphys::Aabb& box) {
    if (!g.world) return false;
    if (a.body != bphys::kNoBody) {
        const bphys::Body* b = g.world->body(a.body);
        return b && b->aabb.overlaps(box);
    }
    const world::EntityDef* d = defOf(a.def);
    const auto cs = d ? g.colShapes.find(attr(d->node, "colObjName")) : g.colShapes.end();
    if (cs == g.colShapes.end() || !cs->second.shape) return false;
    bphys::Transform at;
    at.t = {a.pos[0], a.pos[1], a.pos[2]};
    return cs->second.shape->aabb(at, 0).overlaps(box);
}
// the place of an actor's body (the rigid body's position, hkpRigidBody +0x120), else the actor's
V3 bodyPlace(const Actor& a) {
    if (const bphys::Body* b = a.body != bphys::kNoBody && g.world ? g.world->body(a.body) : nullptr) return {b->xf.t.x, b->xf.t.y, b->xf.t.z};
    return a.pos;
}
#endif
// (the autoplay's reach of an actor: its shape's bounding sphere)
float actorReach(const Actor& a) {
#if BENTLEY_PHYSICS
    if (a.colShape) {
        const bphys::Aabb box = a.colShape->aabb(bphys::Transform{}, 0);
        return std::max({-box.lo.x, -box.lo.y, box.hi.x, box.hi.y});
    }
#endif
    return 1.0f;
}
void bodyRemove(Actor& a) {
#if BENTLEY_PHYSICS
    if (g.world && a.body != 0xFFFFFFFFu) g.world->removeBody(a.body);
#endif
    a.body = 0xFFFFFFFFu;
}
// the rays of the other queries (the walls of flung bits, the boss's beam, a weapon's blocked muzzle, the autoplay) meet the
// level and the solid props, not the enemies' and the items' bodies (as before those had bodies; each its own check)
#if BENTLEY_PHYSICS
bool propRayBody(const bphys::Body& b) {
    const auto* a = static_cast<const Actor*>(b.userData);
    return !a || (a->kind != Kind::Enemy && a->kind != Kind::Pickup);
}
#endif
bool rayWall(V3 from, V3 to, float* frac, uint32_t filter) {
#if BENTLEY_PHYSICS
    if (!g.world) return false;
    bphys::RayHit hit;
    if (!g.world->castRay({from[0], from[1], from[2]}, {to[0], to[1], to[2]}, hit, filter, P().body, kGameplayRayLayers, propRayBody)) return false;
    *frac = hit.fraction;
    return true;
#else
    (void)from, (void)to, (void)frac, (void)filter;
    return false;
#endif
}
// the ray's first hit and the actor whose body it is (a blob, a bomb block ...); false: clear
bool rayActor(V3 from, V3 to, float* frac, Actor** who, uint32_t filter = 0);
bool insideTrigger(const TriggerVol& t, V3 p, float r) {
    if (p[0] < t.lo[0] - r || p[0] > t.hi[0] + r || p[1] < t.lo[1] - r || p[1] > t.hi[1] + r || p[2] < t.lo[2] - r - 3 || p[2] > t.hi[2] + r + 3)
        return false;
#if BENTLEY_PHYSICS
    if (t.shape && t.shape->convex()) {
        const bphys::SphereShape s(r);
        bphys::Transform xs;
        xs.t = {p[0], p[1], t.xf.t.z};
        bphys::ContactPoint cp;
        if (bphys::closestPoint(s, xs, static_cast<const bphys::ConvexShape&>(*t.shape), t.xf, 0.0f, cp)) return cp.distance <= 0;
        return false;
    }
#endif
    return true;
}
// the player's body (vf14 state 5: a sphere of RBRadius 1.1, layer 8 with its own system group; vf190 sets its
// velocity towards the screen target every frame)
void playerBodyPlace(V3 p) {
#if BENTLEY_PHYSICS
    if (!g.world) return;
    if (P().body == bphys::kNoBody) {
        bphys::BodyCinfo b;
        b.name = "AlterEgo_Bentley";
        b.shape = std::make_shared<bphys::SphereShape>(s_rbRadius->f > 0 ? s_rbRadius->f : 1.1f);
        b.motion = bphys::MotionType::SphereInertia;
        b.quality = bphys::Quality::Character;
        b.mass = 3.6f;   // (the def's Mass)
        b.inertiaInvLocal = {1, 1, 1};
        b.maxAngularVelocity = 0;
        b.gravityFactor = 0;   // (the velocity is set every frame; the plane holds it)
        b.material.friction = 0.5f, b.material.restitution = 0.0f;
        b.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(8, 0x22);
        b.position = {p[0], p[1], p[2]};
        P().body = g.world->addBody(b);
    }
    bphys::Transform x;
    x.t = {p[0], p[1], p[2]};
    g.world->setTransform(P().body, x);
    g.world->setLinearVelocity(P().body, {0, 0, 0});
#else
    (void)p;
#endif
}
#if BENTLEY_PHYSICS
// the HackPack blocks (h_93def0c4 HackPack_BlockA..D: a keyframed ColPart) move with their instance's procedural motion
// (the TAG2 position / rotation tables: RENDER.md "Procedural motion"; RPCS3 aeO: O's blocks shuttle up and down,
// the corridors they close open in turn); their bodies follow it
struct Mover {
    bphys::BodyId body = bphys::kNoBody;
    int instance = -1;
    Mat4 at;
};
std::vector<Mover> g_movers;
void moversStep(float dt) {
    if (!g.world || dt <= 0) return;
    const agl::Level* L = world::Current().Render();
    if (!L) return;
    for (const Mover& m : g_movers) {
        Mat4 motion;
        if (!agl::ProceduralMotion(*L, m.instance, motion)) continue;
        const Mat4 w = m.at * motion;
        g.world->applyHardKeyFrame(m.body, {w.at(0, 3), w.at(1, 3), w.at(2, 3)}, quatOf(w), 1.0f / dt);
    }
}
#endif
// one frame: the body's velocity to reach the target this frame (vf190), the world's step; where it got to
V3 playerBodyStep(V3 from, V3 target, float dt) {
#if BENTLEY_PHYSICS
    if (g.world && P().body != bphys::kNoBody && dt > 0) {
        bphys::World& w = *g.world;
        // (several players: the movers and the world step once a frame, at the last player's update, which puts the
        // earlier players at their stepped places)
        const bool last = !multiPlayer() || g.cur + 1 == g.players.size();
        if (!multiPlayer() || g.cur == 0) moversStep(dt);
        bphys::Transform x;
        x.t = {from[0], from[1], g.planeZ};
        w.setTransform(P().body, x);
        const V3 v = mul(sub(target, from), 1.0f / dt);
        w.setLinearVelocity(P().body, {v[0], v[1], 0});
        w.setAngularVelocity(P().body, {0, 0, 0});
        if (!last) return target;
        w.stepFrame(dt);
        if (multiPlayer())
            for (size_t j = 0; j + 1 < g.players.size(); ++j)
                if (Player& o = g.players[j]; o.a && o.body != bphys::kNoBody)
                    if (const bphys::Body* ob = w.body(o.body)) o.a->pos = {ob->xf.t.x, ob->xf.t.y, g.planeZ};
        const bphys::Body* b = w.body(P().body);
        return {b->xf.t.x, b->xf.t.y, g.planeZ};
    }
#endif
    (void)from, (void)dt;
    return target;
}

bool rayActor(V3 from, V3 to, float* frac, Actor** who, uint32_t filter) {
    *who = nullptr;
#if BENTLEY_PHYSICS
    if (!g.world) return false;
    bphys::RayHit hit;
    if (!g.world->castRay({from[0], from[1], from[2]}, {to[0], to[1], to[2]}, hit, filter, P().body, kGameplayRayLayers, propRayBody)) return false;
    *frac = hit.fraction;
    for (auto& a : g.actors)
        if (!a->dead && a->body == hit.body) *who = a.get();
    return true;
#else
    (void)from, (void)to, (void)frac, (void)filter;
    return false;
#endif
}

// ---------------------------------------------------------------- the HUD
struct Hud {
    std::unique_ptr<gui::Widget> root;
    gui::Widget *score = nullptr, *center = nullptr, *message = nullptr, *bombs = nullptr, *level = nullptr, *mult = nullptr;
};
Hud g_hud;
// the 3D HUD's last values (hud3dUpdate)
struct Hud3DState {
    bool shown = false, powShown = false;
    int score = -1, level = -1, bits = -1, bombs = -1;
} g_hud3d;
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
    g_hud.root->name = "AlterEgoHud";
    static const uint8_t green[4] = {0x8c, 0xff, 0x32, 0xff}, white[4] = {255, 255, 255, 255};
    g_hud.score = addLabel(g_hud.root.get(), 1180, 70, 0.55f, green, "MR");
    g_hud.mult = addLabel(g_hud.root.get(), 1180, 110, 0.42f, green, "MR");
    g_hud.bombs = addLabel(g_hud.root.get(), 330, 118, 0.42f, green, "ML");
    g_hud.level = addLabel(g_hud.root.get(), 330, 84, 0.42f, green, "ML");
    g_hud.center = addLabel(g_hud.root.get(), 640, 300, 0.9f, green, "MC");
    g_hud.message = addLabel(g_hud.root.get(), 640, 380, 0.5f, white, "MC");
}
std::string str(const std::string& k0) {
    const std::string k = !k0.empty() && k0[0] == '$' ? k0.substr(1) : k0;
    const char* t = gui::Strings_Get(ape::HashName(k));
    return t ? t : k;
}

// ---------------------------------------------------------------- the score and the challenges' counters
// vfac 0x12b310: a Scoring entity killed / collected scores Score x (level + 1) (the level-up multiplier), counts in
// the player's kills (+0x32c) and in every CollectClass of its Scoring (the challenges: FUN_002c95fc / 2c97a8)
void addScore(int points, const char* why, const V3* source, const world::PointPickupMotion& motion) {
    if (points <= 0) return;
    const int mult = P().level + 1;
    g.score += points * mult;
    ape::TraceCall("AE_Score", "%d x%d %s total %d @%d", points, mult, why, g.score, ape::Frame());
    if (source && g.mode == Mode::Play) g.scorePopups.Spawn(*source, points * mult, motion, "AE_ScorePopup");
}
void countClass(const std::string& cls, int n = 1) {
    if (!cls.empty()) g.collected[cls] += n;
}

// ---------------------------------------------------------------- goals
void loadGoals() {
    g.goals.clear();
    g.goal = 0;
    std::vector<ape::XmbNode> sets;
    std::unique_ptr<ape::XmbDoc> doc;
    if (const mission::Part* part = g.mission ? mission::Current() : nullptr) {
        sets = part->goals;   // (a mission's part: the host job's goals for this level)
    } else {
        const std::string path = "Scripts/Levels/AlterEgo/" + g.level + "/Goals.xml";
        doc = std::make_unique<ape::XmbDoc>(path);
        if (!doc->Load()) return ape::Log("alterego: no %s", path.c_str());
        const ape::XmbNode root = doc->Root(0);
        for (ape::XmbNode gs = root ? root.FirstChild("GoalSet") : ape::XmbNode(); gs; gs = gs.NextSibling("GoalSet")) sets.push_back(gs);
    }
    for (const ape::XmbNode& gs : sets) {
        Goal G;
        G.name = attr(gs, "Name"), G.checkPoint = attr(gs, "checkPoint"), G.scriptComplete = attr(gs, "ScriptComplete");
        for (const char* a : {"CutsceneActivate", "ScriptActivate"})
            if (std::string v = attr(gs, a); !v.empty()) G.setActivate.push_back(v);
        if (std::string v = attr(gs, "CutsceneComplete"); !v.empty()) G.setComplete.push_back(v);
        // FUN_00260288 registers onActivateAndResetComplete for activation as well as reset completion.
        for (ape::XmbNode script = gs.FirstChild("script"); script; script = script.NextSibling("script")) {
            const std::string type = attr(script, "Type");
            if (type == "onActivate" || type == "onActivateAndResetComplete")
                G.activationScripts.push_back(attr(script, "Name"));
            if (type == "onComplete" && g.mission) G.onComplete = attr(script, "Name");
        }
        if (const ape::XmbNode w = gs.FirstChild("Wait")) G.wait = fattr(w, "time", 0);
        if (const ape::XmbNode sc = gs.FirstChild("GoalScore")) {
            G.scoreType = attr(sc, "scoreType"), G.custom = attr(sc, "customData"), G.target = iattr(sc, "target", 1);
            // (the score's entities; a 2-player stage's allPlayersEnter counts every player's Bentley: updatePlayerTriggers)
            for (ape::XmbNode e = sc.FirstChild("Entity"); e; e = e.NextSibling("Entity")) G.entities.push_back(attr(e, "Name"));
        }
        g.goals.push_back(G);
    }
    static std::vector<std::unique_ptr<ape::XmbDoc>> keep;
    if (doc) keep.push_back(std::move(doc));
}
void winStage();
// the Logic Bombs a player starts (and restarts) with: the Hackpack 1 (FUN_00120580(1)), Sly 4 0 (FUN_0016b5f0(0))
int startBombs() { return g.mission ? 0 : 1; }
void activateGoal(size_t i) {
    if (i >= g.goals.size()) {
        // (a mission: the part's goals are done, the job's next goal is in another part: the guest goes on there)
        // (a last goal with scripts on its completion -- TeleportToGoal's warp, then CompleteTo -- ends the part itself)
        if (g.mission && !g.goals.empty() && g.missionState == 0 && g.goals.back().onComplete.empty() && g.goals.back().scriptComplete.empty() &&
            g.goals.back().setComplete.empty()) {
            ape::TraceCall("AE_PartDone", "%s @%d", g.level.c_str(), ape::Frame());
            g.goal = g.goals.size();
            g.missionState = 1;
        }
        return;
    }
    g.goal = i;
    Goal& G = g.goals[i];
    G.progress = 0;
    g.goalWait = G.wait;
    ape::TraceCall("AE_Goal", "%s @%d", G.name.c_str(), ape::Frame());
    if (g.mission) mission::GoalActivated(i);   // (the host job's objective ticker)
    for (const std::string& name : G.activationScripts) oneShot(Director_Start(name));
    for (const std::string& name : G.setActivate) oneShot(Director_Start(name));
    if (G.scoreType == "custom") G.progress = G.target;   // (HighScoresDone: the high scores were shown)
}
void completeGoal() {
    if (g.goal >= g.goals.size()) return;
    Goal& G = g.goals[g.goal];
    ape::TraceCall("AE_GoalDone", "%s @%d", G.name.c_str(), ape::Frame());
    for (const std::string& name : G.setComplete) oneShot(Director_Start(name));
    if (!G.scriptComplete.empty()) oneShot(Director_Start(G.scriptComplete));
    if (!G.onComplete.empty()) oneShot(Director_Start(G.onComplete));
    activateGoal(g.goal + 1);
}
void goalEvent(const std::string& scoreType, const std::string& entity) {
    if (g.goal >= g.goals.size()) return;
    Goal& G = g.goals[g.goal];
    if (G.scoreType != scoreType) return;
    if (!entity.empty() && !G.entities.empty() && std::find(G.entities.begin(), G.entities.end(), entity) == G.entities.end()) return;
    if (++G.progress >= G.target) completeGoal();
}

// ---------------------------------------------------------------- shots
bool hittable(const Actor& e);
void enemyDamaged(Actor& e, float damage, bool byPlayer, const char* cause, bool bomb);

void startShotLifetime(world::Entity& entity, const char* state) {
    if (!entity.lifetimePending) return;
    std::map<uint32_t, int> params{{ape::HashName("This"), entity.id}};
    entity.lifetimePending = false;
    entity.lifetime = Director_Start(entity.def->lifetime, state, nullptr, &params, nullptr, Director_OwnEffectsFlag);
}

void playerShotImpact(Actor& shot) {
    if (world::Entity* entity = entityOf(shot)) {
        startShotLifetime(*entity, "");
        if (Director* lifetime = entity->lifetime) {
            // FUN_0009dfec enters Destroy on contact. Keep the hidden owner until
            // the authored emitter has stopped and its particles have finished.
            placeActor(shot);
            lifetime->ChangeState("destroy");
            shot.dying = lifetime->endTime;
            return;
        }
    }
    removeActor(shot);
}

// EnemyBlob projectiles have an empty default state. The launch and impact drive the lifetime's effects.
void enemyShotImpact(Actor& shot) {
    world::Entity* entity = entityOf(shot);
    if (!entity || !entity->lifetime || entity->def->lifetime != "EnemyBlob_Lifetime") {
        removeActor(shot);
        return;
    }
    world::World& w = world::Current();
    w.SetTransform(*entity, world::Translate(shot.pos));
    for (const char* slot : {"EnemyBlobTrail", "EnemyBlobDischarge"})
        if (world::Entity* effect = w.Get(entity->lifetime->Object(slot))) w.SetEmitRate(*effect, 0);
    entity->lifetime->ChangeState("destroy");
    shot.dying = 1.0f;
}

void fireShot(Actor& from, V3 at, V3 dir, bool player, const std::string& projDef, float speed, float damage, float life) {
    const Kind k = player ? Kind::Shot : Kind::EnemyShot;
    // a muzzle inside a wall (Bentley pressed against it): the shot hits the wall at once (Havok's penetration
    // contact on its first step); a ray starting inside a block would miss it and the shot pass through
    float f = 1;
    Actor* hitActor = nullptr;
    const bool blocked = rayActor(from.pos, at, &f, &hitActor, kShotFilter);
    if (blocked && !player) return;
    const float rightZ = player ? (from.fwd[0] > 0 ? -1.0f : 1.0f) : 0.0f;
    Actor* s = spawnActor(k, projDef, at, dir, {}, rightZ);
    if (!s) return;
    s->vel = mul(dir, speed);
    s->damage = damage, s->life = life;
    // FUN_0021bb88 launches the projectile before the queued weapon director runs. Start the railgun
    // projectile's lifetime here so its cue plays before the power-level cue, even on immediate contacts.
    if (world::Entity* entity = entityOf(*s); entity && (player || entity->def->lifetime == "EnemyBlob_Lifetime"))
        startShotLifetime(*entity, player ? "" : "spawn");
    if (blocked) {
        s->pos = lerp(from.pos, at, f);
        if (hitActor && hittable(*hitActor)) {
            g_hitAt = s->pos, g_hitAtSet = true;
            enemyDamaged(*hitActor, damage, true, "shot", false);
            g_hitAtSet = false;
        }
        playerShotImpact(*s);
        return;
    }
    if (projDef == "NanoCannon_Projectile")
        ape::TraceCall("AE_CannonShot", "%s %.3f %.3f %.3f %.3f %.3f %.3f @%d", from.name.c_str(), at[0], at[1], at[2],
                       s->vel[0], s->vel[1], s->vel[2], ape::Frame());
}
// the weapon's shot (its rate, its spray: SprayCount shots across SprayMin..SprayMax degrees in the plane, the
// shoot effect script)
void fireWeapon(Actor& a, V3 dir, bool player) {
    // (the railgun part's offset (0, -0.3, 1.4) from its Antenna_3 node: 1.4 along the aim, 0.3 below)
    const float reach = player ? 1.4f : a.muzzleReach > 0 ? a.muzzleReach : 1.0f;
    V3 muzzle = add(a.pos, add(mul(dir, reach), V3{0, player ? -0.3f : 0.0f, 0}));
    if (a.cannonMuzzle) {
        if (const world::Entity* ent = entityOf(a))
            for (const world::Part& part : ent->parts) {
                if (part.instance < 0) continue;
                const auto& instance = world::Current().Render()->instances[size_t(part.instance)];
                if (instance.nameHash != a.cannonMuzzle) continue;
                muzzle = posOf(instance.world), dir = norm(colOf(instance.world, 2));
                break;
            }
    }
    const int n = std::max(1, a.sprayCount + (player || a.cannonMuzzle ? 0 : 1));
    for (int i = 0; i < n; ++i) {
        V3 d = dir;
        if (n > 1) {
            const float ang = (a.sprayMin + (a.sprayMax - a.sprayMin) * float(i) / float(n - 1)) * kPi / 180.0f;
            const float c = std::cos(ang), s = std::sin(ang);
            d = {dir[0] * c - dir[1] * s, dir[0] * s + dir[1] * c, 0};
        }
        fireShot(a, muzzle, d, player, a.projDef, a.projSpeed, a.projDamage, a.projLife);
    }
    if (!a.shootEffect.empty()) {
        if (Director* d = oneShot(startOn(a, a.shootEffect, "__"))) {
            d->vars.ints[ape::HashName("shootEffect")] = player ? P().shootEffect : 0;
            d->ChangeState("start");
        }
    }
}

// ---------------------------------------------------------------- the player
void playAnim(const std::string& name, bool loop = true) {
    if (!P().a || P().anim == name) return;
    P().anim = name;
    if (world::Entity* e = entityOf(*P().a)) world::Current().PlayAnim(*e, name, 1, 0.25f, loop ? world::EndState::Loop : world::EndState::Hold, false);
}
void levelSounds(int level, bool up) {
    if (up) {
        if (Director* d = oneShot(Director_Start("AlterEgo_LevelSounds", "__"))) {
            d->vars.ints[ape::HashName("level")] = level;
            d->ChangeState("start");
        }
    } else if (Director* d = oneShot(Director_Start("AlterEgo_LevelDown", "__"))) {
        d->vars.ints[ape::HashName("level")] = level;
        d->ChangeState("start");
    }
}
// C8d8648::vf08 (FUN_00122a08): the orb component on: its index from Bentley's counter (+0x2e8, counted up), its radius /
// direction, and its BentleyRambo_OrbLifetime on Bentley ("This"): the orb STATIC_AlterEgoOrb with its STATIC_AlterEgoOrbB,
// the two OrbBolt emitters, the STATICLIGHT_OrbBolts light and the ~BentleyForceField_Start loop, all moved to the
// lifetime's localMatrix (the component's matrix, set by vf10) every frame by its default state's MoveObject;
// vf0c (FUN_00122c98): off, the counter back to its index, the lifetime's Destroy (.BentleyForceField_Destroy), after
// which the instance ends and takes its objects along
void orbOn() {
    Player& p = P();
    Player::Orb o;
    o.n = p.orbs++;
    o.radius = (float(o.n) * 0.4f + 1.0f) * 2.2f;
    if (o.n & 1) o.dir = -1;
    if (p.a) {
        std::map<uint32_t, int> params{{ape::HashName("This"), p.a->entity}};
        o.life = Director_Start("BentleyRambo_OrbLifetime", std::string(), nullptr, &params, nullptr, Director_OwnEffectsFlag);
        if (o.life) o.life->vars.matrices[ape::HashName("localMatrix")] = world::Translate(p.a->pos).m;
    }
    p.orbList.push_back(o);
}
void orbOff() {
    Player& p = P();
    if (p.orbList.empty()) return;
    const Player::Orb o = p.orbList.back();
    p.orbList.pop_back();
    p.orbs = o.n;
    if (o.life) {
        o.life->ChangeState("Destroy");
        Director_OneShot(o.life);
    }
}
// FUN_0021da34 applies the weapon director's colour state at spawn and when its rate changes.
void applyRailgunColour() {
    const Actor* player = P().a;
    if (player && !player->shootEffect.empty())
        oneShot(startOn(*player, player->shootEffect, "shootEffect" + std::to_string(P().shootEffect)));
}

// a level's component on (vf08) / off (vf0c)
void componentOn(int level) {
    Player& p = P();
    switch (kLevels[std::clamp(level, 0, 10)]) {
    case Comp::Rate:   // C8d8588: +5 shots / s, the next shoot effect (railgun colour / sound)
        if (p.a) p.a->fireRate += 5;
        p.shootEffect = std::min(2, p.shootEffect + 1);
        applyRailgunColour();
        break;
    case Comp::Speed:   // C8d85b8: x 1.25
        p.speed *= 1.25f;
        break;
    case Comp::Missile:   // C8d85e8: the missile weapon's cooldown 1 / (n + 1)
        ++p.missiles;
        break;
    case Comp::Spray:   // C8d8618: the railgun's spray count + 3
        if (p.a) p.a->sprayCount += 3;
        break;
    case Comp::Orb:   // C8d8648: BentleyRambo_OrbLifetime's orb on a ring of (0.4 n + 1) x 2.2 around Bentley
        orbOn();
        break;
    case Comp::Shield:   // FUN_00123928 starts the shield lifetime on Bentley's Beam part.
        p.shield = 1;
        if (p.a && !p.shieldDirector)
            p.shieldDirector = oneShot(startOn(*p.a, "BentleyRambo_ShieldLifetime"));
        break;
    case Comp::None:
        break;
    }
}
void componentOff(int level) {
    Player& p = P();
    switch (kLevels[std::clamp(level, 0, 10)]) {
    case Comp::Rate:
        if (p.a) p.a->fireRate = std::max(1.0f, p.a->fireRate - 5);
        p.shootEffect = std::max(0, p.shootEffect - 1);
        applyRailgunColour();
        break;
    case Comp::Speed:
        p.speed /= 1.25f;
        break;
    case Comp::Missile:
        p.missiles = std::max(0, p.missiles - 1);
        break;
    case Comp::Spray:
        if (p.a) p.a->sprayCount = std::max(0, p.a->sprayCount - 3);
        break;
    case Comp::Orb:
        orbOff();
        break;
    case Comp::Shield:
        p.shield = 0;
        if (p.shieldDirector) {
            p.shieldDirector->ChangeState("Destroy");
            p.shieldDirector = nullptr;
        }
        break;
    case Comp::None:
        break;
    }
}
// FUN_0012af5c: the POW bits; a full meter (bitsPerLevel) is a level up (max 10: the meter stays full)
void addBits(int n) {
    Player& p = P();
    if (p.level < 10) g.powTime = 0;   // (FUN_0012af5c: the meter up again for 2.5 s)
    for (int i = 0; i < n; ++i) {
        if (p.level >= 10) {
            p.bits = p.bitsPerLevel;
            break;
        }
        // (FUN_0028ed4c: each bit added runs the POW meter's BenRamboPM_AddBit<i>, .Bit_PU_<i + 1>; the meter's last
        // bit too, before the level up)
        Director_ScriptSounds("BenRamboPM_AddBit" + std::to_string(std::min(p.bits, 4)), "start");
        ++p.bits;
        if (p.bits >= p.bitsPerLevel || s_levelUpCheat->i) {
            p.bits = 0;
            ++p.level;
            componentOn(p.level);
            g.levelUpTime = 1.5f;
            levelSounds(p.level, true);
            // FUN_0012af5c starts the POW director with the new level to show its upgrade banner.
            if (Director* d = oneShot(Director_Start("BenRamboPM_LevelUp", "__"))) {
                d->vars.ints[ape::HashName("level")] = p.level;
                d->ChangeState("start");
            }
            if (p.a) oneShot(startOn(*p.a, "BentleyRambo_LevelUp"));
            ape::TraceCall("AE_LevelUp", "%d @%d", p.level, ape::Frame());
        }
    }
}
// the sonic bits (FUN_001289c8: SonicBitCountMin..Max AlterEgoBitSonic flung out at SonicBitStrength, collectable
// again after their NoCollectTime)
void scatterBits() {
    if (!P().a) return;
    const int lo = std::max(0, s_sonicMin->i), hi = std::max(lo, s_sonicMax->i);
    const int n = lo + int(rnd01() * float(hi - lo + 1)) % (hi - lo + 1);
    for (int i = 0; i < n; ++i) {
        const float ang = rnd01() * 2 * kPi;
        const V3 dir{std::cos(ang), std::sin(ang), 0};
        if (Actor* b = spawnActor(Kind::Pickup, "AlterEgoBitSonic", P().a->pos, {1, 0, 0})) {
            b->vel = mul(dir, (s_sonicStrength->f > 0 ? s_sonicStrength->f : 28.0f) * 0.5f);
            b->sonic = true;
            b->noCollect = 0.5f;   // (it blinks out and dies by its lifetime's Kill, AlterEgoBitSonic_Lifetime)
            b->collectType = "powBit", b->collectValue = 1;
        }
    }
}
void levelDown(bool scatter) {
    Player& p = P();
    if (p.level <= 0) return;
    componentOff(p.level);
    --p.level;
    levelSounds(p.level, false);
    if (scatter) scatterBits();
    ape::TraceCall("AE_LevelDown", "%d @%d", p.level, ape::Frame());
}
void deathStart();
// vf160 + the hit handling in vf10: the health, then the shield or a level down (the bits lost)
void playerHit(float damage, const char* cause, bool projectile) {
    Player& p = P();
    if (!p.a || g.mode != Mode::Play) return;
    if (projectile && p.invuln > 0) return;
    if (std::getenv("BENTLEY_AE_GOD") || dbg::Invincible()) return;   // (the debug menu's invincibility too)
    if (projectile) p.invuln = 1.0f;
    g.powTime = 0;   // (vf160: the POW meter up again)
    ape::TraceCall("AE_Hit", "%.0f %s health %.0f level %d @%d", damage, cause, p.a->health, p.level, ape::Frame());
    if (p.shield > 0) {
        // C8d8678::vf0c: the shield takes it (its last hit: the shield goes, the level with it)
        levelDown(false);
        return;
    }
    p.a->health = std::max(0.0f, p.a->health - damage);
    // (autoplay, as System Cracker's: Bentley does not die; the hits still cost the levels and the bits)
    static const bool autoplayOn = std::getenv("BENTLEY_AE_AUTOPLAY") != nullptr;
    if (autoplayOn || dbg::Autoplay()) p.a->health = std::max(10.0f, p.a->health);
    g.collected["AlterEgoDamage"] += 1;
    if (p.a->health <= 0) return deathStart();
    if (Director* d = oneShot(startOn(*p.a, "BentleyRambo_Damage", "__"))) d->ChangeState("start");
    lifetimeState(*p.a, "damage");
    p.a->hitFlash = 0.18f;
    p.bits = 0;
    levelDown(true);
}

void spawnPlayer(V3 at) {
    P().gapV = P().gapH = 99;
    world::World& w = world::Current();
    if (!P().a) {
        const std::string def = P().def.empty() ? std::string("AlterEgo_Bentley") : P().def;
        P().a = spawnActor(Kind::Player, def, at, {1, 0, 0}, controllableName(g.cur));
        if (!P().a) return ape::Log("alterego: no %s", def.c_str());
        P().a->radius = s_rbRadius->f > 0 ? s_rbRadius->f : 1.1f;
        if (world::Entity* e = entityOf(*P().a)) {
            if (e->skeleton) {
                const auto& bones = e->skeleton->bones;
                for (size_t i = 0; i < bones.size(); ++i)
                    if (bones[i] == "Arm_Upper_L" || bones[i] == "Arm_Upper_R")
                        e->boneRotations.push_back({i, Mat4{}});
            }
            if (e->lifetime) e->lifetime->ChangeState("spawn");
        }
        applyRailgunColour();
        // (developers: BENTLEY_AE_LEVEL=N starts Bentley at power level N with its components on, e.g. 5 for the
        // orbs; a test aid, not gameplay)
        if (const char* lv = std::getenv("BENTLEY_AE_LEVEL"))
            for (int n = std::min(10, std::atoi(lv)); P().level < n;) componentOn(++P().level);
        // the missile weapon (CompWeapon_AlterEgoMissile: homing, 10 m/s, 3 s, 5 damage)
    }
    Actor& a = *P().a;
    a.pos = at;
    a.fwd = {P().facingLeft ? -1.0f : 1.0f, 0, 0};
    playerBodyPlace(at);
    if (world::Entity* e = entityOf(a)) w.SetVisible(*e, true);
    float sx = 0.5f, sy = 0.5f;
    if (toScreen(at, &sx, &sy)) P().screen = {std::clamp(sx, g.offMin, g.offMax), std::clamp(sy, g.offMin, g.offMax), 0};
    placeActor(a);
    ape::TraceCall("AE_PlayerSpawn", "(%.2f %.2f %.2f) @%d", at[0], at[1], at[2], ape::Frame());
}

void blobPop(Actor& e, bool pop, bool byPlayer);
// the smart bomb (FUN_00128280, R1 with bombs): BentlyRambo_SmartBomb, every enemy within 20 m takes the bomb's
// damage (vf158), the kills counted (+0x354 the best), one bomb used
void enemyDamaged(Actor& e, float damage, bool byPlayer, const char* cause, bool bomb = false);
void smartBomb() {
    Player& p = P();
    if (!p.a || p.bombs <= 0) return;
    --p.bombs;
    oneShot(startOn(*p.a, "BentlyRambo_SmartBomb"));
    int kills = 0;
    for (size_t i = 0; i < g.actors.size(); ++i) {
        Actor& e = *g.actors[i];
        if (e.dead || e.dying >= 0) continue;
        // (the bomb's damage x the target def's factor (+0xe0): the enemies die, the bomb blocks (DamageTypes Bomb)
        // break, a MetaBlob takes one hit of its 3: RPCS3 ae1ae's bomb next to a blob wall left it whole, no score)
        if (e.kind != Kind::Enemy && e.kind != Kind::Boss && e.kind != Kind::Blob && e.kind != Kind::BombBlock && e.kind != Kind::EnemyShot) continue;
        const float d = len(sub(e.pos, p.a->pos));
        if (d <= 0 || d >= 20) continue;
        if (e.kind == Kind::EnemyShot) {
            enemyShotImpact(e);
            continue;
        }
        if (e.kind == Kind::Boss) {
            // FUN_00128280 checks the shield director before delivering the bomb contact.
            if (e.bshield) return;
            e.bhits = 6;
            e.bforceShield = true;
        }
        const bool wasAlive = e.health > 0;
        enemyDamaged(e, e.kind == Kind::Boss ? 20.0f : e.kind == Kind::Blob ? 1.0f : 100.0f, true, "bomb", true);
        if (wasAlive && e.health <= 0 && e.kind == Kind::Enemy) ++kills;
    }
    p.bombKills = std::max(p.bombKills, kills);
    ape::TraceCall("AE_SmartBomb", "kills %d bombs %d @%d", kills, p.bombs, ape::Frame());
}

// vf10 state 6: the left stick drives the screen position (MaxCharacterSpeed x the speed levels; y x 4 / 3) within
// OffsetMin..OffsetMax, the body follows it (and the walls stop it: the target is pulled back within 0.02 of the
// body), the right stick aims (the arms' angle, the facing) and fires the weapon at its rate, R1 throws a smart bomb.
// Keyboard + mouse (the user's decision): the cursor is a crosshair, left click fires at it.
struct Input {
    float mx = 0, my = 0, ax = 0, ay = 0;
    bool fire = false, bomb = false, mouseAim = false;
    float mouseX = -1, mouseY = -1;
};
Input readInput(uint32_t pressed, uint32_t held) {
    Input in;
    const ape::PadState& pad = ape::Pad(P().port);
    auto axis = [](uint8_t v) { return std::abs(int(v) - 128) < 24 ? 0.0f : (float(v) - 128.0f) / 127.0f; };
    // FUN_00439f68 maps the right stick to a signed range with a dead zone and
    // one fewer step on the negative side after subtracting the center.
    auto aimAxis = [](uint8_t v) {
        const int offset = int(v) - 128;
        if (offset > 10) return float(offset - 10) / 117.0f;
        if (offset < -10) return float(offset + 11) / 117.0f;
        return 0.0f;
    };
    in.mx = axis(pad.lx), in.my = axis(pad.ly), in.ax = aimAxis(pad.rx), in.ay = aimAxis(pad.ry);
    in.bomb = (pressed & (ape::Pad_R1 | ape::Pad_R2)) != 0;
    ape::MouseState mouse = P().port == 0 ? ape::Mouse() : ape::MouseState{};
    if (const char* tm = P().port == 0 ? std::getenv("BENTLEY_AE_TEST_MOUSE") : nullptr)
        if (std::sscanf(tm, "%f,%f", &mouse.x, &mouse.y) == 2) mouse.inside = mouse.moved = true;
    if (mouse.moved) P().aimMouse = true;
    if (std::fabs(in.ax) + std::fabs(in.ay) > 0.2f) P().aimMouse = false;
    in.fire = in.ax != 0 || in.ay != 0;
    P().mouseX = P().aimMouse && mouse.inside ? mouse.x : -1;
    P().mouseY = mouse.y;
    if (P().aimMouse && mouse.inside) {
        in.mouseAim = true;
        in.mouseX = mouse.x, in.mouseY = mouse.y;
        GLFWwindow* win = ape::ApeCore_Window();
        const bool click = win && glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
        in.fire = click || (held & ape::Pad_Square) != 0 || std::getenv("BENTLEY_AE_TEST_FIRE") != nullptr;
        (void)pad;
    }
    return in;
}
void autoplayInput(Input& in);
int g_crushCount = 0;   // (the autoplay's assist: crushes so far)
void updatePlayer(float dt, uint32_t pressed, uint32_t held) {
    Player& p = P();
    if (!p.a) return;
    Actor& a = *p.a;
    Input in = readInput(pressed, held);
    autoplayInput(in);
    // FUN_00123c88: the stick (its length at most 1); a laser's hit pushes instead for LaserHitDuration (x 1.15)
    V3 stick{in.mx, in.my, 0};
    if (len(stick) > 1) stick = norm(stick);
    if (p.knock > 0) {
        p.knock -= dt;
        stick = mul(p.knockDir, 1.15f);
    }
    // the screen target
    const V3 prevTarget = p.screen;
    p.screenVel = {stick[0] * p.speed, stick[1] * p.speed * 4.0f / 3.0f, 0};
    p.screen = add(p.screen, mul(p.screenVel, dt));
    p.screen[0] = std::clamp(p.screen[0], g.offMin, g.offMax);
    p.screen[1] = std::clamp(p.screen[1], g.offMin, g.offMax);
    // the body's screen position; the target no further than 0.02 from it (a wall holds the body back)
    float bx = 0.5f, by = 0.5f;
    if (toScreen(a.pos, &bx, &by)) {
        const V3 body{bx, by, 0};
        const V3 toPrev = sub(prevTarget, body);
        if (len(toPrev) > 1e-6f && len(stick) > 1e-6f && dot(norm(toPrev), norm(stick)) < 0) {
            // (the stick turned back: start again from the body)
            p.screen = add(body, mul(p.screenVel, dt));
        }
        const V3 d = sub(p.screen, body);
        if (len(d) > 0.02f) p.screen = add(body, mul(norm(d), 0.02f));
        p.screen[0] = std::clamp(p.screen[0], g.offMin, g.offMax);
        p.screen[1] = std::clamp(p.screen[1], g.offMin, g.offMax);
    }
    const V3 target = fromScreen(p.screen[0], p.screen[1]);
    a.pos = playerBodyStep(a.pos, target, dt);
    a.pos[2] = g.planeZ;
    // the off-screen crush (vf10 state 6: the body outside -0.05..1.05 of the screen: 10 damage, the respawn)
    if (toScreen(a.pos, &bx, &by) && (bx < -0.05f || bx > 1.05f || by < -0.05f || by > 1.05f)) {
        ape::TraceCall("AE_Crush", "(%.2f %.2f) @%d", bx, by, ape::Frame());
        ++g_crushCount;
        p.bits = 0;
        if (!dbg::Invincible()) a.health = std::max(std::getenv("BENTLEY_AE_AUTOPLAY") || dbg::Autoplay() ? 10.0f : 0.0f, a.health - 10.0f);
        if (a.health <= 0) return deathStart();
        g.rewinding = false;
        g.rewindPlayer = g.cur;
        setMode(Mode::Rewind);
        return;
    }
    // the pinch (vf14 state 5 / 6, FUN_00125c40 four times): rays from the body up / down (BentleyPinchUp / Down, 2 m)
    // and left / right; each pair's room (the hits' distances, the ray's length without one) against RBPenetration x 2
    // (1.9 m, the body's 2.2 m squeezed): closed now and not opening since last frame -> every level lost, 10 damage
    // (0x489b49a), the rewind (or the death)
    {
        auto room = [&](V3 dir, float l) {
            float f = 1;
            return rayWall(a.pos, add(a.pos, mul(dir, l)), &f, 0) ? f * l : l;
        };
        const float up = room({0, 1, 0}, s_pinchUp->f), down = room({0, -1, 0}, s_pinchDown->f);
        const float left = room({-1, 0, 0}, s_pinchLeft->f), right = room({1, 0, 0}, s_pinchRight->f);
        const float v = up + down, h = left + right, lim = s_rbPenetration->f * 2.0f;
        const bool pinchV = p.gapV < lim && !(v >= lim && p.gapV < v);
        const bool pinchH = p.gapH < lim && !(h >= lim && p.gapH < h);
        p.gapV = v, p.gapH = h;
        if ((pinchV || pinchH) && p.invuln <= 0) {
            ape::TraceCall("AE_Pinch", "%s room %.2f (%.2f %.2f) @%d", pinchV ? "v" : "h", pinchV ? v : h, a.pos[0], a.pos[1], ape::Frame());
            while (p.level > 0) levelDown(false);
            p.bits = 0;
            p.gapV = p.gapH = 99;
            if (!dbg::Invincible()) a.health = std::max(std::getenv("BENTLEY_AE_AUTOPLAY") || dbg::Autoplay() ? 10.0f : 0.0f, a.health - 10.0f);
            if (a.health <= 0) return deathStart();
            g.rewinding = false;
            g.rewindPlayer = g.cur;
            setMode(Mode::Rewind);
            return;
        }
    }
    // the aim: the right stick (or the cursor's point on the plane); the facing follows its side
    V3 aimDir{in.ax, -in.ay, 0};
    if (in.mouseAim) {
        const V3 at = fromScreen(in.mouseX / 1280.0f, in.mouseY / 720.0f);
        aimDir = sub(at, a.pos), aimDir[2] = 0;
    }
    if (len(aimDir) > (in.mouseAim ? 0.05f : 1e-5f)) {
        p.aim = norm(aimDir);
        p.facingLeft = p.aim[0] <= 0;
        // FUN_00128e60 stores the aim angle at +0x324. After the clip blends, vf30
        // (FUN_001255b0) rotates both upper arms about their parents' X axes.
        // The last angle stays in effect when the stick returns to neutral.
        if (world::Entity* e = entityOf(a)) {
            const float halfPitch = std::atan2(aimDir[1], std::fabs(aimDir[0])) * 0.5f;
            world::Qs pitch;
            pitch.r = {std::sin(halfPitch), 0, 0, std::cos(halfPitch)};
            const Mat4 rotation = world::FromQs(pitch);
            for (auto& arm : e->boneRotations) arm.rotation = rotation;
        }
    }
    const bool firing = in.fire && len(p.aim) > 0.5f;
    a.fwd = {p.facingLeft ? -1.0f : 1.0f, 0, 0};
    // the animation (vf10: idle / forward / Back / up / down, their Shoot variants while firing)
    if (len(stick) < 1e-5f) playAnim(firing ? "Shoot" : "idle");
    else if (std::fabs(stick[1]) < std::fabs(stick[0])) {
        const bool forward = stick[0] * a.fwd[0] > 0;
        playAnim(forward ? (firing ? "ForwardShoot" : "forward") : (firing ? "BackShoot" : "Back"));
    } else if (stick[1] > 0) {
        playAnim(firing ? "DownShoot" : "down");
    } else {
        playAnim(firing ? "UpShoot" : "up");
    }
    placeActor(a);
    // the railgun
    a.fireTimer -= dt;
    if (firing && a.fireRate > 0 && a.fireTimer <= 0) {
        fireWeapon(a, p.aim, true);
        a.fireTimer = 1.0f / a.fireRate;
    }
    // the homing missiles (C8d85e8: the missile weapon's cooldown 1 / (n + 1) s while firing)
    if (p.missiles > 0) {
        p.missileTimer -= dt;
        if (firing && p.missileTimer <= 0) {
            p.missileTimer = 1.0f / float(p.missiles + 1);
            for (int side : {-1, 1}) {
                const V3 dir = norm(V3{p.aim[0] - p.aim[1] * 0.4f * float(side), p.aim[1] + p.aim[0] * 0.4f * float(side), 0});
                Actor* m = spawnActor(Kind::Missile, "AlterEgoMissile_Projectile", add(a.pos, V3{0, 0.7f, 0}), dir, {},
                                      p.facingLeft ? 1.0f : -1.0f);
                if (!m) break;
                m->vel = mul(dir, 10.0f);
                m->damage = 5, m->life = 3, m->turnRate = 90.0f * kPi / 180.0f * 3.0f;
            }
        }
    }
    // the orbs (C8d8648::vf10, FUN_00122de0): each turns once in its period (3 s) on its own ring, in its direction; every
    // frame its 2 m box (the orb's place +-1, DAT_00122da0) asks the broadphase for the bodies it overlaps, and each one's
    // damageable entity (flags +0xc0 & 2) but Bentley and his own shots takes vf158's 100 damage (0 for CPUBoss) x its
    // definition's FIRE scale (the orb's record is type FIRE; vf158 scales by h_825857b0: the generic entity's def +0x10c
    // FUN_000a5118, ItemCollect's +0x104 FUN_001b3f30, both parsed from h_825857b0: the pickups' 0, EgoBombBlock 1,
    // EgoPointBox / EgoLogicSwitch 0); no shape test, no cooldown
    for (Player::Orb& o : p.orbList) {
        o.t += dt;
        if (o.t > 3.0f) o.t -= 3.0f;
        const float ang = o.t * 6.283f * o.dir / 3.0f;
        const V3 at = add(a.pos, V3{std::cos(ang) * o.radius, std::sin(ang) * o.radius, 0});
        if (o.life) o.life->vars.matrices[ape::HashName("localMatrix")] = world::Translate(at).m;
#if BENTLEY_PHYSICS
        bphys::Aabb box;
        box.lo = {at[0] - 1, at[1] - 1, at[2] - 1}, box.hi = {at[0] + 1, at[1] + 1, at[2] + 1};
        for (size_t i = 0; i < g.actors.size(); ++i) {
            Actor& e = *g.actors[i];
            if (e.dead || e.dying >= 0 || (e.kind != Kind::EnemyShot && !hittable(e))) continue;
            if (!actorAabb(e, box)) continue;
            // (and the body's place within 10 m of the orb, not on it: 0 < d^2 < DAT_00122da4 = 100)
            const V3 off = sub(bodyPlace(e), at);
            const float d2 = off[0] * off[0] + off[1] * off[1] + off[2] * off[2];
            if (!(d2 > 0 && d2 < 100.0f)) continue;
            if (e.kind == Kind::EnemyShot) {
                enemyShotImpact(e);
                continue;
            }
            const world::EntityDef* d = defOf(e.def);
            const float scale = d ? fattr(d->node, "h_825857b0", 1) : 1.0f;
            const float damage = e.kind == Kind::Boss ? 0.0f : 100.0f * scale;
            if (damage > 0) enemyDamaged(e, damage, true, "orb");
        }
#endif
    }
    if (in.bomb) smartBomb();
    p.invuln = std::max(0.0f, p.invuln - dt);
    if (a.hitFlash > 0) a.hitFlash -= dt;
}

// ---------------------------------------------------------------- enemies
// C8d88e0's damage (vf160): a hit flash and the lifetime's damage state, the death: its Score, the counters, its
// lifetime's destroy state
void enemyDamaged(Actor& e, float damage, bool byPlayer, const char* cause, bool bomb) {
    if (e.dead || e.dying >= 0) return;
    if (e.kind == Kind::PointBox) {
        // FUN_0053a6a8 rejects damage during the invulnerability interval.
        // FUN_0009eff8 starts the authored timer and queues one Damage event.
        if (damage > 0 && e.pointBoxCooldown <= 0) {
            e.pointBoxCooldown = e.pointBoxHitInterval;
            e.pointBoxDamagePending = true;
        }
        return;
    }
    if (e.kind == Kind::Switch) {
        // FUN_0009eff8 passes each positive hit to the Switch component.
        // FUN_0023e70c advances one state and FUN_001ddf74 resets its damage.
        if (damage > 0 && e.switchState) {
            e.switchDamage += damage;
            if (e.switchDamage >= fattr(e.switchState, "DamageThreshold", 0)) {
                const std::string next = attr(e.switchState, "NextState");
                e.switchState = switchState(e, next);
                e.switchDamage = 0;
                if (e.switchState && e.switchLifetime) e.switchLifetime->ChangeState(next);
            }
        }
        return;
    }
    if (e.bombOnly > 0 && !bomb) return;   // EgoBombBlock: DamageTypes Bomb only
    if (e.kind == Kind::Boss) {
        // Projectile contacts go through the eye filter before the entity's invulnerability check.
        if (g_hitAtSet && !bossEyeHit(e, g_hitAt)) return;
        if (e.binvuln || e.bstate == 12) {
            ape::TraceCall("AE_BossBlocked", "%s state %d @%d", cause, e.bstate, ape::Frame());
            return;
        }
        // A smart bomb uses the impact handler (0xa5118). The projectile
        // handler (0xa51d0) uses the separate shot scale, 1 for CPUBoss.
        if (bomb) damage *= e.bossBombScale;
        if (damage <= 0) return;
        if (e.meterHit != g.time) e.meterFrom = e.health / std::max(1.0f, e.maxHealth);
        e.meterHit = g.time;
    }
    if (e.blobInWall) {
        // (a blob wall's MetaBlob: pops at health <= 1 and regrows (blobWallsUpdate, FUN_002dafc0), never destroyed
        // (MetaBlobBreakable NoDestroy 1))
        if (e.blobPopped) return;
        e.health -= damage;
        e.hitFlash = 0.15f;
        if (e.health <= 1.0f) {
            e.health = std::min(1.0f, e.maxHealth);
            blobPop(e, true, byPlayer);
        } else {
            lifetimeState(e, "damage");
        }
        return;
    }
    e.health -= damage;
    e.hitFlash = 0.15f;
    if (e.kind == Kind::Boss) ape::TraceCall("AE_BossHit", "%s %.3f -> %.3f state %d @%d", cause, damage, e.health, e.bstate, ape::Frame());
    if (e.health > 0) {
        lifetimeState(e, "damage");
        return;
    }
    if (e.kind == Kind::Boss) bossEnter(e, 12);
    e.killedByPlayer = byPlayer;
    if (byPlayer) {
        addScore(e.score, e.def.c_str(), &e.pos, e.scoreMotion);
        for (const std::string& c : e.classes) countClass(c);
        if (e.def == "EgoBombBlock") countClass("EgoBombBlock");
        if (e.kind == Kind::Enemy) ++P().kills;
    }
    ape::TraceCall("AE_Kill", "%s %s %s @%d", e.def.c_str(), e.name.c_str(), cause, ape::Frame());
    // (the killing hit is a hit too: C8d6728::vf160 flags it like any other, so the lifetime passes through its damage
    // state (.Nano_Damage) into destroy (.Nanobot_Explode): RPCS3 sfx_aeA / sfx_aeD, as many of each)
    if (e.kind != Kind::Boss)
        if (world::Entity* ent = entityOf(e); ent && ent->lifetime) {
            ent->lifetime->ChangeState("damage");
            ent->lifetime->Update(0);   // (its time-0 actions now: the destroy below replaces the state this frame)
        }
    lifetimeState(e, "destroy");
    if (world::Entity* ent = entityOf(e))
        if (!ent->lifetime) world::Current().SetVisible(*ent, false);
    bodyRemove(e);
    if (e.nav) Director_Stop(e.nav), e.nav = nullptr;
    if (e.attack) Director_Stop(e.attack), e.attack = nullptr;
    e.dying = e.kind == Kind::Boss ? 4.0f : 0.7f;   // (CPUBoss_Lifetime's destroy: 4 s of explosions)
    if (e.beam >= 0 && size_t(e.beam) < g.lasers.size()) g.lasers[size_t(e.beam)].on = false;
    goalEvent("destroy", e.name);
    // the wave's bonus: every slot of its spawn entry killed by the player (WaveBonus: AwardScore 1000)
    if (byPlayer && e.wave >= 0)
        for (WaveRun& r : g.running)
            if (r.wave == e.wave && e.spawnIndex >= 0) {
                if (++r.killed[e.spawnIndex] == r.total[e.spawnIndex]) {
                    const SpawnDef& sd = g.waves[size_t(r.wave)].spawns[size_t(e.spawnIndex)];
                    if (!sd.bonus.empty()) {
                        ape::TraceCall("AE_WaveBonus", "%s %d @%d", g.waves[size_t(r.wave)].name.c_str(), e.spawnIndex, ape::Frame());
                        if (Director* bonus = oneShot(Director_Start(sd.bonus, "__"))) {
                            bonus->vars.matrices[ape::HashName("CollectMtx")] = world::Translate(e.pos).m;
                            bonus->ChangeState("start");
                        }
                    }
                }
            }
}

// FUN_002dafc0 hides a wall's MetaBlob at health 1 and plays its burst. NoDestroy keeps the actor alive,
// so the removal event that credits its Scoring component in FUN_0012b310 never runs for a pop.
void blobPop(Actor& e, bool pop, bool byPlayer) {
    if (e.blobPopped == pop) return;
    e.blobPopped = pop;
    if (pop) {
        bodyRemove(e);
        lifetimeState(e, "destroy");
        ape::TraceCall("AE_BlobPop", "%s %s @%d", e.name.c_str(), byPlayer ? "player" : "-", ape::Frame());
    } else {
        actorBody(e);
        lifetimeState(e, "default");
        ape::TraceCall("AE_BlobBack", "%s %.2f @%d", e.name.c_str(), e.health, ape::Frame());
    }
}

// the enemy's frame: its motion (along its spline at its speed: OnSplineEnd at the end; a charge straight on), the
// events its scripts get (FUN_001301b0: OnAxis when it lines up with the player on the screen, OnPlayerTargetable
// when its facing points at the player), its weapon while its attack script shoots, its touch
void enemySend(Actor& e, const char* event) {
    if (e.nav) e.nav->Event(event);
    if (e.attack) e.attack->Event(event);
}
void updateBoss(Actor& e, float dt);
void targetCannonPart(Actor& actor, const std::string& partName, bool tracks) {
    actor.cannonTracks = tracks;
    if (partName.empty() || !actor.cannonParts.empty()) return;
    const world::Entity* entity = entityOf(actor);
    if (!entity) return;
    world::World& w = world::Current();
    const auto& scene = w.Scene();
    const auto& instances = w.Render()->instances;
    const uint32_t gun = ape::HashName(partName);
    for (size_t i = 0; i < entity->parts.size(); ++i) {
        const world::Part& part = entity->parts[i];
        if (part.instance < 0 || part.templ < 0) continue;
        for (int index = instances[size_t(part.templ)].sceneIndex, depth = 0;
             index >= 0 && size_t(index) < scene.instances.size() && depth < 64; index = scene.instances[size_t(index)].parent, ++depth) {
            if (scene.instances[size_t(index)].nameHash != gun) continue;
            if (depth == 0) actor.cannonParts.emplace(actor.cannonParts.begin(), i, part.local);
            else actor.cannonParts.emplace_back(i, part.local);
            break;
        }
    }
}

// FUN_0054ebc8 constructs the shortest rotation between two directions.
bphys::Quat rotationBetween(bphys::Vec3 from, bphys::Vec3 to) {
    from = bphys::normalized(from);
    to = bphys::normalized(to);
    const float w = 1.0f + bphys::dot(from, to);
    bphys::Vec3 axis = bphys::cross(from, to);
    if (w > 0.001f) return bphys::normalized(bphys::Quat{axis.x, axis.y, axis.z, w});
    axis = from.y < from.x ? bphys::Vec3{-from.z, 0, from.x} : bphys::Vec3{0, from.z, -from.y};
    return bphys::normalized(bphys::Quat{axis.x, axis.y, axis.z, 0});
}

void updateCannonAim(Actor& actor, float dt) {
    if (!actor.cannonTracks || actor.cannonParts.empty() || !P().a) return;
    world::Entity* entity = entityOf(actor);
    if (!entity) return;
    const V3 target = sub(P().a->pos, actor.pos);
    if (len(target) <= 0.1f) return;

    const auto& [gun, rest] = actor.cannonParts.front();
    Mat4 parent = entity->base;
    for (int i = 0; i < 3; ++i) parent.at(i, 3) = 0;
    const bphys::Quat current = quatOf(parent * entity->parts[gun].local);
    const V3 direction = norm(target);
    constexpr bphys::Vec3 sceneNormal{0, 0, 1};
    // FUN_00207f58 writes the final gun pose using a 0.3 mount-facing cutoff.
    const bphys::Quat desired = dot(direction, norm(colOf(parent, 2))) >= 0.3f
        ? rotationBetween(sceneNormal, {direction[0], direction[1], direction[2]})
        : quatOf(parent);
    const float sign = bphys::dot(current.v(), desired.v()) + current.w * desired.w < 0 ? -1.0f : 1.0f;
    const float blend = 1.0f - std::pow(0.9f, dt * 59.94f);
    const bphys::Quat aim{std::lerp(current.x, sign * desired.x, blend), std::lerp(current.y, sign * desired.y, blend),
                          std::lerp(current.z, sign * desired.z, blend), std::lerp(current.w, sign * desired.w, blend)};
    // Both aim passes align the blended part's X axis to the play plane's normal.
    const bphys::Quat upright = bphys::normalized(rotationBetween(bphys::rotate(aim, {1, 0, 0}), sceneNormal) * aim);
    world::Qs pose;
    pose.r = {upright.x, upright.y, upright.z, upright.w};
    Mat4 bindRotation = rest;
    for (int i = 0; i < 3; ++i) bindRotation.at(i, 3) = 0;
    const Mat4 turn = parent.inverseAffine() * world::FromQs(pose) * bindRotation.inverseAffine();
    for (const auto& [i, at] : actor.cannonParts) entity->parts[i].local = turn * at;
}

void updateEnemy(Actor& e, float dt) {
    if (e.kind == Kind::Boss) return updateBoss(e, dt);
    // the motion
    if (e.onSpline && !e.splineEnded) {
        const Spline& sp = splineNamed(e.spline);
        if (sp.ok()) {
            e.splineT = std::min(1.0f, e.splineT + dt * e.speed / std::max(0.1f, sp.length));
            e.splineEnded = e.splineT >= 1;
            V3 np = sp.at(e.splineT);
            if (e.splineRel) {
                // (the spline's points about its instance's origin, from the spawn point; x mirrored for a boss on the
                // left; in the play plane)
                V3 d = sub(np, sp.at(0));
                if (e.splineMirror) d[0] = -d[0];
                np = add(e.splineOrigin, V3{d[0], d[1], 0});
                np[2] = g.planeZ;
            }
            const V3 d = sub(np, e.pos);
            if (len(d) > 1e-4f) e.fwd = norm(d);
            e.pos = np;
        } else {
            e.splineEnded = true;
        }
        if (e.splineEnded) {
            // NanobotGhost_Navigation sets the speed and keeps the final heading.
            if (e.splineRel && sp.ok()) e.charging = true;
            placeActor(e);
            enemySend(e, "OnSplineEnd");
            if (e.dead || e.dying >= 0) return;
        }
    } else if (e.charging) {
        e.pos = add(e.pos, mul(e.fwd, e.speed * dt));
    }
    // the events
    if (P().a) {
        const V3 to = sub(P().a->pos, e.pos);
        float ex, ey, px, py;
        if (toScreen(e.pos, &ex, &ey) && toScreen(P().a->pos, &px, &py) && ex > 0 && ex < 1 && ey > 0 && ey < 1) {
            if (std::fabs(ex - px) < 0.07f || std::fabs(ey - py) < 0.07f) enemySend(e, "OnAxis");
        }
        const float along = dot(e.fwd, to);
        const V3 perp = sub(mul(e.fwd, along), to);
        if (len(to) > 0 && dot(e.fwd, norm(to)) > 0.9f && len(perp) < 1.0f) enemySend(e, "OnPlayerTargetable");
    }
    // the weapon (ShootWeapon Shoot="1" .. "0" from the attack script)
    e.fireTimer -= dt;
    if (e.shooting && e.fireRate > 0 && e.fireTimer <= 0 && onScreen(e.pos, 0.02f)) {
        V3 dir = e.fwd;
        fireWeapon(e, dir, false);
        e.fireTimer = 1.0f / e.fireRate;
    }
    // the touch (Bentley's update FUN_00128e60: every entity in his body's contact list with flag 0x800 -- the
    // AlterEgoEnemy class -- and alive: a Melee message of 5 (DAT_00128e2c, no impulse) to Bentley's vf150 (x his
    // definition's h_824f3b6f), then the enemy killed by him (FUN_0054d9b0: its HealthMax as damage, so it scores); RPCS3
    // ref/runs/aeA_push2: each NanoBot that reaches Bentley costs him 5 and dies)
#if BENTLEY_PHYSICS
    if (P().a && g.mode == Mode::Play && e.kind == Kind::Enemy && playerTouches(e)) {
        const world::EntityDef* pd = defOf(P().a->def);
        playerHit(5.0f * (pd ? fattr(pd->node, "h_824f3b6f", 1) : 1.0f), "touch", true);
        enemyDamaged(e, std::max(e.maxHealth, e.health), true, "touch");
    }
#endif
    if (e.touch > 0) e.touch -= dt;
    // gone off the screen after showing (the wave's end: FUN_002dded0 -0.5..1.5)
    if (onScreen(e.pos, 0.0f)) e.seen = true;
    else if (e.seen && !onScreen(e.pos, 0.5f) && e.kind == Kind::Enemy && e.wave >= 0) removeActor(e);
    updateCannonAim(e, dt);
    placeActor(e);
}

// The CPU boss (CompAI_CPUBoss AECPUBoss1, C8d30b0: vf08 0x23dc0 the start, vfe0 0x24418 a state's entry, vfe4 0x265b0
// its frame, FUN_00025aac the pattern's next state, FUN_00024268 the shield, FUN_00025c58 the beam, the damage filter
// opd 0x27830). The states:
//   0 asleep until its eye (the "Beam" node) is on the screen and a player exists; invulnerable
//   1 awake: the shield (CPUBoss_ShieldLifetime) for 1 s on the state timer
//   2 / 6 / 9 idle: shield off, vulnerable, "idle"; 5 s on the state timer; seven damage events trigger DamageHeavy.
//     During that clip, each state update has a 40% chance to start the shield director.
//   3 ghost: a NanoBot_Ghost from the eye (none alive, at most 5 sent), at once on to the next state
//   4 / 7 / 10 charge: the shield, invulnerable, "ChargeUp" + CPUBoss_Charge until the clip ends
//   5 Shoot (beam 0.5 m wide), 8 PanSlow (1 m), 11 PanFast (2 m): the clip (the pans sweep the eye up and down), the
//     beam along the eye's z axis to the first wall (50 m at most), hurting what it overlaps; until the clip ends
//   12 Death
// Without a pattern 2 -> 4 -> 5 -> 6 -> 7 -> 8 -> 9 -> 10 -> 11 -> 2; with one, each state's end takes the pattern's
// next entry (Shoot -> 4, Ghost -> 3, Idle -> 2, PanSlow -> 7, PanFast -> 10). Shots count only where they meet the
// eye: in front of it and within 1.2 m of its height (opd 0x27830).
Mat4 beamMatrix(V3 a, V3 b);
void bossBeamShow(Actor& e, bool on);
void bossEye(Actor& e) {
    e.eyePos = add(e.pos, mul(e.fwd, 2.5f)), e.eyeDir = e.fwd;
    world::Entity* ent = entityOf(e);
    if (std::getenv("BENTLEY_AE_BOSSDEBUG") && ent) {
        static bool once = false;
        if (!once) {
            once = true;
            ape::Log("boss skeleton %p bones %zu model %zu", (void*)ent->skeleton, ent->skeleton ? ent->skeleton->bones.size() : 0, ent->model.size());
            if (ent->skeleton)
                for (const std::string& b : ent->skeleton->bones) ape::Log("  bone %s", b.c_str());
        }
    }
    if (!ent || !ent->skeleton) return;
    for (size_t i = 0; i < ent->skeleton->bones.size() && i < ent->model.size(); ++i)
        if (ent->skeleton->bones[i] == "Beam") {
            const Mat4 m = ent->world * ent->model[i];
            e.eyePos = posOf(m);
            V3 z = colOf(m, 2);
            z[2] = 0;
            if (len(z) > 0.1f) e.eyeDir = norm(z);
            return;
        }
}
void bossAnim(Actor& e, const char* clip) {
    if (world::Entity* ent = entityOf(e))
        world::Current().PlayAnim(*ent, clip, 1, 0, world::EndState::Authored, false);
}
void bossShield(Actor& e, bool on) {
    if (!on && e.bshield) {
        e.bshield->ChangeState("Destroy");
        oneShot(e.bshield);   // (ended once its Destroy ran, the shield object with it)
        e.bshield = nullptr;
    } else if (on && !e.bshield) {
        e.bshield = startOn(e, "CPUBoss_ShieldLifetime");
    }
}
void bossLaserVar(Actor& e, int on) {
    if (world::Entity* ent = entityOf(e))
        if (ent->lifetime) ent->lifetime->vars.ints[ape::HashName("drawLaser")] = on;
}
void bossEnter(Actor& e, int st) {
    e.bstate = st, e.stepTime = 0;
    ape::TraceCall("AE_BossState", "%d eye (%.2f %.2f) dir (%.2f %.2f) health %.3f @%d", st, e.eyePos[0], e.eyePos[1], e.eyeDir[0], e.eyeDir[1], e.health, ape::Frame());
    switch (st) {
    case 1: bossShield(e, true); break;
    case 2: case 6: case 9:
        bossShield(e, false);
        e.binvuln = false;
        e.bhits = 0;
        bossAnim(e, "Idle");
        bossLaserVar(e, 0);
        break;
    case 3: {
        bool alive = false;
        for (auto& up : g.actors)
            if (!up->dead && up->dying < 0 && up->entity == e.ghostId && up->def == "NanoBot_Ghost") alive = true;
        if (alive || e.ghosts > 4) break;
        ++e.ghosts;
        if (Actor* gh = spawnActor(Kind::Enemy, "NanoBot_Ghost", e.eyePos, e.eyeDir, "Ghost1")) {
            e.ghostId = gh->entity;
            gh->splineRel = true, gh->splineOrigin = {e.eyePos[0], e.eyePos[1], g.planeZ};
            gh->splineMirror = e.fwd[0] > 0;   // (the Beam node's x axis pointing at -z: a boss facing +x)
            gh->seen = true;
            if (const world::EntityDef* d = defOf("NanoBot_Ghost")) gh->nav = startOn(*gh, attr(d->node, "NavigationScript"));
            ape::TraceCall("AE_BossGhost", "%d @%d", e.ghosts, ape::Frame());
        }
        break;
    }
    case 4: case 7: case 10:
        bossShield(e, true);
        e.binvuln = true;
        e.bhits = 0;
        bossAnim(e, "ChargeUp");
        bossLaserVar(e, 0);
        oneShot(startOn(e, "CPUBoss_Charge"));
        break;
    case 5: case 8: case 11:
        e.bhits = 0;
        e.bwidth = st == 5 ? 0.5f : st == 8 ? 1.0f : 2.0f;
        bossAnim(e, st == 5 ? "Shoot" : st == 8 ? "PanSlow" : "PanFast");
        bossLaserVar(e, 1);
        break;
    case 12:
        bossShield(e, false);
        bossAnim(e, "Death");
        bossLaserVar(e, 0);
        break;
    default: break;
    }
}
// the state after this one: the pattern's next entry, else the fixed order
void bossNext(Actor& e, int fallback) {
    if (e.pattern.empty()) return bossEnter(e, fallback);
    const std::string& n = e.pattern[e.bpat];
    e.bpat = (e.bpat + 1) % e.pattern.size();
    const uint32_t h = ape::HashName(n);
    bossEnter(e, h == ape::HashName("Shoot") ? 4 : h == ape::HashName("Ghost") ? 3 : h == ape::HashName("PanSlow") ? 7 : h == ape::HashName("PanFast") ? 10 : 2);
}
// The lifetime sets a single hit flag even when several projectiles land in one update.
bool bossTakeHit(Actor& e) {
    world::Entity* ent = entityOf(e);
    if (!ent || !ent->lifetime) return false;
    auto& ints = ent->lifetime->vars.ints;
    const auto hit = ints.find(ape::HashName("hit"));
    if (hit == ints.end() || hit->second != 1) return false;
    hit->second = 0;
    return true;
}
// does a shot at p reach the eye (opd 0x27830)?
bool bossEyeHit(const Actor& e, V3 p) {
    const V3 d = sub(p, e.eyePos);
    return dot(d, e.eyeDir) > 0 && std::fabs(d[1]) < 1.2f;
}
void stepBoss(Actor& e, Laser& beam, float dt) {
    beam.on = false;
    e.stepTime += dt;
    const world::Entity* ent = entityOf(e);
    const bool clipDone = !ent || !ent->player.clip || ent->player.done;
    switch (e.bstate) {
    case 0:
        if (P().a) {
            float sx, sy;
            if (toScreen(e.eyePos, &sx, &sy) && sx > 0 && sx < 1 && sy > 0 && sy < 1) {
                e.seen = true;
                ape::TraceCall("AE_BossAwake", "%s eye (%.2f %.2f %.2f) dir (%.2f %.2f) @%d", e.name.c_str(), e.eyePos[0], e.eyePos[1], e.eyePos[2], e.eyeDir[0],
                               e.eyeDir[1], ape::Frame());
                bossEnter(e, 1);
            }
        }
        break;
    case 1:
        if (e.stepTime > 1.0f) {
            bossNext(e, 2);
            bossShield(e, false);
        }
        break;
    case 2: case 6: case 9:
        if (bossTakeHit(e) && !e.bheavy) {
            if (++e.bhits < 7) {
                bossAnim(e, "DamageLight");
            } else {
                e.bhits = 0;
                e.bheavy = true;
                bossAnim(e, "DamageHeavy");
            }
        } else if (clipDone) {
            bossAnim(e, "Idle");
            e.bheavy = false;
        }
        if (e.bheavy && (e.bforceShield || rnd01() > 0.6f)) bossShield(e, true);
        if (e.stepTime > 5.0f) bossNext(e, e.bstate == 2 ? 4 : e.bstate == 6 ? 7 : 10);
        break;
    case 3: bossNext(e, 2); break;
    case 4: case 7: case 10:
        if (clipDone) {
            bossEnter(e, e.bstate + 1);
            bossTakeHit(e);
            e.bheavy = false;
        }
        break;
    case 5: case 8: case 11: {
        // the beam: along the eye's axis to the first wall (+1 m), 50 m at most; what its box overlaps is hurt
        const V3 from = e.eyePos, far = add(from, mul(e.eyeDir, 50));
        float f = 1;
        const float length = rayWall(from, far, &f) ? std::min(50.0f, 50 * f + 1) : 50.0f;
        beam.a = from, beam.b = add(from, mul(e.eyeDir, length));
        beam.on = true;
        if (std::getenv("BENTLEY_AE_BOSSDEBUG") && ape::Frame() % 10 == 0)
            ape::Log("boss beam state %d eye (%.2f %.2f %.2f) dir (%.2f %.2f) length %.1f", e.bstate, from[0], from[1], from[2], e.eyeDir[0], e.eyeDir[1], length);
        if (P().a && g.mode == Mode::Play) {
            const V3 d = sub(P().a->pos, from);
            const float along = dot(d, e.eyeDir);
            const float across = len(sub(d, mul(e.eyeDir, along)));
            // (FUN_00025c58: the characters in the beam's box get vf160 with their own health +0x158: the beam kills
            // unless the shield takes it; RPCS3 rsxaeB2: Bentley died in it with his health poked to 100 every 20 flips)
            if (along > -P().a->radius && along < length + P().a->radius && across < e.bwidth * 0.5f + P().a->radius)
                playerHit(P().a->health, "beam", true);
        }
        if (clipDone) {
            bossNext(e, e.bstate == 5 ? 6 : e.bstate == 8 ? 9 : 2);
            bossTakeHit(e);
            e.bheavy = false;
        }
        break;
    }
    default: break;
    }
    e.bforceShield = false;
}

void updateBoss(Actor& e, float dt) {
    bossEye(e);
    if (e.beam < 0) {
        Laser beam;
        beam.name = e.name + "_Beam";
        beam.boss = true;
        g.lasers.push_back(beam);
        e.beam = int(g.lasers.size()) - 1;
    }
    Laser& beam = g.lasers[size_t(e.beam)];
    // 0x24018 runs the state update in the base controller and again after it.
    // Both calls receive the full simulation step. The skeleton advances once.
    stepBoss(e, beam, dt);
    stepBoss(e, beam, dt);
    bossBeamShow(e, beam.on);
#if BENTLEY_PHYSICS
    // (FUN_00128e60: a flag-2 entity whose definition is CPUBoss: a Melee of 0.2 (DAT_00128e30), the boss not killed)
    if (P().a && g.mode == Mode::Play && playerTouches(e)) {
        const world::EntityDef* pd = defOf(P().a->def);
        playerHit(0.2f * (pd ? fattr(pd->node, "h_824f3b6f", 1) : 1.0f), "boss", true);
    }
#endif
    placeActor(e);
}

// ---------------------------------------------------------------- shots, pickups, lasers, triggers
bool hittable(const Actor& e) {
    return e.kind == Kind::Enemy || e.kind == Kind::Boss || (e.kind == Kind::Blob && !e.blobPopped) || e.kind == Kind::BombBlock || e.kind == Kind::PointBox ||
           e.kind == Kind::Switch;
}
// a projectile's step: its definition's body (colObjName: COL_AmmoBullet / COL_AmmoMissile / COL_EnemyBlob, on the
// projectiles' layer 6) swept from -> to; the first wall or body it meets (FUN_000ad888 takes the contact). A player's
// shot meets the walls and the actors' bodies but not Bentley; an enemy's shot passes the enemies (the projectile's team
// is in the target's flags: ad888's +0xc0 test) and meets Bentley. A projectile whose definition sets IgnorePickups
// (the def's flags +0x174 bit 17, FUN_00081a90) passes the pickups (the ItemCollect class: entity flag 0x40, RPCS3
// ents.py on aeA_enemies2 / aeD_bodies: every ItemCollect 0x63); one without it (NanoBot_Projectile) stops at them and
// is destroyed (the pickup takes no damage: h_ad6099f3 0). The fraction of the step; *met: the actor whose body it is;
// *player: the player whose Bentley it is.
bool shotSweep(const Actor& s, V3 from, V3 to, float* frac, Actor** met, int* player) {
    *met = nullptr, *player = -1;
#if BENTLEY_PHYSICS
    const world::EntityDef* d = defOf(s.def);
    const auto cs = d ? g.colShapes.find(attr(d->node, "colObjName")) : g.colShapes.end();
    if (g.world && cs != g.colShapes.end() && cs->second.shape && cs->second.shape->convex()) {
        const bool enemyShot = s.kind == Kind::EnemyShot;
        const bool ignorePickups = battr(d->node, "IgnorePickups", false);
        const auto accept = [&](const bphys::Body& b) {
            for (const Player& pl : g.players)
                if (b.id == pl.body) return enemyShot;
            const auto* a = static_cast<const Actor*>(b.userData);
            if (!a) return true;
            if (a->dead || a->dying >= 0 || (a->kind == Kind::Pickup && ignorePickups)) return false;
            return !(enemyShot && (a->kind == Kind::Enemy || a->kind == Kind::Boss));
        };
        bphys::Transform start;
        start.t = {from[0], from[1], from[2]};
        bphys::CastHit hit;
        if (!g.world->linearCast(static_cast<const bphys::ConvexShape&>(*cs->second.shape), start, {to[0], to[1], to[2]}, hit,
                                 bphys::GroupFilter::calcFilterInfo(kProjectileLayer), bphys::kNoBody, 0, false, accept))
            return false;
        *frac = hit.fraction;
        const bphys::Body* b = g.world->body(hit.body);
        *met = b ? static_cast<Actor*>(b->userData) : nullptr;
        for (size_t i = 0; i < g.players.size(); ++i)
            if (hit.body == g.players[i].body) *player = int(i);
        return true;
    }
#endif
    Actor* who = nullptr;
    const bool wall = rayActor(from, to, frac, &who, kShotFilter);
    *met = who;
    return wall;
}
void updateShots(float dt) {
    const bool intro = g.mode == Mode::Intro;
    // The railgun definition's off-screen flag uses the current camera
    // with a five-percent margin (FUN_000a90a8). Use the authored view in the intro.
    const agl::View shotView = intro ? world::Current().View(16.0f / 9.0f) : playView();
    for (size_t i = 0; i < g.actors.size(); ++i) {
        Actor& s = *g.actors[i];
        if (s.dead || s.dying >= 0 || (s.kind != Kind::Shot && s.kind != Kind::EnemyShot && s.kind != Kind::Missile)) continue;
        const bool firstStep = s.age == 0;
        s.age += dt;
        if (s.kind == Kind::EnemyShot && s.life >= 0 && s.age >= s.life) {
            enemyShotImpact(s);
            continue;
        }
        if ((s.life >= 0 && s.age >= s.life) || ((!intro || !firstStep) && !onScreen(shotView, s.pos, intro ? 0.05f : 0.3f))) {
            removeActor(s);
            continue;
        }
        if (s.kind == Kind::Missile) {
            // TrackTarget: turns towards the nearest enemy on the screen
            Actor* best = nullptr;
            float bd = 1e9f;
            for (auto& up : g.actors) {
                Actor& e = *up;
                if (e.dead || e.dying >= 0 || (e.kind != Kind::Enemy && e.kind != Kind::Boss) || !onScreen(e.pos)) continue;
                const float d = len(sub(e.pos, s.pos));
                if (d < bd) bd = d, best = &e;
            }
            if (best) {
                const V3 want = norm(sub(best->pos, s.pos));
                const float cur = std::atan2(s.fwd[1], s.fwd[0]), tgt = std::atan2(want[1], want[0]);
                float da = tgt - cur;
                while (da > kPi) da -= 2 * kPi;
                while (da < -kPi) da += 2 * kPi;
                const float turn = std::clamp(da, -s.turnRate * dt, s.turnRate * dt);
                s.fwd = {std::cos(cur + turn), std::sin(cur + turn), 0};
            }
            s.vel = mul(s.fwd, std::min(25.0f, len(s.vel) + 20 * dt));
        }
        const V3 from = s.pos, to = add(s.pos, mul(s.vel, dt));
        // (its body swept along the step: the first wall or body it meets, FUN_000ad888's contact)
        float frac = 1;
        Actor* met = nullptr;
        int playerMet = -1;
        const bool hit = shotSweep(s, from, to, &frac, &met, &playerMet);
        s.pos = lerp(from, to, hit ? frac : 1.0f);
        if (hit && s.kind != Kind::EnemyShot && met && !met->dead && met->dying < 0 && hittable(*met)) {
            static const bool hitDbg = std::getenv("BENTLEY_AE_HIT_DEBUG") != nullptr;
            if (hitDbg)
                ape::TraceCall("AE_ShotHit", "%s %s d (%.3f %.3f) dir (%.3f %.3f) @%d", s.def.c_str(), met->def.c_str(), s.pos[0] - met->pos[0],
                               s.pos[1] - met->pos[1], norm(s.vel)[0], norm(s.vel)[1], ape::Frame());
            g_hitAt = s.pos, g_hitAtSet = true;
            enemyDamaged(*met, s.damage, true, s.kind == Kind::Missile ? "missile" : "shot");
            g_hitAtSet = false;
        } else if (hit && s.kind == Kind::EnemyShot && playerMet >= 0 && g.mode == Mode::Play) {
            ForPlayer scope(size_t(playerMet));
            playerHit(s.damage, "shot", true);
        }
        if (!hit) placeActor(s);
        else if (s.kind == Kind::EnemyShot) enemyShotImpact(s);
        else playerShotImpact(s);
    }
}
void collect(Actor& p) {
    Player& pl = P();
    ape::TraceCall("AE_Collect", "%s %s %.0f @%d", p.def.c_str(), p.collectType.c_str(), p.collectValue, ape::Frame());
    if (p.collectType == "powBit") {
        addBits(std::max(1, int(p.collectValue)));
    } else if (p.collectType == "bomb") {
        pl.bombs = std::min(3, pl.bombs + std::max(1, int(p.collectValue)));
    } else if (p.collectType == "health") {
        if (pl.a) pl.a->health = std::min(pl.a->maxHealth, pl.a->health + p.collectValue);
    }
    addScore(p.score, p.def.c_str(), &p.pos, p.scoreMotion);
    // FUN_0012b310: with a Scoring component, each of its CollectClasses and the entity's def name (def +0x34) are
    // counted (FUN_002c95fc / 2c97a8): AlterEgoBit, AlterEgoMegaBit, ...
    for (const std::string& c : p.classes) countClass(c);
    if (p.scoring) countClass(p.def);
    if (world::Entity* e = entityOf(p))
        if (e->lifetime) {
            e->lifetime->ChangeState("collect");
            world::Current().SetVisible(*e, false);
            p.dying = 1.0f;
            return;
        }
    removeActor(p);
}
void updatePickups(float dt) {
    if (!P().a) return;
    for (size_t i = 0; i < g.actors.size(); ++i) {
        Actor& p = *g.actors[i];
        if (p.dead || p.dying >= 0 || p.kind != Kind::Pickup) continue;
        p.age += dt;
        if (p.life > 0 && p.age > p.life) {
            removeActor(p);
            continue;
        }
        if (p.sonic) {
            // flung out (linearDamping 0.25, GravityScalar 0.1), stopped by the walls
            const V3 to = add(p.pos, mul(p.vel, dt));
            float f = 1;
            if (rayWall(p.pos, to, &f)) p.vel = mul(p.vel, -0.5f);
            else p.pos = to;
            p.vel = mul(p.vel, std::max(0.0f, 1.0f - 0.25f * dt));
            p.vel[1] -= 0.98f * dt;
            placeActor(p);
        }
        p.noCollect = std::max(0.0f, p.noCollect - dt);
        if (p.noCollect > 0 || g.mode != Mode::Play) continue;
        // (whichever player's Bentley reaches it first, in slot order: its bits, levels and bombs)
        for (size_t k = 0; k < g.players.size(); ++k) {
            ForPlayer scope(k);
            if (!P().a) continue;
#if BENTLEY_PHYSICS
            // (Bentley's body touching the item's: its collect)
            if (playerTouches(p)) {
                collect(p);
                break;
            }
#endif
        }
    }
}
// FUN_002b38d8: a fixed beam spans its authored spline or the two endpoint objects.
void parseLasers() {
    lasersClear();
    std::map<uint32_t, std::pair<std::string, ape::XmbNode>> tags;
    for (const LevelXmb& x : g.xmbs) {
        if (std::memcmp(x.kind, "GMTF", 4) != 0) continue;
        const ape::XmbNode gp = x.doc->FindRoot("GAMEPLAY");
        for (ape::XmbNode n = gp.FirstChild("node"); n; n = n.NextSibling("node")) {
            for (ape::XmbNode a = n.FirstChild("association"); a; a = a.NextSibling("association")) {
                const std::string name = attr(a, "Value");
                tags.emplace(ape::HashName(name), std::make_pair(name, n));
            }
        }
    }
    const world::World& w = world::Current();
    const hp::Level& scene = w.Scene();
    for (size_t i = 0; i < scene.instances.size(); ++i) {
        const hp::Instance& in = scene.instances[i];
        const auto tag = tags.find(in.nameHash);
        if (in.kind != "PNTC" || tag == tags.end()) continue;
        const auto& [name, node] = tag->second;
        const std::string type = attr(node, "Type");
        const bool fixed = type == "Sly_LaserFixed", anchor = type == "Sly_LaserAnchor";
        if (!fixed && !anchor && type != "Sly_LaserSpline") continue;

        Laser L;
        L.name = name;
        L.geom = attr(node, "LaserGeomDef");
        L.pointScript[0] = attr(node, fixed ? "Point1DirScript" : anchor ? "PointAnchorDirScript" : "PointSpline1DirScript");
        L.pointScript[1] = attr(node, fixed ? "Point2DirScript" : anchor ? "PointSplineDirScript" : "PointSpline2DirScript");
        L.sound = attr(node, "LaserSound");
        L.damage = fattr(node, "LaserDamageAmount", 10);
        L.alwaysShow = battr(node, "AlwaysShowEndPoints", false);
        L.on = battr(node, "StartEnabled", true);
        if (in.parent >= 0) {
            const hp::Instance& parent = scene.instances[size_t(in.parent)];
            const auto group = tags.find(parent.nameHash);
            L.group = parent.name;
            if (group != tags.end() && attr(group->second.second, "Type") == "Sly_LaserGroup") {
                L.group = group->second.first;
                L.on = battr(group->second.second, "StartEnabled", true);
            }
        }

        if (fixed) {
            std::string spline = attr(node, "MoveableSpline");
            const hp::Instance* first = w.Instance(attr(node, "MoveableObj1"));
            const hp::Instance* second = w.Instance(attr(node, "MoveableObj2"));
            if (spline.empty() && (!first || !second)) {
                for (const hp::Instance& child : scene.instances) {
                    if (child.parent != int(i)) continue;
                    if (child.kind == "SPIS") {
                        spline = child.name;
                        break;
                    }
                    if (!first) {
                        first = &child;
                        const int childIndex = int(&child - scene.instances.data());
                        for (const hp::Instance& end : scene.instances)
                            if (end.parent == childIndex) {
                                second = &end;
                                break;
                            }
                    } else if (!second) {
                        second = &child;
                    }
                }
            }
            const Spline* path = spline.empty() ? nullptr : &splineNamed(spline);
            if (path && path->ok()) {
                L.a = path->at(0);
                L.b = path->at(1);
            } else if (first && second) {
                L.a = posOf(w.InstanceWorld(*first));
                L.b = posOf(w.InstanceWorld(*second));
            } else {
                continue;
            }
        } else {
            // FUN_002b2610 / FUN_002b3098: the named paths or the laser point's spline children.
            std::vector<std::string> paths;
            for (const hp::Instance& child : scene.instances)
                if (child.parent == int(i) && child.kind == "SPIS") paths.push_back(child.name);
            if (anchor) L.a = posOf(w.InstanceWorld(in));
            for (int end = anchor ? 1 : 0; end < 2; ++end) {
                const char* suffix = anchor ? "" : end == 0 ? "1" : "2";
                auto property = [&](const char* field) { return std::string(field) + suffix; };
                std::string pathName = attr(node, property("MoveableSpline").c_str());
                const size_t childIndex = anchor ? 0 : size_t(end);
                if (pathName.empty() && childIndex < paths.size()) pathName = paths[childIndex];
                if (pathName.empty()) continue;
                const Spline& path = splineNamed(pathName);
                if (!path.ok() || path.length <= 0) continue;
                Laser::Rider& rider = L.motion[end];
                rider.path = &path;
                rider.t = std::clamp(fattr(node, property("SplineStartOffset").c_str(), 0), 0.0f, 1.0f);
                rider.rate = fattr(node, property("SplineMoveSpeed").c_str(), 0);
                rider.loop = attr(node, property("SplineMoveType").c_str()) == "Loop";
                const std::string units = attr(node, property("SplineSpeedType").c_str());
                if (units == "MeterPerSec") rider.rate /= path.length;
                if (units == "TimeFromAtoB" && rider.rate != 0) rider.rate = 1.0f / rider.rate;
                (end == 0 ? L.a : L.b) = path.at(rider.t);
            }
            if ((!anchor && !L.motion[0].path) || !L.motion[1].path) continue;
        }

        ape::TraceCall(fixed ? "AE_LaserFixed" : "AE_LaserMoving", "%s %s %.3f %.3f %.3f %.3f %.3f %.3f %d", L.name.c_str(), L.group.c_str(),
                       L.a[0], L.a[1], L.a[2], L.b[0], L.b[1], L.b[2], int(L.on));
        if (L.on) laserSound(L, true);
        g.lasers.push_back(std::move(L));
    }
}
void lasersClear() {
    for (Laser& L : g.lasers) laserSound(L, false);
    g.lasers.clear();
}
// the beam's geometry (STATIC_LaserBC: a flat quad in its x-y plane, x +-0.633, y +-1) stretched from a to b: its y
// along the beam x half the length, its x across the beam in the stage's plane, its z the stage's normal (RPCS3 rsx_ae:
// a 5 m beam's matrix has y x 2.5, x and z unscaled; ours had stretched z, the quad seen edge-on as an hourglass)
Mat4 beamMatrix(V3 a, V3 b) {
    const V3 d = sub(b, a);
    const float l = std::max(0.01f, len(d));
    const V3 y = mul(d, 1.0f / l);
    V3 x{y[1], -y[0], 0};
    if (len(x) < 1e-4f) x = {1, 0, 0};
    x = norm(x);
    Mat4 m;
    const V3 c = mul(add(a, b), 0.5f);
    for (int r = 0; r < 3; ++r) m.at(r, 0) = x[size_t(r)], m.at(r, 1) = y[size_t(r)] * l * 0.5f, m.at(r, 2) = r == 2 ? 1.0f : 0.0f, m.at(r, 3) = c[size_t(r)];
    return m;
}
// the boss's beam drawn: CPUBoss_Lifetime's LaserABeam scaled in its attachment (below); without it (no lifetime
// object) the stage lasers' STATIC_LaserBC stretched from the eye to its end
void bossBeamShow(Actor& e, bool on) {
    if (e.beam < 0) return;
    Laser& L = g.lasers[size_t(e.beam)];
    world::World& w = world::Current();
    // the original's beam (FUN_00025c58, every frame of the shoot states): CPUBoss_Lifetime's LaserABeam
    // (STATIC_CPUBossLaserA: y 0.01 .. 28.82, attached to "Beam" at POSZ -2, ROTX 90: its y along the eye's z) scaled
    // by (width +0x144, length +0x14c x +0x140 = 1 / the geometry's max y, width) (FUN_00447880: the instance's scale);
    // its lifetime's localEyeMatrix (0xdc8d2627) gets the beam's end (0, 0, length) for the end's smoke / sparks /
    // glow (MoveObject Matrix=localEyeMatrix, then POSZ -2 local). The lifetime shows / hides LaserABeam by drawLaser.
    world::Entity* ent = entityOf(e);
    world::Entity* lb = ent && ent->lifetime ? w.Get(ent->lifetime->Object("LaserABeam")) : nullptr;
    if (on && std::getenv("BENTLEY_AE_BOSSDEBUG") && ape::Frame() % 30 == 0)
        ape::Log("boss beam: visible %d state %s entity %d lifetime %s object %d attached %d", lb ? int(lb->visible) : -1, ent && ent->lifetime ? ent->lifetime->state.c_str() : "-", ent ? ent->id : -1, ent && ent->lifetime ? ent->lifetime->name.c_str() : "-",
                 ent && ent->lifetime ? ent->lifetime->Object("LaserABeam") : -2, lb ? lb->attachTo : -3);
    if (lb && lb->attachTo >= 0) {
        if (!e.beamOffsetSet) e.beamOffset = lb->attachLocal, e.beamOffsetSet = true;
        if (on) {
            const float length = len(sub(L.b, L.a));
            Mat4 sc;
            sc.at(0, 0) = e.bwidth, sc.at(1, 1) = length / 28.82f, sc.at(2, 2) = e.bwidth;
            lb->attachLocal = e.beamOffset * sc;
            Mat4 eye;
            eye.at(2, 3) = length;
            ent->lifetime->vars.matrices[0xdc8d2627u] = eye.m;
        }
        if (world::Entity* b = w.Get(L.entity)) w.Remove(b->id), L.entity = -1;   // (no stage laser quad for the boss)
        return;
    }
    if (on && L.entity < 0)
        if (world::Entity* b = w.SpawnGeom("STATIC_LaserBC", beamMatrix(L.a, L.b))) L.entity = b->id;
    if (world::Entity* b = w.Get(L.entity)) {
        if (on) w.SetTransform(*b, beamMatrix(L.a, L.b));
        if (b->visible != on) w.SetVisible(*b, on);
    }
}
// an end point's frame: at p, y along the beam towards the other end, z the stage's normal
Mat4 pointMatrix(V3 p, V3 other) {
    const Mat4 m = beamMatrix(p, add(p, mul(norm(sub(other, p)), 2.0f)));
    Mat4 r = m;
    for (int k = 0; k < 3; ++k) r.at(k, 3) = p[size_t(k)];
    return r;
}
void showLasers(float dt) {
    world::World& w = world::Current();
    for (Laser& L : g.lasers) {
        // (the boss's beam is CPUBoss_Lifetime's LaserABeam, drawn by bossBeamShow; a stage laser quad spawned here
        // for it lay along the beam every frame, additive: its cyan over the green beam, RPCS3 rsx_aeC1 has none)
        if (L.boss) continue;
        const bool moves = L.motion[0].path || L.motion[1].path;
        if (L.on && moves) {
            for (int end = 0; end < 2; ++end) {
                Laser::Rider& rider = L.motion[end];
                if (!rider.path) continue;
                rider.t += dt * rider.rate;
                if (rider.loop && (rider.t < 0 || rider.t > 1)) rider.t -= std::floor(rider.t);
                else if (rider.t < 0 || rider.t > 1) {
                    rider.t = std::clamp(rider.t < 0 ? -rider.t : 2.0f - rider.t, 0.0f, 1.0f);
                    rider.rate = -rider.rate;
                }
                (end == 0 ? L.a : L.b) = rider.path->at(rider.t);
            }
        }
        if (L.entity < 0 && !L.geom.empty())
            if (world::Entity* e = w.SpawnGeom(L.geom, beamMatrix(L.a, L.b))) L.entity = e->id;
        if (world::Entity* e = w.Get(L.entity)) {
            if (L.on && moves) w.SetTransform(*e, beamMatrix(L.a, L.b));
            if (e->visible != L.on) w.SetVisible(*e, L.on);
        }
        // the end points (AlwaysShowEndPoints: shown whether the beam is on or not): the script spawns its objects on
        // its first update; "This" (the point sprite, the others attached to it) is then put at the end
        for (int k = 0; k < 2; ++k) {
            if (L.pointScript[k].empty()) continue;
            if (!L.point[k]) L.point[k] = Director_Start(L.pointScript[k]);
            if (!L.point[k]) continue;
            const bool visible = L.on || L.alwaysShow;
            if (!L.pointPlaced[k]) {
                world::Entity* e = w.Get(L.point[k]->Object("This"));
                if (!e) continue;
                w.SetTransform(*e, k ? pointMatrix(L.b, L.a) : pointMatrix(L.a, L.b));
                L.pointPlaced[k] = true;
                L.pointShown[k] = true;
            }
            else if (L.on && moves)
                if (world::Entity* e = w.Get(L.point[k]->Object("This")))
                    w.SetTransform(*e, k ? pointMatrix(L.b, L.a) : pointMatrix(L.a, L.b));
            if (L.pointShown[k] != visible) {
                for (const auto& binding : L.point[k]->objects)
                    if (world::Entity* e = w.Get(binding.second)) w.SetVisible(*e, visible);
                L.pointShown[k] = visible;
            }
        }
    }
}
void stopLaserPoints() {
    const std::vector<Director*> live = Director_All();
    for (Laser& L : g.lasers)
        for (Director*& d : L.point) {
            if (d && std::find(live.begin(), live.end(), d) != live.end()) {
                for (auto& [h, id] : d->objects)
                    if (id >= 0) world::Current().Remove(id), id = -1;
                Director_Stop(d);
            }
            d = nullptr;
        }
}
float segDist(V3 p, V3 a, V3 b) {
    const V3 ab = sub(b, a);
    const float l2 = dot(ab, ab);
    const float t = l2 > 0 ? std::clamp(dot(sub(p, a), ab) / l2, 0.0f, 1.0f) : 0;
    const V3 c = add(a, mul(ab, t));
    return std::hypot(p[0] - c[0], p[1] - c[1]);
}
void updateLasers(float dt) {
    showLasers(dt);
    if (!P().a || g.mode != Mode::Play) return;
    for (size_t k = 0; k < g.players.size() && g.mode == Mode::Play; ++k) {
    ForPlayer scope(k);
    if (!P().a) continue;
    for (const Laser& L : g.lasers) {
        if (!L.on || L.boss) continue;
        if (segDist(P().a->pos, L.a, L.b) > 0.9f + 0.45f) continue;
        if (P().invuln > 0) continue;
        // pushed away from the beam
        const V3 ab = norm(sub(L.b, L.a));
        const V3 ap = sub(P().a->pos, L.a);
        V3 off = sub(ap, mul(ab, dot(ap, ab)));
        off[2] = 0;
        P().knockDir = len(off) > 1e-4f ? norm(V3{off[0], -off[1], 0}) : V3{-1, 0, 0};
        P().knock = s_laserHit->f > 0 ? s_laserHit->f : 0.25f;
        playerHit(L.damage, "laser", true);
    }
    }
}
// the current player's Bentley against the triggers (each player's own contacts)
void updatePlayerTriggers() {
    if (!P().a || g.mode != Mode::Play) return;
    P().inTrigger.resize(g.triggers.size());
    for (size_t ti = 0; ti < g.triggers.size(); ++ti) {
        TriggerVol& t = g.triggers[ti];
        const bool in = insideTrigger(t, P().a->pos, P().a->radius);
        const bool was = P().inTrigger[ti];
        P().inTrigger[ti] = in;
        if (in && !was) {
            ++t.enters;
            ape::TraceCall("AE_Trigger", "%s @%d", t.name.c_str(), ape::Frame());
            goalEvent("triggerEnter", t.name);
            // allPlayersEnter (the Multi levels' portals: "Reach the Portal 06A (2 player)"): every player's Bentley in it
            bool all = true;
            for (const Player& pl : g.players) all = all && pl.a && ti < pl.inTrigger.size() && pl.inTrigger[ti];
            if (all) goalEvent("allPlayersEnter", t.name);
            if (t.def && !t.def->lifetime.empty() && (!t.def->triggerOnce || t.enters == 1)) {
                if (Director* d = oneShot(Director_Start(t.def->lifetime, "__"))) d->ChangeState(Director_Def(t.def->lifetime).FirstChild("state") ? "OnEnter" : "start");
            }
        }
        t.inside = in;
    }
}

// ---------------------------------------------------------------- waves (FUN_002e2850 / FUN_002dcbd0 / FUN_002dd560)
void parseMechanic() {
    g.waves.clear();
    g.respawns.clear();
    for (const LevelXmb& x : g.xmbs) {
        if (std::memcmp(x.kind, "LVLF", 4) != 0) continue;
        const ape::XmbNode lp = x.doc->Root(0);
        const ape::XmbNode m = lp ? lp.FirstChild("Mechanic") : ape::XmbNode();
        if (!m || attr(m, "Type") != "AlterEgo") continue;
        g.camName = attr(m, "Camera"), g.splineName = attr(m, "Spline");
        g.speedMin = fattr(m, "SpeedMin", 2), g.speedMax = fattr(m, "SpeedMax", 10);
        g.offMin = fattr(m, "OffsetMin", 0.05f), g.offMax = fattr(m, "OffsetMax", 0.95f);
        g.maxCharSpeed = fattr(m, "MaxCharacterSpeed", 0.2f);
        for (ape::XmbNode c = m.FirstChild(); c; c = c.NextSibling()) {
            if (c.NameHash() == ape::HashName("Respawn")) {
                RespawnPt r;
                r.name = attr(c, "Point");
                g.respawns.push_back(r);
            } else if (c.NameHash() == ape::HashName("WAVE")) {
                WaveDef W;
                W.name = attr(c, "Name"), W.trigger = attr(c, "TriggerSpawn");
                W.speedMult = fattr(c, "SpeedMult", 1.0f);
                for (ape::XmbNode s = c.FirstChild("Spawn"); s; s = s.NextSibling("Spawn")) {
                    SpawnDef S;
                    S.point = attr(s, "Point"), S.entity = attr(s, "Entity"), S.motion = attr(s, "motion"), S.spline = attr(s, "Spline");
                    S.bonus = attr(s, "BonusScript");
                    S.time = fattr(s, "time", 0), S.delay = fattr(s, "SpawnDelay", 0);
                    S.percentage = fattr(s, "percentage", 100) * 0.01f;
                    S.speedMin = fattr(s, "SpeedMin", 0), S.speedMax = fattr(s, "SpeedMax", 0);
                    S.maxSpawns = iattr(s, "MaxSpawns", 0);
                    S.respawn = battr(s, "Respawn", false);
                    W.spawns.push_back(S);
                }
                for (ape::XmbNode b = c.FirstChild("BlobWall"); b; b = b.NextSibling("BlobWall")) {
                    BlobWall B;
                    b.GetFloat(0x82e9aea6u, &B.regrow, 0.0005f);
                    for (ape::XmbNode e = b.FirstChild("Entity"); e; e = e.NextSibling("Entity")) B.entities.push_back(attr(e, "Name"));
                    W.blobs.push_back(B);
                }
                g.waves.push_back(W);
            }
        }
    }
    // the waves' places on the camera spline (their TriggerSpawn's closest parameter), sorted
    // A trigger point the level does not have keeps the record's zeroed parameter (the mechanic's parser clears the
    // wave records, Sly 4 FUN_003f0990): the wave starts with the play. Alter Ego06 / 06Multi's Wave1 names
    // Spawn_Wave01, which neither level has; RPCS3 ae06m2 shows its blob wall as blobs (the wave's) from the start.
    for (WaveDef& W : g.waves) {
        Mat4 at;
        W.pos = world::Current().PointWorld(W.trigger, &at) ? g.cam.closest(posOf(at)) : 0.0f;
    }
    std::stable_sort(g.waves.begin(), g.waves.end(), [](const WaveDef& a, const WaveDef& b) { return a.pos < b.pos; });
    for (RespawnPt& r : g.respawns) {
        Mat4 at;
        if (world::Current().PointWorld(r.name, &at)) r.pos = posOf(at), r.t = g.cam.closest(r.pos), r.found = true;
    }
    ape::Log("alterego: %zu waves, %zu respawn points", g.waves.size(), g.respawns.size());
    if (std::getenv("BENTLEY_AE_DEBUG"))
        for (const WaveDef& W : g.waves) ape::Log("alterego: wave %s at %s t %.4f, %zu blob walls", W.name.c_str(), W.trigger.c_str(), W.pos, W.blobs.size());
    for (size_t i = 0; i < g.respawns.size(); ++i) ape::Log("alterego: respawn %zu %s t %.4f", i, g.respawns[i].name.c_str(), g.respawns[i].t);
}
void blobWallStart(int wave, const BlobWall& B);
void startWave(size_t wi) {
    WaveDef& W = g.waves[wi];
    W.started = true;
    g.multTarget = W.speedMult;   // (param_1[0x28]: the camera's speed factor)
    WaveRun r;
    r.wave = int(wi);
    for (size_t si = 0; si < W.spawns.size(); ++si) {
        const SpawnDef& S = W.spawns[si];
        if (rnd01() > S.percentage) continue;
        const int n = std::max(1, S.maxSpawns);
        for (int k = 0; k < n; ++k) r.slots.push_back({int(si), S.time + float(k) * S.delay, false, -1});
        r.total[int(si)] = n;
    }
    ape::TraceCall("AE_Wave", "%s t %.4f mult %.2f slots %zu @%d", W.name.c_str(), g.camT, W.speedMult, r.slots.size(), ape::Frame());
    g.running.push_back(std::move(r));
    for (const BlobWall& B : W.blobs) blobWallStart(int(wi), B);
}
// ---------------------------------------------------------------- the blob walls (FUN_002da0c8 / 002dafc0 / 002da610 / 002dbe98)
std::map<std::string, Actor*> liveBlobs() {
    std::map<std::string, Actor*> m;
    for (auto& a : g.actors)
        if (a->kind == Kind::Blob && !a->dead && a->dying < 0) m[a->name] = a.get();   // (popped ones too: they regrow)
    return m;
}
// FUN_002da0c8: the wall's blobs, their meshes hidden, each linked to the blobs beside it: within 1.05 .. 2.1 x the
// body's radius, lined up within 0.4 on the other axis (up / down / left / right), then the diagonals through those
void blobWallStart(int wave, const BlobWall& B) {
    for (size_t i = 0; i < g.blobGroups.size();)   // (a wave started again after a respawn)
        if (g.blobGroups[i].wave == wave && i < g.blobGroups.size()) g.blobGroups.erase(g.blobGroups.begin() + long(i));
        else ++i;
    const auto live = liveBlobs();
    BlobGroup G;
    G.wave = wave;
    G.regrow = B.regrow;
    std::vector<V3> pos;
    for (const std::string& n : B.entities) {
        const auto it = live.find(n);
        if (it == live.end()) continue;
        Actor& a = *it->second;
        a.blobInWall = true;
        if (world::Entity* e = entityOf(a)) world::Current().SetVisible(*e, false);
        BlobRec r;
        r.name = n;
        r.health = a.health;
        r.phaseA = rnd01() * 3.0f, r.phaseB = rnd01();
        G.recs.push_back(r);
        pos.push_back(a.pos);
    }
    // (+0xfc of the blob's body: the spacing of the walls, 2.5 / 3 m apart, links the neighbours at any value in
    // 1.43 .. 2.38; COL_MetaBlob's half extent in the plane x sqrt 2 / 1.1)
    const float r = 1.6f;
    for (size_t i = 0; i < G.recs.size(); ++i)
        for (size_t j = 0; j < G.recs.size(); ++j) {
            if (i == j) continue;
            const float dx = pos[j][0] - pos[i][0], dy = pos[j][1] - pos[i][1], dz = pos[j][2] - pos[i][2];
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (!(d < r * 2.1f && d > r * 2.1f * 0.5f)) continue;
            if (std::fabs(dy) < std::fabs(dx)) {
                if (std::fabs(dy) < 0.4f) G.recs[i].nb[dx > 0 ? 3 : 2] = int(j);
            } else if (std::fabs(dx) < std::fabs(dy) && std::fabs(dx) < 0.4f) {
                G.recs[i].nb[dy > 0 ? 0 : 1] = int(j);
            }
        }
    for (BlobRec& b : G.recs) {
        auto at = [&](int k, int d) { return k >= 0 ? G.recs[size_t(k)].nb[d] : -1; };
        if (at(b.nb[0], 2) >= 0) b.nb[4] = at(b.nb[0], 2);
        if (at(b.nb[0], 3) >= 0) b.nb[5] = at(b.nb[0], 3);
        if (at(b.nb[1], 2) >= 0) b.nb[6] = at(b.nb[1], 2);
        if (at(b.nb[1], 3) >= 0) b.nb[7] = at(b.nb[1], 3);
        if (at(b.nb[2], 0) >= 0) b.nb[4] = at(b.nb[2], 0);
        if (at(b.nb[2], 1) >= 0) b.nb[6] = at(b.nb[2], 1);
        if (at(b.nb[3], 0) >= 0) b.nb[5] = at(b.nb[3], 0);
        if (at(b.nb[3], 1) >= 0) b.nb[7] = at(b.nb[3], 1);
    }
    if (!G.recs.empty()) g.blobGroups.push_back(std::move(G));
}
// FUN_002dabc0: the hit's flash spreads over every blob connected to it
void blobFlash(BlobGroup& G, int i) {
    std::vector<int> todo{i};
    while (!todo.empty()) {
        const int k = todo.back();
        todo.pop_back();
        BlobRec& b = G.recs[size_t(k)];
        if (b.flash == 0.1f || b.popped) continue;
        b.flash = 0.1f;
        for (int n : b.nb)
            if (n >= 0) todo.push_back(n);
    }
}
// FUN_002da610: the 25 radii (one per 14.4 degrees from up, clockwise): the base leans towards each live neighbour of
// the octant (x 3, weighted by the angle), scaled by the health ((health - 1) / (max - 1)), plus the wobble and two
// slow waves; then min(v, 3) x 2 / 3 + 1, smoothed with the two beside it
void blobRadii(BlobGroup& G, BlobRec& b, const Actor& a) {
    static const int oct[8][2] = {{0, 5}, {5, 3}, {3, 7}, {7, 1}, {1, 6}, {6, 2}, {2, 4}, {4, 0}};
    auto live = [&](int k) { return k >= 0 && !G.recs[size_t(k)].popped; };
    const float wa = std::sin(b.phaseA * 2.0f * 3.1415f / 3.0f), wb = std::sin(b.phaseB * 2.0f * 3.1415f);
    const float hk = a.maxHealth > 1 ? (a.health - 1.0f) / (a.maxHealth - 1.0f) : 1.0f;
    for (int i = 0; i < 25; ++i) {
        const float ang = float(i) * 6.283f / 25.0f;
        float sum = b.base, wsum = 1;
        const int o = std::clamp(int(ang / 0.785375f), 0, 7);
        const float t = (0.785375f - (ang - float(o) * 0.785375f)) / 0.785375f;
        if (live(b.nb[oct[o][0]])) sum += t * 3.0f, wsum += t;
        if (live(b.nb[oct[o][1]])) sum += (1 - t) * 3.0f, wsum += 1 - t;
        const float v = hk * sum / wsum + b.wobble + (wa * 0.1f + wb * 0.02f);
        b.radius[i] = std::min(v, 3.0f) * 2.0f / 3.0f + 1.0f;
    }
    for (int i = 0; i < 25; ++i) b.smooth[i] = ((b.radius[(i + 1) % 25] + b.radius[(i + 24) % 25]) * 0.5f + b.radius[i]) * 0.5f;
}
void blobPop(Actor& a, bool pop, bool byPlayer);
// FUN_002dafc0: per blob, the health regrows by the wall's h_82e9aea6 each frame up to HealthMax (+0x158); a live blob
// at health <= 1 pops (+0x10c bit 30, vf5c(1): ours the body off, MetaBlob_Lifetime's destroy) with its health set to
// 1; a popped blob beside a live one regrows 11 x as fast (+ rate, + 10 x rate) and is back at >= 1.5 (vf5c(0)); then
// the look (radii, wobble). Ours per 1/60 s of game time.
void blobWallsUpdate(float dt) {
    if (g.blobGroups.empty()) return;
    const auto live = liveBlobs();
    const float frames = dt * 60.0f;
    for (BlobGroup& G : g.blobGroups) {
        for (BlobRec& b : G.recs) {
            const auto it = live.find(b.name);
            b.popped = it == live.end() || it->second->blobPopped;
        }
        for (size_t i = 0; i < G.recs.size(); ++i) {
            BlobRec& b = G.recs[i];
            b.flash = std::max(0.0f, b.flash - dt);
            const auto it = live.find(b.name);
            if (it == live.end()) continue;
            Actor& ra = *it->second;
            bool besideLive = false;
            for (int k : b.nb)
                besideLive = besideLive || (k >= 0 && !G.recs[size_t(k)].popped);
            const float grown = std::min(ra.health + G.regrow * frames, ra.maxHealth);
            if (!ra.blobPopped) {
                if (ra.health <= 1.0f) blobPop(ra, true, false), ra.health = std::clamp(std::min(1.0f, ra.maxHealth), 0.0f, ra.maxHealth);
                else ra.health = std::max(0.0f, grown);
            } else if (besideLive) {
                ra.health = std::max(0.0f, grown);
            }
            if (grown >= 1.5f && ra.blobPopped) blobPop(ra, false, false);
            if (ra.blobPopped) {
                if (besideLive) ra.health = std::max(0.0f, std::min(grown + G.regrow * 10.0f * frames, ra.maxHealth));
                b.health = ra.health;
                b.popped = true;
                continue;
            }
            b.popped = false;
            const Actor& a = ra;
            if (a.health != b.health) {   // FUN_002dad08: the flash, and a kick for the blobs around
                blobFlash(G, int(i));
                for (int n : b.nb)
                    if (n >= 0) G.recs[size_t(n)].wobble += 0.1f;
            }
            b.health = a.health;
            blobRadii(G, b, a);
            if ((b.phaseA += dt) > 3.0f) b.phaseA -= 3.0f;
            if ((b.phaseB += dt) > 1.0f) b.phaseB -= 1.0f;
            if (b.wobble < 0.01f) {
                b.wobble = 0.01f;
            } else {
                int n = 0;
                for (int k : b.nb)
                    if (k >= 0 && !G.recs[size_t(k)].popped) ++n;
                const float w = std::min(b.wobble * 0.95f, 2.0f);
                b.wobble = w;
                if (n) {
                    b.wobble = w * 0.7f;
                    for (int k : b.nb)
                        if (k >= 0 && !G.recs[size_t(k)].popped) G.recs[size_t(k)].wobble = std::min(G.recs[size_t(k)].wobble + w * 0.3f / float(n), 1.0f);
                }
            }
        }
    }
}
// FUN_002dc458 / FUN_002dbe98: per wall, the blobs in depth order, each lifted (1 - i / n) x 2 towards the camera; three
// fans facing the camera: the bubble (centre #cfcfcf alpha 16 -> rim #400040 alpha 192, depth written), behind it by
// 0.1 a rim 0.1 wider (#000000 -> #800080, white while flashing), behind by 0.2 the outline 0.3 wider (black, no depth
// write); alpha blended, depth LESS, after the post chain (agl::WorldTrianglesLate)
void blobWallsDraw() {
    if (g.blobGroups.empty()) return;
    const agl::Level* L = world::Current().Render();
    if (!L) return;
    const Mat4 cam = playView().view.inverse();
    const V3 right = colOf(cam, 0), up = colOf(cam, 1), fwd = colOf(cam, 2);
    const auto live = liveBlobs();
    static float sn[26], cs[26];
    static const bool tables = [] {
        for (int k = 0; k < 26; ++k) sn[k] = std::sin(float(k) * 2.0f * kPi / 25.0f), cs[k] = std::cos(float(k) * 2.0f * kPi / 25.0f);
        return true;
    }();
    (void)tables;
    std::vector<agl::HudVertex> fill, rim, outline;
    for (const BlobGroup& G : g.blobGroups) {
        std::vector<std::pair<float, const BlobRec*>> order;
        for (const BlobRec& b : G.recs)
            if (!b.popped && live.count(b.name)) {
                const V3 p = live.at(b.name)->pos;
                order.push_back({-(p[0] * fwd[0] + p[1] * fwd[1] + p[2] * fwd[2]), &b});
            }
        std::stable_sort(order.begin(), order.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        for (size_t i = 0; i < order.size(); ++i) {
            const BlobRec& b = *order[i].second;
            V3 c = live.at(b.name)->pos;
            c[2] += (1.0f - float(i) / float(order.size())) * 2.0f;
            auto fan = [&](std::vector<agl::HudVertex>& out, V3 centre, float grow, const uint8_t mid[4], const uint8_t edge[4]) {
                auto vert = [&](V3 p, const uint8_t* col) {
                    agl::HudVertex v{p[0], p[1], p[2], 0, 0, col[0], col[1], col[2], col[3]};
                    return v;
                };
                for (int k = 0; k < 25; ++k) {
                    const int k1 = k + 1;
                    const float r0 = b.smooth[k] + grow, r1 = b.smooth[k1 % 25] + grow;
                    const V3 p0 = add(centre, add(mul(right, sn[k] * r0), mul(up, cs[k] * r0)));
                    const V3 p1 = add(centre, add(mul(right, sn[k1] * r1), mul(up, cs[k1] * r1)));
                    out.push_back(vert(centre, mid)), out.push_back(vert(p0, edge)), out.push_back(vert(p1, edge));
                }
            };
            static const uint8_t fillMid[4] = {0xcf, 0xcf, 0xcf, 0x10}, fillEdge[4] = {0x40, 0, 0x40, 0xc0};
            static const uint8_t rimMid[4] = {0, 0, 0, 0xff}, rimEdge[4] = {0x80, 0, 0x80, 0xff}, white[4] = {0xff, 0xff, 0xff, 0xff};
            static const uint8_t black[4] = {0, 0, 0, 0xff};
            // (the original draws each blob's three fans in turn; with the depth test the order between blobs only
            // matters where they overlap, as here)
            fill.clear(), rim.clear(), outline.clear();
            fan(fill, c, 0, fillMid, fillEdge);
            fan(rim, sub(c, mul(fwd, 0.1f)), 0.1f, b.flash > 0 ? white : rimMid, b.flash > 0 ? white : rimEdge);
            fan(outline, sub(c, mul(fwd, 0.2f)), 0.3f, black, black);
            agl::WorldTrianglesLate(*L, "", fill.data(), int(fill.size()), true);
            agl::WorldTrianglesLate(*L, "", rim.data(), int(rim.size()), true);
            agl::WorldTrianglesLate(*L, "", outline.data(), int(outline.size()), false);
        }
    }
}

void spawnSlot(WaveRun& r, WaveRun::Slot& s) {
    const SpawnDef& S = g.waves[size_t(r.wave)].spawns[size_t(s.spawn)];
    Mat4 at;
    if (!world::Current().PointWorld(S.point, &at)) {
        // (some stages' waves name points their scenes do not have: E's Spawn_Wave04_EnemyA2 ...; the original's
        // FUN_002dd560 skips those slots too)
        static std::set<std::string> told;
        if (told.insert(g.level + S.point).second) ape::Log("alterego: no spawn point %s", S.point.c_str());
        return;
    }
    V3 p = posOf(at);
    V3 fwd = norm(V3{at.at(0, 2), at.at(1, 2), 0});
    if (len(fwd) < 0.5f) fwd = {-1, 0, 0};
    const world::EntityDef* d = defOf(S.entity);
    Actor* a = spawnActor(Kind::Enemy, S.entity, p, fwd);
    if (!a) return;
    // FUN_002dd560 copies all three axes of the spawn point into the entity.
    // Wall cannons use that mounted pose as the base for the gun's aim.
    if (a->cannonMuzzle) world::Current().SetTransform(*entityOf(*a), at);
    a->wave = r.wave, a->spawnIndex = s.spawn;
    if (S.motion == "spline" && !S.spline.empty()) {
        a->onSpline = true, a->spline = S.spline, a->splineT = 0;
        a->speed = S.speedMin + (S.speedMax - S.speedMin) * rnd01();
        const Spline& sp = splineNamed(S.spline);
        if (sp.ok()) a->pos = sp.at(0), a->fwd = sp.tangent(0);
    } else if (P().a) {
        // FreeMove (the cannons): in place, turned to the player within the gun's range
        a->baseFwd = fwd;
    }
    if (d) {
        a->nav = startOn(*a, attr(d->node, "NavigationScript"));
        a->attack = startOn(*a, attr(d->node, "AttackScript"));
    }
    s.actor = a->entity;
    ape::TraceCall("AE_Spawn", "%s %s @%d", S.entity.c_str(), S.point.c_str(), ape::Frame());
}
void updateWaves(float dt) {
    // the waves the camera passed this frame (vf24: last t < pos <= t)
    if (!g.rewinding)
        for (size_t i = 0; i < g.waves.size(); ++i) {
            WaveDef& W = g.waves[i];
            if (W.started || W.pos < 0) continue;
            if (W.pos <= g.camT && (g.camLastT < 0 || W.pos >= g.camLastT - 1e-6f || W.pos <= 1e-4f)) startWave(i);
        }
    for (WaveRun& r : g.running) {
        r.time += dt;
        for (WaveRun::Slot& s : r.slots)
            if (!s.done && r.time >= s.time) {
                s.done = true;
                spawnSlot(r, s);
            }
    }
    // a wave whose slots are all out and whose enemies are gone ends
    g.running.erase(std::remove_if(g.running.begin(), g.running.end(),
                                   [](const WaveRun& r) {
                                       for (const WaveRun::Slot& s : r.slots) {
                                           if (!s.done) return false;
                                           if (actorOfEntity(s.actor)) return false;
                                       }
                                       return true;
                                   }),
                    g.running.end());
    // the respawn points' on-screen span (C8e1ac8::vf24 state 2 -> FUN_002de528, in the Respawns' order, stopping at
    // the first that counts as shown: on the screen, or passed and the camera within its span)
    for (RespawnPt& rp : g.respawns) {
        if (!rp.found) continue;
        if (!rp.passed) {
            if (onScreen(rp.pos)) {
                if (rp.firstSeen == -1) rp.firstSeen = g.camT;
                if (rp.lastSeen < g.camT) rp.lastSeen = g.camT;
                break;
            }
            if (rp.lastSeen > 0 && rp.lastSeen < g.camT) rp.passed = true;
        } else if (rp.firstSeen <= g.camT && g.camT <= rp.lastSeen) {
            break;
        }
    }
}

// ---------------------------------------------------------------- the stage
void clearStage() {
    g.introCam = IntroCam{};
    g.cameraShakes.clear();
    g.scorePopups.Clear();
    g_oneShots.clear();
    for (auto& a : g.actors) a->nav = a->attack = nullptr;
    g.actors.clear();
    g.players.assign(1, Player{});
    g.cur = 0;
    g.running.clear();
    g.blobGroups.clear();
    g.goals.clear();
    g.triggers.clear();
    stopLaserPoints();
    lasersClear();
    g_splines.clear();
#if BENTLEY_PHYSICS
    g.world.reset();
#endif
}
bool loadLevel(const std::string& levelName) {
    snd::SoundMgr_SetCulling(true);   // (the minigames: 3D sounds past their cut-off stop, PTR_DAT_00d059dc)
    snd::SoundMgr_StopLevelSounds();  // (the level before's sounds end with it)
    ape::ApeLevelDef* def = ape::ApeLevelDef_Find(ape::HashName(levelName));
    if (!def) return ape::Log("alterego: no level %s", levelName.c_str()), false;
    clearStage();
    g_arcade.Reset();
    auto& w = world::Current();
    w.Unload();
    ape::TraceCall("World_EnterLevel", "%s", levelName.c_str());
    ape::ApeLevelDef_LoadLevelXml(*def);
    g.apeLevel = ape::ApeLevel{};
    snd::SoundMgr_Pause(true);
    if (!ape::ApeLevel_Load(*def, g.apeLevel)) return false;
    g.xmbs = Level_LoadXmbs(g.apeLevel);
    Director_Clear();
    Director_Load(g.xmbs);
    // (the HUD prefabs' text frames live in GUI_InGame's scene: loaded before the HUDs bind them)
    if (!gui::GuiSys_Find("InGame") && !gui::GuiSys_LoadScene("InGame")) ape::Log("alterego: no InGame GUI scene");
    g_hud3d = Hud3DState{};
    // (the last level's HUDs point into its XMBs, freed above, and Hud_Load keeps a HUD whose name is already there:
    // stage -> stage read the old stage's freed nodes: a crash in the HUD layer's build on Hud_Show, hp-leaks' replayed
    // autoplay; as System Cracker's and Spark Runner's loadLevel)
    Hud_Clear();
    FreezeScreen_Clear();
    Hud_Load(g.xmbs);
    std::string error;
    if (!w.Load(g.apeLevel, g.xmbs, &error)) return ape::Log("alterego: %s: %s", levelName.c_str(), error.c_str()), false;
    world::Actions_Install();
    Director_SetActionHandler([](Director& d, const ape::XmbNode& a) { return Action(d, a) || world::Actions_Run(d, a); });
    g.level = levelName;
    for (Resource& r : resources(g.apeLevel, "SBK")) snd::SoundMgr_LoadBankData(r.path, std::move(r.data));
    snd::SoundMgr_Pause(false);
    snd::SoundMgr_SetSoundZone("AlterEgo");
    // the Mechanic and the shooter camera: the level camera (Camera_00N)'s rotation, the spline (FUN_000c9f50: the
    // camera's depth relative to the spline instance kept, x / y zeroed)
    parseMechanic();
    const agl::Level* L = w.Render();
    const agl::CameraState* c = L->camera(g.camName);
    if (!c && !L->cameras.empty()) c = &L->cameras.front();
    g.camRot = c ? c->world : Mat4{};
    g.camRot.at(0, 3) = g.camRot.at(1, 3) = g.camRot.at(2, 3) = 0;
    g.fov = c ? c->fovY : 55;
    g.cam = loadSpline(g.splineName);
    g.camDepth = 0;
    if (c) {
        const V3 cp = posOf(c->world);
        if (const hp::Instance* si = w.Instance(g.splineName)) g.camDepth = cp[2] - posOf(w.InstanceWorld(*si))[2];
        else g.camDepth = cp[2];
        w.SetStaticCamera(c->world, c->fovY);
        g.camPos = cp;
    }
    g.camSpeed = g.speedMax;
    parseMechanic();   // (again: the waves' places need the camera spline)
    ape::TraceCall("AE_Camera", "%s fov %.2f spline %s length %.1f points %zu depth %.2f", g.camName.c_str(), g.fov, g.splineName.c_str(), g.cam.length,
                   g.cam.pts.size(), g.camDepth);
    if (std::getenv("BENTLEY_AE_DEBUG")) {
        const hp::Level& S = w.Scene();
        if (const hp::Instance* si = w.Instance(g.splineName)) {
            const auto pts = S.splinePoints.find(si->defHash);
            if (pts != S.splinePoints.end())
                for (size_t i = 0; i < pts->second.size() && i < 8; ++i) {
                    const auto& q = pts->second[i];
                    ape::Log("spline %zu: p (%.2f %.2f %.2f) c1 (%.2f %.2f %.2f) c2 (%.2f %.2f %.2f)", i, q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7], q[8]);
                }
        }
        if (c) {
            const Mat4& m = c->world;
            ape::Log("camera %s: x (%.2f %.2f %.2f) y (%.2f %.2f %.2f) z (%.2f %.2f %.2f) p (%.2f %.2f %.2f)", g.camName.c_str(), m.at(0, 0), m.at(1, 0), m.at(2, 0),
                     m.at(0, 1), m.at(1, 1), m.at(2, 1), m.at(0, 2), m.at(1, 2), m.at(2, 2), m.at(0, 3), m.at(1, 3), m.at(2, 3));
        }
    }
    return true;
}

// the level's iProps (flag 0x400 INST_*): the bits, mega bits, bombs, health, masks (pickups), the MetaBlobs, the
// bomb blocks, the point boxes, the logic switches (solid, shootable), the CPU boss
// the level's entity definitions by their geometry (objInstName / objDefName)
std::map<uint32_t, const world::EntityDef*> entityDefsByGeom() {
    world::World& w = world::Current();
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
    return byGeom;
}

// an actor's kind from its definition, as the original's factories and components make it: the class (ItemCollect a
// pickup, AlterEgoEnemy an enemy), the AI component's Type (AECPUBoss1: C8d30b0, the CPU boss), a Switch component
// (C8e1d18, the logic switches), DamageTypes Bomb (bomb damage only: the bomb blocks), the point box's per-hit interval
// (h_c7348451: AwardScore per hit, never broken), a breakable Item (HealthMax: the MetaBlobs); else a prop
Kind kindOfDef(const world::EntityDef& d) {
    const ape::XmbNode n = d.node;
    if (n.NameHash() == ape::HashName("ItemCollect")) return Kind::Pickup;
    if (n.NameHash() == ape::HashName("AlterEgoEnemy")) return Kind::Enemy;
    for (const ape::XmbNode& c : componentsOf(d)) {
        if (ape::HashName(attr(c, "Type")) == ape::HashName("AECPUBoss1")) return Kind::Boss;
        if (c.NameHash() == ape::HashName("Switch")) return Kind::Switch;
    }
    if (const ape::XmbNode dt = n.FirstChild("DamageTypes"); dt && battr(dt, "Bomb", false)) return Kind::BombBlock;
    float interval = 0;
    if (n.GetFloat(0xc7348451u, &interval, 0) == 0 && interval > 0) return Kind::PointBox;   // (0: found)
    float health = 0;
    if (n.NameHash() == ape::HashName("Item") && n.GetFloat(ape::HashName("HealthMax"), &health, 0) == 0) return Kind::Blob;
    return Kind::Prop;
}

void adoptProps() {
#if BENTLEY_PHYSICS
    g_movers.clear();
#endif
    world::World& w = world::Current();
    const hp::Level& S = w.Scene();
    const std::map<uint32_t, const world::EntityDef*> byGeom = entityDefsByGeom();
    int n = 0;
    for (const hp::Instance& in : S.instances) {
        // (a placed level instance, flag 0x01, at the top of its tree, whose geometry an entity definition names:
        // the instance's own definition, as the stage's entities are made; no instance-name test)
        if (in.kind != "GINS" || in.parent >= 0 || !(in.flags & 0x01)) continue;
        const auto it = byGeom.find(in.defHash);
        const world::EntityDef* d = it == byGeom.end() ? nullptr : it->second;
        if (!d) continue;
        const Kind k = kindOfDef(*d);
        const std::string& dn = d->name;
        if (k == Kind::Prop) {
            const ape::XmbNode part = d->node.FirstChild("ColPart");
            bool partKeyframed = false;
            if (part) part.GetBool(ape::HashName("IsKeyframed"), &partKeyframed, false);
            if (!partKeyframed) {
                // C8d6908::vf10 starts a placed prop's lifetime (the warp pools' attached Vortex loop)
                if (!d->lifetime.empty()) w.Adopt(in.name, dn);
                if (std::getenv("BENTLEY_AE_PHYSDEBUG")) ape::Log("prop %s %s lifetime %d", in.name.c_str(), dn.c_str(), int(!d->lifetime.empty()));
                continue;
            }
            // (a prop with a keyframed ColPart: the HackPack blocks)
            bool clone = false;
            const bool keyframed = partKeyframed;
            d->node.GetBool(ape::HashName("CloneInstDef"), &clone, false);
            const int ri = w.RenderInstance(in.nameHash);
            const Mat4 at = w.InstanceWorld(in);
            Mat4 first;
            const bool moves = w.Render() && (clone && keyframed ? agl::AdoptProceduralMotion(*w.Render(), ri, first)
                                                               : agl::ProceduralMotion(*w.Render(), ri, first));
#if BENTLEY_PHYSICS
            const std::string col = attr(part ? part : d->node, "colObjName");
            const auto cs = g.colShapes.find(col);
            if (g.world && cs != g.colShapes.end()) {
                bphys::BodyCinfo b = cs->second;
                b.name = in.name;
                b.motion = moves ? bphys::MotionType::Keyframed : bphys::MotionType::Fixed;
                b.quality = moves ? bphys::Quality::Keyframed : bphys::Quality::Fixed;
                b.mass = 0;
                const Mat4 pose = moves ? at * first : at;
                b.position = {pose.at(0, 3), pose.at(1, 3), pose.at(2, 3)};
                b.rotation = quatOf(pose);
                const bphys::BodyId id = g.world->addBody(b);
                if (moves) g_movers.push_back({id, ri, at});
                if (std::getenv("BENTLEY_AE_PHYSDEBUG")) ape::Log("hackpack %s moves %d", in.name.c_str(), moves ? 1 : 0);
                ++g.fixedBodies;
                if (std::getenv("BENTLEY_AE_PHYSDEBUG"))
                    if (const bphys::Body* bd = g.world->body(id)) {
                        const bphys::Aabb bb = bd->shape->aabb(bd->xf, 0);
                        ape::Log("hackpack %s filter %08x box (%.2f %.2f %.2f)-(%.2f %.2f %.2f) anim %08x flags %08x parent %d", in.name.c_str(), b.collisionFilterInfo, bb.lo.x,
                                 bb.lo.y, bb.lo.z, bb.hi.x, bb.hi.y, bb.hi.z, in.animHash, in.flags, in.parent);
                    }
            }
#endif
            continue;
        }
        // (the boss: spawned from its def at the instance's place, the level's copy hidden: an adopted instance has
        // no skeleton, so no clips (Idle, ChargeUp, the pans) and no "Beam" node for its eye and beam)
        world::Entity* e = nullptr;
        if (k == Kind::Boss) {
            e = w.Spawn(dn, w.InstanceWorld(in), in.name);
            if (e && e->skeleton) w.SetInstanceTreeVisible(in.name, false);
            else if (e) w.Remove(e->id), e = nullptr;
        }
        if (!e) e = w.Adopt(in.name, dn);
        if (!e) continue;
        ++n;
        auto a = std::make_unique<Actor>();
        a->kind = k, a->entity = e->id, a->name = in.name, a->def = dn;
        a->pos = posOf(e->base), a->home = a->pos;
        a->fwd = norm(V3{e->base.at(0, 2), e->base.at(1, 2), e->base.at(2, 2)});
        readDef(*a, *d);
        actorBody(*a);
        if (k == Kind::Switch) {
            a->switchScript = attr(d->node, "h_7973efa5");
            startSwitch(*a);
        }
        if (k == Kind::Boss) {
            a->bossBombScale = fattr(d->node, "h_825857b0", 1.0f);
            bossAnim(*a, "Idle");
            // CompAI_CPUBoss: this level's pattern
            for (const ape::XmbNode& c : componentsOf(*d))
                for (ape::XmbNode pt = c.FirstChild("Pattern"); pt; pt = pt.NextSibling("Pattern"))
                    if (attr(pt, "Level") == g.level)
                        for (ape::XmbNode st = pt.FirstChild("state"); st; st = st.NextSibling("state")) a->pattern.push_back(attr(st, "Name"));
            ape::TraceCall("AE_Boss", "%s pattern %zu", in.name.c_str(), a->pattern.size());
        }
        // the challenges' totals (vf5c: the stage's AlterEgoBit / masks / ... counted at the start)
        if (k == Kind::Pickup) {
            if (a->scoring) ++g.totals[dn];   // (counted by def name as the collects are, FUN_0012b310)
            for (const std::string& c : a->classes) ++g.totals[c];
        }
        if (dn == "EgoBombBlock") ++g.totals["EgoBombBlock"];
        g.actors.push_back(std::move(a));
    }
    ape::Log("alterego: %d iProps adopted (bits %d, masks %d)", n, g.totals["AlterEgoBit"], g.totals["Masks"]);
}

void spawnStageSwitches() {
    world::World& w = world::Current();
    std::map<uint32_t, std::string> switchScripts;
    for (const LevelXmb& x : g.xmbs) {
        if (std::memcmp(x.kind, "ENTF", 4) != 0) continue;
        const ape::XmbNode entities = x.doc->FindRoot("ENTITIES");
        for (ape::XmbNode list = entities.FirstChild("instances"); list; list = list.NextSibling("instances"))
            for (ape::XmbNode instance = list.FirstChild(); instance; instance = instance.NextSibling()) {
                const std::string script = attr(instance, "h_7973efa5");
                if (!script.empty()) switchScripts.emplace(ape::HashName(attr(instance, "Name")), script);
            }
    }
    for (const LevelXmb& x : g.xmbs) {
        if (std::memcmp(x.kind, "GMTF", 4) != 0) continue;
        const ape::XmbNode gameplay = x.doc->FindRoot("GAMEPLAY");
        for (ape::XmbNode node = gameplay.FirstChild("node"); node; node = node.NextSibling("node")) {
            const std::string defName = attr(node, "EntityDefName");
            const world::EntityDef* spawned = attr(node, "Type") == "Sly_EntitySpawner" ? defOf(defName) : nullptr;
            if (!spawned || kindOfDef(*spawned) != Kind::Switch) continue;   // (the spawners of logic switches)
            for (ape::XmbNode entry = node.FirstChild("association"); entry; entry = entry.NextSibling("association")) {
                const std::string name = attr(entry, "Value");
                Mat4 at;
                if (!w.PointWorld(name, &at)) continue;
                Actor* actor = spawnActor(Kind::Switch, defName, posOf(at), {0, 0, 1}, name);
                if (!actor) continue;
                if (const auto script = switchScripts.find(ape::HashName(name)); script != switchScripts.end())
                    actor->switchScript = script->second;
                if (world::Entity* e = entityOf(*actor)) w.SetTransform(*e, at);
                startSwitch(*actor);
                actorBody(*actor);
                ape::TraceCall("AE_SwitchSpawn", "%s %s", name.c_str(), actor->switchScript.c_str());
            }
        }
    }
}

void expandStagePrefabs() {
    // The circuit board layers are prefab instances. The iProps are placed by adoptProps.
    const auto byGeom = entityDefsByGeom();
    world::Current().ExpandPrefabs(true, [&](const hp::Instance& in) {
        return !byGeom.count(in.defHash);
    });
}

V3 stagePlayerSpawn() {
    Mat4 at;
    if (world::Current().PointWorld("Spawn_Player_Default", &at) ||
        (!g.respawns.empty() && world::Current().PointWorld(g.respawns[0].name, &at))) return posOf(at);
    return {};
}

bool loadResultsLevel() {
    if (!loadLevel(g_arcade.games[size_t(g.gameIndex)].level)) return false;
    expandStagePrefabs();
    g.totals.clear();
    adoptProps();
    const V3 spawn = stagePlayerSpawn();
    g.planeZ = spawn[2];
    // The shooter camera advances at 5 m/s from the closest spline point (FUN_000c95e8).
    // C8e1ac8::vf24 leaves it running for two setup steps, the first 30 steps in state 1
    // (the 0.5-second gate), and the transition step. State 9 then sets its speed to zero.
    constexpr float runInTime = 33.0f / 59.94f;
    g.camT = g.cam.length > 0 ? std::min(1.0f, g.cam.closest(spawn) + runInTime * 5.0f / g.cam.length) : 0.0f;
    cameraPlace();
    spawnPlayer(spawn);
    return true;
}

void beginIntro();
void startStage(int gameIndex) {
    g.gameIndex = gameIndex;
    // (a mission, -1: its level, outside the arcade)
    const std::string stageLevel = gameIndex < 0 ? g.missionLevel : g_arcade.games[size_t(gameIndex)].level;
    if (gameIndex >= 0) g_arcade.game = gameIndex;
    g_arcade.SetMenu(arcade::Menu::None);
    g_arcade.HideMenu();
    g_arcade.ClearPrompts();
    setMode(Mode::Loading);
    if (!loadLevel(stageLevel)) {
        if (gameIndex < 0) {
            g.missionState = 2;
            return;
        }
        if (loadLevel("AlterEgoA")) g_arcade.SetMenu(arcade::Menu::Grid), setMode(Mode::Menu);
        return;
    }
    g.score = 0, g.time = 0, g.deaths = 0, g.won = false;
    g.powTime = 0, g.played = false;
    g.collected.clear(), g.totals.clear();
    g.message.clear();
    g.multTarget = g.mult = 1;
    g.rewinding = false, g.rampTime = 0;
    g.planeZ = 0;
    loadPhysics();
    expandStagePrefabs();
    adoptProps();
    spawnStageSwitches();
    parseLasers();
    if (std::getenv("BENTLEY_AE_DEBUG"))
        for (const std::string& n : world::Current().Anims().Names())
            ape::Log("alterego: clip %s", n.c_str());

    loadGoals();
    // the player at Spawn_Player_Default (AlterEgoBegin's SetPosition), the camera at its closest spline point
    V3 spawn = stagePlayerSpawn();
    g.planeZ = spawn[2];
    // (tests: BENTLEY_AE_START=<respawn point> starts the stage there, the waves before it skipped)
    if (const char* st = std::getenv("BENTLEY_AE_START"))
        for (const RespawnPt& r : g.respawns)
            if (r.name == st) {
                spawn = {r.pos[0], r.pos[1], g.planeZ};
                for (WaveDef& W : g.waves)
                    if (W.pos >= 0 && W.pos < r.t) W.started = true;
                ape::TraceCall("AE_TestStart", "%s t %.4f", st, r.t);
            }
    g.camT = g.cam.ok() ? g.cam.closest(spawn) : 0;
    // the original's camera is 3.34 m further on when the play starts (RPCS3 ae1ae: progress 0.01124 already at the
    // challenges menu with Bentley at Spawn_Player_Default (-14, 0), where ours is 0.0003 on the same 296.8 m spline;
    // constant through the menu and the intro, then 0.01209 at the first play frame): 0.67 s of the camera's 5 m/s
    // between the stage's load (vf5c sets the closest point's progress) and the menu stopping it. Started there.
    if (g.cam.ok() && !std::getenv("BENTLEY_AE_START")) g.camT = std::min(1.0f, g.camT + 3.34f / std::max(1.0f, g.cam.length));
    g.camLastT = -1;
    cameraPlace();
    // the players: one per LevelParams <Player playerControllableDefName> (FUN_00487690: each slot's controllable from
    // that definition, Player%02d_Controllable); the Multi levels: AlterEgo_Bentley and AlterEgo_BentleyBlue, both at the
    // spawn (AlterEgoBeginMulti puts both at Spawn_Player_Default; RPCS3 ae06m2: both at x -7.74 when the play starts)
    {
        std::vector<std::string> defs;
        size_t slots = 1;
        for (const LevelXmb& x : g.xmbs)
            if (std::memcmp(x.kind, "LVLF", 4) == 0)
                if (const ape::XmbNode lp = x.doc->Root(0)) {
                    for (ape::XmbNode n = lp.FirstChild("Player"); n; n = n.NextSibling("Player")) defs.push_back(attr(n, "playerControllableDefName"));
                    slots = std::max(slots, LevelPlayerSlots(lp));
                }
        if (defs.size() > slots) defs.resize(slots);
        if (defs.empty()) defs.emplace_back();
        g.players.resize(defs.size());
        for (size_t i = 0; i < defs.size(); ++i) g.players[i].def = defs[i], g.players[i].port = int(i);
        if (defs.size() > 1) ape::TraceCall("AE_Players", "%zu %s %s @%d", defs.size(), defs[0].c_str(), defs[1].c_str(), ape::Frame());
    }
    for (size_t i = 0; i < g.players.size(); ++i) {
        ForPlayer scope(i);
        spawnPlayer(spawn);
        if (P().a) {
            P().a->fireRate = std::max(1.0f, P().a->fireRate);
            P().speed = g.maxCharSpeed;
            // (vf14 state 3 / 5: the Hackpack's FUN_00120580(1), one Logic Bomb; Sly 4's mechanic starts with none:
            // FUN_0016b5f0(this, 0) in its start FUN_0016bf00 and states 3 / 5 (FUN_00170e90), RPCS3 ae01move has
            // no bomb icon under Bentley's meter; a Bomb pickup adds them, FUN_00483070)
            P().bombs = startBombs();
        }
    }
    // the start: StartLevel (the music, the computer's voice), the level's own (h_040da3ad), AlterEgoBegin
    Director_Start("StartLevel");
    for (const LevelXmb& x : g.xmbs)
        if (std::memcmp(x.kind, "LVLF", 4) == 0)
            if (const ape::XmbNode lp = x.doc->Root(0))
                if (!attr(lp, "h_040da3ad").empty()) Director_Start(attr(lp, "h_040da3ad"));
    // the mechanic's state 0 -> 1 (Sly 4 FUN_003f4198, the Hackpack's FUN_002e2ad0): state 1 waits 0.5 s of its own time
    // (DAT_003f4184 / DAT_002e2ab8), then an arcade level opens its menu (the Hackpack's challenges grid: our Menu
    // mode before startStage), else AlterEgoBegin runs (camera progress under 0.05) or the play starts at once (a
    // later checkpoint). A mission takes that path (RPCS3 ae01i / ae01die: the play 5.1 s into the
    // level timer, AlterEgoBegin's 4.5 s after the wait); the Hackpack's stages come from the menu, which starts
    // the intro at once (FUN_002e2ad0 state 9 -> 0x10)
    if (g.mission) setMode(Mode::Start);
    else beginIntro();
    // (a mission's part may start at a later goal: a jump into it)
    const size_t startGoal = g.mission && mission::Current() ? std::min(mission::Current()->first, g.goals.size()) : 0;
    activateGoal(startGoal);
    if (startGoal < g.goals.size() && g.goals[startGoal].scoreType == "custom") completeGoal();
}

// AlterEgoBegin (one player) / AlterEgoBeginMulti (GameApp's second controllable, +0x21cf8: the Multi levels), the
// players' state 0x11 (FUN_003f4198 / FUN_002e2ad0)
// vf14 state 4 -> 5: no respawn point yet: Bentley at the screen's middle (RPCS3 ae1ae: the screen target 0.5 / 0.5 at
// the first frame of state 6, x -8.47 with the camera at 0.0121) (both Bentleys of a Multi level there: RPCS3 ae06m2,
// both at x -7.74 at the play's first frame)
void startPlayAtScreenMiddle() {
    for (size_t i = 0; i < g.players.size(); ++i) {
        ForPlayer scope(i);
        P().screen = {0.5f, 0.5f, 0};
        if (P().a) {
            P().a->pos = fromScreen(0.5f, 0.5f);
            playerBodyPlace(P().a->pos);
            placeActor(*P().a);
        }
    }
    setMode(Mode::Play);
}

void beginIntro() {
    g.introDone = false;
    g.introShotPending = false;
    g.introAnimLeft = 0, g.introAnimNext.clear();
    setMode(Mode::Intro);   // (before the script: its actions at time 0 see the intro)
    g.introScript = Director_Start(g.players.size() > 1 && g.players[1].a ? "AlterEgoBeginMulti" : "AlterEgoBegin") != nullptr;
}

// the health dish's HUD: the mechanic's start (Sly 4 FUN_00173390, the play state) shows "AlterEgo_Bentley2P" (the
// two-headed red / blue dish, Levels/UI/Meters/BenRambo2P) while the game has two player slots (GameApp +0x1d == 2),
// else "AlterEgo_Bentley"; the POW meter is "AlterEgo_BentleyPOW" either way (FUN_00369cac: "%sPOW" of the first name)
const char* healthHud() { return multiPlayer() && Hud_Find("AlterEgo_Bentley2P") ? "AlterEgo_Bentley2P" : "AlterEgo_Bentley"; }

void hud3dHide(bool immediate = false) {
    if (!g_hud3d.shown) return;
    for (const char* name : {healthHud(), "AlterEgo_BentleyPOW", "PointCounter", "CPU", "AlterEgoLevelUp"}) {
        Hud_Hide(name);
        if (immediate) world::Hud3D_HideNow(name);
    }
    g_hud3d = Hud3DState{};
}

void winStage() {
    if (g.won) return;
    g.won = true;
    arcade::RunStats run;
    run.won = true;
    run.score = g.score;
    run.time = g.time;
    run.health = P().a ? P().a->health : 0;
    run.maxHealth = P().a ? P().a->maxHealth : 100;
    run.collected = g.collected;
    run.collected["PowerLevelComplete"] = P().level;   // (vf24 at the win: FUN_002c95fc(level, PowerLevelComplete))
    run.collected["BombComplete"] = P().bombs;
    run.totals = g.totals;
    if (size_t(g.gameIndex) < g_arcade.games.size()) g_arcade.Win(g.gameIndex, run);
    ape::TraceCall("AE_Win", "%s score %d final %d time %.2f level %d bombs %d kills %d bits %x @%d", g.level.c_str(), g.score, g_arcade.finalScore, g.time,
                   P().level, P().bombs, P().kills, g_arcade.resultsBits, ape::Frame());
    // FUN_0028df34 clears the live HUD's visibility at the Victory transition.
    hud3dHide(true);
    // the GoalSet's CutsceneComplete: AlterEgoWin (Bentley's Victory, after 1 s the freeze screen HACK COMPLETE with
    // Bentley as its FreezeEntity: game/freezescreen.h); the current goal's, else (the debug menu's win from an earlier
    // goal) the last goal's that has one
    g.winResults = false;
    g.winFreezeEnded = FreezeScreen_Ended();
    g.winFreezeEndedAt = -1.0f;
    const Goal* winGoal = g.goal < g.goals.size() && !g.goals[g.goal].setComplete.empty() ? &g.goals[g.goal] : nullptr;
    for (size_t i = g.goals.size(); !winGoal && i-- > 0;)
        if (!g.goals[i].setComplete.empty()) winGoal = &g.goals[i];
    if (winGoal)
        for (const std::string& name : winGoal->setComplete) Director_Start(name);
    setMode(Mode::Win);
}

// the death (all players' health at 0: vf24 FUN_002e2a50 -> the job's fail); ours as System Cracker's: the hacking
// wipe, then the stage from the last respawn point with a new Bentley (level 0, one bomb)
// Sly 4's mechanic asks GameApp for its level state 5 instead (RPCS3 ae01die, Alter Ego01 with Bentley's health
// poked to 0: layer-1 states 5 -> 6 -> 1 -> 2, a new controllable at the level's start (its first goal has no
// checkPoint), the HUD gone at once, the grey-out, the DeathWipe, the intro again): a mission hands it to the guest
// (mission::kLost), which loads the level again at the job's checkpoint
void deathStart() {
    if (g.mode == Mode::Dead) return;
    g.rewindPlayer = g.cur;
    ++g.deaths;
    ape::TraceCall("AE_Death", "@%d", ape::Frame());
    playAnim("Death", false);
    setMode(Mode::Dead);
    if (g.mission && g.missionState == 0) {
        ape::TraceCall("AE_MissionLost", "%s @%d", g.level.c_str(), ape::Frame());
        g.missionState = mission::kLost;
        hud3dHide(true);
    }
}
// the respawn (vf18c state 3 -> FUN_002e0db8): the camera rewinds to the nearest respawn point at least 10 m behind
// (0.8 of its last on-screen progress + 0.2 of its first), Bentley appears there
int pickRespawn() {
    // FUN_002e0db8: among the points shown before (lastSeen > -1, behind the camera's progress) the one whose last
    // camera place is the nearest beyond 10 m (x / y on the camera spline, z left out); none: the first point
    int best = g.respawns.empty() ? -1 : 0;
    float bestD = 100000.0f;
    const V3 c = g.cam.at(g.camT);
    for (size_t i = 0; i < g.respawns.size(); ++i) {
        const RespawnPt& r = g.respawns[i];
        if (!(r.lastSeen < g.camT && -1.0f < r.lastSeen)) continue;
        const V3 q = g.cam.at(r.lastSeen);
        const float d = std::sqrt((q[0] - c[0]) * (q[0] - c[0]) + (q[1] - c[1]) * (q[1] - c[1]));
        if (10.0f < d && d < bestD) bestD = d, best = int(i);
    }
    return best;
}
void beginRewind() {
    g.respawnAt = pickRespawn();
    if (g.respawnAt >= 0) {
        const RespawnPt& r = g.respawns[size_t(g.respawnAt)];
        g.rewindTo = std::min(g.camT, std::max(0.0f, r.lastSeen * 0.8f + r.firstSeen * 0.2f));
        g.rewinding = g.rewindTo < g.camT;
    }
    // the enemies and their shots go
    for (auto& a : g.actors)
        if (!a->dead && (a->kind == Kind::EnemyShot || (a->kind == Kind::Enemy && a->wave >= 0))) removeActor(*a);
    for (const Player& pl : g.players)
        if (pl.a)
            if (world::Entity* e = entityOf(*pl.a)) world::Current().SetVisible(*e, false);
    ape::TraceCall("AE_Rewind", "%s to %.4f from %.4f @%d", g.respawnAt >= 0 ? g.respawns[size_t(g.respawnAt)].name.c_str() : "-", g.rewindTo, g.camT,
                   ape::Frame());
}
void updateTriggers() {
    for (size_t i = 0; i < g.players.size(); ++i) {
        ForPlayer scope(i);
        updatePlayerTriggers();
    }
}
void respawnHere(bool fresh) {
    V3 at = g.respawnAt >= 0 ? g.respawns[size_t(g.respawnAt)].pos : (P().a ? P().a->pos : V3{0, 0, 0});
    at[2] = g.planeZ;
    // (vf14 state 4: the respawn point's screen position, within the screen's bounds)
    float sx = 0.5f, sy = 0.5f;
    if (!toScreen(at, &sx, &sy) || sx < g.offMin || sx > g.offMax || sy < g.offMin || sy > g.offMax)
        at = fromScreen(std::clamp(sx, 0.2f, 0.8f), std::clamp(sy, 0.2f, 0.8f));
    // (waves after the respawn point start again)
    for (WaveDef& W : g.waves)
        if (W.pos > g.camT) W.started = false;
    g.running.clear();
    g.camLastT = g.camT;
    // (every player at the point; the one whose death started it fresh)
    for (size_t i = 0; i < g.players.size(); ++i) {
        ForPlayer scope(i);
        if (fresh && i == g.rewindPlayer && P().a) {
            while (P().level > 0) levelDown(false);
            P().bits = 0;
            P().bombs = startBombs();
            P().a->health = P().a->maxHealth;
            P().anim.clear();
        }
        spawnPlayer(at);
        P().invuln = 2.0f;
    }
    g.rewindPlayer = 0;
    setMode(Mode::Play);
}

// ---------------------------------------------------------------- autoplay (tests)
// BENTLEY_AE_AUTOPLAY=1: Bentley follows the camera (the screen's middle, dodging nothing), fires at the nearest
// enemy on the screen, and the stage's goal triggers are put on his path once the camera reached them, so every
// stage runs end to end (the waves, the boss: its health drained by the shots, the win)
void autoplayInput(Input& in) {
    static const bool on = std::getenv("BENTLEY_AE_AUTOPLAY") != nullptr;
    if ((!on && !dbg::Autoplay()) || !P().a) return;
    const V3 me = P().a->pos;
    const V3 ahead = g.cam.ok() ? g.cam.tangent(g.camT) : V3{1, 0, 0};
    // what blocks the way first (a blob / bomb block in front, within 2.5 m of the path), else the nearest enemy
    Actor* best = nullptr;
    float bd = 1e9f;
    for (auto& up : g.actors) {
        Actor& e = *up;
        if (e.dead || e.dying >= 0 || e.blobPopped || (e.kind != Kind::Blob && e.kind != Kind::BombBlock)) continue;
        const V3 d = sub(e.pos, me);
        const float along = dot(d, ahead);
        const float side = len(sub(d, mul(ahead, along)));
        if (along < 0 || along > 9 || side > 2.6f) continue;
        if (along < bd) bd = along, best = &e;
    }
    if (best && best->kind == Kind::BombBlock) {
        in.bomb = in.bomb || (P().bombs > 0 && bd < 6);
        best = nullptr;
    }
    if (!best) {
        bd = 1e9f;
        for (auto& up : g.actors) {
            Actor& e = *up;
            if (e.dead || e.dying >= 0 || (e.kind != Kind::Enemy && e.kind != Kind::Boss) || !onScreen(e.pos, -0.02f)) continue;
            const float d = len(sub(e.pos, me));
            if (d < bd) bd = d, best = &e;
        }
    }
    in.mouseAim = false;
    if (std::getenv("BENTLEY_AE_AUTODEBUG") && ape::Frame() % 30 == 0) {
        float bx = -1, by = -1;
        if (best) toScreen(best->pos, &bx, &by);
        ape::Log("autoplay target %s %s (%.1f %.1f) screen (%.2f %.2f)", best ? best->def.c_str() : "-", best ? best->name.c_str() : "",
                 best ? best->pos[0] : 0, best ? best->pos[1] : 0, bx, by);
#if BENTLEY_PHYSICS
        if (g.world) {
            bphys::RayHit h;
            for (float dy : {-1.0f, 0.0f, 1.0f})
                if (g.world->castRay({me[0], me[1] + dy, me[2]}, {me[0] + ahead[0] * 8, me[1] + dy + ahead[1] * 8, me[2]}, h, bphys::GroupFilter::calcFilterInfo(8), P().body, ~0u, propRayBody))
                    if (const bphys::Body* b = g.world->body(h.body)) ape::Log("autoplay body ray %+.0f hits %s at %.2f", dy, b->name.c_str(), h.fraction * 8);
        }
        if (best && g.world) {
            bphys::RayHit h;
            if (g.world->castRay({me[0], me[1], me[2]}, {best->pos[0], best->pos[1], best->pos[2]}, h, 0, P().body, kGameplayRayLayers, propRayBody))
                if (const bphys::Body* b = g.world->body(h.body)) ape::Log("autoplay ray hits %s at %.2f", b->name.c_str(), h.fraction);
        }
#endif
    }
    if (best) {
        const V3 d = norm(sub(best->pos, me));
        in.ax = d[0], in.ay = -d[1];
    } else {
        in.ax = ahead[0], in.ay = -ahead[1];
    }
    in.fire = true;
    // move: the lane ahead with the most room (rays along the camera's way at points across the screen, the way
    // there clear too; blobs count as open once shot), a little behind the screen's middle along the way
    float ax0 = 0.5f, ay0 = 0.5f, ax1 = 0.6f, ay1 = 0.5f;
    const V3 mid = fromScreen(0.5f, 0.5f);
    toScreen(mid, &ax0, &ay0);
    toScreen(add(mid, ahead), &ax1, &ay1);
    float sdx = ax1 - ax0, sdy = ay1 - ay0;
    const float sl = std::hypot(sdx, sdy);
    if (sl > 1e-5f) sdx /= sl, sdy /= sl;
    else sdx = 1, sdy = 0;
    const float base = 0.08f;   // (behind the middle)
    float bestSx = 0.5f - sdx * base, bestSy = 0.5f - sdy * base, bestScore = -1e9f;
    Actor* laneBlob = nullptr;
    for (int li = -9; li <= 9; ++li) {
        const float u = float(li) * 0.05f;
        const float lx = 0.5f - sdx * base - sdy * u, ly = 0.5f - sdy * base + sdx * u;
        if (lx < g.offMin + 0.03f || lx > g.offMax - 0.03f || ly < g.offMin + 0.03f || ly > g.offMax - 0.03f) continue;
        const V3 lane = fromScreen(lx, ly);
        float f = 1;
        Actor* blocker = nullptr;
        const V3 side{-ahead[1], ahead[0], 0};
        // (the way there for Bentley's body (RBRadius 1.1): three rays across its width; straight, else across the
        // screen first and then ahead (round a block in the middle of the corridor: O's HackPack blocks))
        auto bodyRay = [&](V3 a, V3 b, Actor** who) {
            const V3 d = sub(b, a);
            if (len(d) < 0.3f) return false;
            const V3 n = norm(V3{-d[1], d[0], 0});
            float ff = 1;
            for (float o : {0.0f, -1.0f, 1.0f})
                if (rayActor(add(a, mul(n, o)), add(b, mul(n, o)), &ff, who)) return true;
            return false;
        };
        V3 via = lane;
        if (bodyRay(me, lane, &blocker)) {
            // (a wall: round it or not at all; a blob / bomb block: there once it is shot)
            if (!blocker || (blocker->kind != Kind::Blob && blocker->kind != Kind::BombBlock)) {
                const V3 corner = add(me, mul(side, dot(sub(lane, me), side)));
                Actor* w1 = nullptr;
                if (bodyRay(me, corner, &w1) || bodyRay(corner, lane, &w1)) {
                    if (std::getenv("BENTLEY_AE_AUTODEBUG") && ape::Frame() % 60 == 0) {
                        Actor* w2 = nullptr;
                        const bool b1 = bodyRay(me, corner, &w2);
                        ape::Log("lane %.2f blocked: corner (%.1f %.1f) lane (%.1f %.1f) first leg %d", u, corner[0], corner[1], lane[0], lane[1], b1 ? 1 : 0);
                    }
                    continue;
                }
                via = len(sub(corner, me)) > 1.5f ? corner : lane, blocker = nullptr;
            }
        }
        float freeLen = 30;
        Actor* front = nullptr;
        // (the room ahead along the camera's way: 12 m along its tangent here, then 18 m along its tangent 20 m on: where
        // the spline turns (O after Spawn_Player_016) a lane open straight ahead may be a dead end)
        const V3 ahead2 = g.cam.ok() && g.cam.length > 1 ? g.cam.tangent(std::min(1.0f, g.camT + 20.0f / g.cam.length)) : ahead;
        for (float dy : {-0.9f, 0.0f, 0.9f}) {
            const V3 from = add(lane, mul(side, dy));
            const V3 mid = add(from, mul(ahead, 12));
            Actor* w = nullptr;
            float got = 30;
            if (rayActor(from, mid, &f, &w)) got = 12 * f;
            else if (rayActor(mid, add(mid, mul(ahead2, 18)), &f, &w)) got = 12 + 18 * f;
            else w = nullptr;
            if (got < 30) {
                if (w && (w->kind == Kind::Blob || w->kind == Kind::BombBlock)) {
                    front = front ? front : w;
                    freeLen = std::min(freeLen, got + 6.0f);
                } else {
                    freeLen = std::min(freeLen, got);
                }
            }
        }
        float score = freeLen - std::fabs(u) * 6.0f - len(sub(lane, me)) * 0.15f;
        if (blocker) score -= 3;
        if (via[0] != lane[0] || via[1] != lane[1]) score -= 2;
        if (std::getenv("BENTLEY_AE_AUTODEBUG") && ape::Frame() % 60 == 0) {
            ape::Log("lane %.2f (%.2f %.2f) free %.2f score %.2f", u, lx, ly, freeLen, score);
#if BENTLEY_PHYSICS
            bphys::RayHit h;
            if (g.world && g.world->castRay({lane[0], lane[1], lane[2]}, {lane[0] + ahead[0] * 30, lane[1] + ahead[1] * 30, lane[2]},
                                           h, 0, P().body, kGameplayRayLayers))
                if (const bphys::Body* b = g.world->body(h.body)) ape::Log("lane   hits %s at %.2f", b->name.c_str(), h.fraction * 30);
#endif
        }
        if (score > bestScore) {
            bestScore = score, bestSx = lx, bestSy = ly, laneBlob = blocker ? blocker : front;
            float vx, vy;
            if ((via[0] != lane[0] || via[1] != lane[1]) && toScreen(via, &vx, &vy)) bestSx = vx, bestSy = vy;
        }
    }
    // (no lane open (a HackPack block moving across them all): hold here until one opens)
    if (bestScore < -1e8f) bestSx = P().screen[0], bestSy = P().screen[1];
    if (laneBlob && (laneBlob->kind == Kind::Blob)) {
        const V3 d = norm(sub(laneBlob->pos, me));
        in.ax = d[0], in.ay = -d[1];
    }
    // the boss: level with its eye while it can be hurt (only shots at the eye count), off its beam's line while it
    // charges and fires; the aim at the eye
    const Actor* stalledBoss = nullptr;
    auto clearBossShot = [](V3 from, const Actor& boss) {
        float fraction = 1;
        Actor* hit = nullptr;
        return !rayActor(from, boss.eyePos, &fraction, &hit, kShotFilter) || hit == &boss;
    };
    for (auto& up : g.actors) {
        Actor& b = *up;
        if (b.dead || b.dying >= 0 || b.kind != Kind::Boss || b.bstate == 0) continue;
        float ex, ey;
        if (!toScreen(b.eyePos, &ex, &ey) || ex < -0.1f || ex > 1.1f) continue;
        if (!b.binvuln) {
            bestSy = ey;
            if (g.camT >= 0.999f && std::getenv("BENTLEY_AE_AUTOPLAY_ASSIST") &&
                (bestScore < -1e8f || !clearBossShot(me, b))) stalledBoss = &b;
        } else {
            const float up = ey - 0.3f, down = ey + 0.3f;
            bestSy = (up > g.offMin + 0.05f && (P().screen[1] < ey || down > g.offMax - 0.05f)) ? up : down;
        }
        bestSy = std::clamp(bestSy, g.offMin + 0.03f, g.offMax - 0.03f);
        const V3 d = norm(sub(b.eyePos, me));
        in.ax = d[0], in.ay = -d[1];
        break;
    }
    // the bomb blocks (EgoBombBlock: a smart bomb's damage only; O / Q / S wall whole corridors with them): with bombs
    // short, a bomb pickup on the screen that Bentley can reach is fetched first (as a player picks up AlterEgoBomb);
    // a bomb is thrown when bomb blocks are within 12 m (the bomb reaches 20 m), one at a time (not on consecutive
    // frames: the first one would be wasted)
    float sx = 0.5f, sy = 0.5f;
    const bool atEdge = toScreen(me, &sx, &sy) && (sx < 0.08f || sx > 0.92f || sy < 0.08f || sy > 0.92f);
    {
        static int lastBomb = -100000;
        Actor* nearBlock = nullptr;
        float nb = 1e9f;
        bool blocksAhead = false;
        for (auto& up : g.actors) {
            const Actor& e = *up;
            if (e.dead || e.dying >= 0 || e.kind != Kind::BombBlock) continue;
            const float d = len(sub(e.pos, me));
            if (d < nb) nb = d, nearBlock = up.get();
            if (d < 40 && onScreen(e.pos, -0.05f)) blocksAhead = true;
        }
        if (blocksAhead && P().bombs < 3) {
            Actor* pick = nullptr;
            float pd = 1e9f;
            for (auto& up : g.actors) {
                Actor& e = *up;
                if (e.dead || e.dying >= 0 || e.kind != Kind::Pickup || e.collectType != "bomb" || !onScreen(e.pos, 0.04f)) continue;
                const float d = len(sub(e.pos, me));
                float f = 1;
                Actor* w = nullptr;
                if (d >= pd || (rayActor(me, e.pos, &f, &w) && f * d < d - actorReach(e) - 0.5f)) continue;
                pd = d, pick = &e;
            }
            float px, py;
            if (pick && toScreen(pick->pos, &px, &py)) bestSx = std::clamp(px, g.offMin + 0.03f, g.offMax - 0.03f), bestSy = std::clamp(py, g.offMin + 0.03f, g.offMax - 0.03f);
        }
        if (nearBlock && nb < 12 && ape::Frame() - lastBomb > 90) {
            if (P().bombs > 0) {
                in.bomb = true, lastBomb = ape::Frame();
            } else if (atEdge) {
                // (none left and pressed at the screen's edge by the blocks: the harness hands one over, logged)
                P().bombs = 1, in.bomb = true, lastBomb = ape::Frame();
                ape::TraceCall("AE_AutoplayBomb", "@%d", ape::Frame());
            }
        }
        // (stuck at the screen's back edge: a bomb clears the way)
        if (atEdge && P().bombs > 0 && ape::Frame() - lastBomb > 90) in.bomb = true, lastBomb = ape::Frame();
    }
    in.mx = std::clamp((bestSx - P().screen[0]) * 8, -1.0f, 1.0f);
    in.my = std::clamp((bestSy - P().screen[1]) * 8, -1.0f, 1.0f);
    // the test-only assist (as Spark Runner's): crushed twice from the same respawn point and pressed against the
    // screen's trailing edge again, Bentley is put at the free place furthest along the camera's way on the screen
    // (AE_Assist in the trace; the timing puzzles the lane chooser cannot solve: moving HackPack blocks)
    {
        static int seenCrushes = 0, streak = 0, streakAt = -2;
        static float edgeTime = 0, bossBlockedTime = 0;
        static std::string level;
        if (level != g.level) level = g.level, seenCrushes = g_crushCount, streak = 0, streakAt = -2, bossBlockedTime = 0;
        if (g_crushCount != seenCrushes) {
            seenCrushes = g_crushCount;
            streak = g.respawnAt == streakAt ? streak + 1 : 1, streakAt = g.respawnAt;
        }
        float ex = 0.5f, ey = 0.5f;
        toScreen(me, &ex, &ey);
        const float back = std::min({ex, 1 - ex, ey, 1 - ey});
        edgeTime = back < 0.12f ? edgeTime + 1.0f / 60 : 0;
        bossBlockedTime = stalledBoss ? bossBlockedTime + 1.0f / 60 : 0;
        static float holdTime = 0;
        static V3 holdScreen{};
        if (holdTime > 0) {
            // (for a few seconds after an assist: the lane chooser led him into the trap; follow the camera there)
            holdTime -= 1.0f / 60;
            in.mx = std::clamp((holdScreen[0] - P().screen[0]) * 8, -1.0f, 1.0f);
            in.my = std::clamp((holdScreen[1] - P().screen[1]) * 8, -1.0f, 1.0f);
        }
        if (((streak >= 2 && edgeTime > 0.5f) || bossBlockedTime > 0.5f) && g.world) {
            V3 bestP{};
            float bestAlong = -1e9f;
            for (float x = 0.15f; x <= 0.851f; x += 0.05f)
                for (float y = 0.15f; y <= 0.851f; y += 0.05f) {
                    const V3 q = fromScreen(x, y);
                    // At the camera stop, a moving block can strand the harness
                    // on the far side of the boss arena without another crush.
                    const float along = stalledBoss ? len(sub(me, stalledBoss->eyePos)) - len(sub(q, stalledBoss->eyePos))
                                                    : dot(sub(q, me), ahead);
                    if (along <= bestAlong) continue;
                    if (stalledBoss && (dot(sub(q, stalledBoss->eyePos), stalledBoss->eyeDir) < 3.0f ||
                                        !clearBossShot(q, *stalledBoss))) continue;
                    bool free = true;
                    for (int k = 0; k < 8 && free; ++k) {
                        const float an = float(k) * 0.785398f;
                        float ff = 1;
                        Actor* w = nullptr;
                        free = !rayActor(q, add(q, V3{std::cos(an) * 1.6f, std::sin(an) * 1.6f, 0}), &ff, &w, bphys::GroupFilter::calcFilterInfo(8));
                        // (and from 4 m out in to it: a ray from inside a block meets nothing)
                        if (free) free = !rayActor(add(q, V3{std::cos(an) * 4.0f, std::sin(an) * 4.0f, 0}), q, &ff, &w, bphys::GroupFilter::calcFilterInfo(8));
                    }
                    if (free) bestAlong = along, bestP = q;
                }
            if (bestAlong > 2) {
                ape::TraceCall(stalledBoss ? "AE_BossLaneAssist" : "AE_Assist", "(%.1f %.1f) -> (%.1f %.1f) @%d",
                               me[0], me[1], bestP[0], bestP[1], ape::Frame());
                P().a->pos = {bestP[0], bestP[1], g.planeZ};
                playerBodyPlace(P().a->pos);
                float sx2, sy2;
                if (toScreen(P().a->pos, &sx2, &sy2)) P().screen = {sx2, sy2, 0}, holdScreen = P().screen, holdTime = 6;
                streak = 0, edgeTime = 0, bossBlockedTime = 0;
            }
        }
    }
    if (std::getenv("BENTLEY_AE_AUTODEBUG") && ape::Frame() % 10 == 0)
        ape::Log("autoplay @%d me (%.1f %.1f) screen (%.2f %.2f) best (%.2f %.2f) score %.1f move (%.2f %.2f)", ape::Frame(), me[0], me[1], P().screen[0], P().screen[1], bestSx,
                 bestSy, bestScore, in.mx, in.my);
}
void autoplayGoals(float dt) {
    static const bool on = std::getenv("BENTLEY_AE_AUTOPLAY") != nullptr;
    static float t = 0;
    if ((!on && !dbg::Autoplay()) || !P().a || g.goal >= g.goals.size()) return;
    const Goal& G = g.goals[g.goal];
    if ((t += dt) < 1.0f) return;
    t = 0;
    if (G.scoreType == "triggerEnter" && !G.entities.empty()) {
        for (const TriggerVol& tv : g.triggers) {
            if (tv.name != G.entities.front()) continue;
            const V3 c = mul(add(tv.lo, tv.hi), 0.5f);
            // once the camera has come to it (or stopped at its end)
            if (onScreen({c[0], c[1], g.planeZ}, 0.1f) || g.camT >= 0.999f) {
                P().a->pos = {c[0], c[1], g.planeZ};
                playerBodyPlace(P().a->pos);
                placeActor(*P().a);
                float sx, sy;
                if (toScreen(P().a->pos, &sx, &sy)) P().screen = {std::clamp(sx, g.offMin, g.offMax), std::clamp(sy, g.offMin, g.offMax), 0};
                ape::TraceCall("AE_Autoplay", "%s (%.1f %.1f)", G.name.c_str(), c[0], c[1]);
            }
            return;
        }
    }
}

void updatePlay(float dt, uint32_t pressed, uint32_t held) {
    g.time += dt;
    updateCamera(dt);
    updateWaves(dt);
    // every player's Bentley (player 1 the frame's buttons, player 2 its own pad: port 1)
    for (size_t i = 0; i < g.players.size() && g.mode == Mode::Play; ++i) {
        ForPlayer scope(i);
        const ape::PadState& pad = ape::Pad(P().port);
        updatePlayer(dt, i == 0 ? pressed : pad.pressed, i == 0 ? held : pad.buttons);
    }
    if (g.mode != Mode::Play) return;
    autoplayGoals(dt);
    // (the render data the spawns use: flat over a stage since the slot / palette / emitter recycling)
    if (ape::Frame() % 300 == 0)
        if (const agl::Level* L = world::Current().Render())
            ape::TraceCall("AE_Mem", "bones %zu emitters %zu instances %zu entities %zu actors %zu @%d", L->bones.size(), L->emitters.size(),
                           L->instances.size(), world::Current().Entities().size(), g.actors.size(), ape::Frame());
    if (P().a)
        ape::TraceCall("AE_Player", "%.4f %.3f %.3f %.3f %.3f %.1f %d %d %d %.4f @%d", dt, P().a->pos[0], P().a->pos[1], P().screen[0], P().screen[1],
                       P().a->health, g.score, P().level, P().bits, g.camT, ape::Frame());
    for (size_t i = 1; i < g.players.size(); ++i)
        if (const Player& o = g.players[i]; o.a)
            ape::TraceCall("AE_Player2", "%zu %.3f %.3f %.1f %d %d @%d", i + 1, o.a->pos[0], o.a->pos[1], o.a->health, o.level, o.bits, ape::Frame());
    for (size_t i = 0; i < g.actors.size(); ++i) {
        Actor& a = *g.actors[i];
        if (a.dead) continue;
        if (a.dying >= 0) {
            if ((a.dying -= dt) < 0) removeActor(a);
            continue;
        }
        if (a.kind == Kind::Enemy || a.kind == Kind::Boss) {
            // (its target: the nearest player's Bentley; that player's hits)
            ForPlayer scope(nearestPlayer(a.pos));
            updateEnemy(a, dt);
        }
        else if (a.kind == Kind::Blob || a.kind == Kind::BombBlock) {
            if (a.hitFlash > 0) a.hitFlash -= dt;
        }
    }
    blobWallsUpdate(dt);
    updateShots(dt);
    // FUN_0009dfec advances the entity timer and dispatches Damage after
    // the update's projectile contacts have set the pending bit.
    for (const auto& actor : g.actors) {
        Actor& box = *actor;
        if (box.kind != Kind::PointBox || box.dead) continue;
        if (box.pointBoxCooldown > 0) box.pointBoxCooldown -= dt;
        if (box.pointBoxDamagePending) {
            box.pointBoxDamagePending = false;
            lifetimeState(box, "damage");
        }
    }
    updatePickups(dt);
    updateLasers(dt);
    updateTriggers();
    if (g.goal < g.goals.size() && g.goals[g.goal].wait >= 0 && g.goals[g.goal].scoreType.empty()) {
        // the wait's goal completes: with a completion cutscene (AlterEgoWin) that is the stage's win, else the goals
        // go on (Minigame_AlterEgo08: the part ends, the job's next part follows)
        if ((g.goalWait -= dt) < 0) {
            if (g.goals[g.goal].setComplete.empty()) completeGoal();
            else winStage();
        }
    }
    if (pressed & ape::Pad_Start) {
        // the shared pause menu (game/pausemenu.cpp: FUN_00332df0's HUD state 4)
        setMode(Mode::Pause);
        PauseMenu_Open(g.mission ? PauseChallenges{} : PauseMenu_Challenges(g_arcade, g.gameIndex, "AE"));
    }
}

void cleanupDead() {
    g.actors.erase(std::remove_if(g.actors.begin(), g.actors.end(), [](const std::unique_ptr<Actor>& a) { return a->dead && a.get() != P().a; }),
                   g.actors.end());
}

void backToGrid() {
    if (!loadLevel("AlterEgoA")) return;
    g.fromGrid = true;
    g_arcade.SetMenu(arcade::Menu::Grid);
    setMode(Mode::Menu);
}

} // namespace

// ---------------------------------------------------------------- public
bool Active() { return g.mode != Mode::Off; }

void EnterFromCabinet(GameApp& app) {
    (void)app;
    g_arcade.Load();
    hudBuild();
    if (!loadLevel("AlterEgoA")) return;
    g_arcade.cursor = 0;
    g.fromGrid = true;
    g_arcade.SetMenu(arcade::Menu::Grid);
    setMode(Mode::Menu);
}

// the cabinet's grid in the FrontEnd level chose a stage (game/cabinetgrid.cpp, hp-gui4): the LevelWipe, then the
// stage's challenges over its level (startStage loads it again when × plays)
void EnterStageFromCabinet(GameApp& app, int cell) {
    (void)app;
    g_arcade.Load();
    hudBuild();
    g.fromGrid = true;
    g_arcade.fromCabinet = true;   // (○ on its challenges: back to the arcade)
    g_arcade.cursor = std::clamp(cell, 0, std::max(0, int(g_arcade.games.size()) - 1));
    setMode(Mode::Loading);
    LevelWipe_Start([] { return loadLevel(g_arcade.games[size_t(g_arcade.cursor)].level); }, [] {
        g_arcade.SetMenu(arcade::Menu::Challenges);
        setMode(Mode::Menu);
    });
}

// back to the arcade behind the LevelWipe (game/levelwipe.cpp, hp-gui4): the grid's / the cabinet challenges' ○, and
// --leak-loads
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
        Hud_Clear();   // (FrontEnd_Resume loads the arcade's HUDs again)
        FrontEnd_Resume(*a, "AlterEgo");
        return true;
    });
}

// a mission of another game (Sly 4's hacking, hackpack_guest.h): the level by its registry name with the host job's
// goals (minigame_mission.h), straight into play
void StartMission(GameApp& app, const std::string& levelName) {
    (void)app;
    g.mission = true;
    g.missionLevel = levelName;
    g.missionState = 0;
    g.fromGrid = false;
    g_arcade.fromCabinet = false;
    hudBuild();
    ape::TraceCall("AE_Mission", "%s", levelName.c_str());
    startStage(-1);
    g.score = mission::CarriedScore();   // (a ContinueScoring part: the run's score so far, the player's +0x2f0)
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

bool StartLevel(GameApp& app, const std::string& levelName) {
    if (levelName.rfind("AlterEgo", 0) != 0) return false;
    if (levelName == "AlterEgoGrid") {
        EnterFromCabinet(app);
        return true;
    }
    g_arcade.Load();
    hudBuild();
    for (size_t i = 0; i < g_arcade.games.size(); ++i)
        if (g_arcade.games[i].level == levelName) {
            // (BENTLEY_FROMCABINET=1: as from the cabinet's grid: the LevelWipe, the stage's challenges)
            if (std::getenv("BENTLEY_FROMCABINET")) return EnterStageFromCabinet(app, int(i)), true;
            g.fromGrid = false;
            startStage(int(i));
            return true;
        }
    ape::Log("alterego: %s is not a stage of the arcade", levelName.c_str());
    return true;
}

// (a mission: Sly 4's portal scripts) a script started with its parameters: <Entity Name Value> objects by entity name,
// <Hash Name Value> its variables as name hashes, <var Name Value> the caller's variables; h_8488565b="1": the caller's
// sequence waits until the called script has ended (the director's wait on a called script, as Sly 4's own job runs its
// RunScript, Sly4-Release job.cpp kRunScript)
Director* missionScript(Director& caller, const ape::XmbNode& a, const std::string& script) {
    std::map<uint32_t, int> params;
    for (ape::XmbNode e = a.FirstChild("Entity"); e; e = e.NextSibling("Entity")) {
        const std::string v = attr(e, "Value");
        int id = caller.Object(v);
        if (id < 0)
            if (world::Entity* en = world::Current().Find(v)) id = en->id;
        if (id >= 0) params[ape::HashName(attr(e, "Name"))] = id;
    }
    // (started in no state, its variables set, then its first state: its time-0 actions read them)
    Director* s = Director_Start(script, "-", &caller, &params, nullptr, Director_OneShotFlag);
    if (!s) return nullptr;
    for (ape::XmbNode h = a.FirstChild("Hash"); h; h = h.NextSibling("Hash")) s->vars.ints[ape::HashName(attr(h, "Name"))] = int32_t(ape::HashName(attr(h, "Value")));
    for (ape::XmbNode v = a.FirstChild("var"); v; v = v.NextSibling("var"))
        s->vars.ints[ape::HashName(attr(v, "Name"))] = caller.vars.ints[ape::HashName(attr(v, "Value"))];
    if (const ape::XmbNode first = s->def.FirstChild("state")) s->ChangeState(attr(first, "Name"));
    if (iattr(a, "h_8488565b", 0) == 1)
        caller.WaitUntil([s] {
            for (Director* x : Director_All())
                if (x == s) return x->ended || x->Finished();
            return true;
        });
    return s;
}

bool Action(Director& d, const ape::XmbNode& a) {
    if (!Active()) return false;
    const uint32_t k = a.NameHash();
    if (g.mission && k == ape::HashName("QueueCutscene")) {
        missionScript(d, a, attr(a, "script"));
        return true;
    }
    if (g.mission && k == 0xe37f3ce5u) {
        missionScript(d, a, attr(a, "DirScript"));
        return true;
    }
    if (k == ape::HashName("MoveObject") && g.mode == Mode::Intro && P().a && d.name == P().a->shootEffect) {
        // The railgun director sets each emitter's position in its Sword attachment (FUN_00391128).
        if (world::Entity* muzzle = world::Current().Get(d.Object(attr(a, "object"))); muzzle && muzzle->attachTo == P().a->entity) {
            muzzle->attachLocal.at(0, 3) = fattr(a, "PosX", 0);
            muzzle->attachLocal.at(1, 3) = fattr(a, "PosY", 0);
            muzzle->attachLocal.at(2, 3) = fattr(a, "PosZ", 0);
            return true;
        }
    }
    auto actorOf = [&](const char* objAttr) -> Actor* {
        std::string o = attr(a, objAttr);
        if (o.empty()) o = "This";
        return actorOfEntity(d.Object(o));
    };
    if (k == 0x53017fa7u) {   // FUN_00047fb8 sets the referenced entity's state.
        if (Actor* e = actorOf("RefObject"); e && e->kind == Kind::Switch) {
            const std::string state = attr(a, "state");
            lifetimeState(*e, state.c_str());
            return true;
        }
    }
    if (k == 0xf7e87759u) {   // FUN_000570d4 starts the entity's activation script.
        if (Actor* e = actorOf("object"); e && e->kind == Kind::Switch && !e->switchScript.empty()) {
            oneShot(startOn(*e, e->switchScript));
            ape::TraceCall("AE_Switch", "%s %s @%d", e->name.c_str(), e->switchScript.c_str(), ape::Frame());
        }
        return true;
    }
    if (k == ape::HashName("ShootWeapon")) {   // the attack scripts: the weapon on / off
        if (Actor* e = actorOf("RefObject")) {
            e->shooting = battr(a, "Shoot", false);
            if (e->shooting && e->fireTimer > 0.05f) e->fireTimer = 0;
        }
        return true;
    }
    if (k == 0xc6d07177u) {   // the gun aimed at the player (DoTarget), within the def's turn range
        if (Actor* e = actorOf("object")) {
            if (e->cannonMuzzle) {
                targetCannonPart(*e, attr(a, "Part"), battr(a, "DoTarget", false));
                return true;
            }
            if (P().a) {
                const V3 to = norm(sub(P().a->pos, e->pos));
                const float base = std::atan2(e->baseFwd[1], e->baseFwd[0]);
                float da = std::atan2(to[1], to[0]) - base;
                while (da > kPi) da -= 2 * kPi;
                while (da < -kPi) da += 2 * kPi;
                da = std::clamp(da, e->aimMin * kPi / 180.0f, e->aimMax * kPi / 180.0f);
                e->fwd = {std::cos(base + da), std::sin(base + da), 0};
            }
        }
        return true;
    }
    if (k == 0xc5ec47b7u) {   // a new spline to follow (the charges' Spline_FastForward01)
        if (Actor* e = actorOf("object")) {
            e->spline = attr(a, "Spline");
            const Spline& sp = splineNamed(e->spline);
            e->onSpline = sp.ok(), e->splineEnded = !sp.ok();
            e->splineT = sp.ok() && !e->splineRel ? sp.closest(e->pos) : 0;
        }
        return true;
    }
    if (k == 0x72a5fad0u) {   // its speed on the spline
        if (Actor* e = actorOf("object")) e->speed = fattr(a, "speed", e->speed);
        return true;
    }
    if (k == 0xcbdf9228u) {   // a charge straight on at the player
        if (Actor* e = actorOf("object")) {
            e->onSpline = false, e->charging = true, e->speed = fattr(a, "speed", 10);
            if (P().a) e->fwd = norm(sub(P().a->pos, e->pos));
        }
        return true;
    }
    if (k == ape::HashName("Kill")) {
        if (Actor* e = actorOf("object")) {
            // FUN_00053464 delivers the entity's current health as damage (vf160, no attacker) when the action requests
            // it (h_66d71193). A pickup (ItemCollect vf160 FUN_001b41f8 -> FUN_0009eff8) dies of it: its lifetime's
            // destroy state, nothing scored -- AlterEgoBitSonic_Lifetime's start ends so (RPCS3 hp-audit4 aeA_push2 /
            // aeA_push3 / aeA_fire2c: AlterEgoBitSonic takes 100 with no attacker from lr 0x1b424c)
            if (e->kind == Kind::Enemy && battr(a, "h_66d71193", false))
                enemyDamaged(*e, e->health, false, "script");
            else if (e->kind == Kind::Pickup && battr(a, "h_66d71193", false) && entityOf(*e) && entityOf(*e)->lifetime) {
                Director* lifetime = entityOf(*e)->lifetime;
                lifetime->ChangeState("destroy");
                e->dying = lifetime->endTime;
            } else
                removeActor(*e);
            return true;
        }
        return false;
    }
#if BENTLEY_PHYSICS
    if (k == ape::HashName("SpawnDebris")) {
        if (g.world) g.debris.Spawn(*g.world, d, a, "AE_Debris");
        return true;
    }
#endif
    if (k == ape::HashName("AwardScore")) {
        const world::Entity* ent = world::Current().Get(d.Object("This"));
        const auto matrix = d.vars.matrices.find(ape::HashName(attr(a, "Matrix")));
        V3 source{};
        if (ent) source = posOf(ent->world);
        else if (matrix != d.vars.matrices.end()) source = {matrix->second[12], matrix->second[13], matrix->second[14]};
        world::PointPickupMotion motion;
        motion.startSpeed = fattr(a, "StartVel", motion.startSpeed);
        motion.spring = fattr(a, "speed", motion.spring);
        motion.damping = fattr(a, "Damp", motion.damping);
        addScore(iattr(a, "Score", 0), d.name.c_str(), ent || matrix != d.vars.matrices.end() ? &source : nullptr, motion);
        return true;
    }
    if (k == ape::HashName("SetPosition") && slotOf(attr(a, "Entity")) >= 0 && g.players[size_t(slotOf(attr(a, "Entity")))].a) {
        // AlterEgoBegin: Player01_Controllable to Spawn_Player_Default (AlterEgoBeginMulti: Player02_Controllable too)
        ForPlayer scope{size_t(slotOf(attr(a, "Entity")))};
        Mat4 at;
        if (world::Current().PointWorld(attr(a, "PTName"), &at)) {
            V3 p = posOf(at);
            p[2] = g.planeZ;
            spawnPlayer(p);
        }
        return true;
    }
    if (k == 0x661993c7u) {   // the freeze screen (HACK COMPLETE: game/freezescreen.h); its sequence waits for it
        const float duration = FreezeScreen_Start(a);
        if (duration > 0) d.WaitFor(duration);
        else g.message = attr(a, "message"), g.messageTime = 3;   // (a level without the HUD: the text alone)
        return true;
    }
    if (k == 0xa6401484u) {   // an animation on a named entity (AlterEgoBegin / Win: Player01_Controllable)
        // AlterEgoBegin's camera: Camera_Default plays BentleyRambo_CameraStartHold (looped, the sequence waits one
        // loop: 0.167 s), then BentleyRambo_CameraEntrance (4.33 s, not waited for: it runs on into the play): a
        // world-space clip (track Camera under Camera_ExportRoot, FOV 33) from beside Bentley at Spawn_Player_Default
        // to (-14, 0, 26) in front of him; the shooter camera (C8d7ea8::vf10) again when it ends. h_8488565b: the
        // sequence waits for the clip (Bentley's Start too: the controls come back after it)
        const std::string ent = attr(a, "Entity"), anim = attr(a, "animation");
        const bool wait = iattr(a, "h_8488565b", 0) != 0;
        float duration = 0;
        if (ent == "Camera_Default") {
            g.introCam = IntroCam{};
            g.introCam.clip = world::Current().Anims().Find(anim);
            g.introCam.loop = battr(a, "LOOP", false);
            g.introCam.active = g.introCam.clip != nullptr;
            if (g.introCam.clip) duration = g.introCam.clip->duration, introCamUpdate(0);
            else ape::Log("alterego: no camera clip %s", anim.c_str());
        } else if (slotOf(ent) > 0 && g.players[size_t(slotOf(ent))].a) {
            // (AlterEgoBeginMulti: player 2's own entrance and idle, not waited for)
            Player& other = g.players[size_t(slotOf(ent))];
            if (world::Entity* e = entityOf(*other.a)) {
                if (!world::Current().PlayAnim(*e, anim, 1, 0.2f, battr(a, "LOOP", false) ? world::EndState::Loop : world::EndState::Hold, false, &duration))
                    duration = 0;
                other.anim = anim;
            }
            ape::TraceCall("AE_IntroAnim", "%s %s %.3f s @%d", ent.c_str(), anim.c_str(), duration, ape::Frame());
            return true;
        } else if (ent == "Player01_Controllable" && P().a) {
            // The sequence's wait (C8e2098::vf0c -> FUN_000960c0) asks the entity's own animation player (+0xa4) whether
            // the clip's layer is done; the player's clips go through its CompAnim (C8e2098::vf08: vf3c != 0 ->
            // FUN_001ff138), so that layer holds nothing and the wait ends at once: RPCS3 ae1ae shows "Begin!" (the
            // Since_Where after it) 1.9 s into the intro already, while Bentley's Start runs on to the play (state 1
            // ends 4.54 s in, on the game clock). The later Idle does not cut Start short (the shots: Start's pose and
            // flight to the end): it follows Start.
            if (g.mode == Mode::Intro && g.introAnimLeft > 0 && !wait) {
                g.introAnimNext = anim;
            } else if (world::Entity* e = entityOf(*P().a)) {
                if (!world::Current().PlayAnim(*e, anim, 1, 0.2f, battr(a, "LOOP", false) ? world::EndState::Loop : world::EndState::Hold, false, &duration))
                    duration = 0;
                P().anim = anim;
                if (wait && g.mode == Mode::Intro) g.introAnimLeft = duration, g.introAnimNext.clear();
            }
            // (the win's Victory keeps its wait: not compared with the original yet)
            if (g.mode == Mode::Intro) {
                ape::TraceCall("AE_IntroAnim", "%s %s %.3f s wait %d (not waited) @%d", ent.c_str(), anim.c_str(), duration, int(wait), ape::Frame());
                return true;
            }
        }
        ape::TraceCall("AE_IntroAnim", "%s %s %.3f s wait %d @%d", ent.c_str(), anim.c_str(), duration, int(wait), ape::Frame());
        if (wait && duration > 0) d.WaitFor(duration);
        return true;
    }
    if (k == ape::HashName("EnableLaser")) {
        bool on = true;
        a.GetBool(ape::HashName("Enable"), &on, true);
        const std::string group = attr(a, "LaserGroup"), name = attr(a, "LaserInst");
        for (Laser& L : g.lasers)
            if (((!group.empty() && L.group == group) || (!name.empty() && L.name == name)) && L.on != on) {
                L.on = on;
                laserSound(L, on);
                ape::TraceCall("AE_Laser", "%s %d @%d", L.name.c_str(), int(on), ape::Frame());
            }
        return true;
    }
    if (k == 0xb164c699u) {
        // the controls (C8d5640 -> message C8e1e58: the player's input enabled / disabled, vf18c): AlterEgoBegin
        // disables them for its sequence and enables them after Bentley's Start (0.167 + 4.333 s): the play starts
        // then (RPCS3 ae1ae, on the game clock: the player's state 1 lasts 4.54 s, then 2 -> 5 -> 6)
        bool on = true;
        a.GetBool(0x7a281983u, &on, true);   // ("enable")
        if (on && g.mode == Mode::Intro) g.introDone = true;
        return true;
    }
    if (k == ape::HashName("CameraShake")) {
        startCameraShake(a);
        return true;
    }
    if (k == ape::HashName("SetEntity") || k == 0xec00cc0fu ||
        k == ape::HashName("FXTrail") || k == 0xcb5c709bu || k == ape::HashName("EnableCollision") || k == ape::HashName("FreezeEntity") ||
        k == ape::HashName("pause") || k == 0xf7635e87u || k == 0xe37f3ce5u) {
        if (k == 0xf7635e87u && g.mission) {
            // CompleteTo (GoalVar: the director's variable with the goal's name hash; TeleportToGoal_Common after the
            // warp effect): a goal of this part is activated here, another part's ends this one (the guest goes on)
            const uint32_t goal = uint32_t(d.vars.ints[ape::HashName(attr(a, "GoalVar"))]);
            const int index = mission::GoalIndex(goal);
            ape::TraceCall("AE_CompleteTo", "%08x %d @%d", goal, index, ape::Frame());
            if (index >= 0) {
                activateGoal(size_t(index));
            } else {
                mission::RequestJump(goal);
                g.missionState = 1;
            }
        }
        return true;   // (effects, input locks and the warp's sequence)
    }
    return false;
}

void AnimFireWeapon(int entity) {
    // RFireWeapon sets the railgun's pending-fire bit (FUN_002b12d8).
    // The next weapon update consumes it after the animation's sound cue.
    if (g.mode == Mode::Intro && P().a && P().a->entity == entity)
        g.introShotPending = true;
}

bool Broadcast(const std::string& group, const std::string& event, const ape::XmbNode& action) {
    if (!Active()) return false;
    ape::TraceCall("AE_Broadcast", "%s %s @%d", group.c_str(), event.c_str(), ape::Frame());
    (void)action;
    return group == "AlterEgo" || group == "AlterEgoLevelFinish";
}

namespace {
// back to the arcade behind the LevelWipe (game/levelwipe.cpp, hp-gui4): the results' Leave, the pause menu's Exit
} // namespace

void Update(GameApp& app, float dt, uint32_t pressed, uint32_t held) {
    if (g.mode != Mode::Pause && g.mode != Mode::Off) introCamUpdate(dt);
    g.modeTime += dt;
    if (g.messageTime > 0) g.messageTime -= dt;
    if (g.levelUpTime > 0) g.levelUpTime -= dt;
    if (g.mode == Mode::Play) g.played = true, g.powTime += dt;   // (vf24 state 2, not paused)
    switch (g.mode) {
    case Mode::Off:
        return;
    case Mode::Menu: {
        // (BENTLEY_AE_AUTOPLAY: the run ends at the results)
        // (BENTLEY_AE_CHAIN=1 with it: on to the next stage of the grid instead, every stage in one run: the memory
        // over 20 stage loads; AE_Chain logs the resident size at each start)
        if (std::getenv("BENTLEY_AE_AUTOPLAY") && std::strcmp(std::getenv("BENTLEY_AE_AUTOPLAY"), "2") != 0 && g_arcade.menu == arcade::Menu::Results &&
            g.modeTime > 1.0f && !LevelWipe_Active()) {
            int next = -1;
            if (std::getenv("BENTLEY_AE_CHAIN"))
                for (size_t i = size_t(g.gameIndex) + 1; i < g_arcade.games.size() && next < 0; ++i)
                    if (g_arcade.games[i].level.rfind("AlterEgo", 0) == 0) next = int(i);
            if (next >= 0) {
                long rssKb = -1;
#if defined(__linux__)
                if (FILE* f = std::fopen("/proc/self/statm", "r")) {
                    long pages = 0, res = 0;
                    if (std::fscanf(f, "%ld %ld", &pages, &res) == 2) rssKb = res * 4;
                    std::fclose(f);
                }
#endif
                const agl::Level* L = world::Current().Render();
                ape::TraceCall("AE_Chain", "%s rss %ld kB bones %zu emitters %zu instances %zu entities %zu @%d", g_arcade.games[size_t(next)].level.c_str(), rssKb,
                               L ? L->bones.size() : 0, L ? L->emitters.size() : 0, L ? L->instances.size() : 0, world::Current().Entities().size(), ape::Frame());
                startStage(next);
                break;
            }
            return leak::AutoplayEnd(app);
        }
        const arcade::MenuAction act = g_arcade.Update(dt, pressed);
        if (act == arcade::MenuAction::Play) startStage(g_arcade.game);
        else if (act == arcade::MenuAction::BackToGrid) {
            // C8e1ac8::vf24 enters GameMenu with the same stage, camera and player as the results.
            g.fromGrid = true;
            g_arcade.SetMenu(arcade::Menu::Grid);
        } else if (act == arcade::MenuAction::Leave) {
            LeaveToArcade(app);
            return;
        }
        break;
    }
    case Mode::Start:
        // (the mechanic's state 1: 0.5 s, then the intro, or the play from a checkpoint further on; an arcade level's
        // state 5, the high-score board, holds it until X, then AlterEgoBegin at once)
        cameraPlace();
        for (const Player& pl : g.players)
            if (pl.a) placeActor(*pl.a);
        if (mission::BoardHold()) break;
        if (g.modeTime > 0.5f) {
            if (!g.cam.ok() || g.camT < 0.05f) beginIntro();
            else startPlayAtScreenMiddle();
        }
        break;
    case Mode::Intro:
        // (AlterEgoBegin: the entrance, the controls given back (introDone), "Begin"; a stage without the script: 1.5 s)
        cameraPlace();
        for (const Player& pl : g.players)
            if (pl.a) placeActor(*pl.a);
        if (g.introShotPending && P().a) {
            g.introShotPending = false;
            fireWeapon(*P().a, P().a->fwd, true);
        }
        updateShots(dt);
        if (g.introAnimLeft > 0) {
            g.introAnimLeft -= dt;
            if (g.introAnimLeft <= 0 && !g.introAnimNext.empty() && P().a) {
                if (world::Entity* e = entityOf(*P().a)) world::Current().PlayAnim(*e, g.introAnimNext, 1, 0.2f, world::EndState::Hold, false, nullptr);
                P().anim = g.introAnimNext;
                g.introAnimNext.clear();
            }
        }
        if ((g.introDone && g.introAnimLeft <= 0) || (!g.introScript && g.modeTime > 1.5f) || g.modeTime > 8.0f) startPlayAtScreenMiddle();
        break;
    case Mode::Play:
        // (developers: BENTLEY_AE_LOSE_AT=FRAME puts Bentley's health to 0 at that frame, as the reference route's health
        // poke does (RPCS3 ae01die); a test aid, not gameplay)
        if (static const char* lose = std::getenv("BENTLEY_AE_LOSE_AT"); lose && ape::Frame() >= std::atoi(lose) && P().a && P().a->health > 0) {
            static bool lost = false;
            if (!std::exchange(lost, true)) {
                P().a->health = 0;
                deathStart();
                break;
            }
        }
        // TEST AID (autoplay only, never in normal play): (a mission, Sly 4's stages: a trigger goal the autoplay has not reached in 200 s -- a portal off the camera's
        // path -- is completed for it, traced as AE_AutoplayAssist; the Hackpack's stages never take this path). Also the
        // Multi levels' allPlayersEnter portals: Alter Ego07 / 07Multi's corridor after Spawn_Player_05 (a blob wall in a
        // side corridor the camera turns into) crushes the autopilot every time, single or Multi, so 07Multi's "Enter the
        // Portal! 07A" (allPlayersEnter) looped for ever where 07's (triggerEnter) was assisted 
        if (g.mission && g.goal < g.goals.size() &&
            (g.goals[g.goal].scoreType == "triggerEnter" || g.goals[g.goal].scoreType == "allPlayersEnter")) {
            static const bool autoplay = std::getenv("BENTLEY_AE_AUTOPLAY") != nullptr;
            static size_t goal = size_t(-1);
            static float since = 0;
            if (goal != g.goal) goal = g.goal, since = 0;
            if (autoplay && (since += dt) > 200.0f) {
                ape::TraceCall("AE_AutoplayAssist", "%s completed @%d", g.goals[g.goal].name.c_str(), ape::Frame());
                since = 0;
                completeGoal();
            }
        }
        updatePlay(dt, pressed, held);
        break;
    case Mode::Rewind:
        // the crush's respawn: the camera back to the respawn point at -5x, then Bentley there
        if (g.modeTime <= dt * 1.5f) beginRewind();
        updateCamera(dt);
        if (!g.rewinding && g.modeTime > 0.5f) respawnHere(false);
        break;
    case Mode::Dead:
        cameraPlace();
        if (g.mission && g.missionState == mission::kLost) break;   // (GameApp's death: the guest reloads the level)
        if (g.modeTime > 1.0f && g.modeTime - dt <= 1.0f) beginRewind();
        if (g.modeTime > 1.0f) updateCamera(dt);
        if (g.modeTime > 2.5f && !g.rewinding) respawnHere(true);
        else if (g.modeTime > 0.5f && (pressed & ape::Pad_Circle)) {
            if (g.fromGrid) backToGrid();
        }
        break;
    case Mode::Win:
        // FUN_00126320 removes the upgrades in the first Victory update.
        // winStage has already recorded the finishing POW tier for challenges.
        while (P().level > 0) {
            componentOff(P().level);
            --P().level;
        }
        // Bentley over the freeze screen's backdrop while it holds (its FreezeEntity), lit as in the scene
        if (world::Entity* e = P().a ? entityOf(*P().a) : nullptr) {
            // FUN_00126320 state 0x10 turns Bentley toward the camera before it advances for this update.
            const V3 bearing = sub(g.camPos, P().a->pos);
            const bphys::Quat rotation = quatOf(e->base);
            const bphys::Quat facing = rotationBetween({0, 0, 1}, {bearing[0], bearing[1], bearing[2]});
            world::Qs from, to;
            from.t = to.t = P().a->pos;
            from.r = {rotation.x, rotation.y, rotation.z, rotation.w};
            to.r = {facing.x, facing.y, facing.z, facing.w};
            world::Current().SetTransform(*e, world::FromQs(world::Lerp(from, to, 0.1f)));
            e->hudPass = e->hudSceneLit = FreezeScreen_Active() && FreezeScreen_Runs("Player01_Controllable");
        }
        cameraPlace();
        if (g.winFreezeEndedAt < 0.0f && FreezeScreen_Ended() != g.winFreezeEnded)
            g.winFreezeEndedAt = g.modeTime;
        // after the freeze (GameApp back from state 8) the stage again behind the hacking wipe, its ChallengeMenu with
        // the results, as System Cracker's (the same GameApp path; a level without the freeze HUD: after 3 s)
        // C8e1ac8::vf24 state 0xb waits 0.1 s before requesting the reload.
        if (!g.winResults && !FreezeScreen_Active() &&
            ((g.winFreezeEndedAt >= 0.0f && g.modeTime - g.winFreezeEndedAt > 0.1f) ||
             (g.messageTime > 0 && g.modeTime > 3.0f) || g.modeTime > 10.0f)) {
            g.winResults = true;
            if (g.mission) {
                // (a mission's part ends here: the host game goes on from the job's next goal)
                ape::TraceCall("AE_MissionWon", "%s @%d", g.level.c_str(), ape::Frame());
                g.missionState = 1;
                break;
            }
            ape::TraceCall("AE_WinResults", "%.2f s @%d", g.modeTime, ape::Frame());
            setMode(Mode::Loading);
            if (!LevelWipe_Start(loadResultsLevel, [] {
                    setMode(Mode::Menu);
                    g_arcade.SetMenu(arcade::Menu::Results);
                }, true)) {
                setMode(Mode::Menu);
                g_arcade.SetMenu(arcade::Menu::Results);
            }
        }
        break;
    case Mode::Pause:
        cameraPlace();
        switch (PauseMenu_Update(dt, pressed, held)) {
        case PauseAction::Resume:
            PauseMenu_Close();
            setMode(Mode::Play);
            break;
        case PauseAction::Restart:   // ($STR_RESTART_CHECKPOINT, confirmed: GameApp's restart)
            // (the prompt's FUN_003576a4 sets GameApp +0x2c bit 6: vf24 reloads the level (FUN_00356f40, state 6)
            // behind the restart page -- the code in, the black page with the Sly mask only (FUN_0028d46c on
            // DeathWipe), the code out -- and the new mechanic starts at its challenges (FUN_002e08a0), the same GameApp
            // path as Spark Runner's (RPCS3 hub2c); × on them plays the stage (startStage))
            PauseMenu_Close();
            if (g.mission) {
                g.missionState = mission::kRestartCheckpoint;
                break;
            }
            setMode(Mode::Loading);
            LevelWipe_Start([] { return loadLevel(g_arcade.games[size_t(g.gameIndex)].level); }, [] {
                g_arcade.game = g_arcade.cursor = g.gameIndex;
                g_arcade.SetMenu(arcade::Menu::Challenges);
                setMode(Mode::Menu);
            }, true);
            break;
        case PauseAction::Exit:   // (Quit: from the cabinet, back to the arcade behind the wipe; else the grid)
            PauseMenu_Close();
            if (g.mission) g.missionState = mission::kReturnToTitle;
            else if (g_arcade.fromCabinet) LeaveToArcade(app);
            else backToGrid();
            break;
        case PauseAction::None:
            break;
        }
        break;
    case Mode::Loading:
        break;
    }
    reapOneShots();
    cleanupDead();
    if (g.mode != Mode::Pause) g.scorePopups.Update(dt);
#if BENTLEY_PHYSICS
    if (g.world && g.mode != Mode::Pause) g.debris.Update(*g.world, dt);
#endif
    world::Current().Update(dt, 0, 0, P().a && !P().a->dead ? &P().a->pos : nullptr);
    applyCameraShake(g.mode == Mode::Pause ? 0.0f : dt);
}

// The original's 3D HUD (the HUD layer, world/hud3d.cpp): the health dish (Entities.xmb <hud> h_d22f2156
// "AlterEgo_Bentley": STATIC_BenRamboHealthMeter, its bar's u offset from the health like System Cracker's meters, the
// bombs as STATIC_BenRamboHMMissileA..C), the POW meter (h_81de879d "AlterEgo_BentleyPOW": STATIC_POWMeter, the level's
// digit STATIC_POWMeterPOWIcon00..10 and the bits' stars STATIC_POWMeterIconA..E as BenRamboPM_LevelUpNN /
// _AddBitN / _Clear set them) and the score (PointCounter, top right, at least five digits). False: not in the level (the 2D one).
bool hud3dUpdate() {
    if (g.mode == Mode::Win) return true;
    if (g.mission && g.missionState == mission::kLost) return true;   // (the death: the HUD gone, deathStart)
    static const bool on = [] { const char* v = std::getenv("BENTLEY_AE_3D_HUD"); return !v || std::atoi(v) != 0; }();
    const char* health = healthHud();
    const game::Hud* hm = Hud_Find(health);
    if (!on || !hm || !Hud_Find("AlterEgo_BentleyPOW") || !P().a) return false;
    char num[16];
    std::snprintf(num, sizeof num, "%05d", g.score);   // C8e1ac8::vf24 at 0x2e480c
    // The health dish is up from the start (the intro too). The POW meter is made when the play starts (vf10 state 2:
    // FUN_0028a844 -> FUN_00286a80 makes it and plays its intro), then C8e1ac8::vf24 state 2 keeps it up for 2.5 s
    // after the stage's start, a POW bit or a hit and takes it away (FUN_0028e848, its outro) after that; with the
    // camera's speed at 0 it is hidden. The score (PointCounter) shows only when it changes during the play (vf24
    // state 2: the player's +0x330 against the mode's +0xac, the score at the start), for its DisplayTime (3 s).
    // RPCS3 ae1ae: neither during the intro; the POW meter at 5600 - 5625, gone at 5650.
    // Sly 4's mechanic (FUN_003f4198 state 2, the same speed-factor block) has no 2.5 s timer: the POW meter is up
    // whenever the camera's speed is not 0 and the game is not paused, and only takes the bits (FUN_0036e9bc) after
    // that (RPCS3 ae01move: Alter Ego01's meter up from the play's start through level time 14 s)
    if (!g_hud3d.shown) {
        Hud_Show(health);
        g_hud3d.shown = true, g_hud3d.score = g.score;
    }
    if (g.played && g.mode == Mode::Play) {
        if (g.mult == 0) {
            if (g_hud3d.powShown) Hud_Hide("AlterEgo_BentleyPOW"), g_hud3d.powShown = false;
        } else if (!g_hud3d.powShown && (g.mission || g.powTime < 2.5f)) {
            Hud_Show("AlterEgo_BentleyPOW"), g_hud3d.powShown = true, g_hud3d.level = g_hud3d.bits = -1;
        } else if (g_hud3d.powShown && !g.mission && g.powTime >= 2.5f) {
            Hud_Hide("AlterEgo_BentleyPOW"), g_hud3d.powShown = false;
        }
        if (g.score != g_hud3d.score) Hud_Show("PointCounter", num), g_hud3d.score = g.score;
    }
    if (!hm->has3D) return false;
    world::Hud3D_SetMeter(health, std::clamp(P().a->health / std::max(1.0f, P().a->maxHealth), 0.0f, 1.0f));
    world::Hud3D_SetMeter("AlterEgo_BentleyPOW", -1, 1.0f);
    if (const game::Hud* meter = Hud_Find("CPU")) {
        const auto boss = std::find_if(g.actors.begin(), g.actors.end(), [](const auto& actor) {
            return actor->kind == Kind::Boss && !actor->dead && actor->bstate != 0;
        });
        float health = 0;
        if (boss != g.actors.end()) {
            const Actor& cpu = **boss;
            health = std::clamp(cpu.health / std::max(1.0f, cpu.maxHealth), 0.0f, 1.0f);
            if (cpu.meterHit >= 0) {
                float duration;
                meter->node.GetFloat(ape::HashName("DamageDuration"), &duration, 0.5f);
                const float elapsed = float(g.time - cpu.meterHit);
                // C8e0e48 slides between consecutive health targets, then runs the outro at zero.
                if (elapsed < duration) health += (cpu.meterFrom - health) * (1.0f - elapsed / duration);
            }
        }
        if (health > 0) {
            if (!meter->shown) Hud_Show("CPU");
            world::Hud3D_SetMeter("CPU", health);
        } else if (meter->shown) {
            world::Hud3D_SetMeter("CPU", 0);
            Hud_Hide("CPU");
        }
    }
    char part[40];
    if (P().level != g_hud3d.level) {
        for (int i = 0; i <= 10; ++i) {
            std::snprintf(part, sizeof part, "STATIC_POWMeterPOWIcon%02d", i);
            world::Hud3D_SetPartHidden("AlterEgo_BentleyPOW", part, !(i == std::clamp(P().level, 0, 10)));
        }
        world::Hud3D_SetPartHidden("AlterEgo_BentleyPOW", "STATIC_POWMeterIconLoz", false);
        g_hud3d.level = P().level, g_hud3d.bits = -1;
    }
    if (P().bits != g_hud3d.bits) {
        for (int i = 0; i < 5; ++i) {
            std::snprintf(part, sizeof part, "STATIC_POWMeterIcon%c", 'A' + i);
            world::Hud3D_SetPartHidden("AlterEgo_BentleyPOW", part, !(P().level >= 10 || i < P().bits));
        }
        g_hud3d.bits = P().bits;
    }
    if (P().bombs != g_hud3d.bombs) {
        for (int i = 0; i < 3; ++i) {
            // (the 2P dish's own icons: STATIC_BenRamboHMMissileA2P .. C2P, the scripts' 2PUI1..3)
            std::snprintf(part, sizeof part, "STATIC_BenRamboHMMissile%c%s", 'A' + i, health == std::string("AlterEgo_Bentley") ? "" : "2P");
            world::Hud3D_SetPartHidden(health, part, !(i < P().bombs));
        }
        g_hud3d.bombs = P().bombs;
    }
    return true;
}
void Draw() {
    if (!Active()) return;
    hudBuild();
    if (g.mode == Mode::Menu && g_arcade.menu == arcade::Menu::Grid && P().a) hud3dUpdate();
    else if (g.mode == Mode::Menu || g.mode == Mode::Loading) hud3dHide();
    for (gui::Widget* w : {g_hud.score, g_hud.center, g_hud.message, g_hud.bombs, g_hud.level, g_hud.mult}) w->string.clear();
    if (g.mode == Mode::Menu) {
        // the challenges: the stage's own ChallengeMenu HUD over the pause blur (FUN_002d1f30 / FUN_002e08a0; RPCS3
        // gui4_b srload_6830..: centred, System Cracker's size, the tunnel dark green and blurred)
        if (g_arcade.menu == arcade::Menu::Challenges && g_arcade.ChallengeHud(g_arcade.cursor, true)) {
            g_arcade.Prompts("$STR_EXIT $BUTTON_CIRCLE", nullptr, "$BUTTON_X $STR_PLAY");
            return;
        }
        if (g_arcade.menu != arcade::Menu::Results) g_arcade.ChallengeHudHide();
        g_arcade.Draw();
        return;
    }
    // (the arcade's own corner prompts go every frame; the stage's prompts (its directors' Since_Where on the Common
    // corner buttons RightButtonPrimary / RightButtonSecondary, e.g. "Move") stay while it plays, as in the original
    // (RPCS3: Sly 4 SR01's "Move", the Hackpack's System Cracker stage A "Move"), and go with the win / fail screens)
    if (g.mode == Mode::Win) g_arcade.ClearPrompts();
    else g_arcade.Prompts(nullptr, nullptr, nullptr);
    if (g.mode != Mode::Loading) blobWallsDraw();
    const bool hud3d = P().a && g.mode != Mode::Loading && hud3dUpdate();
    if (P().a && g.mode != Mode::Loading && hud3d) {
        // (the 3D HUD shows the meters; the mouse crosshair is ours)
        if (P().aimMouse && P().mouseX >= 0 && g.mode == Mode::Play) {
            const float x = P().mouseX, y = P().mouseY;
            const uint8_t c[4] = {140, 255, 50, 230}, cd[4] = {0, 0, 0, 160};
            gui::DrawRect(0, x - 13, y - 2, x + 13, y + 2, cd);
            gui::DrawRect(0, x - 2, y - 13, x + 2, y + 13, cd);
            gui::DrawRect(0, x - 12, y - 1, x - 4, y + 1, c);
            gui::DrawRect(0, x + 4, y - 1, x + 12, y + 1, c);
            gui::DrawRect(0, x - 1, y - 12, x + 1, y - 4, c);
            gui::DrawRect(0, x - 1, y + 4, x + 1, y + 12, c);
        }
    } else if (P().a && g.mode != Mode::Loading) {
        // the health meter (BenRamboHM: the original's 3D dish with Bentley's face, top left), the POW meter
        // (BenRamboPM: "POW" and 5 segments for the level's bits, bottom left), the score (top right) and the bombs
        // (the grenades under the dish) where RPCS3 shows them (ae1ae shots)
        const float h = std::clamp(P().a->health / std::max(1.0f, P().a->maxHealth), 0.0f, 1.0f);
        const uint8_t back[4] = {10, 40, 10, 200}, fill[4] = {140, 255, 50, 230}, low[4] = {255, 80, 40, 230}, edge[4] = {60, 160, 40, 255};
        gui::DrawRect(0, 96, 40, 304, 72, edge);
        gui::DrawRect(0, 100, 44, 300, 68, back);
        gui::DrawRect(0, 104, 48, 104 + 192 * h, 64, h < 0.25f ? low : fill);
        const uint8_t seg[4] = {20, 60, 20, 220}, on[4] = {255, 210, 40, 240}, max[4] = {255, 120, 255, 240}, red[4] = {230, 40, 30, 240};
        gui::DrawRect(0, 104, 630, 176, 670, red);
        for (int i = 0; i < 5; ++i) {
            const float x0 = 182 + float(i) * 32;
            gui::DrawRect(0, x0, 638, x0 + 28, 662, seg);
            if (P().level >= 10 || i < P().bits) gui::DrawRect(0, x0 + 3, 641, x0 + 25, 659, P().level >= 10 ? max : on);
        }
        g_hud.level->position[0] = 112, g_hud.level->position[1] = 650;
        g_hud.level->string = "POW " + std::to_string(P().level) + (g.levelUpTime > 0 && std::fmod(g.levelUpTime, 0.3f) < 0.15f ? "!" : "");
        g_hud.bombs->position[0] = 104, g_hud.bombs->position[1] = 92;
        g_hud.bombs->string = std::string(size_t(std::clamp(P().bombs, 0, 3)), 'o') + (P().bombs == 0 ? "-" : "");
        const uint8_t sback[4] = {20, 90, 20, 200};
        gui::DrawRect(0, 1000, 52, 1260, 88, sback);
        g_hud.score->position[0] = 1240, g_hud.score->position[1] = 70;
        g_hud.score->string = std::to_string(g.score);
        g_hud.mult->position[0] = 1240, g_hud.mult->position[1] = 108;
        if (P().level > 0) g_hud.mult->string = "x" + std::to_string(P().level + 1);
        // the mouse crosshair (ours: the original has none; the cursor's point, where the shots go)
        if (P().aimMouse && P().mouseX >= 0 && g.mode == Mode::Play) {
            const float x = P().mouseX, y = P().mouseY;
            const uint8_t c[4] = {140, 255, 50, 230}, cd[4] = {0, 0, 0, 160};
            gui::DrawRect(0, x - 13, y - 2, x + 13, y + 2, cd);
            gui::DrawRect(0, x - 2, y - 13, x + 2, y + 13, cd);
            gui::DrawRect(0, x - 12, y - 1, x - 4, y + 1, c);
            gui::DrawRect(0, x + 4, y - 1, x + 12, y + 1, c);
            gui::DrawRect(0, x - 1, y - 12, x + 1, y - 4, c);
            gui::DrawRect(0, x - 1, y + 4, x + 1, y + 12, c);
        }
    }
    // (Mode::Pause: the shared pause menu's HUD, game/pausemenu.cpp)
    if (g.mode == Mode::Dead && g.modeTime > 0.8f && !(g.mission && g.missionState == mission::kLost)) {   // (a mission: the guest's DeathWipe)
        const uint8_t wipe[4] = {20, 90, 30, uint8_t(std::clamp((g.modeTime - 0.8f) / 1.0f, 0.0f, 1.0f) * 200)};
        gui::DrawRect(0, 0, 0, 1280, 720, wipe);
    }
    if (g.messageTime > 0 && !g.message.empty()) g_hud.center->string = str(g.message);
    gui::Gui_Draw(g_hud.root.get());
}

void Dump(const char* path) {
    FILE* f = std::fopen(path, "w");
    if (!f) return;
    std::fprintf(f, "mode %s level %s goal %zu/%zu score %d time %.2f camT %.4f deaths %d\n", modeName(g.mode), g.level.c_str(), g.goal, g.goals.size(),
                 g.score, g.time, g.camT, g.deaths);
    if (P().a)
        std::fprintf(f, "player (%.3f %.3f %.3f) screen (%.3f %.3f) health %.1f level %d bits %d bombs %d kills %d\n", P().a->pos[0], P().a->pos[1],
                     P().a->pos[2], P().screen[0], P().screen[1], P().a->health, P().level, P().bits, P().bombs, P().kills);
    for (const auto& [c, n] : g.collected) std::fprintf(f, "collected %s %d\n", c.c_str(), n);
    for (const auto& [c, n] : g.totals) std::fprintf(f, "total %s %d\n", c.c_str(), n);
    std::map<std::string, int> alive;
    for (const auto& a : g.actors)
        if (!a->dead) alive[a->def]++;
    for (const auto& [d, n] : alive) std::fprintf(f, "alive %s %d\n", d.c_str(), n);
    // (the blocking pieces within 30 m of Bentley: bomb blocks, blobs)
    for (const auto& a : g.actors)
        if (!a->dead && P().a && (a->kind == Kind::BombBlock || a->kind == Kind::Blob) && len(sub(a->pos, P().a->pos)) < 30)
            std::fprintf(f, "near %s %s (%.1f %.1f) health %.0f\n", a->def.c_str(), a->name.c_str(), a->pos[0], a->pos[1], a->health);
    // the world's entities by definition / object (a growing count: something spawned and never removed)
    std::map<std::string, int> ents;
    for (const auto& e : world::Current().Entities()) ents[(e->def ? e->def->name : std::string("-")) + (e->object.empty() ? "" : " as " + e->object)]++;
    for (const auto& [d, n] : ents) std::fprintf(f, "entity %s %d\n", d.c_str(), n);
    for (const WaveDef& W : g.waves) std::fprintf(f, "wave %s pos %.4f mult %.2f started %d\n", W.name.c_str(), W.pos, W.speedMult, int(W.started));
    for (const TriggerVol& t : g.triggers)
        std::fprintf(f, "trigger %s box (%.1f %.1f %.1f)-(%.1f %.1f %.1f) enters %d\n", t.name.c_str(), t.lo[0], t.lo[1], t.lo[2], t.hi[0], t.hi[1], t.hi[2],
                     t.enters);
    for (const RespawnPt& r : g.respawns) std::fprintf(f, "respawn %s t %.4f seen %.4f..%.4f\n", r.name.c_str(), r.t, r.firstSeen, r.lastSeen);
    std::fclose(f);
}

// ---------------------------------------------------------------- the debug menu (game/debugmenu.cpp)
bool Debug_Info(dbg::MinigameInfo& out) {
    if (g.mode == Mode::Off) return false;
    out.level = g.level, out.mode = modeName(g.mode);
    out.playing = g.mode == Mode::Play || g.mode == Mode::Rewind;
    out.score = g.score;
    if (P().a) {
        out.hasPos = true;
        for (int i = 0; i < 3; ++i) out.pos[i] = P().a->pos[size_t(i)];
        out.health = P().a->health, out.maxHealth = P().a->maxHealth;
        out.special = 2, out.specialCount = P().bombs;   // (the Logic Bomb, R1 with bombs)
    }
    return true;
}
bool Debug_Win() {
    if ((g.mode != Mode::Play && g.mode != Mode::Rewind) || g.won) return false;
    winStage();   // (the final goal's win: the challenges by this run's numbers, the results)
    return true;
}
void Debug_Refill() {
    for (Player& pl : g.players)
        if (pl.a) pl.a->health = pl.a->maxHealth;
}

} // namespace ae
} // namespace game

#else   // no render layer: no minigame

namespace game::ae {
bool Active() { return false; }
void EnterFromCabinet(GameApp&) {}
void EnterStageFromCabinet(GameApp&, int) {}
bool StartLevel(GameApp&, const std::string&) { return false; }
void StartMission(GameApp&, const std::string&) {}
int MissionState() { return 2; }
int MissionScore() { return 0; }
int Players() { return 1; }
void EndMission() {}
void LeaveToArcade(GameApp&) {}
void Update(GameApp&, float, uint32_t, uint32_t) {}
void AnimFireWeapon(int) {}
void Draw() {}
bool Action(Director&, const ape::XmbNode&) { return false; }
bool Broadcast(const std::string&, const std::string&, const ape::XmbNode&) { return false; }
void Dump(const char*) {}
bool Debug_Info(dbg::MinigameInfo&) { return false; }
bool Debug_Win() { return false; }
void Debug_Refill() {}
} // namespace game::ae

#endif
