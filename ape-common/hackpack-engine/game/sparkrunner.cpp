// Spark Runner: the cabinet's game menu, the stages, the results and the save (notes/SPARKRUNNER.md). Ported from
// the executable's game mode / HUD class C8e1a08 (vf24 0x2d4de0: the per-frame state machine; FUN_002d45b8 the tilt;
// FUN_002d4460 / FUN_002d3f58 the rails; FUN_002d27a0 the time-out; the camera block at its end) and the ball C8d8320
// (vf14 0x11d9e0 the contact / bump counters and the bumpers, vf178 0x11e928 the contact listener, vfac 0x11f000 and
// FUN_0011ed78 the pickups and the atom groups), driven by the game's data: the stage packs' entity definitions
// (SparkRunner_Ball, the pickups' ItemCollect / Scoring, the bumpers' Bumper strength, the magnetic fences), the
// stages' GAMEPLAY spawners, Goals.xmb (the time limit, the goal trigger), the directors and the
// Mechanic.SparkRunner.* tuning. The ball is a bphys body as the original's hkpRigidBody (notes/PHYSICS.md); the
// tilt is the world's gravity (game/tilt.h).
#include "sparkrunner.h"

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
#include <set>
#include <tuple>
#include <string>
#include <vector>

#include <GLFW/glfw3.h>

#include "agl/agl_internal.h"
#include "../ape/ape.h"
#include "../ape/core.h"
#include "../ape/leveldef.h"
#include "../ape/tune.h"
#include "../middleware/sound.h"
#include "../ui/gui_render.h"
#include "../ui/gui_widget.h"
#include "../world/hud3d.h"
#include "../world/world.h"
#include "arcade.h"
#include "minigame_mission.h"
#include "director.h"
#include "freezescreen.h"
#include "leakcheck.h"
#include "game.h"
#include "gui.h"
#include "hackpack/hp_install.h"
#include "tilt.h"
#include "world/goals.h"
#if BENTLEY_PHYSICS
#include "bphys.h"
#include "bphys_native.h"
#endif

