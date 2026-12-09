#pragma once
// El Jefe, Japan's boss: Altitude Sickness on Japan Rooftops. The fight is code in the EBOOT (the
// CompAI_Eljefe "Boss_ElJefe" component): setup FUN_0004a5a8, frame FUN_0004ccf8, state entry FUN_0004f7a8, the next
// action FUN_0004ef38 / FUN_0004e9e8, timed states FUN_00050eb8, damage FUN_0004e728 / FUN_0004f530, fire rings
// FUN_0004c478, the electric swords FUN_0004be50, the grid FUN_0004b640, the anim events FUN_0004dc28; tunings
// Entity.ElJefe.* (FUN_00067738, Scripts/Tuning.xmb). Ported from those (notes/PROGRESS.md):
//  - his path: SAIProxyPt_ElJefe01..08 (the traverse index picks the node: Tower1 at 03, Tower2 at 06, Tower3 at 08);
//    the player reaching Trigger_ProxyPt_ElJefe<index + 2> sends him on (Traverse_<n> or the IGCs Traverse1 / 3 / 6)
//  - the stages: Trigger_EJA_S<nn>_<mm> (nn - 1 = the traverse index it belongs to, mm = Entity.ElJefe.Stage<mm>):
//    Burst4 / 5 / 6 / Burst6NoDirect: fireball bursts at the player; Tower1 / 2 / 3: the tower fight
//  - the tower fight runs Entity.ElJefe.Tower<N>Pattern letter by letter: S small fire ring, L large fire ring, E the
//    electric sweep, Q / W the left / right swipe, M the lawnmower, G the electric grid (GridPatternTower2 / 3), F a
//    fireball the samurai shield can reflect, I / C the tower idle; a reflected fireball that hits him counts toward
//    HitsToDizzy: stunned (StunnedTimeTower<N>), the player's attacks take his health; at Tower<N>Threshold of
//    Health the tower is destroyed (the goals' "destroy Tower<N>") and he moves on; Tower3's ends the fight
//  - coming within PairedActionDist of him while he is not stunned: AltitudeOp_IGC_PairedAction (he grabs Sly and
//    throws him; the armor comes off)
//  - the tower camera (TowerCam* / FireRingCam* / ElectricCam* / StunnedCam*: gimbal radius, angle, target height)
#include "tuning.h"

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace ape { class XmbNode; }
namespace world { class World; }

