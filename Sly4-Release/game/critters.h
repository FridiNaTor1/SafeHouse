#pragma once
// The Critter AI: the AI component Type="Critter" (constructed in FUN_000179c0 for 0x685b0be7,
// vtable 0xb0e148) that the rats, pigeons, cockroaches, fish, fireflies, bats, geckos and frogs carry, with its
// CritterSetting (the schema FUN_00067738: BoundingRadius, ScaleMin / Max, IdleDelayMin / Max, POIDelayMin / Max,
// QuickTurnDelayMin / Max, QuickTurnAngleMin / Max, POITargetDist, FleePlayerDist, StopFleeingPlayerDist,
// ChargePlayerDist, AttackPlayerDist, NoticePlayerDist, SpeedScale, AttackBone, IdleAnimClip, SpawnAnimClip,
// FleeAnimClip, OneHitKill, UseNavigation, PerchOnRails, ...).
// The AI base's frame (FUN_00012e70): vf d8 the critter's frame (FUN_00020310: the player's distance -> flee / spook /
// charge, the countdowns), then, when that changed nothing, vf d4 the decisions (FUN_0001f408) - only when the state's
// clip ended (a loop's wrap too), or it arrived with the arrive check on (FUN_00014da8: within +0xd0 of its target).
// The states (vf dc enter FUN_000149e0 -> vf e0 FUN_000215d8; the clips by the AnimSet's names):
//   0  Spawn      the SpawnAnimClip
//   1  Idle       the IdleAnimClip ("Idle"); at its end a delay in IdleDelayMin..Max (+0x138), > 0 -> Wander
//   3  Wander     "Move" toward a point in the spawn field or within BoundingRadius of its spawn (FUN_0001e068); arrived (1 m) or
//                 past 6 s at a decision: a new point; the idle delay (+0x138) running out: Idle; the POI delay
//                 (+0x148, drawn in POIDelayMin..Max) running out: the point of interest (5)
//   5  ToPOI      within POITargetDist of the POI, clip 0x376e1de7; arrived: 6
//   6  POI        "POI" for a draw of POIDelayMin..Max, facing it: 7
//   7  FromPOI    clip 0x9c2d2710 to a wander point; arrived: Wander
//   8  Flee       the player within FleePlayerDist: "MoveFast" StopFleeingPlayerDist away from him (FUN_0001e420);
//                 arrived or past 4 s: Idle / Wander once he is farther than StopFleeingPlayerDist, else a new point;
//                 every QuickTurnDelayMin..Max a quick turn (9): the flee direction turned by QuickTurnAngleMin..Max
//                 either way, the point farther from him
//   9  QuickTurn  "MoveFast" to that point (0.2 m); arrived or 4 s: Flee
//   10 Charge     in Wander within ChargePlayerDist: "MoveFast" at the player (kept inside its bounds); within
//                 AttackPlayerDist: Attack; out of ChargePlayerDist: Wander
//   11 Attack     "Attack"; then Attack again, or Charge when he is out of AttackPlayerDist
//   12 Spook      within NoticePlayerDist: "Spook"; at its end, Idle once he is farther than NoticePlayerDist
//   13 Death      "Death" (hit: OneHitKill), then the critter is gone
//   14 FleeAnim   with a FleeAnimClip (the pigeons' FlyAway): that clip, then the critter is gone
// The speed is the clip's own root motion; the turn its RSetMaxRotationRate. A draw of ScaleMin..Max sizes it at the
// start (FUN_0001d670 -> FUN_000d7904).
// Not ported: the perch states 15-19 (PerchOnRails: FUN_00020100's rail search), UseFlightAnims (FUN_000210f8).
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "navgraph.h"
#include "spawners.h"
#include "xmbl.h"

namespace world { class World; }