namespace game {
namespace sr {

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
std::string str(const std::string& k0, long number = -1) {
    const std::string k = !k0.empty() && k0[0] == '$' ? k0.substr(1) : k0;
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

// Mechanic.SparkRunner.* (FUN_002f7250 registers them; the stock tuning may override)
ape::TuneRef s_gravity("Mechanic.SparkRunner.Gravity");               // 9.8: x 2 = the tilt's gravity, the factor 9.75
ape::TuneRef s_maxVelocity("Mechanic.SparkRunner.MaxVelocity");       // 46: no tilt along the velocity beyond it
ape::TuneRef s_cameraDist("Mechanic.SparkRunner.CameraDist");         // 120: the camera's height over the ball
ape::TuneRef s_cameraFov("Mechanic.SparkRunner.CameraFov");           // 45
ape::TuneRef s_cameraLead("Mechanic.SparkRunner.CameraLeadScalar");   // 0: x the mean of the last velocities
ape::TuneRef s_cameraBlend("Mechanic.SparkRunner.CameraBlendRate");   // 0.25 per frame
ape::TuneRef s_velocitySamples("Mechanic.SparkRunner.NumVelocitySamples");   // 16
ape::TuneRef s_railVel("Mechanic.SparkRunner.RailVel");               // 68 (the director's RailVelocity too)
ape::TuneRef s_jumpVel("Mechanic.SparkRunner.JumpVel");               // 105
ape::TuneRef s_projectRadiusMax("Mechanic.SparkRunner.ProjectRadiusMax");   // 10: a rail this close catches the ball
ape::TuneRef s_jumpRadiusMax("Mechanic.SparkRunner.JumpRadiusMax");   // 30
ape::TuneRef s_jumpRadiusMin("Mechanic.SparkRunner.JumpRadiusMin");   // 0.5
ape::TuneRef s_stickDeadZone("Mechanic.SparkRunner.AnalogStickDeadZone");   // 0.5 (the rails' jump stick)
ape::TuneRef s_pitchCurve("Mechanic.SparkRunner.PitchBendCurveType");   // 0: the rolling sound's bend, linear
ape::TuneRef s_jumpAccel("Mechanic.SparkRunner.JumpAccel");           // 0.4: the rail jump's arc
ape::TuneRef s_maxTrailAlpha("Mechanic.SparkRunner.MaxTrailAlpha");       // 0.75: a new trail sample's alpha
ape::TuneRef s_trailAlphaDecay("Mechanic.SparkRunner.TrailAlphaDecay");   // 1 per second
ape::TuneRef s_trailTexture("Mechanic.SparkRunner.TrailTexture");         // traila_c.tga (a hash)
ape::TuneRef s_trailMaxTexture("Mechanic.SparkRunner.TrailMaxSpeedTexture");
ape::TuneRef s_trailMaxColor("Mechanic.SparkRunner.TrailMaxSpeedColor");
ape::TuneRef s_pointCounterTime("Mechanic.SparkRunner.PointCounterDisplayTime");
ape::TuneRef s_showController("Mechanic.SparkRunner.ShowController");

float tune(const ape::TuneRef& t, float def) { return t->f != 0 ? t->f : def; }

arcade::Arcade g_arcade("SparkRunner", "SR", "SR");

// ---------------------------------------------------------------- level resources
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

// ---------------------------------------------------------------- splines (the rails)
struct Spline {
    std::string name;
    std::vector<V3> pts;
    std::vector<float> s;   // 0..1, by length
    float length = 0;
    bool ok() const { return pts.size() >= 2 && length > 0; }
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
    // FUN_0045cd9c: the closest parameter and its distance
    float closest(V3 p, float* dist) const {
        float best = 1e30f, bt = 0;
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const V3 ab = sub(pts[i + 1], pts[i]);
            const float l2 = dot(ab, ab);
            const float u = l2 > 0 ? std::clamp(dot(sub(p, pts[i]), ab) / l2, 0.0f, 1.0f) : 0;
            const V3 c = add(pts[i], mul(ab, u));
            const float d = len(sub(p, c));
            if (d < best) best = d, bt = s[i] + (s[i + 1] - s[i]) * u;
        }
        if (dist) *dist = best;
        return bt;
    }
};
Spline splineFrom(const std::string& name, const std::vector<std::array<float, 9>>& P, const Mat4& w) {
    Spline sp;
    sp.name = name;
    if (P.empty()) return sp;
    auto pos = [&](size_t i) { return w.point({P[i][0], P[i][1], P[i][2]}); };
    auto c1 = [&](size_t i) { return w.point({P[i][3], P[i][4], P[i][5]}); };
    auto c2 = [&](size_t i) { return w.point({P[i][6], P[i][7], P[i][8]}); };
    auto v3 = [](const world::Vec3& v) { return V3{v[0], v[1], v[2]}; };
    sp.pts.push_back(v3(pos(0)));
    for (size_t i = 0; i + 1 < P.size(); ++i) {
        const V3 p0 = v3(pos(i)), p3 = v3(pos(i + 1)), o = v3(c1(i)), n = v3(c2(i));
        for (int k = 1; k <= 16; ++k) {
            const float t = float(k) / 16, u = 1 - t;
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

// ---------------------------------------------------------------- the stage's things
enum class Kind { Pickup, Bumper, Fence, Obstacle, Prop, Goal };
struct Actor {
    Kind kind = Kind::Prop;
    int entity = -1;
    std::string def, name, group;    // group: the atom group (its spawner group PNTC) for AtomB
    V3 pos{};
    float radius = 2;
    // pickups (ItemCollect + Scoring)
    std::string collectType;         // score / time / pause
    float collectValue = 0;
    int score = 0, groupScore = 0;
    float groupTime = 0;             // h_da297d6f: the group's time limit (7.5 s)
    world::PointPickupMotion scoreMotion;
    std::vector<std::string> classes;
    bool taken = false;
    // bumpers (Bumper strength) / fences
    float strength = 0;
    std::string bumpScript;          // ScriptCollision
    bool touching = false, touched = false;   // (a contact with the ball this frame / the frame before)
    bool solid = true;               // the magnetic fences: off until a magnet
    float onTime = 0;
    std::string listens;             // the group its lifetime RegisterListener's (the magnets': MagneticFences)
#if BENTLEY_PHYSICS
    bphys::BodyId body = bphys::kNoBody;
    // the def's <ColPart>s (or its colObjName): the prop file's bodies at their place in the prop, the keyframed ones
    // following their part (STATIC_FallingBoardADoorA ...) as it animates
    struct ColPart {
        bphys::BodyId body = bphys::kNoBody;
        Mat4 local;                  // the body in the prop's space (the prop file's transform)
        int part = -1;               // the entity part it follows (-1: the root)
        bool keyframed = false;
    };
    std::vector<ColPart> cols;
#endif
    // the moving obstacles (h_bc6fa23b: FallingBoard / SlidingPlatform / RotatingBoard; C8d9930, its def C8d9918
    // FUN_001669d8): seven timed states (0x89fa74: 0, offIdle, RampUp, 3, onIdle, 5, RampDown), each state's length from
    // the def (d5f932f0, h_eabe8e36, h_800acf3a, f9217a56, h_7ba17740, a9262fcf, Doesn_Threshold (a88c3581)); unset = -1:
    // passed at once (onIdle: held for ever)
    int phase = -1;
    float phaseTime = 0;
    float stateLen[7] = {-1, -1, -1, -1, -1, -1, -1};
    float startTime = 0;   // h_7b2f95a0 (FUN_00167d60: the cycle advanced by it at the start)
};

// the magnets' parts (their lifetimes RegisterListener group="MagneticFences": hidden, no collision; `activate`: collision
// and visible for 10 s): the fences (MagneticFenceA / B, guard rails) and the pits (MagneticPitA / B: ramps over a gap)
bool magnetic(const Actor& a) { return a.kind == Kind::Fence; }
// the group a lifetime script registers its entity with (its RegisterListener action, any state): the props a broadcast
// to that group reaches
std::string listenerGroup(const std::string& lifetime) {
    std::function<std::string(const ape::XmbNode&)> find = [&](const ape::XmbNode& n) -> std::string {
        for (ape::XmbNode c = n.FirstChild(); c; c = c.NextSibling()) {
            if (c.NameHash() == ape::HashName("RegisterListener")) return attr(c, "group");
            if (std::string g = find(c); !g.empty()) return g;
        }
        return {};
    };
    const ape::XmbNode d = lifetime.empty() ? ape::XmbNode() : Director_Def(lifetime);
    return d ? find(d) : std::string();
}

struct TriggerVol {
    std::string name, defName, component, script, deathType;
    V3 lo{}, hi{};
#if BENTLEY_PHYSICS
    bphys::ShapeRef shape;
    bphys::Transform xf;
    bphys::BodyId body = bphys::kNoBody;
#endif
    bool inside = false;
    bool once = false;
    int enters = 0;
};

struct Spawner {
    std::string name, def, group;   // the PNTC, the entity def, its group PNTC
    Mat4 where;
    bool scripted = false, spawned = false, forceName = false;
};

enum class Mode { Off, Menu, Loading, Intro, Countdown, Play, Win, Dead, Fail, Pause };
constexpr float kCountHold = 0.8f, kGoHold = 0.5f;   // the countdown's hold before the CountDown HUD, Go! to the release
const char* modeName(Mode m) {
    static const char* n[] = {"Off", "Menu", "Loading", "Intro", "Countdown", "Play", "Win", "Dead", "Fail", "Pause"};
    return n[int(m)];
}
// the ball's sub-states while playing (vf24 states 2..5: rolling, onto a rail, grinding, the jump to another)
enum class Ball { Roll, ToRail, Grind, Jump };

struct State {
    Mode mode = Mode::Off;
    float modeTime = 0;
    int gameIndex = 0;
    bool fromGrid = true;
    // a mission of another game (Sly 4's hacking, StartMission): the level by name with the host job's goals
    // (minigame_mission.h), no arcade; 1 won, 2 left
    bool mission = false;
    std::string missionLevel;
    int missionState = 0;
    int missionDeaths = 0;
    bool doScoring = true;   // LevelParams DoScoring (the score HUD and its pop-ups; Sly 4's story hacks have none)   // (the autoplay's falls in this mission: the stall assist after 3)
    std::string level;
    ape::ApeLevel apeLevel;
    std::vector<LevelXmb> xmbs;
    std::vector<std::unique_ptr<Actor>> actors;
    std::vector<TriggerVol> triggers;
    std::vector<Spawner> spawners;
    std::vector<Spline> rails;
#if BENTLEY_PHYSICS
    std::unique_ptr<bphys::World> world;
    bphys::BodyId ball = bphys::kNoBody;
    bphys::BodyCinfo ballCinfo;
    std::map<std::string, bphys::BodyCinfo> propShapes;   // COL_<prop> from the props' files
#endif
    size_t staticBodies = 0;
    int ballEntity = -1;
    V3 spawn{};                       // the ball's start (Spawn_Player_* + 2.3 up: vf24 state 1)
    V3 goalPos{};
    float deathPlane = -75;           // LevelParams Mechanic DeathPlane
    // the run
    float timeLimit = 45, timeLeft = 45, freeze = 0, elapsed = 0;
    float timeWarn = 10;   // GoalTimer h_d4a5405e (FUN_00266848, default 10): the last seconds the Timer HUD ticks
    int timerSecond = -1;
    int score = 0;
    std::map<std::string, int> collected, totals;
    int contacts = 0, bumps = 0;
    int stageGen = 0;                 // (counts the stages' pieces built: the autopilot's tables of them)
    bool won = false, maxSpeed = false;
    float maxSpeedTime = 0;
    std::string goalTrigger, winScript, goalActivate;
    // the play goal's nested goal sets that are not its NOR time limit (Sly 4's Spark Runner01: the SEQUENTIAL
    // "Tutorials" set: freeplay -> tutorial2 (ScriptActivate Tutorial_SR01_02_Start, the RIGHT prompt and its VO) ->
    // freeplay2 -> tutorial3 (Tutorial_SR01_03_Start, the UP prompt)), run by the shared goal tree (world::Goals, the
    // original's generic goal sets FUN_00322d88) while the play goal is active; the trigger enters reach them
    std::vector<ape::XmbNode> goalSubSets;
    std::vector<std::unique_ptr<world::Goals>> goalSubs;
    // the rails' speed (DAT_0108562c): the mechanic's start sets it to Mechanic.SparkRunner.RailVel (FUN_003e6058), the
    // director's RailVelocity action (h_b6cd6ff1, FUN_00091cd0) sets it (Sly 4's Tutorial_SR01_01: 51; the Hackpack's
    // stages: 68, the tuning's); the grind (FUN_003e7d78) and the rail pull ride at it
    float railVel = 68;
    std::string checkPoint;           // the goal set's checkPoint (Spawn_Player_LevelA): the ball's spawn point
    float winWait = -1.0f;
    float winHandoffTime = 0.0f;
    bool winScoreShown = false;
    std::vector<std::string> goalScripts;
    // the atom groups (FUN_0011ed78): group -> (time since its first, its limit, left)
    struct GroupRun { float t = 0, limit = 0; int left = 0, total = 0; bool running = false; };
    std::map<std::string, GroupRun> groups;
    // the ball
    Ball ballState = Ball::Roll;
    V3 ballPos{}, ballVel{};
    int railIndex = -1;
    float railT = 0, railDir = 1;
    int jumpRail = -1;
    float jumpRailT = 0;
    // the tilt (FUN_002d45b8): the input, the 0.25 s average, the gravity last set
    tilt::Input input;
    V3 cursorTiltSample{};
    tilt::Averager accel;
    V3 gravity{0, -19.6f, 0};
    V3 worldTilt{0, 0, 0};
    // the camera
    V3 camTarget{}, camPos{};
    std::vector<V3> velSamples;
    size_t velNext = 0;
    // the trail (C8e1a08 +0x60: 64 samples of (alpha, the ball's position), the newest at +0x860)
    struct TrailSample { float alpha = 0; V3 pos{}; };
    std::array<TrailSample, 64> trail{};
    int trailHead = 0;
    float trailHalfWidth = 0;
    // the original's camera (vf24's end: rows +X, +Z, -Y) shows +Z up the screen; in our right-handed camera (x right, y
    // up, looking down -z) that is x = -X, y = +Z, z = +Y (RPCS3 sr1e: the tilt to +Z rolls the ball up the screen,
    // shot_play_005450; the start bowl's capacitors above it, shot_play_005300)
    V3 screenRight{-1, 0, 0}, screenUp{0, 0, 1};
    // messages, effects
    std::string message;
    float messageTime = 0;
    world::PointPickups scorePopups{"PointCounter"};
    snd::Handle rollSound = 0;
    bool autoplay = false;
    // traces
    float traceT = 0;
    bool countdownSoundPlayed[4] = {false, false, false, false};
};
State g;
// the stage's counters (--leak-check)
const bool g_leakCounters = [] {
    leak::Provide("sr.actors", [] { return double(g.actors.size()); });
#if BENTLEY_PHYSICS
    leak::Provide("sr.bodies", [] { return g.world ? double(g.world->bodyCount()) : 0.0; });
#endif
    return true;
}();

// the in-game cutscenes (LevelParams Mechanic CutsceneBegin: SparkRunnerBegin / SparkRunnerBegin2; the goal's
// ScriptComplete: WinSparkRunner): Super Bentley (SparkRunner_Bentley) at Spawn_IGC_Start / _End, the camera
// (Camera_Default) parented to a SparkRunner_CameraAnchor there and playing SparkRunner_Camera_Intro / _JobComplete
// (the sequence waits for it), then the camera eased back over EaseOutTime (h_99f875fe)
struct Igc {
    const world::AnimClip* clip = nullptr;   // the camera's clip
    float t = 0;
    Mat4 anchor;                             // the anchor's world transform when the camera was parented
    bool parented = false;
    Mat4 cam;                                // the cutscene's camera (the last placed)
    float fov = 45;
    bool active = false;                     // a cutscene camera is up
    float easeOut = 0, easeT = 0;            // the ease back to the game camera
    bool easing = false;
    bool done = false;                       // the cutscene's script ran to its end (the intro: the countdown next)
    Director* script = nullptr;              // the cutscene's director (its sequence running = the cutscene)
    bool seenSequence = false;
};
Igc g_igc;

void trailClear() {
    for (auto& t : g.trail) t = {};
    g.trailHead = 0;
    g.trailHalfWidth = 0;
}

bool g_failWipe = false;   // (the fail's wipe started for this Mode::Fail)
void setMode(Mode m) {
    ape::TraceCall("SR_Mode", "%s @%d", modeName(m), ape::Frame());
    // (the stage's ChallengeMenu HUD and its blur go with the menus: FUN_002d230c when the state changes)
    if (m != Mode::Menu) g_arcade.ChallengeHudHide();
    g.mode = m;
    g.modeTime = 0;
    g_failWipe = false;
}

const world::EntityDef* defOf(const std::string& name) { return world::Current().Def(name); }
world::Entity* entityOf(int id) { return id >= 0 ? world::Current().Get(id) : nullptr; }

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
void readComponents(Actor& a, const world::EntityDef& def) {
    for (const ape::XmbNode& c : componentsOf(def)) {
        if (c.NameHash() == ape::HashName("Scoring")) {
            a.score = iattr(c, "Score", 0);
            a.groupScore = iattr(c, "GroupScore", 0);
            a.groupTime = fattr(c, "h_da297d6f", 7.5f);
            constexpr V3 zero{};
            c.GetVec3(key("EndPOS"), a.scoreMotion.target.data(), zero.data());
            a.scoreMotion.startSpeed = fattr(c, "StartVel", a.scoreMotion.startSpeed);
            a.scoreMotion.spring = fattr(c, "speed", a.scoreMotion.spring);
            a.scoreMotion.damping = fattr(c, "Damp", a.scoreMotion.damping);
            if (std::string cls = attr(c, "CollectClass"); !cls.empty()) a.classes.push_back(std::move(cls));
            for (ape::XmbNode cc = c.FirstChild("CollectClass"); cc; cc = cc.NextSibling("CollectClass")) a.classes.push_back(attr(cc, "class"));
        } else if (c.NameHash() == ape::HashName("Bumper")) {
            a.strength = fattr(c, "strength", 50);
        }
    }
}

// ---------------------------------------------------------------- physics (ape-physics)
#if BENTLEY_PHYSICS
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
#endif

// the trigger definitions (Trigger / TriggerFX / TriggerDeath / TriggerCamera: objPrefix), longest prefix first
const world::EntityDef* triggerDef(const std::string& body) {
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
    return best;
}

#if BENTLEY_PHYSICS
void onContact(const bphys::ContactEvent& c);
bool noteBumperContact(bphys::BodyId other);
#endif
void loadPhysics() {
#if BENTLEY_PHYSICS
    g.world = std::make_unique<bphys::World>();
    g.world->onContact = onContact;
    g.world->onToiContact = [](bphys::BodyId moving, bphys::BodyId fixed) {
        if (moving == g.ball) noteBumperContact(fixed);
    };
    g.ball = bphys::kNoBody;
    g.propShapes.clear();
    g.staticBodies = 0;
    std::map<uint32_t, bphys::BodyCinfo> kit;   // STATIC_<piece> -> its COLSTATIC_<piece> body
    static const bool debug = std::getenv("BENTLEY_SR_PHYS_DEBUG") != nullptr;
    for (const Resource& r : resources(g.apeLevel, "HVK")) {
        bphys::HkxPhysics hk;
        std::string err;
        if (!bphys::loadNativePhysics(r.data.data(), r.data.size(), hk, &err)) {
            ape::Log("sparkrunner: %s: %s", r.path.c_str(), err.c_str());
            continue;
        }
        const bool levelFile = r.path.find("Levels\\") == 0 || r.path.find("Levels/") == 0;
        for (const bphys::BodyCinfo& b : hk.bodies) {
            if (debug)
                ape::Log("phys %s: %s motion %d at (%.1f %.1f %.1f) filter %x", r.path.c_str(), b.name.c_str(), int(b.motion), b.position.x, b.position.y, b.position.z,
                         b.collisionFilterInfo);
            if (!levelFile) {
                // a prop's file (COL_Atom, COL_BumperFenceA, COL_SparkRunnerBall ...): shapes for the instances
                if (b.name.rfind("COL_", 0) == 0) g.propShapes.emplace(b.name, b);
                continue;
            }
            if (b.name.rfind("Trigger", 0) == 0) {
                TriggerVol t;
                t.name = b.name;
                const world::EntityDef* td = triggerDef(b.name);
                if (td) {
                    t.defName = td->name;
                    t.script = attr(td->node, "ScriptLifetime");
                    t.once = td->triggerOnce;
                    t.deathType = attr(td->node, "DeathType");
                }
                t.shape = b.shape;
                t.xf.r = b.rotation, t.xf.t = b.position;
                const bphys::Aabb box = b.shape->aabb(t.xf, 0);
                t.lo = {box.lo.x, box.lo.y, box.lo.z}, t.hi = {box.hi.x, box.hi.y, box.hi.z};
                bphys::BodyCinfo tb = b;
                tb.trigger = true;
                tb.motion = bphys::MotionType::Fixed;
                t.body = g.world->addBody(tb);
                static const bool list = std::getenv("BENTLEY_SR_TRIGGERS") != nullptr;   // (developers: the boxes)
                if (list)
                    ape::Log("sparkrunner: trigger %s (%s) (%.2f %.2f %.2f) - (%.2f %.2f %.2f)", t.name.c_str(), t.defName.c_str(), t.lo[0], t.lo[1], t.lo[2],
                             t.hi[0], t.hi[1], t.hi[2]);
                g.triggers.push_back(std::move(t));
                continue;
            }
            if (b.motion != bphys::MotionType::Fixed) continue;
            if (b.name.rfind("COLSTATIC_", 0) == 0) {
                kit.emplace(ape::HashName("STATIC_" + b.name.substr(10)), b);
                continue;
            }
            g.world->addBody(b);
            ++g.staticBodies;
        }
    }
    // the kit's pieces at the level's instances (the boards, the walls, the bowls)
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
        ++g.staticBodies;
    }
    ape::Log("sparkrunner: physics: %zu fixed bodies, %zu triggers, %zu prop shapes", g.staticBodies, g.triggers.size(), g.propShapes.size());
#endif
}

#if BENTLEY_PHYSICS
// a prop's COL_ shape at an instance (COL_<def's colObjName>)
Mat4 matOf(const bphys::Vec3& t, const bphys::Quat& q) {
    Mat4 m = world::Translate({t.x, t.y, t.z});
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    const float r[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
                           {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
                           {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)}};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) m.at(i, j) = r[i][j];
    return m;
}
// a prop's COL_ body at an instance: the prop file's transform is the body's place in the prop (COL_BowlCupFinishAPivotA
// 6.5 under the cup's origin)
bphys::BodyId propBody(const std::string& colName, const Mat4& at, bool trigger, void* user, Mat4* localOut = nullptr, bool keyframed = false) {
    const auto it = g.propShapes.find(colName);
    if (it == g.propShapes.end() || !g.world) return bphys::kNoBody;
    bphys::BodyCinfo b = it->second;
    const Mat4 local = matOf(b.position, b.rotation);
    if (localOut) *localOut = local;
    const Mat4 w = at * local;
    b.name = colName;
    b.position = {w.at(0, 3), w.at(1, 3), w.at(2, 3)};
    b.rotation = quatOf(w);
    b.motion = keyframed ? bphys::MotionType::Keyframed : bphys::MotionType::Fixed;
    b.quality = keyframed ? bphys::Quality::Keyframed : bphys::Quality::Fixed;
    b.mass = 0;
    b.trigger = trigger;
    const bphys::BodyId id = g.world->addBody(b);
    if (bphys::Body* body = g.world->body(id)) body->userData = user;
    return id;
}
#endif

// ---------------------------------------------------------------- the ball (C8d8320, COL_SparkRunnerBall)
// The original: a sphere r 2.7357, mass 5, inverse inertia 0.0668, angular damping 0.05, friction 0.5, restitution
// 0.4, allowed penetration 0.1, quality MOVING (TOI against the level), filter layer 4 group 0xf at the spawn, layer 8
// group 0x10 while playing; fixed (setMotionType) during the countdown and the win, its gravity factor 0 then and 9.75
// (Mechanic.SparkRunner.Gravity as an hkHalf) while playing, max velocities 117 / 72 (packed) while playing.
// the ball's definition: LevelParams <Player playerControllableDefName> (the player slot's controllable, made from it
// and named Player01_Controllable, as System Cracker's ships; every Spark Runner level: SparkRunner_Ball)
std::string ballDef() {
    for (const LevelXmb& x : g.xmbs)
        if (std::memcmp(x.kind, "LVLF", 4) == 0)
            if (const ape::XmbNode lp = x.doc->Root(0))
                if (const ape::XmbNode n = lp.FirstChild("Player")) return attr(n, "playerControllableDefName");
    return std::string();
}

void ballMake() {
#if BENTLEY_PHYSICS
    if (!g.world) return;
    bphys::BodyCinfo b;
    // the ball's body: its definition's colObjName (LevelParams' playerControllableDefName, SparkRunner_Ball:
    // COL_SparkRunnerBall)
    const world::EntityDef* bd = defOf(ballDef());
    const auto it = g.propShapes.find(bd ? attr(bd->node, "colObjName") : std::string());
    if (it != g.propShapes.end()) b = it->second;
    else {
        b.shape = std::make_shared<bphys::SphereShape>(2.7357f);
        b.mass = 5;
        b.inertiaInvLocal = {0.0668f, 0.0668f, 0.0668f};
        b.angularDamping = 0.05f;
        b.material.friction = 0.5f, b.material.restitution = 0.4f;
        b.allowedPenetrationDepth = 0.1f;
    }
    b.name = "SparkRunner_Ball";
    b.motion = bphys::MotionType::SphereInertia;
    b.quality = bphys::Quality::Moving;
    b.position = {g.spawn[0], g.spawn[1], g.spawn[2]};
    b.rotation = bphys::Quat{};
    b.linearVelocity = {0, 0, 0}, b.angularVelocity = {0, 0, 0};
    b.collisionFilterInfo = 0xf0004;
    b.gravityFactor = 0;
    g.ballCinfo = b;
    g.ball = g.world->addBody(b);
    g.world->setMotionType(g.ball, bphys::MotionType::Fixed);
#endif
}
// the countdown / the win: the ball held (fixed) at a point, no gravity
void ballHold(V3 p) {
#if BENTLEY_PHYSICS
    if (!g.world || g.ball == bphys::kNoBody) return;
    bphys::Transform x;
    x.t = {p[0], p[1], p[2]};
    if (const bphys::Body* b = g.world->body(g.ball)) x.r = b->xf.r;
    g.world->setMotionType(g.ball, bphys::MotionType::Fixed);
    g.world->setTransform(g.ball, x);
    g.world->setLinearVelocity(g.ball, {0, 0, 0});
    g.world->setAngularVelocity(g.ball, {0, 0, 0});
    g.world->setGravityFactor(g.ball, 0);
    g.world->setGravity({0, 0, 0});
#endif
    g.ballPos = p, g.ballVel = {0, 0, 0};
}
// OnCountdownDone (vf24 state 0x15 -> 2): dynamic, gravity factor 9.75, the max velocities 117 / 72, layer 8
void ballRelease() {
#if BENTLEY_PHYSICS
    if (!g.world || g.ball == bphys::kNoBody) return;
    g.world->setMotionType(g.ball, bphys::MotionType::SphereInertia);
    g.world->setGravityFactor(g.ball, bphys::halfToFloat(bphys::floatToHalf(tune(s_gravity, 9.8f))));
    g.world->setMaxVelocities(g.ball, bphys::unpackMaxVelocity(117), bphys::unpackMaxVelocity(72));
    g.world->setFilterInfo(g.ball, 0x100008);
    g.world->setLinearVelocity(g.ball, {0, 0, 0});
    g.world->activate(g.ball);
#endif
}

// ---------------------------------------------------------------- the HUD
struct Hud {
    std::unique_ptr<gui::Widget> root;
    gui::Widget *score = nullptr, *timer = nullptr, *center = nullptr, *message = nullptr, *prompt = nullptr, *hint = nullptr;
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
    g_hud.root->name = "SparkRunnerHud";
    static const uint8_t yellow[4] = {0xe8, 0xe0, 0x40, 0xff}, green[4] = {0x8c, 0xff, 0x32, 0xff}, white[4] = {255, 255, 255, 255};
    g_hud.score = addLabel(g_hud.root.get(), 1100, 111, 0.6f, yellow, "MC");
    g_hud.timer = addLabel(g_hud.root.get(), 640, 617, 0.6f, yellow, "MC");
    g_hud.center = addLabel(g_hud.root.get(), 640, 300, 1.2f, green, "MC");
    g_hud.message = addLabel(g_hud.root.get(), 640, 390, 0.5f, white, "MC");
    g_hud.prompt = addLabel(g_hud.root.get(), 640, 470, 0.42f, white, "MC");
    g_hud.hint = addLabel(g_hud.root.get(), 640, 505, 0.32f, white, "MC");
}

// ---------------------------------------------------------------- the stage: spawners, goals, props
void parseGameplay() {
    g.spawners.clear();
    std::map<std::string, bool> groupScripted;   // the Sly_SpawnerGroup's SpawnBaseOnScript
    std::vector<std::pair<std::string, ape::XmbNode>> spawnerNodes;
    for (const LevelXmb& x : g.xmbs) {
        if (std::memcmp(x.kind, "GMTF", 4) != 0) continue;
        const ape::XmbNode gp = x.doc->FindRoot("GAMEPLAY");
        for (ape::XmbNode n = gp ? gp.FirstChild("node") : ape::XmbNode(); n; n = n.NextSibling("node")) {
            const std::string type = attr(n, "Type");
            if (type == "Sly_SpawnerGroup") {
                const bool scripted = attr(n, "SpawnMode") == "SpawnBaseOnScript";
                for (ape::XmbNode as = n.FirstChild("association"); as; as = as.NextSibling("association")) groupScripted[attr(as, "Value")] = scripted;
            } else if (type == "Sly_EntitySpawner") {
                spawnerNodes.emplace_back(attr(n, "EntityDefName"), n);
            }
        }
    }
    const world::World& w = world::Current();
    const hp::Level& S = w.Scene();
    for (const auto& [def, n] : spawnerNodes) {
        const bool scripted = attr(n, "SpawnMode") == "SpawnBaseOnScript";
        for (ape::XmbNode as = n.FirstChild("association"); as; as = as.NextSibling("association")) {
            Spawner sp;
            sp.name = attr(as, "Value"), sp.def = def;
            sp.forceName = iattr(n, "ForceUseSpawnerNameAsObjName", 0) != 0;
            const hp::Instance* in = w.Instance(sp.name);
            if (!in) {
                // (the scene's names are cut at 31 characters: match by the name hash)
                const auto it = S.instanceByName.find(ape::HashName(sp.name));
                if (it != S.instanceByName.end()) in = &S.instances[size_t(it->second)];
            }
            if (!in) continue;
            sp.where = w.InstanceWorld(*in);
            if (in->parent >= 0 && size_t(in->parent) < S.instances.size()) sp.group = S.instances[size_t(in->parent)].name;
            const auto gs = groupScripted.find(sp.group);
            sp.scripted = scripted || (gs != groupScripted.end() && gs->second);
            g.spawners.push_back(sp);
        }
    }
    ape::Log("sparkrunner: %zu spawners", g.spawners.size());
}

Actor* addPickup(const std::string& defName, const Mat4& at, const std::string& name, const std::string& group, int existingEntity) {
    world::World& w = world::Current();
    const world::EntityDef* d = defOf(defName);
    if (!d) return nullptr;
    world::Entity* e = existingEntity >= 0 ? w.Get(existingEntity) : w.Spawn(defName, at, name);
    if (!e) return nullptr;
    d->node.GetBool(key("LockY"), &e->lockRenderY, false);
    auto a = std::make_unique<Actor>();
    a->kind = Kind::Pickup;
    a->entity = e->id, a->def = defName, a->name = name, a->group = group;
    a->pos = posOf(at);
    a->collectType = attr(d->node, "CollectType");
    a->collectValue = fattr(d->node, "CollectValue", 0);
    readComponents(*a, *d);
    a->radius = 2.5f;
#if BENTLEY_PHYSICS
    const std::string col = attr(d->node, "colObjName");
    if (!col.empty()) {
        a->body = propBody(col, at, true, a.get());
        if (const bphys::Body* b = g.world ? g.world->body(a->body) : nullptr) {
            const bphys::Aabb bb = b->shape->aabb(b->xf, 0);
            a->radius = std::max({bb.hi.x - bb.lo.x, bb.hi.y - bb.lo.y, bb.hi.z - bb.lo.z}) * 0.5f;
        }
    }
#endif
    for (const std::string& c : a->classes) ++g.totals[c];
    if (!group.empty() && a->groupScore > 0) {
        State::GroupRun& gr = g.groups[group];
        ++gr.total, ++gr.left;
    }
    Actor* out = a.get();
    g.actors.push_back(std::move(a));
    return out;
}

void spawnGroup(const std::string& group) {
    for (Spawner& sp : g.spawners) {
        if (sp.spawned || (sp.group != group && sp.name != group)) continue;
        sp.spawned = true;
        addPickup(sp.def, sp.where, sp.forceName ? sp.name : std::string(), sp.group, -1);
    }
}

// Place Spark Runner's scenery and adopt its interactive props as entities.
void placeProps() {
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
    const auto propDef = [&](const hp::Instance& in) -> const world::EntityDef* {
        if (in.kind != "GINS" || in.parent >= 0 || in.name.rfind("INST_", 0) != 0) return nullptr;
        const auto it = byGeom.find(in.defHash);
        return it == byGeom.end() ? nullptr : it->second;
    };
    // Spark Runner's placed iProps lack 0x400. Adopt instantiates their prefab
    // children and applies the animation used by the keyframed collision.
    w.ExpandPrefabs(false, [&](const hp::Instance& in) { return !propDef(in); });
    int n = 0;
    for (const hp::Instance& in : S.instances) {
        const world::EntityDef* d = propDef(in);
        if (!d) continue;
        world::Entity* e = w.Adopt(in.name, d->name);
        if (!e) continue;
        ++n;
        const Mat4 at = e->base;
        if (d->node.NameHash() == ape::HashName("ItemCollect")) {
            addPickup(d->name, at, in.name, std::string(), e->id);
            continue;
        }
        auto a = std::make_unique<Actor>();
        a->entity = e->id, a->def = d->name, a->name = in.name;
        a->pos = posOf(at);
        readComponents(*a, *d);
        a->bumpScript = attr(d->node, "ScriptCollision");
        const std::string col = attr(d->node, "colObjName");
        a->listens = listenerGroup(d->lifetime);
        if (a->strength > 0) a->kind = Kind::Bumper;
        // the magnets' parts (MagneticFenceA / B, the pits' ramps): their lifetimes listen to a group, hidden and
        // without collision until its broadcast (Magnet_Lifetime's activate)
        else if (!a->listens.empty()) a->kind = Kind::Fence, a->solid = false;
        else if (d->node.NameHash() == ape::HashName("PressDeactivate")) a->kind = Kind::Goal;   // (BowlCupFinishA)
        else if (d->node.NameHash() == 0xbc6fa23bu || d->node.NameHash() == 0x93def0c4u) a->kind = Kind::Obstacle;
#if BENTLEY_PHYSICS
        // the collision: its <ColPart>s, else its colObjName
        auto addCol = [&](const std::string& name, const std::string& partName, bool keyframed) {
            Actor::ColPart cp;
            cp.keyframed = keyframed;
            if (!partName.empty())
                for (size_t pi = 0; pi < e->parts.size(); ++pi) {
                    const int inst = e->parts[pi].instance;
                    if (inst >= 0 && ape::HashName(w.Render()->instances[size_t(inst)].name) == ape::HashName(partName)) cp.part = int(pi);
                }
            cp.body = propBody(name, at, false, a.get(), &cp.local, keyframed);
            if (cp.body == bphys::kNoBody) return;
            if (a->body == bphys::kNoBody) a->body = cp.body;
            if (magnetic(*a)) g.world->setFilterInfo(cp.body, bphys::GroupFilter::calcFilterInfo(31));
            a->cols.push_back(cp);
        };
        bool anyPart = false;
        for (ape::XmbNode cp = d->node.FirstChild("ColPart"); cp; cp = cp.NextSibling("ColPart")) {
            anyPart = true;
            addCol(attr(cp, "colObjName"), attr(cp, "PartName"), iattr(cp, "IsKeyframed", 0) != 0);
        }
        if (!anyPart && !col.empty()) addCol(col, std::string(), false);
#endif
        if (a->kind == Kind::Obstacle) {
            static const char* keys[7] = {"h_d5f932f0", "h_eabe8e36", "h_800acf3a", "h_f9217a56", "h_7ba17740", "h_a9262fcf", "h_a88c3581"};
            for (int i = 0; i < 7; ++i) a->stateLen[i] = fattr(d->node, keys[i], -1);
            a->startTime = fattr(d->node, "h_7b2f95a0", 0);
        }
        g.actors.push_back(std::move(a));
    }
#if BENTLEY_PHYSICS
    // layer 31: the magnetic fences while off (no collisions with anything)
    if (g.world) g.world->filter().layerMask[31] = 0, [] {
        for (int l = 0; l < 32; ++l) g.world->filter().layerMask[l] &= ~(1u << 31);
    }();
#endif
    ape::Log("sparkrunner: %d iProps adopted", n);
}

void loadGoals() {
    g.timeLimit = 0;
    g.winWait = -1.0f;
    g.goalTrigger.clear(), g.winScript.clear(), g.goalActivate.clear(), g.checkPoint.clear();
    g.goalScripts.clear();
    g.goalSubSets.clear(), g.goalSubs.clear();
    {
        const std::string path = "Scripts/Levels/SparkRunner/" + g.level + "/Goals.xml";
        const mission::Part* part = g.mission ? mission::Current() : nullptr;
        auto doc = std::make_unique<ape::XmbDoc>(path);
        if (!part && !doc->Load()) {
            ape::Log("sparkrunner: no %s", path.c_str());
        }
        const ape::XmbNode root = part ? ape::XmbNode() : doc->Root(0);
        // (a goal set's children: depth -1 = the document's top-level goal sets, 0 = a top-level set's own; a nested
        // set other than a NOR time limit is the play goal's own sub-goal tree (goalSubSets), not its goal: its scores
        // and scripts are not the stage's)
        std::function<void(const ape::XmbNode&, int)> walk = [&](const ape::XmbNode& set, int depth) {
            for (ape::XmbNode c = set.FirstChild(); c; c = c.NextSibling()) {
                const uint32_t k = c.NameHash();
                if (k == ape::HashName("GoalSet")) {
                    if (depth >= 0 && attr(c, "Op") != "NOR") {
                        g.goalSubSets.push_back(c);
                        continue;
                    }
                    if (!attr(c, "ScriptActivate").empty()) g.goalActivate = attr(c, "ScriptActivate");
                    if (!attr(c, "checkPoint").empty()) g.checkPoint = attr(c, "checkPoint");
                    if (attr(c, "Name") == "win")
                        if (const ape::XmbNode wait = c.FirstChild("wait")) g.winWait = fattr(wait, "time", -1.0f);
                    walk(c, depth + 1);
                } else if (k == ape::HashName("GoalTimer")) {
                    g.timeLimit = std::max(g.timeLimit, fattr(c, "limit", 0));
                    g.timeWarn = fattr(c, "h_d4a5405e", 10);
                } else if (k == ape::HashName("GoalScore")) {
                    if (attr(c, "scoreType") == "triggerEnter")
                        if (const ape::XmbNode e = c.FirstChild("Entity")) {
                            g.goalTrigger = attr(e, "Name"), g.winScript = attr(c, "ScriptComplete");
                            // the score's own completion scripts (FUN_00322d88 gives every goal node its lists: the
                            // ScriptComplete attribute and its <script Type="onComplete"> children; Sly 4's Pretty Pink
                            // authors WinSparkRunner as a child, IsCutscene="1")
                            for (ape::XmbNode sc = c.FirstChild("script"); sc && g.winScript.empty(); sc = sc.NextSibling("script"))
                                if (attr(sc, "Type") == "onComplete") g.winScript = attr(sc, "Name");
                        }
                } else if (k == ape::HashName("script")) {
                    if (attr(c, "Type") == "onActivate") g.goalScripts.push_back(attr(c, "Name"));
                }
            }
        };
        if (root) walk(root, -1);
        // (a mission's part: the host job's goal sets for this level, as the children of a goals document)
        if (part) {
            for (size_t i = part->first; i < part->goals.size(); ++i) {
                const ape::XmbNode& c = part->goals[i];
                if (!attr(c, "ScriptActivate").empty()) g.goalActivate = attr(c, "ScriptActivate");
                if (!attr(c, "checkPoint").empty()) g.checkPoint = attr(c, "checkPoint");
                if (attr(c, "Name") == "win")
                    if (const ape::XmbNode wait = c.FirstChild("wait")) g.winWait = fattr(wait, "time", -1.0f);
                walk(c, 0);
            }
        }
    }
    if (g.timeLimit <= 0) g.timeLimit = 60;
    ape::Log("sparkrunner: goal %s (%s), time %.0f s", g.goalTrigger.c_str(), g.winScript.c_str(), g.timeLimit);
}

// the rails: every scene spline (the rail prefabs' wires); FUN_002d40e8 picks the closest within reach
// The rails are prefabs: the template (STATIC_RailB at its own place) holds the wire as a nested SPIS
// (Spline_Rail101); each placement (INST_RailB01) gets the template's spline moved with it.
void loadRails() {
    g.rails.clear();
    world::World& w = world::Current();
    // (the scene keeps the instances nested in another's since asset version 6: the rails' SPIS)
    const hp::Level& S = w.Scene();
    auto worldOf = [&](const hp::Instance& in) { return w.InstanceWorld(in); };
    for (const hp::Instance& in : S.instances) {
        if (in.kind != "SPIS") continue;
        const auto pts = S.splinePoints.find(in.defHash);
        if (pts == S.splinePoints.end() || pts->second.size() < 2) continue;
        // its root: a template (a STATIC_ geometry whose name is its def) or a placed instance
        int root = in.parent;
        while (root >= 0 && S.instances[size_t(root)].parent >= 0) root = S.instances[size_t(root)].parent;
        const Mat4 splineWorld = worldOf(in);
        if (root < 0 || S.instances[size_t(root)].nameHash != S.instances[size_t(root)].defHash) {
            Spline sp = splineFrom(in.name, pts->second, splineWorld);
            if (sp.ok()) g.rails.push_back(std::move(sp));
            continue;
        }
        const hp::Instance& templ = S.instances[size_t(root)];
        const Mat4 local = worldOf(templ).inverseAffine() * splineWorld;
        for (const hp::Instance& p : S.instances) {
            if (p.kind != "GINS" || p.defHash != templ.defHash || p.nameHash == p.defHash) continue;
            Spline sp = splineFrom(p.name, pts->second, worldOf(p) * local);
            if (sp.ok()) g.rails.push_back(std::move(sp));
        }
    }
    int spis = 0;
    for (const hp::Instance& in : S.instances) spis += in.kind == "SPIS";
    ape::Log("sparkrunner: %d SPIS, %zu spline defs, %zu rails", spis, S.splinePoints.size(), g.rails.size());
    for (const Spline& sp : g.rails)
        ape::Log("sparkrunner: rail %s (%.1f %.1f %.1f) -> (%.1f %.1f %.1f) %.1f m", sp.name.c_str(), sp.pts.front()[0], sp.pts.front()[1], sp.pts.front()[2],
                 sp.pts.back()[0], sp.pts.back()[1], sp.pts.back()[2], sp.length);
}

// ---------------------------------------------------------------- the camera (vf24's end: C8e1a08 + 0x880)
// The camera keeps a fixed rotation (rows +X, +Z, -Y: straight down, +Z up the screen) at CameraDist over its target,
// the target blended towards the ball (+ CameraLeadScalar x the mean of the last NumVelocitySamples velocities) by
// CameraBlendRate per frame.
void cameraPlace(bool snap, float dt) {
    // the mean velocity (lead)
    const size_t ns = size_t(std::clamp(int(tune(s_velocitySamples, 16)), 1, 256));
    if (g.velSamples.size() != ns) g.velSamples.assign(ns, V3{0, 0, 0}), g.velNext = 0;
    g.velSamples[g.velNext++ % ns] = g.ballVel;
    V3 mean{0, 0, 0};
    for (const V3& v : g.velSamples) mean = add(mean, v);
    mean = mul(mean, 1.0f / float(ns));
    V3 target = g.mode == Mode::Win ? g.goalPos : g.ballPos;
    target = add(target, mul(mean, s_cameraLead->f));
    const float rate = std::clamp(tune(s_cameraBlend, 0.25f), 0.0f, 1.0f);
    const float k = snap ? 1.0f : 1.0f - std::pow(1.0f - rate, std::clamp(dt * 60.0f, 0.0f, 4.0f));
    g.camTarget = add(g.camTarget, mul(sub(target, g.camTarget), k));
    const float dist = tune(s_cameraDist, 120);
    g.camPos = add(g.camTarget, V3{0, dist, 0});
    // ours: x right, y up the screen, looking down -z
    Mat4 cam;
    const V3 x = g.screenRight, y = g.screenUp, z{0, 1, 0};
    for (int r = 0; r < 3; ++r) cam.at(r, 0) = x[size_t(r)], cam.at(r, 1) = y[size_t(r)], cam.at(r, 2) = z[size_t(r)];
    cam.at(0, 3) = g.camPos[0], cam.at(1, 3) = g.camPos[1], cam.at(2, 3) = g.camPos[2];
    float fov = tune(s_cameraFov, 45);
    if (g_igc.active) {
        // the cutscene's camera; easing back: blended towards the game's (positions lerped, axes lerped and
        // re-orthonormalised: a smoothstep over EaseOutTime)
        if (g_igc.easing && g_igc.easeOut > 0) {
            const float k0 = std::clamp(g_igc.easeT / g_igc.easeOut, 0.0f, 1.0f), k = k0 * k0 * (3 - 2 * k0);
            Mat4 b;
            V3 ax[3];
            for (int c = 0; c < 3; ++c) ax[c] = lerp(colOf(g_igc.cam, c), colOf(cam, c), k);
            ax[2] = norm(ax[2]);
            ax[0] = norm(sub(ax[0], mul(ax[2], dot(ax[0], ax[2]))));
            ax[1] = V3{ax[2][1] * ax[0][2] - ax[2][2] * ax[0][1], ax[2][2] * ax[0][0] - ax[2][0] * ax[0][2], ax[2][0] * ax[0][1] - ax[2][1] * ax[0][0]};
            for (int c = 0; c < 3; ++c)
                for (int r = 0; r < 3; ++r) b.at(r, c) = ax[c][size_t(r)];
            const V3 p = lerp(posOf(g_igc.cam), posOf(cam), k);
            b.at(0, 3) = p[0], b.at(1, 3) = p[1], b.at(2, 3) = p[2];
            fov = g_igc.fov + (fov - g_igc.fov) * k;
            cam = b;
        } else {
            cam = g_igc.cam, fov = g_igc.fov;
        }
    }
    world::Current().SetCamera(cam, fov);
    const V3 cp = posOf(cam), fwd = mul(colOf(cam, 2), -1), up = colOf(cam, 1);
    snd::SoundMgr_SetListener(cp.data(), fwd.data(), up.data());
}

// the cutscene camera's frame: the clip's chain (root, camera) under the anchor; the ease's clock
void igcUpdate(float dt) {
    if (g_igc.clip) {
        g_igc.t += dt;
        std::vector<world::Qs> tracks;
        std::vector<float> floats;
        g_igc.clip->Sample(std::min(g_igc.t, g_igc.clip->duration), tracks, &floats);
        Mat4 w;
        for (const world::Qs& q : tracks) w = w * world::FromQs(q);
        g_igc.cam = g_igc.parented ? g_igc.anchor * w : w;
        const float fov = g_igc.clip->Float(floats, "FOV", 0);
        if (fov > 1) g_igc.fov = fov;
    }
    if (g_igc.easing) {
        g_igc.easeT += dt;
        if (g_igc.easeT >= g_igc.easeOut) g_igc = Igc{}, g_igc.done = true;
    } else if (g_igc.script && !g_igc.done) {
        // (the win's cutscene: no ease, its sequence's end; the camera stays at its last frame)
        const bool running = g_igc.script->SequencesRunning();
        if (running) g_igc.seenSequence = true;
        else if (g_igc.seenSequence) {
            g_igc.done = true;
            if (g.mode == Mode::Win) g_igc.clip = nullptr;
        }
    }
}

// ---------------------------------------------------------------- scoring, pickups
void hudScore();
void hudTimer(bool force);
void hudHideAll();
void addScore(int points, bool doubled, const Actor* source = nullptr) {
    if (points <= 0) return;
    const int p = points * (doubled ? 2 : 1);
    g.score += p;
    hudScore();
    if (source && g.doScoring) {
        const world::Entity* e = entityOf(source->entity);
        g.scorePopups.Spawn(e ? posOf(e->world) : source->pos, p, source->scoreMotion, "SR_ScorePopup");
    }
    ape::TraceCall("SR_Score", "%d -> %d @%d", p, g.score, ape::Frame());
}

void setGroupPickupState(const std::string& group, const char* state) {
    for (const auto& pickup : g.actors) {
        if (pickup->kind != Kind::Pickup || pickup->taken || pickup->group != group) continue;
        if (world::Entity* e = entityOf(pickup->entity); e && e->lifetime)
            e->lifetime->ChangeState(state);
    }
}

void collect(Actor& a) {
    if (a.taken) return;
    // vfac: the Scoring component's score (x 2 at the max speed), its classes counted for the challenges
    int points = a.score;
    if (a.groupScore > 0 && !a.group.empty()) {
        // FUN_0011ed78 takes the time limit from the first pickup and selects the last pickup's group award on completion.
        State::GroupRun& gr = g.groups[a.group];
        const int active = gr.left;   // (this one still counted: the first of five is 5)
        const bool started = !gr.running && gr.left == gr.total;
        if (started) {
            gr.running = true;
            gr.t = 0;
            gr.limit = a.groupTime;
        }
        // the atom's lifetime reads its group (AtomB_Lifetime collect: h_18b87a6a numActiveSpawns, h_eb2152e9 groupTimer,
        // -1 when the group's clock is not running): .AtomB1 for the first of five, then .AtomB2..5 while the clock
        // runs, .AtomA otherwise (RPCS3 sfx_srH)
        if (world::Entity* e = entityOf(a.entity); e && e->lifetime) {
            e->lifetime->vars.ints[ape::HashName("numActiveSpawns")] = active;
            e->lifetime->vars.floats[ape::HashName("groupTimer")] = gr.running ? gr.t : -1.0f;
        }
        // the ball's lifetime: OnGroupCollectStart (~AtomB_Multi_FX in its SFX_BMult slot) with the group's first,
        // OnGroupCollectFinished (stopped) at its end
        if (started) {
            // FUN_0011ed78 activates the spawner group's pickups. The
            // collected pickup's own collect state hides its ActiveA.
            setGroupPickupState(a.group, "groupActivate");
            if (world::Entity* b = entityOf(g.ballEntity); b && b->lifetime) b->lifetime->ChangeState("OnGroupCollectStart");
        }
        if (gr.left > 0) --gr.left;
        if (gr.left == 0 && gr.running && gr.t < gr.limit) {
            points = a.groupScore;
            g.message = "GROUP BONUS", g.messageTime = 1.5f;
        }
        if (gr.left == 0) {
            if (gr.running)
                if (world::Entity* b = entityOf(g.ballEntity); b && b->lifetime) b->lifetime->ChangeState("OnGroupCollectFinished");
            gr.running = false;
        }
    }
    a.taken = true;
    addScore(points, g.maxSpeed, &a);
    for (const std::string& c : a.classes) ++g.collected[c];
    if (a.collectType == "time") {
        g.timeLeft += a.collectValue;
        if (Hud_Find("SRTimerPickup")) Hud_Show("SRTimerPickup", "+" + std::to_string(int(a.collectValue)), -1);
        hudTimer(true);
    }
    else if (a.collectType == "pause") g.freeze = std::max(g.freeze, a.collectValue);
    ape::TraceCall("SR_Collect", "%s %s %s %.0f score %d time %.2f @%d", a.def.c_str(), a.name.c_str(), a.collectType.c_str(), a.collectValue, g.score,
                   g.timeLeft, ape::Frame());
    // FUN_001b7c78 enters Collect and switches the item to removal state 4.
    // Hide its model now. The attached effects still run the authored collect state.
    if (world::Entity* e = entityOf(a.entity)) {
        if (e->lifetime) e->lifetime->ChangeState("collect");
        // TimeFreeze's pickup cue is in the original item removal state's despawn block.
        if (a.def == "TimeFreeze") world::Current().PlayEntitySound(*e, ".TimePickupsCollect", key("attachtoEntity"), true);
        world::Current().SetVisible(*e, false);
    }
#if BENTLEY_PHYSICS
    if (g.world && a.body != bphys::kNoBody) g.world->removeBody(a.body), a.body = bphys::kNoBody;
#endif
}

void magnetsOn(const std::string& group) {
    // Magnet_Lifetime collect: BroadcastEvent ChangeScriptState activate -> MagneticFences (their lifetimes: collision
    // and visibility on for 10 s; the fences and the pits)
    for (auto& ap : g.actors) {
        Actor& a = *ap;
        if (!magnetic(a) || ape::HashName(a.listens) != ape::HashName(group)) continue;
        a.solid = true, a.onTime = 10;
#if BENTLEY_PHYSICS
        if (g.world)
            for (const Actor::ColPart& cp : a.cols) g.world->setFilterInfo(cp.body, 0x10001);   // (every part of it)
#endif
        if (world::Entity* e = entityOf(a.entity))
            if (e->lifetime) e->lifetime->ChangeState("activate");
    }
}

// ---------------------------------------------------------------- the stage
void clearStage() {
    hudHideAll();
    g.actors.clear(), ++g.stageGen;
    g.triggers.clear();
    g.spawners.clear();
    g.rails.clear();
    g.groups.clear();
#if BENTLEY_PHYSICS
    g.world.reset();
    g.ball = bphys::kNoBody;
    g.propShapes.clear();
#endif
    g.ballEntity = -1;
    if (g.rollSound) snd::SoundMgr_Stop(g.rollSound, true), g.rollSound = 0;
}

bool loadLevel(const std::string& levelName) {
    snd::SoundMgr_SetCulling(true);   // (the minigames: 3D sounds past their cut-off stop, PTR_DAT_00d059dc)
    snd::SoundMgr_StopLevelSounds();  // (the level before's sounds end with it)
    ape::ApeLevelDef* def = ape::ApeLevelDef_Find(ape::HashName(levelName));
    if (!def) return ape::Log("sparkrunner: no level %s", levelName.c_str()), false;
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
    Hud_Clear();   // (the last level's HUDs point into its XMBs)
    Hud_Load(g.xmbs);
    std::string error;
    if (!w.Load(g.apeLevel, g.xmbs, &error)) return ape::Log("sparkrunner: %s: %s", levelName.c_str(), error.c_str()), false;
    world::Actions_Install();
    Director_SetActionHandler([](Director& d, const ape::XmbNode& a) { return Action(d, a) || world::Actions_Run(d, a); });
    g.level = levelName;
    for (Resource& r : resources(g.apeLevel, "SBK")) snd::SoundMgr_LoadBankData(r.path, std::move(r.data));
    snd::SoundMgr_Pause(false);
    snd::SoundMgr_SetSoundZone("SparkRunner");
    // LevelParams: <Mechanic Type="Marble" DeathPlane>
    g.deathPlane = -75;
    g.doScoring = false;
    for (const LevelXmb& x : g.xmbs)
        if (std::memcmp(x.kind, "LVLF", 4) == 0)
            if (const ape::XmbNode lp = x.doc->Root(0)) {
                g.doScoring = iattr(lp, "DoScoring", 0) != 0;
                if (const ape::XmbNode m = lp.FirstChild("Mechanic")) g.deathPlane = fattr(m, "DeathPlane", -75);
            }
    // a level camera for the menus (the grid / challenges are drawn in front of it)
    const agl::Level* L = w.Render();
    if (L && !L->cameras.empty()) w.SetStaticCamera(L->cameras.front().world, L->cameras.front().fovY);
    return true;
}

// the ball's spawn: the goal set's checkPoint (every stage's Spawn_Player_LevelA), else LevelParams' default spawn
V3 findSpawn() {
    Mat4 at;
    world::World& w = world::Current();
    if (!g.checkPoint.empty() && w.PointWorld(g.checkPoint, &at)) return posOf(at);
    if (w.PointWorld("Spawn_Player_Default", &at)) return posOf(at);
    ape::Log("sparkrunner: no spawn point (checkPoint '%s')", g.checkPoint.c_str());
    return {0, 10, 0};
}

void startCountdown();
void autopilotReset();
bool loadStage(int gameIndex) {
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
            return false;
        }
        if (loadLevel("SparkRunnerA")) g_arcade.SetMenu(arcade::Menu::Grid), setMode(Mode::Menu);
        return false;
    }
    g.score = 0, g.elapsed = 0, g.freeze = 0, g.contacts = 0, g.bumps = 0, g.won = false, g.maxSpeed = false, g.maxSpeedTime = 0;
    g.collected.clear(), g.totals.clear();
    g.message.clear(), g.messageTime = 0;
    g.ballState = Ball::Roll, g.railIndex = -1;
    g_igc = Igc{};
    trailClear();
    autopilotReset();
    loadPhysics();
    parseGameplay();
    placeProps();
    loadGoals();
    loadRails();
    g.timeLeft = g.timeLimit;
    g.timerSecond = -1;
    // the goal bowl's position (the win's camera target)
    g.goalPos = g.spawn;
    for (auto& a : g.actors)
        if (a->kind == Kind::Goal) g.goalPos = a->pos;
    // spawner groups that are not scripted spawn now (the atoms); the masks wait for the level's script
    std::set<std::string> groups;
    for (const Spawner& sp : g.spawners)
        if (!sp.scripted) groups.insert(sp.group.empty() ? sp.name : sp.group);
    for (const std::string& gname : groups) spawnGroup(gname);
    // the ball (Player01_Controllable: SparkRunner_Ball) at its spawn + 2.3 (vf24 state 1)
    g.spawn = add(findSpawn(), V3{0, 2.3f, 0});
    if (const char* sp = std::getenv("BENTLEY_SR_SPAWN"))   // (developers: the ball's start elsewhere, "x,y,z")
        std::sscanf(sp, "%f,%f,%f", &g.spawn[0], &g.spawn[1], &g.spawn[2]);
    ballMake();
    if (world::Entity* e = world::Current().Spawn(ballDef(), world::Translate({g.spawn[0], g.spawn[1], g.spawn[2]}), "Player01_Controllable")) {
        g.ballEntity = e->id;
        const auto& geoms = world::Current().Scene().geoms;
        if (auto geom = geoms.find(hp::xmbHash(e->def->objDefName)); geom != geoms.end())
            g.trailHalfWidth = len(sub(geom->second.bboxMax, geom->second.bboxMin)) * 0.25f;
    }
    ballHold(g.spawn);
    g.camTarget = g.spawn;
    cameraPlace(true, 0);
    return true;
}

// the play goal's nested goal sets (goalSubSets): each one's children run in order by the shared goal tree, as the
// original's SEQUENTIAL set does (every such set in the data is SEQUENTIAL: Spark Runner01's "Tutorials"); their
// ScriptActivate / onActivate / onComplete scripts start as their goals activate and complete
void startGoalSubs() {
    g.goalSubs.clear();
    for (const ape::XmbNode& set : g.goalSubSets) {
        if (attr(set, "Op") != "SEQUENTIAL") {
            ape::Log("sparkrunner: nested goal set %s (Op %s) not run", attr(set, "Name").c_str(), attr(set, "Op").c_str());
            continue;
        }
        auto goals = std::make_unique<world::Goals>();
        world::GoalHost host;
        // (as System Cracker's nested waves: the scripts are not waited for -- the sets' scripts here are prompts and VO)
        host.startScript = [](const std::string& script, bool) -> void* {
            Director_Start(script);
            return nullptr;
        };
        host.running = [](void*) { return false; };
        host.stopScript = [](void*) {};
        host.enable = [](uint32_t, const std::string&, bool, const ape::XmbNode&) {};
        host.activated = [](const ape::XmbNode&) {};
        host.failed = [](const ape::XmbNode&) {};
        host.trace = [](const std::string& line) { ape::TraceCall("SR_SubGoal", "%s @%d", line.c_str(), ape::Frame()); };
        goals->SetHost(host);
        goals->Load(set);
        if (goals->Start()) g.goalSubs.push_back(std::move(goals));
    }
}

void startStage(int gameIndex) {
    if (!loadStage(gameIndex)) return;
    // FUN_0011a31c and FUN_002d4de0 start a separate roll sound only when the Spark definition names one.
    if (world::Entity* ball = entityOf(g.ballEntity)) {
        const std::string sound = attr(ball->def->node, "SoundRoll");
        if (!sound.empty()) g.rollSound = world::Current().PlayEntitySound(*ball, sound, key("attachToEntity"));
    }
    // the start: the level's start script (h_040da3ad: StartLevel_SparkRunnerA: the music, the masks), the goal's
    // onActivate (the intro VO), SparkRunnerBegin (Super Bentley brings the spark)
    for (const LevelXmb& x : g.xmbs)
        if (std::memcmp(x.kind, "LVLF", 4) == 0)
            if (const ape::XmbNode lp = x.doc->Root(0))
                if (!attr(lp, "h_040da3ad").empty()) Director_Start(attr(lp, "h_040da3ad"));
    for (const std::string& s : g.goalScripts) Director_Start(s);
    g.railVel = tune(s_railVel, 68);   // (FUN_003e6058: the mechanic's start; before the goal's scripts set it)
    if (!g.goalActivate.empty()) Director_Start(g.goalActivate);
    startGoalSubs();
    // the intro cutscene (LevelParams Mechanic CutsceneBegin; FUN_0034f900's default SparkRunnerBegin): it plays
    // .SparkRunner_Intro itself; BENTLEY_SR_SKIP_IGC=1 (developers): none
    std::string begin = "SparkRunnerBegin";
    for (const LevelXmb& x : g.xmbs)
        if (std::memcmp(x.kind, "LVLF", 4) == 0)
            if (const ape::XmbNode lp = x.doc->Root(0))
                if (const ape::XmbNode m = lp.FirstChild("Mechanic"))
                    if (!attr(m, "CutsceneBegin").empty()) begin = attr(m, "CutsceneBegin");
    static const bool skipIgc = std::getenv("BENTLEY_SR_SKIP_IGC") != nullptr;
    if (skipIgc || !(g_igc.script = Director_Start(begin))) g_igc.done = true, snd::SoundMgr_Play(".SparkRunner_Intro");
    // (a mission: the host job's objective ticker for the part's goal; Spark Runner has one goal to play)
    if (g.mission && mission::Current())
        for (size_t i = mission::Current()->first; i < mission::Current()->goals.size(); ++i)
            if (attr(mission::Current()->goals[i], "Text").size()) {
                mission::GoalActivated(i);
                break;
            }
    ape::TraceCall("SR_Start", "%s spawn (%.2f %.2f %.2f) time %.0f deathPlane %.1f @%d", g.level.c_str(), g.spawn[0], g.spawn[1], g.spawn[2], g.timeLimit,
                   g.deathPlane, ape::Frame());
    setMode(Mode::Intro);
}

// the HUD prefabs (the HUD's 3D layer): the score (PointCounter: shown with the score when it changes, for
// PointCounterDisplayTime; vf24 0x2d5020), the job timer (Timer), the time pickups (SRTimerPickup)
std::string scoreText() {
    char text[16];
    std::snprintf(text, sizeof text, "%05d", g.score);
    return text;
}

void hudScore() {
    // (LevelParams DoScoring="0" or absent: no score HUD -- Sly 4's story hacks; RPCS3 sr01 shows no PointCounter)
    if (!Hud_Find("PointCounter") || !g.doScoring) return;
    Hud_Show("PointCounter", scoreText(), s_pointCounterTime->f > 0 ? s_pointCounterTime->f : 3.0f);
}

std::string fmtClock(int seconds) {
    char text[16];
    std::snprintf(text, sizeof text, "%d:%02d", seconds / 60, seconds % 60);
    return text;
}

void hudTimer(bool force) {
    // GoalTimer (0x2669b8) truncates the positive remaining time to whole seconds.
    const int sec = int(std::max(0.0f, g.timeLeft));
    if (!force && sec == g.timerSecond) return;
    const bool tick = !force && g.timerSecond > 0 && float(g.timerSecond) <= g.timeWarn;
    g.timerSecond = sec;
    if (!Hud_Find("Timer")) return;
    Hud_Show("Timer", fmtClock(sec), 0);
    // (C8e07c0::vf10, the GoalTimer: in its last h_d4a5405e seconds each new second shows the Timer HUD again with a
    // trigger, so its lifetime's onUpdate plays .Scroll: ten ticks, 10 -> 1; RPCS3 sfx_menus' time-out)
    if (tick) Hud_Retrigger("Timer");
}
void hudHideAll() {
    g.scorePopups.Clear();
    for (const char* h : {"CountDown", "PointCounter", "Timer", "FX_PS3Controller", "SRTimerPickup"})
        if (Hud_Find(h)) Hud_Hide(h);
}

void startCountdown() {
    g.input.SetSettings(tilt::LoadSettings());
    g.input.Recentre();
    g.accel.Clear();
    for (bool& b : g.countdownSoundPlayed) b = false;
    setMode(Mode::Countdown);
}

void winStage() {
    if (g.won) return;
    g.won = true;
    g.goalSubs.clear();   // (the play goal completed: its nested sets end with it)
    // vf24 at "Win": the bowl's Win, the ball held in it, the time left x 10 added (0x2c316c the time challenge)
    const int timeBonus = int(std::max(0.0f, g.timeLeft) * 10.0f);
    g.score += timeBonus;
    g.winHandoffTime = 0.0f;
    g.winScoreShown = g.winWait < 0.0f;
    if (g.winScoreShown) hudScore();
    // GoalTimer (FUN_002669b8) closes the timer HUD when the goal stops its clock.
    Hud_Hide("Timer");
    if (Hud_Find("FX_PS3Controller")) Hud_Hide("FX_PS3Controller");
    arcade::RunStats run;
    run.won = true;
    run.score = g.score;
    run.time = g.elapsed;
    run.timeLeft = std::max(0.0f, g.timeLeft);
    run.health = run.maxHealth = 1;
    run.collected = g.collected;
    run.collected["Contact"] = g.contacts;
    run.collected["Bump"] = g.bumps;
    run.totals = g.totals;
    if (size_t(g.gameIndex) < g_arcade.games.size()) g_arcade.Win(g.gameIndex, run);
    ape::TraceCall("SR_Win", "%s score %d final %d time %.2f left %.2f contacts %d bumps %d bits %x @%d", g.level.c_str(), g.score, g_arcade.finalScore,
                   g.elapsed, g.timeLeft, g.contacts, g.bumps, g_arcade.resultsBits, ape::Frame());
    for (auto& a : g.actors)
        if (a->kind == Kind::Goal)
            if (world::Entity* e = entityOf(a->entity)) {
                if (e->lifetime) e->lifetime->ChangeState("Win");
                world::Current().PlayAnim(*e, "BowlCupFinishA_Win", 1, 0.1f, world::EndState::Hold, false);
            }
    if (world::Entity* e = entityOf(g.ballEntity))
        if (e->lifetime) e->lifetime->ChangeState("win");
    g_igc = Igc{};
    setMode(Mode::Win);
    if (!g.winScript.empty()) g_igc.script = Director_Start(g.winScript);
    if (!g_igc.script) g_igc.done = true;
    // (.SR_EnterGoal and .SparkRunner_Win are the goal's lifetime's, BowlCupFinishA_Lifetime "Win": not played here too)
    ballHold(g.ballPos);
    // (no text here: the Hackpack's WinSparkRunner has no freeze screen, RPCS3 srA_win shows the cutscene alone; Sly 4's
    // runs one from its own director, Action h_661993c7)
    g.message.clear(), g.messageTime = 0;
}

void assistDeath(const char* why);
void death(const char* why) {
    if (g.mode != Mode::Play) return;
    assistDeath(why);
    if (g.mission) ++g.missionDeaths;
    ape::TraceCall("SR_Death", "%s at (%.2f %.2f %.2f) time %.2f @%d", why, g.ballPos[0], g.ballPos[1], g.ballPos[2], g.timeLeft, ape::Frame());
    if (world::Entity* e = entityOf(g.ballEntity)) {
        if (e->lifetime) e->lifetime->ChangeState("death");
        else world::Current().SetVisible(*e, false);
    }
    if (g.rollSound) snd::SoundMgr_Stop(g.rollSound), g.rollSound = 0;
    if (Hud_Find("FX_PS3Controller")) Hud_Hide("FX_PS3Controller");
    ballHold(g.ballPos);
    g.message = std::strcmp(why, "time") == 0 ? "TIME UP" : "", g.messageTime = 2;
    setMode(Mode::Dead);
}

void backToGrid() {
    if (!loadLevel("SparkRunnerA")) return;
    g.fromGrid = true;
    g_arcade.SetMenu(arcade::Menu::Grid);
    setMode(Mode::Menu);
}

void autopilotStick(ape::PadState& pad, float dt);

// ---------------------------------------------------------------- the tilt -> the world's gravity
// our input (right, forward) -> the world's tilt (the camera's screen axes) -> a SIXAXIS reading -> FUN_002d45b8
V3 currentReading() {
    if (g.input.Scripted()) return g.input.ScriptedReading();
    const V3 d = add(mul(g.screenRight, g.input.Right()), mul(g.screenUp, g.input.Forward()));
    g.worldTilt = d;
    return tilt::SixaxisForWorldTilt(d[0], d[2]);
}

bool g_autoMouse = false;
float g_autoMouseDx = 0, g_autoMouseDy = 0;
void readInput(float dt) {
    double cx = 0, cy = 0;
    bool held = false;
    if (GLFWwindow* win = ape::ApeCore_Window()) {
        glfwGetCursorPos(win, &cx, &cy);
        held = glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT + g.input.GetSettings().mouseButton) == GLFW_PRESS && ape::Mouse().inside;
        // (the window's pixels -> the 1280 x 720 space, so the range is the same at any size)
        int ww = 1280, wh = 720;
        glfwGetWindowSize(win, &ww, &wh);
        if (ww > 0) cx *= 1280.0 / ww, cy *= 1280.0 / ww;
    }
    ape::PadState pad = ape::Pad(0);
    g_autoMouse = false;
    if (g.autoplay || dbg::Autoplay()) autopilotStick(pad, dt);   // (BENTLEY_SR_AUTOPLAY / the debug menu: the autopilot's stick / gyro / mouse)
    if (g_autoMouse) {
        // (the autopilot's mouse: held, the cursor at the tilt's offset from a fixed down point)
        if (!g.input.MouseHeld()) g.input.Update(pad, 640, 360, true, dt);
        cx = 640 + g_autoMouseDx, cy = 360 + g_autoMouseDy, held = true;
    }
    g.input.Update(pad, cx, cy, held, dt);
    if (g.input.Active() == tilt::Source::Gyro && ape::PadPhysicalConnected() && !g.autoplay && !dbg::Autoplay()) {
        const V3 sample = {pad.accel[0], pad.accel[1], pad.accel[2]};
        if (len(sub(sample, g.cursorTiltSample)) > 0.7f) {
            g.cursorTiltSample = sample;
            ape::NotePadTilt();
        }
    }
}