namespace cane::sly4 {

class Player;

class ElJefe {
public:
    struct Host {
        world::World* world = nullptr;
        Player* player = nullptr;
        const Tuning* tuning = nullptr;
        std::function<void(const std::string& scoreType, const std::string& entity)> event;   // the goals
        std::function<bool(const std::string& trigger)> inside;        // the player is in that trigger
        std::function<void(const std::string& script)> cutscene;       // a job script started (QueueCutscene)
        std::function<bool()> cinematic;                               // an IGC owns the view
        std::function<void(const std::string&)> trace;
        std::function<void(const char*)> sound;
        std::function<void(const std::string& entity, bool visible)> visible;   // an entity or iProp (INST_*) shown / hidden
        // the breakable items (iProps of a BREAKABLE definition) whose collision overlaps a box, each with
        // its definition's NoDestroy; an event sent to an entity / iProp (its lifetime's state of that name)
        std::function<std::vector<std::pair<std::string, bool>>(const float lo[3], const float hi[3])> breakablesIn;
        // a level instance's world position (an item's body sits at its instance)
        std::function<bool(const std::string&, float out[3])> instancePos;
        std::function<void(const std::string& entity, const std::string& event)> entityEvent;
        std::function<void(const std::string& entity)> kill;   // an entity / iProp gone (its collision too)
        // (the local split screen, game/localcoop.h) the other players in the world and their entities' names
        // (Player02_Controllable ...): his attacks hurt every player, he aims at the one the original's AI target rule
        // picks (FUN_0002dc20: the nearest of the player slots' controllables, the earlier slot on a tie)
        struct Other {
            Player* player = nullptr;
            std::string name;
        };
        std::vector<Other> others;
    };
    void SetHost(Host h) { m_host = std::move(h); }
    void SetOthers(std::vector<Host::Other> others) { m_host.others = std::move(others); }
    // the boss entity (the Eljefe AI spawner's) at the job's current goal (the original's setup reads it: Get to
    // Tower1 / Defeat El Jefe (Tower1) / Get to Tower2 ...)
    void Start(int entity, const std::string& goal);
    void Clear();
    // a later goal of the fight (the job moved on: a skipped IGC, the developers' goal autoplay): where that goal's setup
    // puts him, if he is behind it (his health kept when lower)
    void GoalActivated(const std::string& goal);
    bool Active() const { return m_entity >= 0; }
    int Entity() const { return m_entity; }
    void Update(float dt, bool control);
    // the player's attack this frame (a sphere and its damage)
    void Hit(const float centre[3], float radius, float damage);
    // an AnimEvent of his clips (RSendEvent, RFireProjectile): from the level's world
    void AnimEvent(int entity, const ape::XmbNode& event);
    // an event sent to him by a script (SendEvent Recipient="Eljefe_inst00001": DestroyPlanksB / D); the same handler
    // as his clips' RSendEvent (FUN_0004dc28)
    void Event(const std::string& name);
    // the tower camera while he fights (world transform, fov); false: the follow camera. who: the player whose view
    // it is (the local split screen's other players: each its own, behind that player; null: player 1)
    bool Camera(float out[16], float* fovY, const Player* who = nullptr) const;
    float Health() const { return m_health; }
    float HealthMax() const { return m_healthMax; }
    int State() const { return m_state; }
    int TraverseIndex() const { return m_traverse; }
    const float* Position() const { return m_jefePos; }
    bool Fighting() const { return fighting(); }
    // (developers, the boss autoplay) the nearest reflectable fireball coming at the player (-1: none), the swords' beams
    float Incoming() const;
    bool Swords() const { return m_swordL || m_swordR; }
    // the nearest fire ring's edge from the player (metres; -1: none)
    float RingEdge() const;

    // the original's states (param_1[1])
    enum St {
        Idle = 0, IdleToCombat = 1, TowerIdle = 2, FireStartup = 3, FireIdle = 4, Fire = 5, LargeRing = 6,
        SmallRing = 7, SweepStart = 8, Sweep = 9, Unused10 = 10, Swipe = 11, LawnMower = 12, GridStart = 13,
        GridLoop = 14, GridEnd = 15, Traverse = 16, Paired = 17, Stunned = 18, Recover = 19, Defeated = 20, Victory = 21
    };

private:
    void setState(int s);
    void next();                 // FUN_0004ef38: the clip ended, the next action
    void pattern();              // FUN_0004e9e8: the tower pattern's next letter
    bool fighting() const;       // FUN_0004b200
    int towerOf(uint32_t stage) const;
    float nextLightning();
    void towerBegins(int tower);   // 1..3 for Tower1..3, else 0
    bool play(const std::string& clip, bool loop, float speed = 1);
    bool clipDone() const;
    void placeAtNode();
    void fire(const std::string& def, int count);
    void deflected();
    void tookDamage(float amount);
    void sweepHits();
    // FUN_00049060: the breakable items in the box get "destroy" (NoDestroy ones "damage1": the burning planks); with
    // collect, they are queued to be let go one a frame (FUN_0004b33c)
    void destroyBox(const float lo[3], const float hi[3], bool collect);
    void restoreCraneCollapse();
    void restoreTowers(int upTo);   // FUN_0004979c / 000499f8 / 00049c58 / 00049e78: a later goal's boxes, in order
    void namedEvent(const std::string& n);
    std::vector<std::pair<std::string, bool>> m_collected;   // (the held items: name, its definition's NoDestroy)
    std::set<std::string> m_broken;                          // (items a box or a release already damaged / destroyed)
    int m_restoredTo = 0;   // (the goal boxes already run this level)   // (+0x71c: the collected items, at most 128)
    float tf(const char* key, float def) const;
    std::string ts(const char* key) const;
    void trace(const char* fmt, ...) const;
    void hurtPlayer(Player& p, const std::string& name, float amount, const float from[3], bool fire);
    // the players his attacks reach: player 1 (Player01_Controllable), then the other players in the world, in slot
    // order; f(Player&, its entity name)
    template <class F>
    void forPlayers(F&& f) {
        if (m_host.player) f(*m_host.player, std::string("Player01_Controllable"));
        for (const Host::Other& o : m_host.others)
            if (o.player) f(*o.player, o.name);
    }
    // FUN_0002dc20 (the AI target): the nearest player slot's controllable to him (3D), the earlier slot on a tie;
    // with one player, the player
    Player* target() const;
    bool anyDead() const;   // (anyone's death is everyone's: the job's death sequence)
    const Player* m_aimed = nullptr;   // (the split screen's trace: whom he aimed at last)