namespace cane::sly4 {

class Player;

struct CritterSetting {
    float boundingRadius = 10, scaleMin = 1, scaleMax = 1, idleDelayMin = 0, idleDelayMax = 0;
    float poiDelayMin = 0, poiDelayMax = 0, quickTurnDelayMin = 0, quickTurnDelayMax = 0;
    float quickTurnAngleMin = 0, quickTurnAngleMax = 0, poiTargetDist = 1;
    float fleePlayerDist = 0, stopFleeingPlayerDist = 0, chargePlayerDist = 0, attackPlayerDist = 0, noticePlayerDist = 0;
    float speedScale = 1;
    std::string idleClip, spawnClip, fleeClip, attackBone;
    bool useNavigation = false, perchOnRails = false, isFlyer = false, oneHitKill = true;
    bool alwaysUseBoundingRadius = false, snapToGround = false;
    static CritterSetting From(const ape::XmbNode& n);
};

class Critters {
public:
    struct Host {
        world::World* world = nullptr;
        Player* player = nullptr;
        std::function<void(const std::string&)> trace;
        std::function<float()> unit;       // the game's generator, [0, 1] (ape::Rng::Unit)
        std::function<bool()> igcQueued;   // an IGC is queued (GameApp +0x128214: no charging then)
        std::function<bool(const float*)> canReachPlayer;
        const NavGraph* nav = nullptr;     // the level's NavGraph.bfx_res: UseNavigation's paths
    };
    void SetHost(Host h) { m_host = std::move(h); }
    void Clear() { m_critters.clear(); }
    void Add(int entity, const CritterSetting& s, const SpawnField* field);
    void Removed(int entity);
    void OnEvent(int listener, uint32_t event, int sender);
    void Update(float dt);
    // an attack's volume: the critters in it die (OneHitKill: the Death state)
    void Hit(const float centre[3], float radius);
    size_t Count() const { return m_critters.size(); }
    // (for the fishing minigame) the critter's state (-1: not a critter); FUN_0001f330: the clip its Wander
    // moves with (+0x190: the fish's IdleAnim "Move" / TrackedMove), played at once while it wanders; the turn rate's
    // factor (the entity's +0xe0 x +0xf0: the tracked fish turns at h_4a78c8ce 0.5); Release: the "Death" clip
    // (vf a4 0x3de9a54) and the entity left to its caller (the caught fish flies to the magnet)
    int StateOf(int entity) const;
    void SetMoveClip(int entity, const std::string& clip);
    void SetTurnScale(int entity, float scale);
    void Release(int entity, const std::string& clip);
    static constexpr int kFleeState = 8;

private:
    struct Critter {
        int entity = -1;
        CritterSetting s;
        std::optional<SpawnField> field;
        float home[3]{0, 0, 0}, pos[3]{0, 0, 0}, target[3]{0, 0, 0}, poi[3]{0, 0, 0};
        float yaw = 0, time = 0, arrive = 1, turnRate = 90, speed = 0, scale = 1;
        std::string moveClip = "Move";   // +0x190 (FUN_0001f330)
        float turnScale = 1;       // the entity's +0xe0 rate factor
        float idleDelay = 0;       // +0x138: the wander's length (IdleDelayMin..Max)
        float poiDelay = 0;        // +0x148: to the point of interest / the POI's length (POIDelayMin..Max)
        float quickTurnDelay = 0;  // +0x140: QuickTurnDelayMin..Max
        int state = -1;
        bool arriveCheck = false;  // +0x130 bit 2 (FUN_00014da8): the decisions run on arrival too
        std::string clip;
        bool clipDone = false;
        float clipTime = 0;
        NavPath path;   // UseNavigation: the bfx navigator's path (FUN_006c0b24 / FUN_006c1c14)
    };
    void enter(Critter& c, int state);
    void play(Critter& c, const std::string& clip, bool loop);
    bool hasClip(const Critter& c, const std::string& clip) const;
    bool frame(Critter& c, float dt, float d2);   // FUN_00020310: true when it changed the state
    void decide(Critter& c, float d2);           // FUN_0001f408
    void wanderPoint(Critter& c, float out[3]);
    void fleePoint(Critter& c, const float fromPlayer[3], float out[3]);
    float random(float lo, float hi);
    Host m_host;
    std::vector<Critter> m_critters;
    uint32_t m_seed = 0x12345678u;
};

}  // namespace cane::sly4