// ---------------------------------------------------------------- the tilt indicator (FUN_002d3590)
// vf24 hands the spark lifetime's InputIndicator (STATICParticle_SparkInputA, attached TranslationOnly) the tilt's
// gravity with its y zeroed, every frame (zero outside the play: the countdown's branch): the emitter's node is turned so
// its x = up x d, its y = d (the tilt's direction on the ground), its z = down (the basis (side, up, d) times the
// static rotation at 0xe29ea0, -90 degrees about x, read from RPCS3's memory), and scaled by InputIndicatorScale
// (0.05) x the horizontal gravity's length (FUN_00447880; uniform). At no tilt only the scale is set (0: not seen).
// The particles (GeoParticle meshes along their velocity in that frame) then point where the board tilts.
void indicatorUpdate(V3 grav) {
    world::Entity* ball = entityOf(g.ballEntity);
    if (!ball || !ball->lifetime) return;
    world::Entity* e = entityOf(ball->lifetime->Object("InputIndicator"));
    if (!e) return;
    const float kScale = 0.05f;   // (Spark_Lifetime's InputIndicatorScale)
    grav[1] = 0;
    const float n = len(grav);
    Mat4 m = e->attachOrient;
    if (n > 0) {
        const V3 d = mul(grav, 1.0f / n), s{d[2], 0, -d[0]};
        m = Mat4{};
        for (int r = 0; r < 3; ++r) m.at(r, 0) = s[size_t(r)], m.at(r, 1) = d[size_t(r)], m.at(r, 2) = r == 1 ? -1.0f : 0.0f;
    }
    // (the scale on the unit basis; at n == 0 the turn is kept and the scale is 0)
    const float k = kScale * n;
    float cl[3] = {0, 0, 0};
    for (int c = 0; c < 3; ++c) cl[c] = std::sqrt(m.at(0, c) * m.at(0, c) + m.at(1, c) * m.at(1, c) + m.at(2, c) * m.at(2, c));
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r) m.at(r, c) = cl[c] > 0 ? m.at(r, c) / cl[c] * k : (r == c ? k : 0.0f);
    e->attachOrient = m;
}

// ---------------------------------------------------------------- the trail (vf24's start, C8e1a08::vf40)
// The alpha decays every update. State 6 (death) stops adding samples. vf40 submits one strip with four vertices
// per segment, newest first. Its half width is half the GeomDef's bounding-sphere radius.
void trailStep(float dt, bool add) {
    const float decay = s_trailAlphaDecay->f;
    for (auto& t : g.trail)
        if (t.alpha > 0) t.alpha -= dt * decay;
    if (!add) return;
    g.trailHead = (g.trailHead + 1) % int(g.trail.size());
    g.trail[size_t(g.trailHead)] = {s_maxTrailAlpha->f, g.ballPos};
}
void trailQueue() {
    const agl::Level* L = world::Current().Render();
    const world::Entity* ball = entityOf(g.ballEntity);
    if (!L || !ball || !ball->visible || g.trailHalfWidth <= 0) return;
    std::array<agl::HudVertex, 4 * g.trail.size()> vertices;
    int count = 0;
    const int n = int(g.trail.size());
    uint8_t rgb[3] = {255, 255, 255};
    if (g.maxSpeed) rgb[0] = s_trailMaxColor->c[0], rgb[1] = s_trailMaxColor->c[1], rgb[2] = s_trailMaxColor->c[2];
    auto vertex = [&](V3 pos, float u, float v, float alpha) {
        vertices[size_t(count++)] = {pos[0], pos[1], pos[2], u, v, rgb[0], rgb[1], rgb[2],
                                     uint8_t(std::clamp(alpha * 256.0f, 0.0f, 255.0f))};
    };
    for (int k = 0, i = g.trailHead; k < n; ++k) {
        const int j = (i + n - 1) % n;   // the older neighbour
        const State::TrailSample &a = g.trail[size_t(i)], &b = g.trail[size_t(j)];
        if (a.alpha <= 0) break;
        const V3 d = sub(b.pos, a.pos);
        const float l = len(d);
        const V3 side = l > 0 ? mul(V3{d[2], 0, -d[0]}, g.trailHalfWidth / l) : V3{};
        vertex(sub(a.pos, side), 0, 0, a.alpha);
        vertex(add(a.pos, side), 1, 0, a.alpha);
        vertex(sub(b.pos, side), 0, 1, b.alpha);
        vertex(add(b.pos, side), 1, 1, b.alpha);
        i = j;
    }
    char tex[16];
    const uint32_t th = g.maxSpeed ? s_trailMaxTexture->h : s_trailTexture->h;
    std::snprintf(tex, sizeof tex, "#%08x", th);
    agl::SparkTrail(*L, tex, vertices.data(), count);
}

// ---------------------------------------------------------------- the play (vf24 state 2 and the ball's vf14)
bool g_contactFlag = false, g_impactFlag = false;
Actor* g_bumper = nullptr;

#if BENTLEY_PHYSICS
bool noteBumperContact(bphys::BodyId other) {
    const bphys::Body* ob = g.world->body(other);
    Actor* a = ob ? static_cast<Actor*>(ob->userData) : nullptr;
    if (!a || a->kind != Kind::Bumper) return false;
    // FUN_0011e928 reacts to new contacts. Count continuous and solved contacts
    // together so a bumper still touching from the previous frame bumps only once.
    a->touching = true;
    if (!a->touched) g_bumper = a;
    return true;
}