    Host m_host;
    int m_entity = -1;
    int m_state = -1;
    float m_stateTime = 0;
    float m_lightning = 0;       // 0x700: the time to the next Lightning<n> script
    uint32_t m_rng = 0x2545f491u;
    std::string m_clip;
    std::string m_pendingGoal;   // (a goal activated while he was moving on: taken up when he arrives)
    int m_traverse = 0;          // 0x1b7: the node / section index
    int m_patternPos = 0;        // 0x1b8
    int m_hits = 0;              // 0x1b9 (deflected fireballs since the last stun)
    float m_health = 900, m_healthMax = 900;
    uint32_t m_stage = 0;        // 0x1c2: the current stage's type (HashName: Burst5, Tower1 ...)
    int m_slot = -1;             // 0x1c1: the current stage slot (mm - 1)
    bool m_towerStarted[3]{};    // 0x70c / 0x70d / 0x70e
    bool m_arrived = false;      // 0x1c3: the player reached the first tower
    struct Slot {
        std::string trigger;
        int section = -1;        // nn - 1
        uint32_t stage = 0;
    };
    std::vector<Slot> m_slots;   // (32 at most, by mm - 1)
    // projectiles (ElJefe_FireBall / _Fast / FireBallDeflect)
    struct Ball {
        int entity = -1;
        float pos[3]{}, vel[3]{};
        float life = 5, damage = 10;
        bool reflectable = false, reflected = false;
    };
    std::vector<Ball> m_balls;
    std::vector<std::pair<int, float>> m_dying;   // spent fireballs: entity, seconds until removed
    // fire rings (5 slots: radius grows at FireRingSpeed to FireRingRange)
    struct Ring {
        bool on = false, large = false;
        float r = 0;
        float centre[3]{};
    };
    Ring m_rings[5];
    // the electric swords (StartElectricSwordLeft / Right / Swords ... StopElectricSwords)
    bool m_swordL = false, m_swordR = false;
    // the grid (20 cells: arc, tell, damage)
    struct Cell {
        float t = 0;
        float pos[3]{};
        int entity = -1;
    };
    Cell m_cells[20];
    float m_gridTimer = 0;
    int m_gridNext = 0, m_gridCount = 0;
    bool m_tower3Grid = false;
    bool m_pairedPending = false;
    bool m_throwRadius = false;  // 0x712: the lifetime's ShowThrowRadius sent
    float m_roarTime = -1;
    float m_jefePos[3]{};
    // the tower camera's eased numbers (gimbal radius, angle, target height)
    void updateCamera(float dt);
    float m_cam[3]{7.4f, 13, 2};
    bool m_camInit = false;
};

}  // namespace cane::sly4