void onContact(const bphys::ContactEvent& c) {
    if (c.a != g.ball && c.b != g.ball) return;
    const bphys::BodyId other = c.a == g.ball ? c.b : c.a;
    if (noteBumperContact(other)) return;
    // vf178: a wall (normal within +-0.2 of horizontal) hit faster than 1 m/s: the "contact" class
    if (std::fabs(c.normal.y) <= 0.2f && c.separatingVelocity < -1.0f) g_contactFlag = true;
    if (c.separatingVelocity < -8.0f) g_impactFlag = true;
}
#endif

void bump(Actor& a) {
    // vf14 state 1 (+0x1c2, set by vf178 for a body whose entity has the Bumper component): the bump counter (+0x1c4,
    // the "Bump" class); if the ball's centre is more than 0.01 from the bumper's (x / z: the entities' +0x90 / +0x98),
    // its velocity (vf8c) loses its part along n = normalize(ball - bumper, y 0) and gets the Bumper's strength along it
    // (0x11e2b0..0x11e384: v' = v - (v . n) n + strength n, written back by vf88): it leaves at strength whatever its
    // speed in; then its Scoring score (component 0x29, FUN_00226cc4's popup; not doubled), its ScriptCollision
    ++g.bumps;
    const V3 d{g.ballPos[0] - a.pos[0], 0, g.ballPos[2] - a.pos[2]};
    const float l = std::sqrt(0.0f + d[0] * d[0] + d[2] * d[2]);
#if BENTLEY_PHYSICS
    if (l > 0.01f && g.world && g.ball != bphys::kNoBody) {
        const V3 n = mul(d, 1.0f / l);
        const V3 v = g.ballVel;
        const float vn = dot(v, n);
        const V3 out = add(sub(v, mul(n, vn)), mul(n, a.strength));
        g.world->setLinearVelocity(g.ball, {out[0], out[1], out[2]});
        g.ballVel = out;
        ape::TraceCall("SR_BumpVel", "(%.3f %.3f %.3f) -> (%.3f %.3f %.3f) n (%.3f %.3f) @%d", v[0], v[1], v[2], out[0], out[1], out[2], n[0], n[2],
                       ape::Frame());
    }
#endif
    addScore(a.score, false, &a);
    if (!a.bumpScript.empty()) {
        std::map<uint32_t, int> params{{ape::HashName("This"), a.entity}};
        Director_Start(a.bumpScript, std::string(), nullptr, &params, nullptr, Director_OneShotFlag);   // (one per bump: ended when done)
    }
    ape::TraceCall("SR_Bump", "%s strength %.0f bumps %d @%d", a.name.c_str(), a.strength, g.bumps, ape::Frame());
}

void triggers() {
#if BENTLEY_PHYSICS
    for (TriggerVol& t : g.triggers) {
        const float r = 2.7357f;
        bool in = g.ballPos[0] + r > t.lo[0] && g.ballPos[0] - r < t.hi[0] && g.ballPos[1] + r > t.lo[1] && g.ballPos[1] - r < t.hi[1] &&
                  g.ballPos[2] + r > t.lo[2] && g.ballPos[2] - r < t.hi[2];
        // the trigger volume (hkpTriggerVolume on the trigger's own shape) meets the ball's body, the sphere of r 2.7357,
        // not the box around the shape: a rotated or slanted trigger's corners are outside it (as Alter Ego's
        // insideTrigger and System Cracker's ship capsule)
        if (in && t.shape && t.shape->convex()) {
            const bphys::SphereShape ball(r);
            bphys::Transform xs;
            xs.t = {g.ballPos[0], g.ballPos[1], g.ballPos[2]};
            bphys::ContactPoint cp;
            in = bphys::closestPoint(ball, xs, static_cast<const bphys::ConvexShape&>(*t.shape), t.xf, 0.0f, cp) && cp.distance <= 0;
        }
        if (in && !t.inside) {
            ++t.enters;
            ape::TraceCall("SR_Trigger", "%s (%s) @%d", t.name.c_str(), t.defName.c_str(), ape::Frame());
            for (auto& sub : g.goalSubs) sub->Event("triggerEnter", t.name, t.defName);   // (the nested sets' scores)
            if (t.name == g.goalTrigger) {   // (the goal's GoalScore triggerEnter entity: every stage names one)
                t.inside = in;
                winStage();
                return;
            }
            if (!t.deathType.empty()) {
                t.inside = in;
                death(t.deathType.c_str());
                return;
            }
            if (!t.script.empty() && (!t.once || t.enters == 1)) Director_Start(t.script);
        }
        t.inside = in;
    }
#endif
}

// the rails (vf24 states 3 / 4 / 5): a rail within ProjectRadiusMax pulls the ball onto it (3), the ball rides it at
// RailVel (4), leaves its end along the tangent; the stick / d-pad jumps to the closest rail in that direction (5)
bool railCatch() {
    if (g.rails.empty() || g.ballState != Ball::Roll) return false;
    const float reach = tune(s_projectRadiusMax, 10);
    int best = -1;
    float bestD = reach, bestT = 0;
    for (size_t i = 0; i < g.rails.size(); ++i) {
        float d;
        const float t = g.rails[i].closest(g.ballPos, &d);
        if (d < bestD && t < 0.5f) best = int(i), bestD = d, bestT = t;   // (FUN_002d4460: param < 0.5)
    }
    if (best < 0) return false;
    g.railIndex = best, g.railT = bestT, g.railDir = 1;
    g.ballState = Ball::ToRail;
    ape::TraceCall("SR_Rail", "%s t %.3f d %.2f @%d", g.rails[size_t(best)].name.c_str(), bestT, bestD, ape::Frame());
    return true;
}
// FUN_002d3f58: the jump direction while grinding: the d-pad's bits (pressed this frame) or the left stick past
// AnalogStickDeadZone (once per push: the stick has to come back first), in the screen's frame -> a world direction
bool g_stickArmedX = true, g_stickArmedY = true;
int g_autoJumpDir = -1;   // (the autopilot's d-pad press while grinding)
bool railJumpDir(uint32_t pressed, V3* dir) {
    const ape::PadState& pad = ape::Pad(0);
    const float dz = tune(s_stickDeadZone, 0.5f);
    const float sx = (float(pad.lx) - 128) / 127.0f, sy = (float(pad.ly) - 128) / 127.0f;
    float r = 0, f = 0;
    if (pressed & ape::Pad_Left) r = -1;
    if (pressed & ape::Pad_Right) r = 1;
    if (pressed & ape::Pad_Up) f = 1;
    if (pressed & ape::Pad_Down) f = -1;
    if (std::fabs(sx) >= dz) {
        if (g_stickArmedX && r == 0) r = sx > 0 ? 1 : -1;
        g_stickArmedX = false;
    } else {
        g_stickArmedX = true;
    }
    if (std::fabs(sy) >= dz) {
        if (g_stickArmedY && f == 0) f = sy > 0 ? -1 : 1;
        g_stickArmedY = false;
    } else {
        g_stickArmedY = true;
    }
    if (g_autoJumpDir >= 0) {   // (the autopilot's press)
        const float rr[4] = {1, -1, 0, 0}, ff[4] = {0, 0, 1, -1};
        r = rr[g_autoJumpDir], f = ff[g_autoJumpDir];
    }
    if (r == 0 && f == 0) return false;
    *dir = norm(add(mul(g.screenRight, r), mul(g.screenUp, f)));
    return true;
}
// state 4 -> 5 (vf24 state 4's loop over the four directions of FUN_002d3f58): a direction across the rail (|its dot
// with the rail's tangent| < 0.3) picks the closest other rail that way within JumpRadiusMax (ApeSplineInstance
// 0x2d3b68) that runs alongside (|the direction . its tangent| < 0.3 too); the ball then flies to it at JumpVel
bool railJump(V3 dir) {
    const float maxR = tune(s_jumpRadiusMax, 30), minR = tune(s_jumpRadiusMin, 0.5f);
    const V3 tan = g.rails[size_t(g.railIndex)].tangent(std::min(1.0f, g.railT));
    if (std::fabs(dot(dir, tan)) >= 0.3f) return false;
    int best = -1;
    float bestD = maxR, bestT = 0;
    for (size_t i = 0; i < g.rails.size(); ++i) {
        if (int(i) == g.railIndex) continue;
        float d;
        const float t = g.rails[i].closest(g.ballPos, &d);
        const V3 c = g.rails[i].at(t);
        const V3 off{c[0] - g.ballPos[0], 0, c[2] - g.ballPos[2]};
        if (d < minR || d > bestD || t >= 0.98f || dot(norm(off), dir) < 0.7f) continue;
        if (std::fabs(dot(dir, g.rails[i].tangent(t))) >= 0.3f) continue;
        best = int(i), bestD = d, bestT = t;
    }
    if (best < 0) return false;
    g.jumpRail = best, g.jumpRailT = bestT;
    g.ballState = Ball::Jump;
    snd::SoundMgr_Play(".SR_BallJump", g.ballPos.data());
    ape::TraceCall("SR_RailJump", "%s -> %s t %.3f d %.2f @%d", g.rails[size_t(g.railIndex)].name.c_str(), g.rails[size_t(best)].name.c_str(), bestT, bestD,
                   ape::Frame());
    return true;
}

void railStep(float dt, uint32_t pressed) {
    const float vel = g.railVel;
    if (g.ballState == Ball::Jump || g.ballState == Ball::ToRail) {
        // states 3 / 5 (0x2d78a0, the same code): each frame straight towards the target rail's closest point to the
        // ball (FUN_0045cd9c) at RailVel (3) / JumpVel (5) x dt; within that step: on it at that parameter, grinding
        // (state 4; 3 -> grind_on). JumpAccel is registered but this path never reads it: the jump is a straight line.
        if (g.ballState == Ball::Jump) g.railIndex = g.jumpRail;
        const Spline& tr = g.rails[size_t(g.railIndex)];
        const float step = (g.ballState == Ball::Jump ? tune(s_jumpVel, 105) : vel) * dt;
        float d;
        const float t = tr.closest(g.ballPos, &d);
        const V3 target = tr.at(t);
        if (d < step) {
            g.ballPos = target, g.railT = t;
            if (g.ballState == Ball::ToRail)
                if (world::Entity* e = entityOf(g.ballEntity))
                    if (e->lifetime) e->lifetime->ChangeState("grind_on");
            g.ballState = Ball::Grind;
        } else {
            const V3 dir = norm(sub(target, g.ballPos));
            g.ballPos = add(g.ballPos, mul(dir, step));
            g.ballVel = mul(dir, step / std::max(dt, 1e-6f));
        }
    #if BENTLEY_PHYSICS
        if (g.world) {
            bphys::Transform x;
            x.t = {g.ballPos[0], g.ballPos[1], g.ballPos[2]};
            g.world->setMotionType(g.ball, bphys::MotionType::Fixed);
            g.world->setTransform(g.ball, x);
        }
    #endif
        return;
    }
    const Spline& sp = g.rails[size_t(g.railIndex)];
    V3 jd;
    if (g.ballState == Ball::Grind && railJumpDir(pressed, &jd) && railJump(jd)) return;
    if (g.ballState == Ball::Grind) {
        g.railT += vel / std::max(1.0f, sp.length) * dt;
        g.ballPos = sp.at(std::min(1.0f, g.railT));
        if (g.railT >= 1) {
            // the end: off along the tangent at RailVel (grind_off), rolling again
            const V3 tan = sp.tangent(1);
            g.ballVel = mul(tan, vel);
            g.ballState = Ball::Roll;
            if (world::Entity* e = entityOf(g.ballEntity))
                if (e->lifetime) e->lifetime->ChangeState("grind_off");
#if BENTLEY_PHYSICS
            if (g.world) {
                bphys::Transform x;
                x.t = {g.ballPos[0], g.ballPos[1], g.ballPos[2]};
                g.world->setMotionType(g.ball, bphys::MotionType::SphereInertia);
                g.world->setTransform(g.ball, x);
                g.world->setLinearVelocity(g.ball, {g.ballVel[0], g.ballVel[1], g.ballVel[2]});
                g.world->setGravityFactor(g.ball, bphys::halfToFloat(bphys::floatToHalf(tune(s_gravity, 9.8f))));
            }
#endif
            g.railIndex = -1;
            return;
        }
        g.ballVel = mul(sp.tangent(g.railT), vel);
    }
#if BENTLEY_PHYSICS
    if (g.world) {
        bphys::Transform x;
        x.t = {g.ballPos[0], g.ballPos[1], g.ballPos[2]};
        g.world->setMotionType(g.ball, bphys::MotionType::Fixed);
        g.world->setTransform(g.ball, x);
    }
#endif
}

// the moving obstacles' cycle (C8d9930::vf10: the state's handler vf1a8 + 4 x state each frame, until one stays) and the
// keyframed collision parts following their animated parts
void obstacleEnter(Actor& a, world::Entity* e, int state, bool force) {
    // vf1a4: the state's sound, the lifetime's TimeInState = its length, the lifetime's state of that name (when the
    // length is > 0 or forced); (states 0 / 3 / 5 have no lifetime state)
    static const char* names[7] = {nullptr, "offIdle", "RampUp", nullptr, "onIdle", nullptr, "RampDown"};
    a.phase = state, a.phaseTime = 0;
    const float len = a.stateLen[state];
    if (!(force || len > 0) || !e || !e->lifetime || !names[state]) return;
    e->lifetime->vars.floats[ape::HashName("TimeInState")] = len;
    e->lifetime->ChangeState(names[state]);
}
void obstacleStep(Actor& a, world::Entity* e, float dt) {
    if (a.phase < 0) {
        // vf1c8 -> FUN_00167d60: from state 0, the start time consumed through the states' lengths
        int st = 0;
        float t = a.startTime;
        while (t > 0) {
            const float len = a.stateLen[st];
            if (t < len) break;
            if (len > 0) t -= len;
            else if (st == 4) { t = 0; break; }
            if (++st == 7) st = 1;
        }
        obstacleEnter(a, e, st, true);
        a.phaseTime = std::max(0.0f, t);
    } else {
        a.phaseTime += dt;
    }
    // the handlers: 0 -> 1 -> 2 -> 3 -> 4 (forced) -> 5 -> 6 -> 1; a state passes when its length < 0 or its time >= the
    // length; onIdle (4) stays while its length < 0
    for (int guard = 0; guard < 16; ++guard) {
        const float len = a.stateLen[a.phase];
        if (a.phase == 4) {
            if (len < 0 || a.phaseTime < len) break;
        } else if (!(len < 0 || len <= a.phaseTime)) {
            break;
        }
        static const int next[7] = {1, 2, 3, 4, 5, 6, 1};
        const int n = next[a.phase];
        obstacleEnter(a, e, n, n == 4);
    }
}
#if BENTLEY_PHYSICS
void obstacleRecord(const Actor& a, size_t col, const bphys::Transform& x);   // (the autopilot's timetable)
#endif
void updateProps(float dt) {
    for (auto& ap : g.actors) {
        Actor& a = *ap;
        world::Entity* e = entityOf(a.entity);
        if (!e) continue;
        if (a.kind == Kind::Obstacle && a.stateLen[1] != -1) obstacleStep(a, e, dt);
#if BENTLEY_PHYSICS
        if (!g.world) continue;
        for (const Actor::ColPart& cp : a.cols) {
            if (!cp.keyframed) continue;
            Mat4 d = e->world;
            if (cp.part >= 0 && size_t(cp.part) < e->parts.size()) {
                const world::Part& p = e->parts[size_t(cp.part)];
                if (p.bone >= 0 && size_t(p.bone) < e->model.size() && size_t(p.bone) < e->invBind.size()) d = d * e->model[size_t(p.bone)] * e->invBind[size_t(p.bone)];
            }
            const Mat4 w = d * cp.local;
            g.world->applyHardKeyFrame(cp.body, {w.at(0, 3), w.at(1, 3), w.at(2, 3)}, quatOf(w), dt > 0 ? 1.0f / dt : 60.0f);
            if (g.autoplay || dbg::Autoplay()) {
                bphys::Transform x;
                x.t = {w.at(0, 3), w.at(1, 3), w.at(2, 3)}, x.r = quatOf(w);
                obstacleRecord(a, size_t(&cp - a.cols.data()), x);
            }
        }
#endif
    }
}

// ---------------------------------------------------------------- the debug menu's noclip / invincibility
// (game/debugmenu.cpp; nothing here runs with Debug mode off)
V3 g_dbgGround{};
bool g_dbgHaveGround = false;
float g_dbgGroundT = 0;
void debugPlaceBall(V3 p) {
#if BENTLEY_PHYSICS
    if (g.world && g.ball != bphys::kNoBody) {
        bphys::Transform x;
        x.t = {p[0], p[1], p[2]};
        if (const bphys::Body* b = g.world->body(g.ball)) x.r = b->xf.r;
        g.world->setTransform(g.ball, x);
        g.world->setLinearVelocity(g.ball, {0, 0, 0});
        g.world->setAngularVelocity(g.ball, {0, 0, 0});
    }
#endif
    g.ballPos = p, g.ballVel = {0, 0, 0};
}
// the ball flies from where it was before the step (the step's collisions undone): the stick along the screen's axes,
// R2 / L2 up / down, R1 x4, L1 x0.25
void debugNoclip(V3 before, float dt) {
    const dbg::NoclipInput in = dbg::NoclipPad();
    const float speed = 25.0f * in.speed * dt;
    const V3 move = add(add(mul(g.screenRight, in.x), mul(g.screenUp, in.y)), V3{0, in.up, 0});
    debugPlaceBall(add(before, mul(move, speed)));
}
// the last ground the ball rolled on (every 0.25 s while it rolls slowly up / down, well above the death plane)
void debugGround() {
    if (!dbg::Invincible()) return void(g_dbgHaveGround = false);
    if ((g_dbgGroundT += 1.0f / 60.0f) < 0.25f) return;
    g_dbgGroundT = 0;
    if (std::fabs(g.ballVel[1]) < 3 && g.ballPos[1] > g.deathPlane + 5) g_dbgGround = g.ballPos, g_dbgHaveGround = true;
}
bool debugRespawn() {
    const V3 at = g_dbgHaveGround ? g_dbgGround : g.spawn;
    debugPlaceBall(add(at, V3{0, 2.0f, 0}));
    ape::TraceCall("SR_DebugRespawn", "(%.1f %.1f %.1f) @%d", at[0], at[1], at[2], ape::Frame());
    return true;
}

void updatePlay(float dt, uint32_t pressed) {
    if (pressed & ape::Pad_Start) {
        // the shared pause menu (game/pausemenu.cpp: FUN_00332df0's HUD state 4)
        setMode(Mode::Pause);
        PauseMenu_Open(g.mission ? PauseChallenges{} : PauseMenu_Challenges(g_arcade, g.gameIndex, "SR"));
        return;
    }
    if (pressed & ape::Pad_Select) g.input.Recentre();
    g.elapsed += dt;
    // the job timer (GoalTimer; TimeFreeze pauses it)
    if (g.freeze > 0) g.freeze -= dt;
    else if (!dbg::Invincible()) g.timeLeft -= dt;   // (the debug menu's invincibility stops the timer)
    hudTimer(false);
    for (auto& [name, gr] : g.groups)
        if (gr.running && (gr.t += dt) > gr.limit) {
            // FUN_0011d9e0 deactivates the remaining pickups and stops the ball's group sound.
            gr.running = false;
            setGroupPickupState(name, "groupDeactivate");
            if (world::Entity* b = entityOf(g.ballEntity); b && b->lifetime) b->lifetime->ChangeState("OnGroupCollectFinished");
        }
    // FUN_002d27a0: out of time = the death
    if (g.timeLeft <= 0) {
        g.timeLeft = 0;
        death("time");
        return;
    }
#if BENTLEY_PHYSICS
    if (!g.world || g.ball == bphys::kNoBody) return;
    // FUN_002d45b8: the tilt's gravity (the averaged reading), no part along the velocity at the max speed
    g.accel.Push(g.elapsed, currentReading());
    V3 mean;
    V3 grav = g.accel.Mean(g.elapsed, 0.25f, &mean) ? tilt::GravityFromSixaxis(mean, tune(s_gravity, 9.8f)) : V3{0, -tune(s_gravity, 9.8f) * 2, 0};
    indicatorUpdate(grav);
    grav = tilt::ClampAlongVelocity(grav, g.ballVel, tune(s_maxVelocity, 46));
    // a new tilt wakes the ball (its deactivation class is 2: at rest against a wall it sleeps, and the world's gravity
    // alone does not wake a body; RPCS3 srH: the original's ball, resting still against the start board's wall for
    // 100 flips, rolls off the moment the tilt changes)
    if (len(sub(grav, g.gravity)) > 1e-4f && g.ball != bphys::kNoBody) g.world->activate(g.ball);
    g.gravity = grav;
    updateProps(dt);
    if (g.ballState == Ball::Roll) {
        g.world->setGravity({grav[0], grav[1], grav[2]});
        g_contactFlag = g_impactFlag = false;
        g_bumper = nullptr;
        for (auto& ap : g.actors) ap->touched = ap->touching, ap->touching = false;
        const V3 before = g.ballPos;
        g.world->stepFrame(dt);
        const bphys::Body* b = g.world->body(g.ball);
        g.ballPos = {b->com.x, b->com.y, b->com.z};
        g.ballVel = {b->linVel.x, b->linVel.y, b->linVel.z};
        if (dbg::Noclip()) debugNoclip(before, dt);
        else debugGround();
        if (g_bumper) bump(*g_bumper);
        if (g_contactFlag) ++g.contacts, ape::TraceCall("SR_Contact", "%d @%d", g.contacts, ape::Frame());
        if (g_impactFlag)
            if (world::Entity* e = entityOf(g.ballEntity))
                if (e->lifetime) e->lifetime->ChangeState("impact");
        railCatch();
    } else {
        railStep(dt, pressed);
        g.world->setGravity({0, 0, 0});
        g.world->stepFrame(dt);   // (the rest of the world)
    }
    for (auto& ap : g.actors) {
        Actor& a = *ap;
        if (magnetic(a) && a.solid && (a.onTime -= dt) <= 0) {
            a.solid = false;
            for (const Actor::ColPart& cp : a.cols) g.world->setFilterInfo(cp.body, bphys::GroupFilter::calcFilterInfo(31));
            if (world::Entity* e = entityOf(a.entity))
                if (e->lifetime) e->lifetime->ChangeState("hide");
        }
    }
#endif
    // the max speed (vf24 state 2: faster than 0.95 x MaxVelocity: StartMaxSpeed / EndMaxSpeed, points x 2)
    const bool fast = len(g.ballVel) > tune(s_maxVelocity, 46) * 0.95f;
    if (fast != g.maxSpeed) {
        g.maxSpeed = fast;
        if (world::Entity* e = entityOf(g.ballEntity))
            if (e->lifetime) e->lifetime->ChangeState(fast ? "StartMaxSpeed" : "EndMaxSpeed");
    }
    if (fast) g.maxSpeedTime += dt;
    // the pickups: the ball's sphere against their shapes
    for (auto& ap : g.actors) {
        Actor& a = *ap;
        if (a.kind != Kind::Pickup || a.taken) continue;
        if (len(sub(a.pos, g.ballPos)) < a.radius + 2.7357f) collect(a);
    }
    for (auto& sub : g.goalSubs) sub->Update(dt);
    triggers();
    if (g.mode != Mode::Play) return;
    // the death plane (LevelParams Mechanic DeathPlane, else -75)
    if (g.ballPos[1] < g.deathPlane) {
        if (dbg::Invincible() && debugRespawn()) return;   // (the debug menu: back on the last ground instead)
        death("fall");
    }
}

void placeBall() {
    world::Entity* e = entityOf(g.ballEntity);
    if (!e) return;
    Mat4 m = world::Translate({g.ballPos[0], g.ballPos[1], g.ballPos[2]});
#if BENTLEY_PHYSICS
    if (g.world && g.ball != bphys::kNoBody)
        if (const bphys::Body* b = g.world->body(g.ball)) {
            const bphys::Quat q = b->xf.r;
            const float x = q.x, y = q.y, z = q.z, w = q.w;
            const float r[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
                                   {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
                                   {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)}};
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) m.at(i, j) = r[i][j];
        }
#endif
    world::Current().SetTransform(*e, m);
}

void cleanup() {
    for (auto& ap : g.actors) {
        if (!ap->taken || ap->entity < 0) continue;
        const world::Entity* e = entityOf(ap->entity);
        if (e && e->lifetime && !e->lifetime->Finished()) continue;
        if (e) world::Current().Remove(ap->entity);
        ap->entity = -1;
    }
}

// ---------------------------------------------------------------- the autopilot (BENTLEY_SR_AUTOPLAY)
// Steers the tilt along the stage: a shortest route over a grid of the boards' tops (rays down every 3 m) from the ball
// to the goal trigger, with the rails (a rail's start -> its end -> the next rail or the ground ahead) and the jumps
// over gaps (off an edge onto lower ground ahead) as edges; then the tilt towards the route point ahead, braking before
// turns, fast at the rails and the jumps. The same tilt drives the stick, the gyro or the mouse
// (BENTLEY_SR_AUTOPLAY_INPUT=stick / gyro / mouse) so each input path is exercised.
struct Route {
    std::vector<V3> pts;
    std::vector<uint8_t> kind;   // 0 ground, 1 a rail's start, 2 a jump's take-off, 3 a rail's end / a landing
    std::vector<uint8_t> room;   // the ground's clearance there (0 a narrow bridge / an edge, 2 open)
    std::vector<int> zone;       // a moving board's zone (g_obs index), -1 fixed ground
    size_t next = 0;
    float replan = 0;
    // the rail-to-rail jumps on the route: from rail -> (the rail's parameter to jump at, the direction 0..3: right,
    // left, up, down the screen)
    std::map<int, std::pair<float, int>> railJumps;
} g_route;
// (the autopilot's memory of the stage: where it got stuck against something the grid does not show; cleared at a
// stage's start)
std::vector<V3> g_blocked;
float g_stuckTime = 0, g_backOff = 0;
V3 g_backDir{};
// The test-only assist (BENTLEY_SR_AUTOPLAY_ASSIST=1, with the autopilot): the places it failed at on this stage (a
// death: where the ball was 2.5 s before; no headway towards the goal for 10 s: where it is) are remembered across its
// retries; reaching one again, the ball is put on the route 40 m past it (SR_Assist in the trace). A checkpoint
// teleport for testing the rest of a stage, not play: the stages it needs one on are the autopilot's limits.
std::vector<V3> g_trouble;
std::vector<int> g_troubleCount;   // (failures there: the skip grows 40 m each time)
std::string g_troubleLevel;
std::vector<std::pair<float, V3>> g_hist;   // (elapsed, position) every 0.25 s, the last 4 s
float g_bestRemain = 1e30f, g_noProgress = 0, g_assistCool = 0;
int g_assists = 0;
bool assistOn() {
    static const bool on = std::getenv("BENTLEY_SR_AUTOPLAY_ASSIST") != nullptr;
    return (on || dbg::Assist()) && (g.autoplay || dbg::Autoplay());
}
void assistTrouble(V3 p, const char* why) {
    for (size_t i = 0; i < g_trouble.size(); ++i)
        if (std::hypot(g_trouble[i][0] - p[0], g_trouble[i][2] - p[2]) < 15) {
            ++g_troubleCount[i];
            ape::TraceCall("SR_AssistTrouble", "%s again at (%.1f %.1f %.1f): %d @%d", why, p[0], p[1], p[2], g_troubleCount[i], ape::Frame());
            return;
        }
    g_trouble.push_back(p), g_troubleCount.push_back(0);
    ape::TraceCall("SR_AssistTrouble", "%s at (%.1f %.1f %.1f) @%d", why, p[0], p[1], p[2], ape::Frame());
}
void assistDeath(const char* why) {
    if (!assistOn()) return;
    V3 p = g.ballPos;
    for (const auto& [t, q] : g_hist)
        if (t <= g.elapsed - 1.5f) p = q;   // (the last grounded place 1.5 s before)
    if (g_hist.size() && p[1] < g.deathPlane + 5) p = g_hist.back().second;
    assistTrouble(p, why);
}
#if BENTLEY_PHYSICS
struct ZoneRun {
    int mode = 0;          // 0 none, 1 waiting at the edge, 2 crossing at `speed`, 3 riding part `part`
    int zone = -1;
    float speed = 0;
    int part = -1;
    bphys::Vec3 anchor;    // the ride's place in the part's frame (its middle)
    V3 gate{};
    float since = 0;
} g_zr;
#endif
void autopilotReset() {
    g_blocked.clear(), g_stuckTime = g_backOff = 0, g_route = Route{};
#if BENTLEY_PHYSICS
    g_zr = ZoneRun{};
#endif
    if (g_troubleLevel != g.level) g_trouble.clear(), g_troubleCount.clear(), g_troubleLevel = g.level;
    g_hist.clear(), g_bestRemain = 1e30f, g_noProgress = 0, g_assistCool = 0;
}

bool groundAt(float x, float z, float* y) {
#if BENTLEY_PHYSICS
    if (!g.world) return false;
    bphys::RayHit hit;
    const float top = 120, bottom = -80;
    if (!g.world->castRay({x, top, z}, {x, bottom, z}, hit, 0x100008, g.ball)) return false;
    const bphys::Body* b = g.world->body(hit.body);
    if (!b || b->trigger || hit.normal.y < 0.6f) return false;
    *y = top + (bottom - top) * hit.fraction;
    // (ground under the stage's death plane is a hole: E's DeathPlane 25 kills the ball 7 m under its boards; ground
    // just above it is ground: Q's last boards at -58 over its DeathPlane -60)
    if (*y < g.deathPlane + 0.5f) return false;
    return true;
#else
    (void)x, (void)z, (void)y;
    return false;
#endif
}

// ground of a fixed body (not a moving board's keyframed part, not a prop's): where the assist may put the ball
bool staticGroundAt(float x, float z, float* y) {
#if BENTLEY_PHYSICS
    if (!groundAt(x, z, y)) return false;
    bphys::RayHit hit;
    if (!g.world->castRay({x, 120, z}, {x, -80, z}, hit, 0x100008, g.ball)) return false;
    const bphys::Body* b = g.world->body(hit.body);
    if (!b || b->motion != bphys::MotionType::Fixed || b->userData) return false;
    for (const auto& ap : g.actors)   // (and clear of the moving boards)
        if (ap->kind == Kind::Obstacle && std::hypot(ap->pos[0] - x, ap->pos[2] - z) < 20) return false;
    return true;
#else
    (void)x, (void)z, (void)y;
    return false;
#endif
}

// The moving boards' timetable (the autopilot's; FallingBoard trap doors, SlidingPlatform shuttles, RotatingBoard): each
// board's cycle is the original's timer (obstacleStep), so the pose of every keyframed part is a function of the time in
// the cycle. The parts' poses are recorded per 0.05 s of the cycle as the boards run (from the level's start: the intro
// and the countdown cover a whole cycle); a place on a board's zone has floor at cycle time t when a part's top covers it
// in that pose. The planner treats such places as ground of that zone; the autopilot only enters a zone when its crossing
// (at a steady speed, or onto a board, carried, and off at the far end) finds floor under the ball all the way.
#if BENTLEY_PHYSICS
struct ObsTable {
    const Actor* a = nullptr;
    float period = 0, binDt = 0.05f;
    std::vector<size_t> cols;                   // the actor's keyframed parts
    std::vector<bphys::Aabb> local;             // their shapes' boxes in their own frames
    std::vector<std::vector<bphys::Transform>> pose;   // [bin][part]
    std::vector<uint8_t> seen;                  // [bin]
    float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f, top = -1e30f;   // the zone (the parts' boxes as they move)
};
std::vector<ObsTable> g_obs;
int g_obsGen = -1;

bool floorKind(const Actor& a) { return a.kind == Kind::Obstacle && a.def.rfind("Paddle", 0) != 0; }

// the time in the board's cycle (states 1..6; -1: not cycling: the start state 0, or held for ever in onIdle)
float cycleTime(const Actor& a, float* period) {
    float off[7] = {}, t = 0;
    for (int s = 1; s <= 6; ++s) off[s] = t, t += std::max(0.0f, a.stateLen[s]);
    *period = t;
    if (a.phase < 1 || t <= 0.1f || a.stateLen[4] < 0) return -1;
    return off[a.phase] + std::min(a.phaseTime, std::max(0.0f, a.stateLen[a.phase]));
}

ObsTable* obsOf(const Actor& a) {
    if (g_obsGen != g.stageGen) g_obs.clear(), g_obsGen = g.stageGen;   // (a new stage's pieces)
    for (ObsTable& t : g_obs)
        if (t.a == &a) return &t;
    if (!floorKind(a) || !g.world) return nullptr;
    ObsTable t;
    t.a = &a;
    cycleTime(a, &t.period);
    if (t.period <= 0.1f) return nullptr;
    float fixedTop = -1e30f;
    for (size_t i = 0; i < a.cols.size(); ++i) {
        const bphys::Body* b = g.world->body(a.cols[i].body);
        if (!b) continue;
        if (!a.cols[i].keyframed) {
            fixedTop = std::max(fixedTop, b->shape->aabb(b->xf, 0).hi.y);   // (the board's frame: the floor's height)
            continue;
        }
        t.cols.push_back(i), t.local.push_back(b->shape->aabb(bphys::Transform{}, 0));
    }
    t.top = fixedTop;
    if (t.cols.empty()) return nullptr;
    const size_t bins = size_t(std::ceil(t.period / t.binDt)) + 1;
    t.pose.assign(bins, std::vector<bphys::Transform>(t.cols.size()));
    t.seen.assign(bins, 0);
    g_obs.push_back(std::move(t));
    return &g_obs.back();
}

void obstacleRecord(const Actor& a, size_t col, const bphys::Transform& x) {
    ObsTable* t = obsOf(a);
    float period;
    const float ct = cycleTime(a, &period);
    if (!t || ct < 0) return;
    const size_t k = size_t(std::find(t->cols.begin(), t->cols.end(), col) - t->cols.begin());
    if (k >= t->cols.size()) return;
    const size_t bin = std::min(t->seen.size() - 1, size_t(ct / t->binDt));
    t->pose[bin][k] = x;
    if (k + 1 == t->cols.size()) t->seen[bin] = 1;
    const bphys::Aabb& l = t->local[k];
    for (int c = 0; c < 8; ++c) {
        const bphys::Vec3 p = x.apply({(c & 1) ? l.hi.x : l.lo.x, (c & 2) ? l.hi.y : l.lo.y, (c & 4) ? l.hi.z : l.lo.z});
        t->x0 = std::min(t->x0, p.x), t->x1 = std::max(t->x1, p.x), t->z0 = std::min(t->z0, p.z), t->z1 = std::max(t->z1, p.z);
    }
    // (no frame: the floor's height is the top of the part's box in its level pose)
    const bphys::Vec3 up = x.apply({0, l.hi.y, 0}), axis = rotate(x.r, bphys::Vec3{0, 1, 0});
    if (t->top < -1e29f && axis.y > 0.95f) {
        // the floor: where rays down onto the part meet it (the most common height); the box's top only without hits
        // (R's RotatingBoardA: its box is 10 m tall (the flipping board's walls), its floor 1.5 m above its origin: the
        // box's top made the zone a 9 m wall above the corridor's floor and the planner never crossed it)
        std::map<int, int> votes;
        const bphys::Body* pb = g.world ? g.world->body(a.cols[col].body) : nullptr;
        for (int iu = 1; iu < 8 && pb; ++iu)
            for (int iv = 1; iv < 8; ++iv) {
                const bphys::Vec3 c = x.apply({l.lo.x + (l.hi.x - l.lo.x) * float(iu) / 8, l.hi.y, l.lo.z + (l.hi.z - l.lo.z) * float(iv) / 8});
                bphys::RayHit hit;
                if (g.world->castRay({c.x, c.y + 1, c.z}, {c.x, c.y - (l.hi.y - l.lo.y) - 2, c.z}, hit, 0x100008, g.ball) && hit.body == a.cols[col].body &&
                    hit.normal.y > 0.6f) {
                    const float hy = c.y + 1 - (l.hi.y - l.lo.y + 3) * hit.fraction;
                    ++votes[int(std::lround(hy * 4))];
                }
            }
        int best = 0;
        for (const auto& [q, n] : votes)
            if (n > best) best = n, t->top = float(q) / 4;
        if (t->top < -1e29f) t->top = up.y;
        ape::Log("sparkrunner: zone %s: floor at y %.2f (%d of 49 rays on it; the part's box top %.2f)", a.name.c_str(), t->top, best, up.y);
    }
}

bool inZone(const ObsTable& t, float x, float z) { return x >= t.x0 && x <= t.x1 && z >= t.z0 && z <= t.z1; }

// a part of the board covers (x, z) at cycle time ct (its top within 1.5 m of the zone's floor height; its box 0.5 m
// wider: the seam between two trap doors is no gap for the ball): the part's index, -1 none, -2 not yet seen
int obsCover(const ObsTable& t, float x, float z, float ct) {
    if (t.period <= 0) return -1;
    ct = std::fmod(ct, t.period);
    if (ct < 0) ct += t.period;
    const size_t bin = std::min(t.seen.size() - 1, size_t(ct / t.binDt));
    if (!t.seen[bin]) return -2;
    for (size_t k = 0; k < t.cols.size(); ++k) {
        // (a rotating board is floor only while it lies within 60 degrees of level: R's RotatingBoardA flips about its
        // long axis and its 10 m box, on edge, swept the gaps beside it, which the planner took for floor at some time
        // and crossed from the side; the trap doors keep their whole cycle (their seams, markSeams, were tuned on it:
        // G loses its time pickup's route otherwise))
        if (t.a->def.rfind("RotatingBoard", 0) == 0 && rotate(t.pose[bin][k].r, bphys::Vec3{0, 1, 0}).y < 0.5f) continue;
        const bphys::Vec3 q = t.pose[bin][k].applyInv({x, t.top, z});
        const bphys::Aabb& l = t.local[k];
        if (q.x > l.lo.x - 0.5f && q.x < l.hi.x + 0.5f && q.z > l.lo.z - 0.5f && q.z < l.hi.z + 0.5f && q.y > l.lo.y - 1.5f && q.y < l.hi.y + 1.5f) return int(k);
    }
    return -1;
}
float obsNow(const ObsTable& t) {
    float p;
    return cycleTime(*t.a, &p);
}

// fixed ground under (x, z) (the moving boards' keyframed parts and the ball looked through)
bool fixedGroundAt(float x, float z, float* y) {
    if (!g.world) return false;
    float top = 120;
    for (int guard = 0; guard < 6; ++guard) {
        bphys::RayHit hit;
        if (!g.world->castRay({x, top, z}, {x, -80, z}, hit, 0x100008, g.ball)) return false;
        const float hy = top + (-80 - top) * hit.fraction;
        const bphys::Body* b = g.world->body(hit.body);
        if (b && !b->trigger && b->motion == bphys::MotionType::Fixed) {
            if (hit.normal.y < 0.6f || hy < g.deathPlane + 0.5f) return false;
            *y = hy;
            return true;
        }
        top = hy - 0.05f;
    }
    return false;
}
#endif

// a moving board's zone that turns about y (RotatingBoardB): ridden round in the original
bool turntableZone(int z) {
#if BENTLEY_PHYSICS
    return z >= 0 && size_t(z) < g_obs.size() && g_obs[size_t(z)].a && g_obs[size_t(z)].a->def.rfind("RotatingBoardB", 0) == 0;
#else
    (void)z;
    return false;
#endif
}

// the route from the ball to `goal` (the stage's goal, a magnet); its end's distance from the goal
float planRouteTo(V3 goal) {
    g_route = Route{};



    const float cell = 3.0f;
    float x0 = std::min(g.ballPos[0], goal[0]) - 300, x1 = std::max(g.ballPos[0], goal[0]) + 300;
    float z0 = std::min(g.ballPos[2], goal[2]) - 300, z1 = std::max(g.ballPos[2], goal[2]) + 300;
    for (const Spline& r : g.rails)
        for (const V3& p : {r.pts.front(), r.pts.back()})
            x0 = std::min(x0, p[0] - 60), x1 = std::max(x1, p[0] + 60), z0 = std::min(z0, p[2] - 60), z1 = std::max(z1, p[2] + 60);
    const int nx = int((x1 - x0) / cell) + 1, nz = int((z1 - z0) / cell) + 1;
    if (nx * nz > 600000) return 1e30f;
    const int N = nx * nz, R = int(g.rails.size());
    std::vector<float> h(size_t(N), -1e9f);
    for (int i = 0; i < nx; ++i)
        for (int k = 0; k < nz; ++k) {
            float y;
            if (groundAt(x0 + float(i) * cell, z0 + float(k) * cell, &y)) h[size_t(i * nz + k)] = y;
        }
    auto idx = [&](V3 p) { return std::pair<int, int>{int(std::lround((p[0] - x0) / cell)), int(std::lround((p[2] - z0) / cell))}; };
    std::vector<int> zoneOf(size_t(N), -1);
    std::vector<uint8_t> bumperNear(size_t(N), 0);
#if BENTLEY_PHYSICS
    // the moving boards' zones (their timetables): fixed ground there is ground; elsewhere a place a part covers at some
    // time of its cycle is that zone's ground (at the board's floor height), else a hole
    for (const auto& ap : g.actors) {
        ObsTable* t = floorKind(*ap) ? obsOf(*ap) : nullptr;
        if (!t || t->x0 > t->x1) continue;
        const int zi = int(t - g_obs.data());
        for (int i = std::max(0, int((t->x0 - x0) / cell)); i < nx && x0 + float(i) * cell <= t->x1; ++i)
            for (int k = std::max(0, int((t->z0 - z0) / cell)); k < nz && z0 + float(k) * cell <= t->z1; ++k) {
                const float x = x0 + float(i) * cell, z = z0 + float(k) * cell;
                float fy;
                const bool fixed = fixedGroundAt(x, z, &fy);
                if (fixed && fy > t->top - 3) {
                    h[size_t(i * nz + k)] = fy;
                    continue;
                }
                bool covered = false;
                for (size_t b = 0; b < t->seen.size() && !covered; ++b)
                    covered = t->seen[b] && obsCover(*t, x, z, float(b) * t->binDt + 0.5f * t->binDt) >= 0;
                if (covered) h[size_t(i * nz + k)] = t->top, zoneOf[size_t(i * nz + k)] = zi;
                else h[size_t(i * nz + k)] = fixed ? fy : -1e9f;
            }
    }
    // the bumpers, the solid fences and the paddles block (thinner than a cell: the rays miss them)
    for (const auto& ap : g.actors) {
        const Actor& a = *ap;
        // (autoplay only: a pit's ramp is ridden over, not a wall)
        const bool wall = a.kind == Kind::Fence && a.solid && a.def.rfind("MagneticPit", 0) != 0;
        if (!(a.kind == Kind::Bumper || wall || (a.kind == Kind::Obstacle && !floorKind(a)))) continue;
        for (const Actor::ColPart& cp : a.cols) {
            const bphys::Body* b = g.world ? g.world->body(cp.body) : nullptr;
            if (!b) continue;
            const bphys::Aabb bb = b->shape->aabb(b->xf, 0);
            if (bb.hi.y - bb.lo.y < 1.5f) continue;   // (a floor part: the moving boards' boards)
            // (blocked to the ball's radius; a bumper's push: dear within 6 m of it, so the route keeps wide of the
            // bumpers where it can and still finds the gaps between them (C))
            const bool bumper = a.kind == Kind::Bumper;
            const float m = bumper ? 6.0f : 2.0f, core = bumper ? 2.0f : 2.0f;
            for (float x = bb.lo.x - m; x <= bb.hi.x + m; x += cell * 0.5f)
                for (float z = bb.lo.z - m; z <= bb.hi.z + m; z += cell * 0.5f) {
                    const auto [i, k] = idx(V3{x, 0, z});
                    if (i < 0 || k < 0 || i >= nx || k >= nz) continue;
                    const float out = std::max({bb.lo.x - x, x - bb.hi.x, bb.lo.z - z, z - bb.hi.z, 0.0f});
                    if (out <= core) h[size_t(i * nz + k)] = -1e9f;
                    else bumperNear[size_t(i * nz + k)] = 1;
                }
        }
    }
#endif
    for (const V3& b : g_blocked) {
        const auto [bi, bk] = idx(b);
        for (int di = -1; di <= 1; ++di)
            for (int dk = -1; dk <= 1; ++dk)
                if (bi + di >= 0 && bk + dk >= 0 && bi + di < nx && bk + dk < nz) h[size_t((bi + di) * nz + bk + dk)] = -1e9f;
    }
    auto ok = [&](int i, int k) { return i >= 0 && k >= 0 && i < nx && k < nz && h[size_t(i * nz + k)] > -1e8f; };
    auto posOfCell = [&](int v) { return V3{x0 + float(v / nz) * cell, h[size_t(v)], z0 + float(v % nz) * cell}; };
    // clearance: 0 a wall / hole next to it, 1 the neighbours level, 2 two cells of level ground around
    std::vector<uint8_t> clear(size_t(N), 0);
    auto level = [&](int i, int k, int r) {
        const float y = h[size_t(i * nz + k)];
        for (int di = -r; di <= r; ++di)
            for (int dk = -r; dk <= r; ++dk)
                // (a hole or a wall next to it; ground falling away (a funnel, a step down) is fine)
                if (!ok(i + di, k + dk) || h[size_t((i + di) * nz + k + dk)] - y > 2.5f * float(std::max(std::abs(di), std::abs(dk))) ||
                    y - h[size_t((i + di) * nz + k + dk)] > 12.0f) return false;
        return true;
    };
    for (int i = 0; i < nx; ++i)
        for (int k = 0; k < nz; ++k)
            if (ok(i, k)) clear[size_t(i * nz + k)] = level(i, k, 1) ? (level(i, k, 2) ? 2 : 1) : 0;
    // (developers: BENTLEY_SR_PROBE=x0,z0,x1,z1: the grid's cells along that line: height, zone, clearance)
    if (const char* pr = std::getenv("BENTLEY_SR_PROBE")) {
        float ax, az, bx, bz;
        if (std::sscanf(pr, "%f,%f,%f,%f", &ax, &az, &bx, &bz) == 4)
            for (float u = 0; u <= 1.0001f; u += cell / std::max(1.0f, std::hypot(bx - ax, bz - az))) {
                const auto [pi, pk] = idx(V3{ax + (bx - ax) * u, 0, az + (bz - az) * u});
                if (pi < 0 || pk < 0 || pi >= nx || pk >= nz) continue;
                const size_t v = size_t(pi * nz + pk);
                float fy = -1e9f;
                const bool fx = fixedGroundAt(x0 + float(pi) * cell, z0 + float(pk) * cell, &fy);
                ape::Log("sparkrunner: probe (%.1f %.1f) h %.1f zone %d clear %d fixed %d %.1f", x0 + float(pi) * cell, z0 + float(pk) * cell, h[v], zoneOf[v], clear[v],
                         fx ? 1 : 0, fy);
            }
    }
    auto [si, sk] = idx(g.ballPos);
    auto [gi, gk] = idx(goal);
    // edges beyond the grid's neighbours: (from, to, cost, kind of the from point)
    struct Edge { int to; float cost; uint8_t kind; };   // kind 16..19: a rail jump in direction kind - 16
    std::map<std::pair<int, int>, float> jumpAt;
    std::vector<std::vector<Edge>> extra(size_t(N + R));
    const float reach = tune(s_projectRadiusMax, 10);
    auto landAhead = [&](V3 from, V3 dir, float d0, float d1) {
        for (float d = d0; d < d1; d += 1.5f) {
            const auto [li, lk] = idx(add(from, mul(dir, d)));
            if (ok(li, lk) && clear[size_t(li * nz + lk)] && h[size_t(li * nz + lk)] <= from[1] + 1.0f) return li * nz + lk;
        }
        return -1;
    };
    for (int ri = 0; ri < R; ++ri) {
        const Spline& r = g.rails[size_t(ri)];
        // its entry: ground within reach (and a flight off an edge) of its first half
        int entries = 0;
        for (int i = 0; i < nx; ++i)
            for (int k = 0; k < nz; ++k) {
                if (!ok(i, k) || clear[size_t(i * nz + k)] == 0) continue;
                float d;
                const float t = r.closest(posOfCell(i * nz + k), &d);
                if (t < 0.5f && d < reach + 6) extra[size_t(i * nz + k)].push_back({N + ri, d, 1}), ++entries;
            }
        // its exits: a rail it hands the ball to, else the ground ahead of its end
        const V3 end = r.pts.back(), tan = r.tangent(1);
        bool chained = false;
        for (int rj = 0; rj < R; ++rj) {
            if (rj == ri) continue;
            float d;
            const float t = g.rails[size_t(rj)].closest(add(end, mul(tan, 2)), &d);
            if (t < 0.5f && d < reach) extra[size_t(N + ri)].push_back({N + rj, r.length * 0.3f, 3}), chained = true;
        }
        const int land = landAhead(end, tan, 4, 45);
        if (land >= 0) extra[size_t(N + ri)].push_back({land, r.length * 0.3f + 10, 3});
        // the jumps to the other rails while grinding (FUN_002d3f58: a screen direction, the closest rail that way
        // within JumpRadiusMax)
        const V3 dirs[4] = {g.screenRight, mul(g.screenRight, -1), g.screenUp, mul(g.screenUp, -1)};
        for (int rj = 0; rj < R; ++rj) {
            if (rj == ri) continue;
            float bestD = tune(s_jumpRadiusMax, 30), bestT = -1;
            int bestDir = -1;
            for (int sIdx = 0; sIdx <= 40; ++sIdx) {
                const float t = float(sIdx) / 40.0f;
                const V3 p = r.at(t);
                float d;
                const float t2 = g.rails[size_t(rj)].closest(p, &d);
                if (d < 0.5f || d >= bestD || t2 >= 0.95f) continue;
                const V3 off = norm(V3{g.rails[size_t(rj)].at(t2)[0] - p[0], 0, g.rails[size_t(rj)].at(t2)[2] - p[2]});
                for (int di = 0; di < 4; ++di)
                    if (dot(off, dirs[di]) >= 0.75f) bestD = d, bestT = t, bestDir = di;
            }
            if (bestDir >= 0) {
                extra[size_t(N + ri)].push_back({N + rj, r.length * bestT * 0.3f + bestD + 10, uint8_t(16 + bestDir)});
                jumpAt[{ri, rj}] = bestT;
            }
        }
        {
            // (the nearest ground to its start, for the log)
            float bestH = 1e9f, bestY = 0;
            for (int i = 0; i < nx; ++i)
                for (int k = 0; k < nz; ++k)
                    if (ok(i, k)) {
                        const V3 c = posOfCell(i * nz + k);
                        const float d = std::hypot(c[0] - r.pts.front()[0], c[2] - r.pts.front()[2]);
                        if (d < bestH) bestH = d, bestY = c[1];
                    }
            ape::Log("sparkrunner: route: %s: %d entry cells, %s, %s (nearest ground to its start %.1f m away at y %.1f, the rail at y %.1f)", r.name.c_str(),
                     entries, chained ? "chained" : "-", land >= 0 ? "lands" : "no landing", bestH, bestY, r.pts.front()[1]);
        }
    }
    // jumps: off a board's edge onto lower ground ahead (the ball flies 15-25 m at 40 m/s)
    for (int i = 0; i < nx; ++i)
        for (int k = 0; k < nz; ++k) {
            const int v = i * nz + k;
            if (!ok(i, k) || clear[size_t(v)] == 0) continue;
            for (int di = -1; di <= 1; ++di)
                for (int dk = -1; dk <= 1; ++dk) {
                    if ((!di && !dk) || ok(i + 2 * di, k + 2 * dk)) continue;   // (only towards a hole / an edge)
                    const V3 dir = norm(V3{float(di), 0, float(dk)});
                    const int land = landAhead(posOfCell(v), dir, 9, 27);
                    if (land < 0) continue;
                    // (nothing higher than the take-off in the flight: H's start corridor ends at a 14 m wall, a
                    // gap behind it, the lower corridor beyond)
                    const V3 from = posOfCell(v), to = posOfCell(land);
                    bool blocked = false;
                    for (float d = 1.5f; d < len(sub(to, from)) && !blocked; d += 1.5f) {
                        const auto [ci, ck] = idx(add(from, mul(dir, d)));
                        blocked = ok(ci, ck) && h[size_t(ci * nz + ck)] > from[1] + 1.0f;
                    }
#if BENTLEY_PHYSICS
                    bphys::RayHit hit;
                    if (!blocked && g.world)
                        blocked = g.world->castRay({from[0], from[1] + 1.5f, from[2]}, {to[0], from[1] + 1.5f, to[2]}, hit, 0x100008, g.ball) &&
                                  std::fabs(hit.normal.y) < 0.5f;
#endif
                    if (!blocked) extra[size_t(v)].push_back({land, len(sub(to, from)) * 2 + 15, 2});
                }
        }
    // Dijkstra (height: down is cheap, up costs; low clearance costs)
    std::vector<float> dist(size_t(N + R), 1e30f);
    std::vector<int> prev(size_t(N + R), -1);
    std::vector<uint8_t> prevKind(size_t(N + R), 0);
    using Q = std::pair<float, int>;
    std::vector<Q> heap;
    auto push = [&](float d, int v) { heap.push_back({-d, v}), std::push_heap(heap.begin(), heap.end()); };
    int start = -1;
    for (int r = 0; r < 6 && start < 0; ++r)
        for (int di = -r; di <= r && start < 0; ++di)
            for (int dk = -r; dk <= r && start < 0; ++dk)
                if (ok(si + di, sk + dk) && clear[size_t((si + di) * nz + sk + dk)]) start = (si + di) * nz + sk + dk;
    // (on a rail now: from its node)
    if (g.ballState != Ball::Roll && g.railIndex >= 0) start = N + g.railIndex;
    if (start < 0) return 1e30f;
    int found = -1;
    float bestGoal = 1e30f;
    auto relax = [&](int v, int u, float c, uint8_t kind) {
        if (dist[size_t(v)] + c < dist[size_t(u)]) dist[size_t(u)] = dist[size_t(v)] + c, prev[size_t(u)] = v, prevKind[size_t(u)] = kind, push(dist[size_t(u)], u);
    };
    // (the route checked for thin walls between its cells, which the grid's rays miss (H's start: a rail between the
    // two corridors): a wall found blocks the cell past it and the search runs again)
    for (int pass = 0; pass < 8; ++pass) {
    std::fill(dist.begin(), dist.end(), 1e30f), std::fill(prev.begin(), prev.end(), -1), heap.clear();
    found = -1, bestGoal = 1e30f;
    dist[size_t(start)] = 0;
    push(0, start);
    while (!heap.empty()) {
        std::pop_heap(heap.begin(), heap.end());
        const Q q = heap.back();
        heap.pop_back();
        const int v = q.second;
        if (-q.first > dist[size_t(v)]) continue;
        for (const Edge& e : extra[size_t(v)]) relax(v, e.to, e.cost, e.kind);
        if (v >= N) continue;
        const int i = v / nz, k = v % nz;
        // (the goal's height too: N's goal platform is up the rails, over a floor 12 m under it)
        const float dg = std::hypot(std::hypot(float(i - gi), float(k - gk)), std::max(0.0f, std::fabs(h[size_t(v)] - goal[1]) - 6.0f) / cell);
        if (dg < bestGoal) bestGoal = dg, found = v;
        if (dg < 2) break;
        for (int di = -1; di <= 1; ++di)
            for (int dk = -1; dk <= 1; ++dk) {
                if (!di && !dk) continue;
                const int ni = i + di, nk = k + dk;
                const bool nearGoal = std::hypot(float(ni - gi), float(nk - gk)) < 8;
                if (!ok(ni, nk)) continue;
                const float dy = h[size_t(ni * nz + nk)] - h[size_t(v)];
                if (dy > 2.0f) continue;   // (a wall)
                // (narrow bridges: allowed, dear; two cells of room preferred)
                const uint8_t c = clear[size_t(ni * nz + nk)];
                const bool zoned = zoneOf[size_t(ni * nz + nk)] >= 0;   // (a moving board: its timing, not its edges)
                // (a turntable (RotatingBoardB: a plank turning about y) is ridden round, which the zone run does not do:
                // dear, taken only when there is no other way (N's sliding platforms; T has none))
                const bool turntable = zoned && turntableZone(zoneOf[size_t(ni * nz + nk)]);
                const float step = std::hypot(float(di), float(dk)) * cell * (zoned ? (turntable ? 30.0f : 3.0f) : 1.0f) + std::max(0.0f, dy) * 3.0f +
                                   (nearGoal || zoned ? 0.0f : c == 0 ? 14.0f : c == 1 ? 4.0f : 0.0f) + (bumperNear[size_t(ni * nz + nk)] ? 20.0f : 0.0f);
                relax(v, ni * nz + nk, step, 0);
            }
    }
    bool wall = false;
#if BENTLEY_PHYSICS
    for (int v = found; v >= 0 && prev[size_t(v)] >= 0 && g.world && !wall; v = prev[size_t(v)]) {
        const int u = prev[size_t(v)];
        if (v >= N || u >= N || prevKind[size_t(v)] != 0 || zoneOf[size_t(v)] >= 0 || zoneOf[size_t(u)] >= 0) continue;
        const V3 a = posOfCell(u), b = posOfCell(v);
        for (float up : {0.6f, 1.5f, 2.6f}) {   // (the ball's height: a low rail stops it too)
            const float y = std::max(a[1], b[1]) + up;
            bphys::RayHit hit;
            if (!wall && g.world->castRay({a[0], y, a[2]}, {b[0], y, b[2]}, hit, 0x100008, g.ball)) {
                const bphys::Body* hb = g.world->body(hit.body);
                if (hb && !hb->trigger && hb->motion == bphys::MotionType::Fixed && std::fabs(hit.normal.y) < 0.5f) h[size_t(v)] = -1e9f, wall = true;
            }
        }
    }
#endif
    if (!wall) break;
    }
    if (const char* dbg = std::getenv("BENTLEY_SR_ROUTE_DEBUG"); dbg && *dbg) {
        for (int ri = 0; ri < R; ++ri) {
            int landed = -1;
            for (const Edge& e : extra[size_t(N + ri)]) if (e.to < N) landed = e.to;
            ape::Log("sparkrunner: route debug: %s reached %s, its landing (%.1f %.1f %.1f) %s", g.rails[size_t(ri)].name.c_str(),
                     dist[size_t(N + ri)] < 1e29f ? "yes" : "no", landed >= 0 ? posOfCell(landed)[0] : 0.0f, landed >= 0 ? posOfCell(landed)[1] : 0.0f,
                     landed >= 0 ? posOfCell(landed)[2] : 0.0f, landed >= 0 && dist[size_t(landed)] < 1e29f ? "reached" : "-");
        }
        // (developers: the grid as an image: grey = ground by height, green = clear, red = reached, white = the route)
        std::vector<uint8_t> img(size_t(N) * 3, 0);
        for (int i = 0; i < nx; ++i)
            for (int k = 0; k < nz; ++k) {
                const size_t v = size_t(i * nz + k), o = (size_t(nz - 1 - k) * size_t(nx) + size_t(nx - 1 - i)) * 3;
                if (!ok(i, k)) continue;
                const uint8_t gy = uint8_t(std::clamp(80.0f + h[v] * 3.0f, 20.0f, 200.0f));
                img[o] = img[o + 1] = img[o + 2] = gy;
                if (clear[v]) img[o + 1] = uint8_t(clear[v] == 2 ? 255 : 180);
                if (dist[v] < 1e29f) img[o] = 255;
            }
        for (int v = found; v >= 0; v = prev[size_t(v)]) {
            if (v >= N) continue;
            const size_t o = (size_t(nz - 1 - v % nz) * size_t(nx) + size_t(nx - 1 - v / nz)) * 3;
            img[o] = img[o + 1] = img[o + 2] = 255;
        }
        if (FILE* f = std::fopen(dbg, "wb")) {
            ape::Log("sparkrunner: route debug grid x0 %.2f z0 %.2f cell %.1f nx %d nz %d (image: x right = -X, up = +Z)", x0, z0, cell, nx, nz);
            std::fprintf(f, "P6 %d %d 255\n", nx, nz);
            std::fwrite(img.data(), 1, img.size(), f);
            std::fclose(f);
        }
    }
    if (found < 0) return 1e30f;
    std::vector<V3> pts;
    std::vector<uint8_t> kinds, room;
    for (int v = found; v >= 0; v = prev[size_t(v)]) {
        while (room.size() < pts.size()) room.push_back(2);
        if (v >= N) {
            const Spline& r = g.rails[size_t(v - N)];
            pts.push_back(r.pts.back()), kinds.push_back(3);
            if (prevKind[size_t(v)] >= 16 && prev[size_t(v)] >= N) {
                // (reached by a jump from the rail before: no approach to its start)
                const int from = prev[size_t(v)] - N;
                g_route.railJumps[from] = {jumpAt[{from, v - N}], prevKind[size_t(v)] - 16};
            } else {
                pts.push_back(r.pts.front()), kinds.push_back(1);
            }
        } else {
            pts.push_back(posOfCell(v)), kinds.push_back(prevKind[size_t(v)] == 2 ? 3 : 0);
            // (the point a jump starts from)
            if (prev[size_t(v)] >= 0 && prev[size_t(v)] < N && prevKind[size_t(v)] == 2) {
                pts.push_back(posOfCell(prev[size_t(v)])), kinds.push_back(2);
                v = prev[size_t(v)];
            }
        }
    }
    room.assign(pts.size(), 2);
    std::vector<int> zones(pts.size(), -1);
    for (size_t i = 0; i < pts.size(); ++i) {
        const auto [ci, ck] = idx(pts[i]);
        if (ok(ci, ck)) room[i] = clear[size_t(ci * nz + ck)], zones[i] = kinds[i] == 0 ? zoneOf[size_t(ci * nz + ck)] : -1;
        if (zones[i] >= 0) room[i] = 2;
    }
    std::reverse(pts.begin(), pts.end());
    std::reverse(kinds.begin(), kinds.end());
    std::reverse(room.begin(), room.end());
    std::reverse(zones.begin(), zones.end());
    pts.push_back(goal), kinds.push_back(0), room.push_back(2), zones.push_back(-1);
    const auto jumps = g_route.railJumps;
    g_route = Route{};
    g_route.railJumps = jumps;
    g_route.pts = pts, g_route.kind = kinds, g_route.room = room, g_route.zone = zones;
    ape::TraceCall("SR_Route", "%zu points, %zu rail jumps, %.1f to the goal @%d", pts.size(), jumps.size(), bestGoal * cell, ape::Frame());
    return bestGoal * cell;
}

// the magnets' parts on (as after a Magnet: the pits' ramps over their gaps, the fences) or as they are
void magnetPartsSolid(bool on) {
#if BENTLEY_PHYSICS
    for (auto& ap : g.actors)
        if (magnetic(*ap) && !ap->solid)
            for (const Actor::ColPart& cp : ap->cols) g.world->setFilterInfo(cp.body, on ? 0x10001 : bphys::GroupFilter::calcFilterInfo(31));
#else
    (void)on;
#endif
}

// the route to the stage's goal; when it does not get there but would with the magnets' parts on (L's pits), the route
// to the nearest Magnet it reaches instead (its parts last 10 s: the route to the goal is planned again once it is taken)
void planRoute() {
    V3 goal = g.goalPos;
    for (const TriggerVol& t : g.triggers)
        if (t.name == g.goalTrigger) goal = mul(add(t.lo, t.hi), 0.5f);
    const float d = planRouteTo(goal);
    bool off = false, magnets = false;
    for (const auto& ap : g.actors) {
        off = off || (magnetic(*ap) && !ap->solid);
        magnets = magnets || (ap->kind == Kind::Pickup && !ap->taken && ap->def == "Magnet");
    }
    if (d < 15 || !off || !magnets) return;
    const Route direct = g_route;
    magnetPartsSolid(true);
    const float dOn = planRouteTo(goal);
    magnetPartsSolid(false);
    if (dOn > d - 10) {
        g_route = direct;
        return;
    }
    std::vector<std::pair<float, const Actor*>> ms;
    for (const auto& ap : g.actors)
        if (ap->kind == Kind::Pickup && !ap->taken && ap->def == "Magnet") ms.push_back({len(sub(ap->pos, g.ballPos)), ap.get()});
    std::sort(ms.begin(), ms.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [dist, m] : ms)
        if (planRouteTo(m->pos) < 6) {
            ape::TraceCall("SR_RouteMagnet", "to %s at (%.1f %.1f %.1f): the goal %.0f m off, %.0f m with the magnets' parts @%d", m->name.c_str(), m->pos[0], m->pos[1],
                           m->pos[2], d, dOn, ape::Frame());
            return;
        }
    g_route = direct;
}

// the moving boards' crossings (see ObsTable): wait at the zone's edge until a crossing finds floor all the way: a run at
// a steady speed, or onto a board parked at this side, carried (held at its middle) until it parks again, then off
#if BENTLEY_PHYSICS

// the time to go d metres from speed v0 to speed v (the autopilot's steering: ~9 m/s^2 on average; full tilt 13.8)
float travelTime(float d, float v0, float v) {
    const float acc = 9;
    v0 = std::clamp(v0, 0.0f, 60.0f);
    if (v <= 0.1f) return 1e9f;
    const float tr = std::fabs(v - v0) / acc, dr = (v0 + v) * 0.5f * tr;
    if (d <= dr) {
        // (within the ramp: v0 t +- acc t^2 / 2 = d)
        const float a = v > v0 ? acc : -acc;
        const float disc = v0 * v0 + 2 * a * d;
        return disc <= 0 ? tr : (-v0 + std::sqrt(disc)) / a;
    }
    return tr + (d - dr) / v;
}

// samples of a path every 1.5 m: the place, its distance along the path, and the ball's footprint there (the place and
// 2.2 m to either side, ahead and behind): which of those points have fixed ground (or are off the board's zone)
struct PathSample {
    V3 p;
    float s;
    bool fixed;              // all five on fixed ground: no timing
    V3 probe[5];
    bool probeFixed[5];
};
std::vector<PathSample> pathSamples(const std::vector<V3>& path, const ObsTable& t) {
    std::vector<PathSample> out;
    float s = 0;
    auto fixedAt = [&](V3 q) {
        float y;
        return !inZone(t, q[0], q[2]) || (fixedGroundAt(q[0], q[2], &y) && y > t.top - 3);
    };
    auto sample = [&](V3 p, float at, V3 dir) {
        PathSample q;
        q.p = p, q.s = at;
        const V3 side{-dir[2], 0, dir[0]};
        const V3 offs[5] = {V3{}, mul(side, 2.2f), mul(side, -2.2f), mul(dir, 2.2f), mul(dir, -2.2f)};
        q.fixed = true;
        for (int i = 0; i < 5; ++i) q.probe[i] = add(p, offs[i]), q.probeFixed[i] = fixedAt(q.probe[i]), q.fixed = q.fixed && q.probeFixed[i];
        // (the place itself on the seam between the board and the fixed ground: fixed a metre on either way (G's
        // FallingBoardB1: the ray straight down at x 174.5 meets the board's edge face))
        if (!q.probeFixed[0] && (fixedAt(add(p, dir)) || fixedAt(sub(p, dir)))) {
            q.probeFixed[0] = true;
            q.fixed = q.probeFixed[1] && q.probeFixed[2] && q.probeFixed[3] && q.probeFixed[4];
        }
        out.push_back(q);
    };
    V3 dir{1, 0, 0};
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        const V3 a = path[i], b = path[i + 1];
        const float l = std::hypot(b[0] - a[0], b[2] - a[2]);
        if (l > 0) dir = V3{(b[0] - a[0]) / l, 0, (b[2] - a[2]) / l};
        for (float u = 0; u < l; u += 1.5f) sample(lerp(a, b, u / l), s + u, dir);
        s += l;
    }
    if (!path.empty()) sample(path.back(), s, dir);
    return out;
}
bool supported(const ObsTable& t, const PathSample& q, float ct);
// (a sample the board never covers at any time of its cycle though the route's grid found ground there, or one at
// the edge of the board's box covered only now and then, is the seam between the board's frame and the fixed ground
// (G's FallingBoardB8: one sample at its far edge, covered 1 bin in 34): no timing there)
void markSeams(const ObsTable& t, std::vector<PathSample>& ps) {
    std::vector<uint8_t> wasFixed(ps.size());
    for (size_t i = 0; i < ps.size(); ++i) wasFixed[i] = ps[i].fixed ? 1 : 0;
    for (size_t qi = 0; qi < ps.size(); ++qi) {
        PathSample& q = ps[qi];
        if (q.fixed) continue;
        // (next to fixed ground along the path: a gap of a metre or two between the frame and the doors' edge, which
        // the ball (r 2.7) rolls over; M's FallingBoardB1200: both ends of the crossing)
        bool besideFixed = false;
        for (size_t j = qi > 0 ? qi - 1 : 0; j <= qi + 1 && j < ps.size(); ++j)
            besideFixed = besideFixed || (j != qi && wasFixed[j] && std::fabs(ps[j].s - q.s) < 4.6f);
        int on = 0, bins = 0;
        bool unseen = false;
        for (float c = 0; c < t.period; c += 0.25f, ++bins) {
            if (obsCover(t, q.p[0], q.p[2], c) == -2) unseen = true;
            on += supported(t, q, c) ? 1 : 0;
        }
        const float edge = std::min({q.p[0] - t.x0, t.x1 - q.p[0], q.p[2] - t.z0, t.z1 - q.p[2]});
        if (!unseen && (on == 0 || ((edge < 1.6f || besideFixed) && on * 4 < bins))) {
            q.fixed = true;
            for (bool& f : q.probeFixed) f = true;
        }
    }
}

// the ball's footprint has floor at cycle time ct: the place, and three of the four points around it (a crack, the
// frame's edge), on fixed ground or a part of the board (a narrow strip of frame beside an open trap door is no floor)
bool supported(const ObsTable& t, const PathSample& q, float ct) {
    auto ok = [&](int i) { return q.probeFixed[i] || obsCover(t, q.probe[i][0], q.probe[i][2], ct) >= 0; };
    if (!ok(0)) return false;
    int n = 0;
    for (int i = 1; i < 5; ++i) n += ok(i) ? 1 : 0;
    return n >= 3;
}

// floor under every sample at the ball's time there (0.2 s before to 0.6 s after) for a run at speed v starting at time
// t0 from v0 (strict: the start's check; a run under way keeps going while it holds with less margin: no back and forth)
bool runOK(const ObsTable& t, const std::vector<PathSample>& ps, float ct, float t0, float v0, float v, bool strict = true) {
    for (const PathSample& q : ps) {
        if (q.fixed) continue;
        const float at = t0 + travelTime(q.s, v0, v);
        if (at > 2 * t.period + 10) return false;
        for (float dt : {-0.2f, 0.0f, 0.3f, 0.6f})
            if ((strict || std::fabs(dt - 0.1f) < 0.25f) && !supported(t, q, ct + at + dt)) return false;
    }
    return true;
}

// part k's pose at cycle time ct (its recorded bin)
bphys::Transform obsPose(const ObsTable& t, int k, float ct) {
    ct = std::fmod(ct, t.period);
    if (ct < 0) ct += t.period;
    return t.pose[std::min(t.seen.size() - 1, size_t(ct / t.binDt))][size_t(k)];
}

// carried on part k at `anchor` from cycle time ct: the time it next parks after moving (still for 0.4 s), -1 none
float rideParks(const ObsTable& t, int k, const bphys::Vec3& anchor, float ct, bphys::Vec3* where) {
    bphys::Vec3 last = obsPose(t, k, ct).apply(anchor);
    const float y0 = last.y;
    bool moved = false;
    float still = 0;
    for (float tau = t.binDt; tau < t.period * 1.5f; tau += t.binDt) {
        const bphys::Vec3 p = obsPose(t, k, ct + tau).apply(anchor);
        if (std::fabs(p.y - y0) > 1.5f) return -1;   // (a trap door opening: no ride)
        const float d = std::hypot(p.x - last.x, p.z - last.z);
        last = p;
        if (d > 0.05f) moved = true, still = 0;
        else if (moved && (still += t.binDt) >= 0.4f) {
            *where = p;
            return tau - 0.4f;
        }
    }
    return -1;
}

// the route from the ball to the zone's exit (the first fixed ground after it)
std::vector<V3> zonePath(size_t from, size_t exit, V3 start) {
    std::vector<V3> p{start};
    for (size_t i = from; i <= exit && i < g_route.pts.size(); ++i) p.push_back(g_route.pts[i]);
    return p;
}

// a ride on part k from the board's middle: after it parks, a run to the exit; the run's speed, or 0 none
// the place on part k to ride at: its top's nearest point to `toward` (the zone's exit), 6 m in from the edges
bphys::Vec3 rideAnchor(const ObsTable& t, int k, float ct, V3 from) {
    const bphys::Aabb& l = t.local[size_t(k)];
    const bphys::Vec3 q = obsPose(t, k, ct).applyInv({from[0], from[1], from[2]});
    auto inside = [](float v, float lo, float hi) { return lo + 6 < hi - 6 ? std::clamp(v, lo + 6, hi - 6) : (lo + hi) * 0.5f; };
    return {inside(q.x, l.lo.x, l.hi.x), l.hi.y, inside(q.z, l.lo.z, l.hi.z)};
}
float rideThenRun(const ObsTable& t, int k, float ct, float tOn, size_t exit, const bphys::Vec3& anchor) {
    bphys::Vec3 park;
    const float tp = rideParks(t, k, anchor, ct + tOn, &park);
    if (tp < 0) return 0;
    // (from where it parks: the route's nearest point on, to the exit; it must be nearer the exit than now)
    size_t near = exit;
    float bd = 1e30f;
    for (size_t i = g_route.next; i <= exit && i < g_route.pts.size(); ++i)
        if (const float d = std::hypot(g_route.pts[i][0] - park.x, g_route.pts[i][2] - park.z); d < bd) bd = d, near = i;
    if (near <= g_route.next + 1 && exit > g_route.next + 3) return 0;
    auto ps = pathSamples(zonePath(near, exit, V3{park.x, park.y, park.z}), t);
    markSeams(t, ps);
    for (float v : {10.0f, 14.0f, 18.0f, 22.0f, 26.0f})
        if (runOK(t, ps, ct, tOn + tp, 0, v)) return v;
    return 0;
}

// the zone logic for this frame: true with the desired velocity when it steers (else the normal route steering, at
// `*want` when it is set > 0)
bool zoneSteer(size_t best, V3* desired, float* want) {
    *want = 0;
    const float dt = 1.0f / 60;
    g_zr.since += dt;
    if (g.ballState != Ball::Roll || g_route.zone.size() != g_route.pts.size()) {
        g_zr = ZoneRun{};
        return false;
    }
    // the zone on the route here or ahead within the braking distance (+ 12 m)
    int z = -1;
    size_t first = 0;
    float ahead = 0;
    const float look = 12 + std::max(13.0f, (g.ballVel[0] * g.ballVel[0] + g.ballVel[2] * g.ballVel[2]) / (2 * 8.0f));
    for (size_t i = best; i < g_route.pts.size() && ahead < look; ++i) {
        if (i > best) ahead += len(sub(g_route.pts[i], g_route.pts[i - 1]));
        if (g_route.zone[i] >= 0 && size_t(g_route.zone[i]) < g_obs.size()) {
            z = g_route.zone[i], first = i;
            break;
        }
    }
    if (g_zr.mode >= 2 && g_zr.zone >= 0 && size_t(g_zr.zone) < g_obs.size() && inZone(g_obs[size_t(g_zr.zone)], g.ballPos[0], g.ballPos[2]))
        z = g_zr.zone;   // (still on that board)
    if (z < 0) {
        g_zr = ZoneRun{};
        return false;
    }
    const ObsTable& t = g_obs[size_t(z)];
    const float ct = obsNow(t);
    if (ct < 0) return false;
    if (g_zr.zone != z) g_zr = ZoneRun{}, g_zr.zone = z;
    // (the crossing: the route on from the zone's first point while it is within the board's box: its frame too)
    size_t exit = first;
    while (exit < g_route.pts.size() && (g_route.zone[exit] == z || inZone(t, g_route.pts[exit][0], g_route.pts[exit][2]))) ++exit;
    if (exit >= g_route.pts.size()) exit = g_route.pts.size() - 1;
    const bool inside = inZone(t, g.ballPos[0], g.ballPos[2]);
    const float v0 = len(V3{g.ballVel[0], 0, g.ballVel[2]});
    auto ps = pathSamples(zonePath(inside ? best + 1 : first, exit, g.ballPos), t);
    markSeams(t, ps);
    // (a run starts only when it also makes it 20 % slower and 25 % faster: the steering's speed is not the plan's)
    auto trySpeeds = [&](float t0) {
        for (float v : {12.0f, 16.0f, 20.0f, 24.0f, 28.0f, 8.0f})
            if (runOK(t, ps, ct, t0, v0, v) && runOK(t, ps, ct, t0, v0, v * 0.8f) && runOK(t, ps, ct, t0, v0, v * 1.25f)) return v;
        return 0.0f;
    };
    const int under = obsCover(t, g.ballPos[0], g.ballPos[2], ct);
    if (g_zr.mode == 3) {
        // riding: off when the board is parked and a run from here makes it
        const bphys::Vec3 c0 = obsPose(t, g_zr.part, ct).apply(g_zr.anchor), c2 = obsPose(t, g_zr.part, ct + 0.2f).apply(g_zr.anchor);
        const bool parked = std::hypot(c2.x - c0.x, c2.z - c0.z) < 0.1f;
        if (const float v = parked ? trySpeeds(0) : 0.0f; v > 0) {
            g_zr.mode = 2, g_zr.speed = v, g_zr.since = 0;
            ape::TraceCall("SR_ZoneRun", "zone %d off the board at %.0f m/s @%d", z, v, ape::Frame());
        } else {
            const bphys::Transform x0 = obsPose(t, g_zr.part, ct), x1 = obsPose(t, g_zr.part, ct + 0.1f);
            const bphys::Vec3 c = x0.apply(g_zr.anchor), c1 = x1.apply(g_zr.anchor);
            const V3 ff{(c1.x - c.x) / 0.1f, 0, (c1.z - c.z) / 0.1f};
            V3 d = add(ff, mul(V3{c.x - g.ballPos[0], 0, c.z - g.ballPos[2]}, 2.0f));
            if (len(d) > 30) d = mul(norm(d), 30);
            *desired = d;
            return true;
        }
    }
    if (g_zr.mode == 2) {
        if (runOK(t, ps, ct, 0, v0, g_zr.speed, false)) {
            *want = g_zr.speed;
            return false;
        }
        if (const float v = trySpeeds(0); v > 0) {
            g_zr.speed = v, *want = v;
            return false;
        }
        if (const bphys::Vec3 an = under >= 0 ? rideAnchor(t, under, ct, g_route.pts[exit]) : bphys::Vec3{}; under >= 0 && rideThenRun(t, under, ct, 0, exit, an) > 0) {
            g_zr.mode = 3, g_zr.part = under, g_zr.anchor = an, g_zr.since = 0;
            ape::TraceCall("SR_ZoneRun", "zone %d riding part %d @%d", z, under, ape::Frame());
            return zoneSteer(best, desired, want);
        }
        // (no run makes it any more: back to the edge while still on fixed ground, else on at full speed)
        bool onFixed = false;
        for (const PathSample& q : ps)
            if (std::hypot(q.p[0] - g.ballPos[0], q.p[2] - g.ballPos[2]) < 1.6f) onFixed = q.fixed;
        if (onFixed && under < 0) {
            g_zr.mode = 0;
            ape::TraceCall("SR_ZoneRun", "zone %d: back to the edge @%d", z, ape::Frame());
            return zoneSteer(best, desired, want);
        }
        *want = 28;
        return false;
    }
    // before the zone: go when a run makes it, or onto a board parked at this side for a ride; else wait at the edge
    if (!inside && g_zr.mode == 0 && std::hypot(g_route.pts[first][0] - g.ballPos[0], g_route.pts[first][2] - g.ballPos[2]) > 15) {
        *want = 12;   // (the timing is judged near the board: slow on the way there)
        return false;
    }
    const V3 p0 = g_route.pts[first];
    const int k = obsCover(t, p0[0], p0[2], ct);
    if (k >= 0) {
        // (on at its near edge while it stays put, then across it to the end towards the exit: carried there)
        const bphys::Vec3 an = rideAnchor(t, k, ct, g_route.pts[exit]), edge = rideAnchor(t, k, ct, g.ballPos);
        const bphys::Vec3 c = obsPose(t, k, ct).apply(an), e = obsPose(t, k, ct).apply(edge);
        const float tEdge = travelTime(std::max(0.0f, std::hypot(e.x - g.ballPos[0], e.z - g.ballPos[2]) - 6), v0, 14);
        const float tOn = travelTime(std::hypot(c.x - g.ballPos[0], c.z - g.ballPos[2]), v0, 14);
        const bphys::Vec3 cOn = obsPose(t, k, ct + tEdge + 0.3f).apply(an);
        if (std::hypot(cOn.x - c.x, cOn.z - c.z) < 0.5f && rideThenRun(t, k, ct, std::min(tOn, tEdge + 0.3f), exit, an) > 0) {
            g_zr.mode = 3, g_zr.part = k, g_zr.anchor = an, g_zr.since = 0;
            ape::TraceCall("SR_ZoneRun", "zone %d (%s) onto part %d for a ride @%d", z, t.a->name.c_str(), k, ape::Frame());
            return zoneSteer(best, desired, want);
        }
    }
    // (else a run at a steady speed; a ride first: a carried ball is the surer crossing; a board that slides across a
    // gap (SlidingPlatform) is only ridden: a run would have to meet it in the middle)
    bool slides = false;
    for (size_t k = 0; k < t.cols.size() && !slides; ++k) {
        const bphys::Aabb& l = t.local[k];
        const bphys::Vec3 mid{(l.lo.x + l.hi.x) * 0.5f, l.hi.y, (l.lo.z + l.hi.z) * 0.5f}, a0 = obsPose(t, int(k), 0).apply(mid);
        for (float c = 0; c < t.period && !slides; c += 0.25f) {
            const bphys::Vec3 a1 = obsPose(t, int(k), c).apply(mid);
            slides = std::hypot(a1.x - a0.x, a1.z - a0.z) > 5 && std::fabs(a1.y - a0.y) < 1;
        }
    }
    if (const float v = slides ? 0.0f : trySpeeds(0); v > 0) {
        g_zr.mode = 2, g_zr.speed = v, g_zr.since = 0, *want = v;
        ape::TraceCall("SR_ZoneRun", "zone %d (%s) run at %.0f m/s @%d", z, t.a->name.c_str(), v, ape::Frame());
        return false;
    }
    if (g_zr.mode != 1) {
        // (the edge: the route back from the zone to a point on fixed ground 4 m clear of the zone's box)
        V3 gate = first > 0 ? g_route.pts[first - 1] : g.ballPos;
        for (size_t i = first; i-- > g_route.next && i + 8 > first;) {
            const V3 p = g_route.pts[i];
            const float dx = std::max({t.x0 - p[0], p[0] - t.x1, 0.0f}), dz = std::max({t.z0 - p[2], p[2] - t.z1, 0.0f});
            float y;
            gate = p;
            if (std::hypot(dx, dz) >= 4 && fixedGroundAt(p[0], p[2], &y)) break;
        }
        g_zr.mode = 1, g_zr.gate = gate, g_zr.since = 0;
        ape::TraceCall("SR_ZoneRun", "zone %d (%s) waiting at (%.1f %.1f) @%d", z, t.a->name.c_str(), gate[0], gate[2], ape::Frame());
    }
    // (no crossing in two whole cycles (T's RotatingBoardB: a plank turning about y, its two halves of the path covered at
    // different times; it is ridden round, which the timetable does not plan): the assist's trouble, as no headway)
    if (assistOn() && g_zr.mode == 1 && g_zr.since > std::max(15.0f, 2 * t.period)) {
        assistTrouble(g.ballPos, "no crossing");
        g_zr.since = 0;
    }
    // (developers: BENTLEY_SR_ZONE_DEBUG=1: while waiting, every 2 s the path's samples and their floor over the cycle,
    // per 0.25 s: # fixed, + supported, . not, ? not seen yet)
    if (static const bool dbg = std::getenv("BENTLEY_SR_ZONE_DEBUG") != nullptr; dbg && ape::Frame() % 120 == 0) {
        ape::Log("sparkrunner: zone %s: cycle %.2f of %.2f s, floor at y %.1f, box x %.1f..%.1f z %.1f..%.1f", t.a->name.c_str(), ct, t.period, t.top, t.x0,
                 t.x1, t.z0, t.z1);
        for (const PathSample& q : ps) {
            std::string row;
            for (float c = 0; c < t.period; c += 0.25f) row += q.fixed ? '#' : obsCover(t, q.p[0], q.p[2], c) == -2 ? '?' : supported(t, q, c) ? '+' : '.';
            ape::Log("sparkrunner: zone   (%.1f %.1f) s %5.1f %s", q.p[0], q.p[2], q.s, row.c_str());
        }
    }
    V3 d = mul(V3{g_zr.gate[0] - g.ballPos[0], 0, g_zr.gate[2] - g.ballPos[2]}, 1.5f);
    if (len(d) > 10) d = mul(norm(d), 10);
    *desired = d;
    return true;
}
#endif

// the autopilot's tilt (right, forward) for this frame
bool autopilotTilt(float dt, float* right, float* forward) {
    g_autoJumpDir = -1;
    if (g.mode != Mode::Play) return false;
    if (g.ballState == Ball::Grind && g.railIndex >= 0) {
        const auto j = g_route.railJumps.find(g.railIndex);
        if (j != g_route.railJumps.end() && g.railT >= j->second.first - 0.01f) g_autoJumpDir = j->second.second;
    }
    // (a magnet taken or run out: its parts changed the stage: plan again now)
    static bool magnetsWere = false;
    bool magnetsAre = false;
    for (const auto& ap : g.actors) magnetsAre = magnetsAre || (magnetic(*ap) && ap->solid);
    if (magnetsAre != magnetsWere) g_route.replan = 0, magnetsWere = magnetsAre;
    // (no route (the ball over a hole, falling to the death plane: no start cell) plans again after 0.25 s, not every
    // frame: S's ~3 fps after a fall were a full grid search per frame)
    static float failWait = 0;
    failWait -= dt;
    if ((g_route.pts.empty() && failWait <= 0) || (g_route.replan -= dt) <= 0) {
        planRoute();
        g_route.replan = 2.0f;
        failWait = g_route.pts.empty() ? 0.25f : 0.0f;
    }
    if (g_route.pts.empty()) return false;
    size_t best = g_route.next;
    float bd = 1e30f;
    for (size_t i = g_route.next; i < g_route.pts.size() && i < g_route.next + 40; ++i) {
        const float d = std::hypot(g_route.pts[i][0] - g.ballPos[0], g_route.pts[i][2] - g.ballPos[2]);
        if (d < bd) bd = d, best = i;
    }
    g_route.next = best;
    size_t aim = best;
    bool special = false;   // a rail's start or a jump ahead: straight at it, fast
    while (aim + 1 < g_route.pts.size() && std::hypot(g_route.pts[aim][0] - g.ballPos[0], g_route.pts[aim][2] - g.ballPos[2]) < 9) {
        if (g_route.kind[aim + 1] == 1 || g_route.kind[aim] == 2) break;
        ++aim;
    }
    for (size_t i = best; i < g_route.pts.size() && i <= aim + 3; ++i)
        if (g_route.kind[i] == 1 || g_route.kind[i] == 2) {
            special = std::hypot(g_route.pts[i][0] - g.ballPos[0], g_route.pts[i][2] - g.ballPos[2]) < 30;
            if (special) aim = g_route.kind[i] == 2 && i + 1 < g_route.pts.size() ? i + 1 : i;
            break;
        }
    const V3 to{g_route.pts[aim][0] - g.ballPos[0], 0, g_route.pts[aim][2] - g.ballPos[2]};
    if (assistOn() && g.ballState == Ball::Roll) {
        // (where it rolled on ground: a fall's trouble is where it left the boards, not the void)
        if ((g_hist.empty() || g.elapsed - g_hist.back().first >= 0.25f) && std::fabs(g.ballVel[1]) < 3 && g.ballPos[1] > g.deathPlane + 5)
            g_hist.push_back({g.elapsed, g.ballPos});
        while (g_hist.size() > 1 && g_hist.front().first < g.elapsed - 6) g_hist.erase(g_hist.begin());
        float remain = 0;
        for (size_t i = best; i + 1 < g_route.pts.size(); ++i) remain += len(sub(g_route.pts[i + 1], g_route.pts[i]));
        if (remain < g_bestRemain - 5) g_bestRemain = remain, g_noProgress = 0;
        else if ((g_noProgress += dt) > 10) assistTrouble(g.ballPos, "no headway"), g_noProgress = 0, g_bestRemain = remain;
        if (g_assistCool > 0) g_assistCool -= dt;
        for (size_t ti = 0; ti < g_trouble.size(); ++ti) {
            const V3 t = g_trouble[ti];
            if (g_assistCool > 0 || std::hypot(t[0] - g.ballPos[0], t[2] - g.ballPos[2]) > 12) continue;
            const float skip = 40.0f * float(1 + g_troubleCount[ti]);
            // the route point nearest the trouble, then 40 m on along the route, on ground
            size_t k = best;
            float bd2 = 1e30f;
            for (size_t i = 0; i < g_route.pts.size(); ++i)
                if (const float d = len(sub(g_route.pts[i], t)); d < bd2) bd2 = d, k = i;
            float walked = 0;
            V3 target{};
            bool found = false;
            for (size_t i = k; i + 1 < g_route.pts.size(); ++i) {
                walked += len(sub(g_route.pts[i + 1], g_route.pts[i]));
                float y;
                // (and clear of the other places it failed at: a landing short of one (T: 18 m before the next board)
                // rolled past it within the assist's cool-down and fell there on every retry)
                bool nearOther = false;
                for (size_t tj = 0; tj < g_trouble.size(); ++tj)
                    nearOther = nearOther || (tj != ti && std::hypot(g_trouble[tj][0] - g_route.pts[i + 1][0], g_trouble[tj][2] - g_route.pts[i + 1][2]) < 25);
                if (walked >= skip && !nearOther && g_route.kind[i + 1] == 0 && staticGroundAt(g_route.pts[i + 1][0], g_route.pts[i + 1][2], &y)) {
                    target = {g_route.pts[i + 1][0], y + 3.0f, g_route.pts[i + 1][2]}, found = true;
                    break;
                }
            }
            if (!found) {
                // (the goal is closer: into it, if the route really gets there (its last ground point near the goal,
                // height too); else no checkpoint)
                const size_t n = g_route.pts.size();
                if (n < 2 || len(sub(g_route.pts[n - 2], g_route.pts[n - 1])) > 15) continue;
                target = g_route.pts.back();
            }
#if BENTLEY_PHYSICS
            if (g.world && g.ball != bphys::kNoBody) {
                bphys::Transform x;
                x.t = {target[0], target[1], target[2]};
                g.world->setTransform(g.ball, x);
                g.world->setLinearVelocity(g.ball, {0, 0, 0});
                g.world->setAngularVelocity(g.ball, {0, 0, 0});
            }
#endif
            ++g_assists;
            ape::TraceCall("SR_Assist", "%d: (%.1f %.1f %.1f) -> (%.1f %.1f %.1f) past the trouble at (%.1f %.1f %.1f) @%d", g_assists, g.ballPos[0], g.ballPos[1],
                           g.ballPos[2], target[0], target[1], target[2], t[0], t[1], t[2], ape::Frame());
            g.ballPos = target, g.ballVel = {0, 0, 0};
            g_assistCool = 1.5f, g_route.replan = 0, g_bestRemain = 1e30f, g_noProgress = 0, g_hist.clear();
            return false;
        }
    }
    float zoneWant = 0;
#if BENTLEY_PHYSICS
    // a moving board's zone ahead / under the ball: wait, run or ride (waiting and riding are not being stuck)
    if (V3 zd{}; zoneSteer(best, &zd, &zoneWant)) {
        g_stuckTime = 0, g_noProgress = 0, g_backOff = 0;
        V3 steer = mul(sub(zd, V3{g.ballVel[0], 0, g.ballVel[2]}), 0.15f);
        if (const float l = len(steer); l > 1) steer = mul(steer, 1.0f / l);
        *right = dot(steer, g.screenRight), *forward = dot(steer, g.screenUp);
        return true;
    }
#endif
    // stuck (pushing into something the grid misses): remember the spot ahead, back off, plan again
    if (g_backOff > 0) {
        g_backOff -= dt;
        *right = dot(g_backDir, g.screenRight), *forward = dot(g_backDir, g.screenUp);
        return true;
    }
    // (no headway: within 4 m of where it was 1.5 s ago while rolling)
    static V3 anchor{};
    if (g.ballState != Ball::Roll || len(sub(g.ballPos, anchor)) > 4.0f) anchor = g.ballPos, g_stuckTime = 0;
    else g_stuckTime += dt;
    if (g_stuckTime > 1.5f && len(to) > 1) {
        anchor = g.ballPos;
        g_blocked.push_back(add(g.ballPos, mul(norm(to), 4.5f)));
        g_backDir = mul(norm(to), -0.8f), g_backOff = 0.6f, g_stuckTime = 0;
        g_route.replan = 0.6f;
        ape::TraceCall("SR_Stuck", "at (%.1f %.1f %.1f), %zu blocked @%d", g.ballPos[0], g.ballPos[1], g.ballPos[2], g_blocked.size(), ape::Frame());
    }
    float turn = 0;
    if (!special && aim + 4 < g_route.pts.size()) {
        const V3 a = norm(sub(g_route.pts[aim], g_route.pts[best])), b = norm(sub(g_route.pts[aim + 4], g_route.pts[aim]));
        turn = 1 - std::clamp(dot(a, b), -1.0f, 1.0f);
    }
    float want = special ? 40.0f : std::clamp(28.0f - 22.0f * turn, 8.0f, 28.0f);
    for (size_t i = best; !special && i < g_route.pts.size() && i <= aim + 2; ++i)
        if (g_route.room[i] == 0) want = std::min(want, 14.0f);   // (a narrow bridge: slowly)
    if (zoneWant > 0 && !special) want = zoneWant;   // (crossing a moving board at the speed its timing allows)
    const V3 desired = mul(norm(to), want);
    const V3 err = sub(desired, V3{g.ballVel[0], 0, g.ballVel[2]});
    V3 steer = mul(err, 0.12f);
    const float l = len(steer);
    if (l > 1) steer = mul(steer, 1.0f / l);
    *right = dot(steer, g.screenRight), *forward = dot(steer, g.screenUp);
    return true;
}

// the autopilot's tilt through one of the inputs: the stick, the gyro (a pad tilted that way: SDL's accelerometer) or
// the mouse (the cursor held and moved from where it went down)
void autopilotStick(ape::PadState& pad, float dt) {
    float r = 0, f = 0;
    // The published 59.94 Hz replays use 1/60 s per steering update.
    const float steeringDt = (dt / (1.0f / 59.94f)) * (1.0f / 60.0f);
    if (!autopilotTilt(steeringDt, &r, &f)) return;
    static const std::string how = [] { const char* e = std::getenv("BENTLEY_SR_AUTOPLAY_INPUT"); return std::string(e ? e : "stick"); }();
    pad.connected = true;
    if (how == "gyro") {
        // a pad tilted by asin(r) to the right and asin(f) forward: its "up" in its own frame (SDL: x right, y up, z
        // towards the player)
        const float rr = std::clamp(r, -0.99f, 0.99f), ff = std::clamp(f, -0.99f, 0.99f);
        const float up = std::sqrt(std::max(0.0f, 1 - rr * rr - ff * ff));
        pad.hasAccel = true;
        pad.accel[0] = -rr * 9.81f, pad.accel[1] = up * 9.81f, pad.accel[2] = ff * 9.81f;
        pad.lx = pad.ly = 128;
    } else if (how == "mouse") {
        g_autoMouse = true;
        g_autoMouseDx = r * 200.0f, g_autoMouseDy = -f * 200.0f;
        pad.lx = pad.ly = 128;
        pad.hasAccel = false;
    } else {
        pad.lx = uint8_t(std::clamp(128.0f + r * 127.0f, 0.0f, 255.0f));
        pad.ly = uint8_t(std::clamp(128.0f - f * 127.0f, 0.0f, 255.0f));
        pad.hasAccel = false;
    }
}

} // namespace

// ---------------------------------------------------------------- public
bool Active() { return g.mode != Mode::Off; }

void SetTiltMode(const std::string& mode) {
    auto settings = g.input.GetSettings();
    settings.mode = mode;
    g.input.SetSettings(settings);
    g.input.Recentre();
}

// the HUD prefabs' text frames (InGame.3DElements: Timer, Counter.Point, Effects.Countdown ...): GUI_InGame's scene
void loadInGameGui() {
    if (!gui::GuiSys_Find("InGame") && !gui::GuiSys_LoadScene("InGame")) ape::Log("sparkrunner: no InGame GUI scene");
    if (!gui::GuiSys_Find("MiniGames") && !gui::GuiSys_LoadScene("MiniGames")) ape::Log("sparkrunner: no MiniGames GUI scene");
    for (const char* f : {"InGame.3DElements.Timer", "InGame.3DElements.Counter.Point", "MiniGames", "InGame"})
        ape::Log("sparkrunner: gui %s: %s", f, gui::Gui_Find(f) ? "found" : "-");
    if (gui::Widget* m = gui::Gui_Find("MiniGames"))
        for (auto& c : m->children) ape::Log("sparkrunner: gui MiniGames.%s", c->name.c_str());
}

void EnterFromCabinet(GameApp& app) {
    (void)app;
    loadInGameGui();
    g_arcade.Load();
    hudBuild();
    g.autoplay = std::getenv("BENTLEY_SR_AUTOPLAY") != nullptr;
    if (!loadLevel("SparkRunnerA")) return;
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
    g.autoplay = std::getenv("BENTLEY_SR_AUTOPLAY") != nullptr;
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
        FrontEnd_Resume(*a, "SparkRunner");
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
    if (!mission::Reloading()) g.missionDeaths = 0;   // (the TEST AID's count goes on across the checkpoint reloads)
    g.fromGrid = false;
    g_arcade.fromCabinet = false;
    g.autoplay = std::getenv("BENTLEY_SR_AUTOPLAY") != nullptr;
    hudBuild();
    loadInGameGui();
    ape::TraceCall("SR_Mission", "%s", levelName.c_str());
    startStage(-1);
    g.score = mission::CarriedScore();
    if (g.mode == Mode::Off || g.mode == Mode::Loading) g.missionState = g.missionState ? g.missionState : 2;
}

int MissionState() { return g.mission ? g.missionState : 0; }
int MissionScore() { return g.mission ? g.score : 0; }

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
    if (levelName.rfind("SparkRunner", 0) != 0) return false;
    g.autoplay = std::getenv("BENTLEY_SR_AUTOPLAY") != nullptr;
    if (levelName == "SparkRunnerGrid") {
        EnterFromCabinet(app);
        return true;
    }
    g_arcade.Load();
    hudBuild();
    loadInGameGui();
    for (size_t i = 0; i < g_arcade.games.size(); ++i)
        if (g_arcade.games[i].level == levelName) {
            // (BENTLEY_FROMCABINET=1: as from the cabinet's grid: the LevelWipe, the stage's challenges)
            if (std::getenv("BENTLEY_FROMCABINET")) return EnterStageFromCabinet(app, int(i)), true;
            g.fromGrid = false;
            startStage(int(i));
            return true;
        }
    ape::Log("sparkrunner: %s is not a stage of the arcade", levelName.c_str());
    return true;
}

bool Action(Director& d, const ape::XmbNode& a) {
    if (!Active()) return false;
    const uint32_t k = a.NameHash();
    if (k == 0x3f74df1au) {   // Enable SpawnerGroup (StartLevel_SparkRunnerA: the masks)
        const std::string group = attr(a, "SpawnerGroup");
        if (!group.empty()) spawnGroup(group);
        return true;
    }
    if (k == 0x661993c7u) {   // the freeze screen (HACK COMPLETE: game/freezescreen.h; Sly 4's WinSparkRunner after its
        // 5 s wait); its sequence waits for it, as System Cracker's and Alter Ego's (no Hackpack stage has one)
        const float duration = FreezeScreen_Start(a);
        if (duration > 0) d.WaitFor(duration);
        else g.message = attr(a, "message"), g.messageTime = 3;   // (a level without the HUD: the text alone)
        return true;
    }
    if (k == 0xb6cd6ff1u) {   // RailVelocity (FUN_00091cd0: the rails' speed, DAT_0108562c, when the attribute is there)
        float v = 0;
        if (a.GetFloat(ape::HashName("RailVelocity"), &v, 0) == 0) g.railVel = v;
        return true;
    }
    // the cutscenes' actions (SparkRunnerBegin / WinSparkRunner)
    world::World& w = world::Current();
    auto entityNamed = [&](const std::string& n) -> world::Entity* {
        if (n == "Player01_Controllable") return entityOf(g.ballEntity);
        return n.empty() ? nullptr : w.Find(n);
    };
    if (k == 0x1bc5155fu) {   // spawn EntityDef at SpawnPt named entityName
        Mat4 at;
        if (!w.PointWorld(attr(a, "SpawnPt"), &at)) ape::Log("sparkrunner: no spawn point %s", attr(a, "SpawnPt").c_str());
        w.Spawn(attr(a, "EntityDef"), at, attr(a, "entityName"));
        return true;
    }
    if (k == 0xe37f3ce5u) {   // a script with entities bound (<Entity Name Value>)
        std::map<uint32_t, int> params;
        for (ape::XmbNode e = a.FirstChild("Entity"); e; e = e.NextSibling("Entity"))
            if (world::Entity* en = entityNamed(attr(e, "Value"))) params[ape::HashName(attr(e, "Name"))] = en->id;
        Director_Start(attr(a, "DirScript"), std::string(), nullptr, &params, nullptr, Director_OneShotFlag);
        return true;
    }
    if (k == 0x1ddc65f3u) {   // the magnetic parts' visibility action takes a bound RefObject
        if (world::Entity* e = w.Get(d.Object(attr(a, "RefObject"))))
            w.SetVisible(*e, iattr(a, "visible", 1) != 0, iattr(a, "PropagateChildren", 0) != 0);
        return true;
    }
    if (k == 0xa6fc4a0du) {   // SetEntityVisible
        // PropagateChildren="1": the entities attached to it (AttachObject) too, and theirs. The intro shows the ball
        // (Player01_Controllable) this way, so every effect its Spark_Lifetime spawned and attached comes on with it,
        // the speed sphere (STATIC_SpkRSpeedSphereA) and ripple (STATIC_SpkRunnerFastA) among them; CreateSparkBall
        // then hides the explosion and grind sparks again, the sphere and ripple stay (RPCS3 rsx_srA_rest draws 106-108:
        // the bright white ball at rest)
        if (world::Entity* e = entityNamed(attr(a, "Entity"))) {
            const bool visible = iattr(a, "visible", 1) != 0;
            w.SetVisible(*e, visible, iattr(a, "PropagateChildren", 0) != 0);
        }
        return true;
    }
    if (k == 0xa1df0c27u) {   // the camera parented to an entity
        if (world::Entity* e = entityNamed(attr(a, "ParentEntity"))) g_igc.anchor = e->world, g_igc.parented = true;
        g_igc.active = true;
        return true;
    }
    if (k == 0xff8d82f5u) return true;   // (unparented: the camera stays where the clip left it)
    if (k == 0xa6401484u) {   // an animation on an entity (or the camera); h_8488565b: the sequence waits for it
        const std::string ent = attr(a, "Entity"), anim = attr(a, "animation");
        const bool wait = iattr(a, "h_8488565b", 0) != 0;
        float duration = 0;
        if (ent == "Camera_Default") {
            g_igc.clip = w.Anims().Find(anim);
            g_igc.t = 0, g_igc.active = true;
            if (g_igc.clip) duration = g_igc.clip->duration, igcUpdate(0);
            if (g_igc.clip && std::getenv("BENTLEY_SR_IGC_DEBUG"))
                for (float t : {0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, g_igc.clip->duration}) {
                    std::vector<world::Qs> tr;
                    std::vector<float> fl;
                    g_igc.clip->Sample(t, tr, &fl);
                    const auto m = g_igc.clip->Motion(t);
                    ape::Log("sparkrunner: igc cam t %.1f motion (%.2f %.2f %.2f) yaw %.2f", t, m[0], m[1], m[2], m[3]);
                    for (size_t i = 0; i < tr.size(); ++i)
                        ape::Log("sparkrunner: igc cam t %.1f track %zu (%.2f %.2f %.2f) r (%.3f %.3f %.3f %.3f) fov %.1f floats %zu", t, i, tr[i].t[0], tr[i].t[1], tr[i].t[2],
                                 tr[i].r[0], tr[i].r[1], tr[i].r[2], tr[i].r[3], g_igc.clip->Float(fl, "FOV", 0), fl.size());
                }
            else ape::Log("sparkrunner: no camera clip %s", anim.c_str());
        } else if (world::Entity* e = entityNamed(ent)) {
            // (with its extracted motion: Super Bentley's flight in and out is the clip's reference frame)
            w.PlayAnim(*e, anim, 1, 0, world::EndState::Hold, true, &duration);
            if (std::getenv("BENTLEY_SR_IGC_DEBUG"))
                if (const world::AnimClip* c = w.Anims().Find(anim))
                    for (float t : {0.0f, 1.0f, 2.0f, 4.0f, c->duration}) {
                        std::vector<world::Qs> tr;
                        c->Sample(t, tr);
                        const auto m = c->Motion(t);
                        ape::Log("sparkrunner: igc %s t %.1f motion (%.2f %.2f %.2f) yaw %.2f", anim.c_str(), t, m[0], m[1], m[2], m[3]);
                        for (size_t i = 0; i < tr.size() && i < 3; ++i)
                            ape::Log("sparkrunner: igc %s t %.1f track %zu %s (%.2f %.2f %.2f) s %.2f r (%.2f %.2f %.2f %.2f)", anim.c_str(), t, i,
                                     i < c->trackNames.size() ? c->trackNames[i].c_str() : "?", tr[i].t[0], tr[i].t[1], tr[i].t[2], tr[i].s[0], tr[i].r[0], tr[i].r[1],
                                     tr[i].r[2], tr[i].r[3]);
                    }
        }
        ape::TraceCall("SR_IgcAnim", "%s %s %.2f s @%d", ent.c_str(), anim.c_str(), duration, ape::Frame());
        if (wait && duration > 0) {
            // The win goal ends the cutscene and stops Camera_Default when its authored wait expires.
            if (ent == "Camera_Default" && g.mode == Mode::Win && g.winWait >= 0.0f)
                duration = std::min(duration, g.winWait);
            d.WaitFor(duration);
        }
        return true;
    }
    if (k == ape::HashName("KillEntity")) {
        if (world::Entity* e = entityNamed(attr(a, "Name")); e && e->id != g.ballEntity) w.Remove(e->id);
        return true;
    }
    if (k == 0x9f872a66u) {   // an entity's lifetime to a state (the ball's showfx / hidefx)
        if (world::Entity* e = entityNamed(attr(a, "Entity")))
            if (e->lifetime) e->lifetime->ChangeState(attr(a, "state"));
        return true;
    }
    if (k == 0x99f875feu) {   // the camera eased back to the game's over EaseOutTime: the cutscene's end
        g_igc.easeOut = fattr(a, "EaseOutTime", 1), g_igc.easeT = 0, g_igc.easing = true, g_igc.clip = nullptr;
        if (g_igc.easeOut <= 0) g_igc = Igc{}, g_igc.done = true;
        return true;
    }
    if (k == ape::HashName("EnableCollision")) return true;   // (the ball is held through the cutscenes)
    if (k == ape::HashName("AwardScore")) {
        addScore(iattr(a, "Score", 0), false);
        return true;
    }
    if (k == ape::HashName("CameraShake") || k == ape::HashName("SetEntity") || k == 0xb164c699u || k == 0xec00cc0fu ||
        k == ape::HashName("FreezeEntity") || k == 0xe61291feu || k == 0xfc622478u)
        return true;   // (input locks and the IGCs' camera parenting)
    return false;
}

bool Broadcast(const std::string& group, const std::string& event, const ape::XmbNode& action) {
    if (!Active()) return false;
    ape::TraceCall("SR_Broadcast", "%s %s @%d", group.c_str(), event.c_str(), ape::Frame());
    // (the props listening to the group: the magnets' parts)
    for (const auto& ap : g.actors)
        if (!ap->listens.empty() && ape::HashName(ap->listens) == ape::HashName(group)) {
            magnetsOn(group);
            return true;
        }
    (void)action;
    return group == "SparkRunner" || group == "SparkRunnerLevelFinish";
}

namespace {
// back to the arcade behind the LevelWipe (game/levelwipe.cpp, hp-gui4): the results' Leave, the pause menu's Exit
} // namespace

void Update(GameApp& app, float dt, uint32_t pressed, uint32_t held) {
    g.modeTime += dt;
    if (g.messageTime > 0) g.messageTime -= dt;
    // The HUD advances the existing popups before gameplay spawns new ones.
    if (g.mode != Mode::Pause) g.scorePopups.Update(dt);
    if (g.mode != Mode::Play) indicatorUpdate({0, 0, 0});   // (the countdown: the indicator at scale 0)
    switch (g.mode) {
    case Mode::Off:
        return;
    case Mode::Menu: {
        if (g.autoplay && g_arcade.menu == arcade::Menu::Results &&
            g.modeTime > 1.0f && !LevelWipe_Active()) return leak::AutoplayEnd(app);
        const arcade::MenuAction act = g_arcade.Update(dt, pressed);
        if (act == arcade::MenuAction::Play) startStage(g_arcade.game);
        else if (act == arcade::MenuAction::BackToGrid) {
            // C8e1a08::vf24 opens GameMenu over the same stage and spawn camera.
            g.fromGrid = true;
            g_arcade.SetMenu(arcade::Menu::Grid);
        } else if (act == arcade::MenuAction::Leave) {
            LeaveToArcade(app);
            return;
        }
        break;
    }
    case Mode::Intro:
        // the intro cutscene (SparkRunnerBegin: Super Bentley brings the spark); the boards run from the level's
        // start (their timers count through it, as the original's entities update during it)
        updateProps(dt);
        igcUpdate(dt);
        placeBall();
        cameraPlace(false, dt);
        if (g_igc.done || g.modeTime > 30.0f) startCountdown();
        break;
    case Mode::Countdown: {
        // the countdown (vf24 0x2d8f..: the ball held at its spawn, no gravity): after 0.8 s the CountDown HUD
        // (FUN_00289bcc / 00289978: its MessageObjects ...3... / ...2... / ...1... / Go! a second apart); at Go!
        // state 0x15, 0.5 s later OnCountdownDone (state 2; RPCS3 srC3: 0x15 lasts 8 flips of 0.0667 s), the
        // FX_PS3Controller HUD (ShowController)
        readInput(dt);
        updateProps(dt);
        placeBall();
        cameraPlace(false, dt);
        if (g.mission && mission::BoardHold()) g.modeTime = 0;   // (an arcade level's high-score board: the count after X)
        static const char* msgs[4] = {"...3...", "...2...", "...1...", "Go!"};
        const int n = g.modeTime >= kCountHold ? std::min(3, int(g.modeTime - kCountHold)) : -1;
        if (n >= 0 && !g.countdownSoundPlayed[n]) {
            g.countdownSoundPlayed[n] = true;
            // (no sound: the CountDown HUD (HUDCountdown) has no LifetimeScript, so Countdown_Lifetime's
            // .Minigame_Countdown / .Countdown_Go never play in the original: RPCS3 sfx_menus / sfx_srH)
            // (the HUD's own DisplayTime 2 after the last message)
            if (Hud_Find("CountDown")) Hud_Show("CountDown", msgs[n], n == 3 ? 2.0f : 0.0f);
        }
        if (g.modeTime >= kCountHold + 3.0f + kGoHold) {
            ballRelease();
            // (the ball's own visibility is the scripts': Spark_Lifetime's spawn hides it, the Hackpack's intro
            // (SparkRunnerBegin: h_a6fc4a0d PropagateChildren) shows it with its effects; Sly 4's levels have no intro and
            // its Spark_Lifetime no OnCountdownDone: the ball stays hidden, its bolts show (RPCS3 sr01: the core, no
            // white sphere). The release itself does not show it.)
            if (world::Entity* e = entityOf(g.ballEntity))
                if (e->lifetime) e->lifetime->ChangeState("OnCountdownDone");
            if (s_showController->b && Hud_Find("FX_PS3Controller")) Hud_Show("FX_PS3Controller", std::string(), 0);
            setMode(Mode::Play);
        }
        break;
    }
    case Mode::Play:
        readInput(dt);
        // TEST AID (autoplay only, never in normal play): (a mission, Sly 4's boards: after the autopilot fell 3 times the ball is put over the goal's bowl, traced as
        // SR_AutoplayAssist; the Hackpack's stages never take this path)
        if (g.mission && g.autoplay && g.missionDeaths >= 3 && g.modeTime < 0.05f) {
#if BENTLEY_PHYSICS
            if (g.world && g.ball != bphys::kNoBody) {
                bphys::Transform x;
                x.t = {g.goalPos[0], g.goalPos[1] + 3.0f, g.goalPos[2]};
                g.world->setTransform(g.ball, x);
                g.world->setLinearVelocity(g.ball, {0, 0, 0});
                g.world->setAngularVelocity(g.ball, {0, 0, 0});
            }
#endif
            g.ballPos = {g.goalPos[0], g.goalPos[1] + 3.0f, g.goalPos[2]}, g.ballVel = {0, 0, 0};
            ape::TraceCall("SR_AutoplayAssist", "to the goal (%.1f %.1f %.1f) after %d falls @%d", g.goalPos[0], g.goalPos[1], g.goalPos[2], g.missionDeaths, ape::Frame());
        }
        // The rails take the ball by its place after each step (railCatch: the first half of the next rail, within 10 m),
        // at 68 m/s: a long step carries it past the next rail's first half (or over the board behind the rail), and it
        // falls at the end of the rail. So longer frames are played in steps of at most the original's update (59.94 Hz):
        // every rail's end then goes as at 60 frames per second.
        {
            const int steps = std::max(1, int(std::ceil(dt * 59.94f - 0.05f)));
            for (int i = 0; i < steps && g.mode == Mode::Play; ++i) updatePlay(dt / float(steps), i == 0 ? pressed : 0);
        }
        trailStep(dt, g.mode == Mode::Play);
        placeBall();
        cameraPlace(false, dt);
        if (g.rollSound) {
            // vf24 state 2: the rolling sound's bend = the curve (PitchBendCurveType: 0 linear, 1 squared, 2 square
            // root, 3 sin(x pi / 2)) of the speed / MaxVelocity (FUN_0031aa48: SndPlayParams bend)
            float x = len(g.ballVel) / tune(s_maxVelocity, 46);
            const int curve = s_pitchCurve->type == ape::TuneType::Float ? int(s_pitchCurve->f) : s_pitchCurve->i;
            if (curve == 1) x = x * x;
            else if (curve == 2) x = std::sqrt(x);
            else if (curve == 3) x = std::sin(x * 3.1415927f * 0.5f);
            snd::SoundMgr_SetBend(g.rollSound, x);
        }
        // (BENTLEY_SR_TRACE=FILE: the ball every frame of play, for tools/hackpack/hp_sr_compare.py)
        if (static FILE* tf = [] { const char* p = std::getenv("BENTLEY_SR_TRACE"); return p && *p ? std::fopen(p, "w") : nullptr; }(); tf && g.mode == Mode::Play) {
            std::fprintf(tf, "%d %.5f %.4f %.4f %.4f %.4f %.4f %.4f %.3f %.3f %.3f %s %d\n", ape::Frame(), g.elapsed, g.ballPos[0], g.ballPos[1], g.ballPos[2],
                         g.ballVel[0], g.ballVel[1], g.ballVel[2], g.gravity[0], g.gravity[1], g.gravity[2], g.level.c_str(), g.score);
            std::fflush(tf);
        }
        if (g.mode == Mode::Play && (g.traceT += dt) >= 0.5f) {
            g.traceT = 0;
            ape::TraceCall("SR_Ball", "t %.2f pos (%.2f %.2f %.2f) vel (%.2f %.2f %.2f) g (%.2f %.2f %.2f) src %s left %.2f score %d @%d", g.elapsed,
                           g.ballPos[0], g.ballPos[1], g.ballPos[2], g.ballVel[0], g.ballVel[1], g.ballVel[2], g.gravity[0], g.gravity[1], g.gravity[2],
                           tilt::SourceName(g.input.Active()), g.timeLeft, g.score, ape::Frame());
        }
        break;
    case Mode::Dead:
        // the ball's death (Spark_Lifetime death -> destroy), then the job's fail: × retry, ○ quit to the grid
        trailStep(dt, false);
        cameraPlace(false, dt);
        // Sly 4's mechanic (FUN_003e7d78 state 6): once the ball's lifetime is in its "destroy" state it asks GameApp for
        // its level state 5, the death: the level reloaded at the job's checkpoint (minigame_mission.h kLost; the
        // guest does it). The Hackpack's goes on to its fail state (0x13)
        if (g.mission) {
            const world::Entity* e = entityOf(g.ballEntity);
            if (g.missionState == 0 && (!e || !e->lifetime || ape::HashName(e->lifetime->state) == ape::HashName("destroy"))) {
                ape::TraceCall("SR_MissionLost", "%s @%d", g.missionLevel.c_str(), ape::Frame());
                g.missionState = mission::kLost;
            }
            break;
        }
        if (g.modeTime > 2.0f) setMode(Mode::Fail);
        break;
    case Mode::Fail:
        // the job's fail (state 0x13): the original goes back to the stage's ChallengeMenu (Exit / Play; RPCS3 srN)
        cameraPlace(false, dt);
        if (g.autoplay && g.modeTime > 0.5f) startStage(g.gameIndex);
        else if (!g.autoplay && !g_failWipe && !LevelWipe_Active()) {
            g_failWipe = true;
            // (RPCS3 srS: after the fall the original plays the falling-digit wipe, then the stage's challenges; ours the
            // LevelWipe HUD over the stage, the challenges when it opens)
            LevelWipe_Start([] {
                hudHideAll();
                return true;
            }, [] {
                g_arcade.game = g_arcade.cursor = g.gameIndex;
                g_arcade.SetMenu(arcade::Menu::Challenges);
                setMode(Mode::Menu);
            }, true);
        }
        break;
    case Mode::Win: {
        const bool cutsceneWasDone = g_igc.done;
        igcUpdate(dt);
        placeBall();
        cameraPlace(false, dt);
        bool ready = g_igc.done && g.modeTime > std::max(0.5f, g.winWait);
        if (ready && g.winWait >= 0.0f) {
            // C8e1a08::vf24 holds for 0.1 s after the cutscene, refreshes the score, then waits another 0.1 s.
            if (cutsceneWasDone) g.winHandoffTime += dt;
            ready = g.winHandoffTime > 0.1f;
            if (ready && !g.winScoreShown) {
                hudScore();
                g.winScoreShown = true;
                g.winHandoffTime = 0.0f;
                ready = false;
            }
        }
        // after the cutscene GameApp reloads the stage behind the hacking wipe (RPCS3 srA_win: app 01 06 at the clip's
        // end, the green code, the black page with the mask, the code out) and the stage's ChallengeMenu shows the
        // results, as System Cracker's and Alter Ego's wins (they were shown over the cutscene's last frame before)
        // (a win script still running its sequence holds the stage as a cutscene does: Sly 4's WinSparkRunner has no
        // camera clip, its Freeze_Seq waits 5 s and then runs the HACK COMPLETE freeze screen, RPCS3
        // ref/sr01-active-ball-goal: state 8 about 4 s after the five-second wait)
        const bool winScriptRuns = g_igc.script && g_igc.seenSequence && !g_igc.done;
        if (ready || g.modeTime > (g_igc.clip || g_igc.active || winScriptRuns ? 30.0f : 3.0f)) {
            if (g.mission) {
                // (a mission ends here: the host game goes on from the job's next goal)
                ape::TraceCall("SR_MissionWon", "%s @%d", g.level.c_str(), ape::Frame());
                g.missionState = 1;
                break;
            }
            ape::TraceCall("SR_WinResults", "%.2f s @%d", g.modeTime, ape::Frame());
            setMode(Mode::Loading);
            if (!LevelWipe_Start([] { return loadStage(g.gameIndex); }, [] {
                    setMode(Mode::Menu);
                    g_arcade.SetMenu(arcade::Menu::Results);
                }, true)) {
                setMode(Mode::Menu);
                g_arcade.SetMenu(arcade::Menu::Results);
            }
        }
        break;
    }
    case Mode::Pause:
        cameraPlace(false, dt);
        switch (PauseMenu_Update(dt, pressed, held)) {
        case PauseAction::Resume:
            PauseMenu_Close();
            setMode(Mode::Play);
            break;
        case PauseAction::Restart:   // ($STR_RESTART_CHECKPOINT, confirmed: GameApp's restart)
            // (the original restarts the level behind the restart page -- the hacking code in, the black page with the
            // Sly mask only (FUN_0028d46c on DeathWipe), the code out -- and shows the stage's challenges, as after a
            // fall: RPCS3 hub2c restart_004690..004834; the Fail mode's wipe does exactly that)
            PauseMenu_Close();
            if (g.mission) g.missionState = mission::kRestartCheckpoint;
            else setMode(Mode::Fail);
            break;
        case PauseAction::Exit:   // (Quit: from the cabinet, back to the arcade behind the wipe; else the grid)
            PauseMenu_Close();
            if (g.mission) {
                g.missionState = mission::kReturnToTitle;
            } else if (g_arcade.fromCabinet) {
                LeaveToArcade(app);
            } else if (g.fromGrid) {
                backToGrid();
            } else {
                startStage(g.gameIndex);
            }
            break;
        case PauseAction::None:
            break;
        }
        break;
    case Mode::Loading:
        break;
    }
    cleanup();
    world::Current().Update(dt);
}

namespace {
// the prompt for the active tilt input (dynamic: the gyro, the mouse, the stick)
std::string tiltPrompt() {
    switch (g.input.Active()) {
    case tilt::Source::Gyro: return "Tilt the controller to roll the spark";
    case tilt::Source::Mouse: return "Move the mouse to tilt";
    case tilt::Source::Stick: return "$LSTICK_CIRCLE_ANIM Tilt";
    default: break;
    }
    if (g.input.GyroAvailable()) return "Tilt the controller to roll the spark";
    if (ape::Pad(0).connected && glfwJoystickPresent(GLFW_JOYSTICK_1)) return "$LSTICK_CIRCLE_ANIM Tilt";
    return "Hold the left mouse button and move the mouse to tilt";
}
} // namespace

void QueueTrail() {
    if (g.mode == Mode::Play || g.mode == Mode::Dead) trailQueue();
}

void Draw() {
    if (!Active()) return;
    hudBuild();
    for (gui::Widget* w : {g_hud.score, g_hud.timer, g_hud.center, g_hud.message, g_hud.prompt, g_hud.hint}) w->string.clear();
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
    if (g.mode == Mode::Win || g.mode == Mode::Fail) g_arcade.ClearPrompts();
    else g_arcade.Prompts(nullptr, nullptr, nullptr);
    if (g.mode != Mode::Loading) {
        // the score (the original's green pill, top right) and the timer (bottom centre): the HUD prefabs (PointCounter,
        // Timer) when the level has them, else drawn here
        const uint8_t pill[4] = {20, 90, 20, 210}, edge[4] = {90, 230, 60, 255}, timerBack[4] = {20, 90, 20, 220};
        // (no score at all when the level does not score: LevelParams DoScoring, Sly 4's story hacks)
        if (g.doScoring && !Hud_Find("PointCounter")) {
            gui::DrawRect(0, 936, 84, 1280, 140, edge);
            gui::DrawRect(0, 940, 88, 1280, 136, pill);
            g_hud.score->string = scoreText();
        }
        if (g.mode != Mode::Win && !Hud_Find("Timer") && g.timerSecond >= 0) {
            gui::DrawRect(0, 556, 585, 724, 650, edge);
            gui::DrawRect(0, 560, 589, 720, 646, timerBack);
            g_hud.timer->string = fmtClock(g.timerSecond);
        }
        if (g.freeze > 0) g_hud.timer->color[0] = 120, g_hud.timer->color[1] = 200, g_hud.timer->color[2] = 255;
        else g_hud.timer->color[0] = 0xe8, g_hud.timer->color[1] = 0xe0, g_hud.timer->color[2] = 0x40;
        // (no tilt box: the original's HUD has none (RPCS3 srH); its tilt indicator is the spark's InputIndicator
        // particle, Spark_Lifetime's STATICParticle_SparkInputA)
    }
    switch (g.mode) {
    case Mode::Countdown: {
        const int n = 3 - int(g.modeTime - kCountHold);
        if (!Hud_Find("CountDown") && g.modeTime >= kCountHold) g_hud.center->string = n > 0 ? std::to_string(n) : "GO!";
        g_hud.prompt->string = tiltPrompt();
        if (g.input.GyroAvailable()) g_hud.hint->string = "Select: recentre";
        break;
    }
    case Mode::Play:
        if (g.modeTime < 1.0f && !Hud_Find("CountDown")) g_hud.center->string = "GO!";
        if (g.modeTime < 4.0f) g_hud.prompt->string = tiltPrompt();
        if (g.messageTime > 0 && !g.message.empty()) g_hud.message->string = str(g.message);
        break;
    case Mode::Pause:   // (the shared pause menu's HUD: game/pausemenu.cpp)
        break;
    case Mode::Dead:
    case Mode::Fail: {
        if (g.mode == Mode::Fail) {
            // (the LevelWipe covers it)
        } else if (g.messageTime > 0 && !g.message.empty()) {
            g_hud.center->string = g.message;
        }
        break;
    }
    case Mode::Win:
        if (g.messageTime > 0) g_hud.center->string = str(g.message);
        break;
    default:
        break;
    }
    gui::Gui_Draw(gui::Gui_Find("InGame"));   // (the HUD prefabs' texts at their 3D anchors)
    gui::Gui_Draw(g_hud.root.get());
}

void Dump(const char* path) {
    FILE* f = std::fopen(path, "w");
    if (!f) return;
    std::fprintf(f, "mode %s level %s score %d time_left %.2f elapsed %.2f contacts %d bumps %d won %d\n", modeName(g.mode), g.level.c_str(), g.score,
                 g.timeLeft, g.elapsed, g.contacts, g.bumps, g.won ? 1 : 0);
    std::fprintf(f, "ball (%.2f %.2f %.2f) vel (%.2f %.2f %.2f)\n", g.ballPos[0], g.ballPos[1], g.ballPos[2], g.ballVel[0], g.ballVel[1], g.ballVel[2]);
    for (const auto& [c, n] : g.collected) std::fprintf(f, "collected %s %d / %d\n", c.c_str(), n, g.totals.count(c) ? g.totals.at(c) : 0);
    std::fprintf(f, "results bits %x final %d\n", g_arcade.resultsBits, g_arcade.finalScore);
#if BENTLEY_PHYSICS
    if (const bphys::Body* b = g.world && g.ball != bphys::kNoBody ? g.world->body(g.ball) : nullptr)
        std::fprintf(f, "ball body active %d deactivation class %d motion %d\n", int(b->active), int(b->deactivationClass), int(b->motion));
#endif
    // (the stage's pieces: kind, name, place, the moving boards' state, the magnets' parts' state, their bodies' boxes)
    static const char* kinds[] = {"pickup", "bumper", "fence", "pit", "obstacle", "prop", "goal"};
    for (const auto& ap : g.actors) {
        const Actor& a = *ap;
        if (a.kind == Kind::Pickup && a.taken) continue;
        std::fprintf(f, "actor %s %s %s (%.1f %.1f %.1f) phase %d %.2f solid %d", kinds[int(a.kind)], a.name.c_str(), a.def.c_str(), a.pos[0], a.pos[1], a.pos[2],
                     a.phase, a.phaseTime, a.solid ? 1 : 0);
#if BENTLEY_PHYSICS
        for (const Actor::ColPart& cp : a.cols)
            if (const bphys::Body* b = g.world ? g.world->body(cp.body) : nullptr) {
                const bphys::Aabb bb = b->shape->aabb(b->xf, 0);
                std::fprintf(f, " [%.1f %.1f %.1f .. %.1f %.1f %.1f]", bb.lo.x, bb.lo.y, bb.lo.z, bb.hi.x, bb.hi.y, bb.hi.z);
            }
#endif
        std::fprintf(f, "\n");
    }
    std::fclose(f);
}

// ---------------------------------------------------------------- the debug menu (game/debugmenu.cpp)
bool Debug_Info(dbg::MinigameInfo& out) {
    if (g.mode == Mode::Off) return false;
    out.level = g.level, out.mode = modeName(g.mode);
    out.playing = g.mode == Mode::Play;
    out.score = g.score;
    out.timeLeft = g.timeLeft;
    out.grinding = g.mode == Mode::Play && g.ballState == Ball::Grind;
    out.countdown = g.mode == Mode::Countdown;
    out.tilting = g.mode == Mode::Play || g.mode == Mode::Countdown;
    if (g.mode != Mode::Menu && g.mode != Mode::Loading) {
        out.hasPos = true;
        for (int i = 0; i < 3; ++i) out.pos[i] = g.ballPos[size_t(i)];
    }
    return true;
}
bool Debug_Win() {
    if (g.mode != Mode::Play || g.won) return false;
    winStage();   // (the goal reached: the challenges by this run's numbers, the job-complete cutscene, the results)
    return true;
}
void Debug_Refill() {
    if (g.mode == Mode::Play) g.timeLeft = std::max(g.timeLeft, g.timeLimit);
}

} // namespace sr
} // namespace game

#else
namespace game::sr {
bool Active() { return false; }
void SetTiltMode(const std::string&) {}
void EnterFromCabinet(GameApp&) {}
void EnterStageFromCabinet(GameApp&, int) {}
bool StartLevel(GameApp&, const std::string&) { return false; }
void StartMission(GameApp&, const std::string&) {}
int MissionState() { return 2; }
int MissionScore() { return 0; }
void EndMission() {}
void LeaveToArcade(GameApp&) {}
void Update(GameApp&, float, uint32_t, uint32_t) {}
void Draw() {}
bool Action(Director&, const ape::XmbNode&) { return false; }
bool Broadcast(const std::string&, const std::string&, const ape::XmbNode&) { return false; }
void Dump(const char*) {}
bool Debug_Info(dbg::MinigameInfo&) { return false; }
bool Debug_Win() { return false; }
void Debug_Refill() {}
} // namespace game::sr
#endif
