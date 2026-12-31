#pragma once
// The level's other actors: the guards (the original's Enemy AI, ported), what the player's attacks and
// Bentley's bombs break (the goals' "destroy" targets), Bentley's bombs, Murray's barrels, pickpocketing and takedowns.
//
// The guards: every guard of every episode is the one AI component Type="Enemy" (FUN_000179c0's default
// case: vtable 0xb0e6d8, 0x1e0 bytes) driven by its EnemySetting (the schema FUN_00067738 at 0xf94b14..0xf952ac, with
// the defaults below) through the setting's inherit chain (DefaultLightSetting / DefaultHeavyPatrolSetting -> the
// species' setting -> the variant). The kinds differ only by data: Heavy (the flashlight cylinder instead of the vision
// cone, other hit reactions), Turret (stands and shoots: states 2-6, Cover jumps), Patrol (a proxy-point path),
// CombatAlways, RatTrooper, the attack ranges, the clips of the species' AnimSet (whose AnimEvents carry the damage:
// RStartMeleeAttack / REndMeleeAttack, RFireProjectile, the turn rate). The state numbers are the original's (the
// vtable's +0xdc SetState: +0xe8 exit, +0xe0 enter FUN_00036df0; +0xe4 the state's frame FUN_00039670; +0xd4 a state's
// end FUN_00034598; +0xd8 damage FUN_00035de0; +0x118 perception FUN_0003aa78; +0x30 messages FUN_00031008; +0x14 the
// frame FUN_0002f9c0 over the base FUN_00012e70). notes/PROGRESS.md.
#include "climb.h"
#include "loot.h"
#include "navgraph.h"
#include "player.h"
#include "tuning.h"
#include "xmbl.h"

#include <array>
#include <set>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace world { class World; struct Entity; }

namespace cane::sly4 {

class Player;

// an EnemySetting (the original's schema and defaults, FUN_00067738)
struct EnemySetting {
    struct Attack {
        float range = 0, angle = 30, hMin = 0, hMax = 4;
    };
    std::string name, entityDef;
    float health = 100;
    bool heavy = false, ratTrooper = false, turret = false, cover = false, patrol = false, noTarget = false,
         combatAlways = false, awareness = true, respondToDistress = true, audioInvestigate = true,
         attackRequiresLOS = true, attackUsesTimer = true, playerDamageOnly = false, visionRelativeToBase = false;
    float turretAttackMin = -1, turretAttackMax = -1;
    float patrolIdleMin = 5, patrolIdleMax = 12, patrolInteractionMinTime = 30, patrolInteractionMinDist = 5,
          patrolInteractionMaxDist = 7, scale = 1;
    std::string idleAnim = "PatrolCheck", spawnAnim, movementAnim = "Walk", attackCloseAnim = "CombatAttackClose",
                attackMidAnim = "CombatAttackMid", attackFarAnim = "CombatAttackFar", attackRangedAnim = "CombatAttackRanged",
                otherAnim = "CombatOther", combatMovementAnim = "Run", visionBone = "Head";
    float optimalMin = 4, optimalMax = 8;
    Attack closeA{4, 30, 0, 4}, midA{8, 30, 0, 4}, farA{15, 10, 0, 4}, rangedA{30, 10, -20, 20};
    float rangedChaseFrequency = 2, counterAttackRange = 0, searchRange = 0, dodgeRate = 0, tauntRate = 1, stunTime = 4,
          sleepTime = 10, throwDamage = 50, knockbackDamage = 20, initialAttackTime = 3, loseTargetTime = 10,
          loseTargetDist = 30, tooCloseRadius = 2, tooCloseHeight = 3.8f, lightRadius = 4.5f, lightHeight = 2.5f,
          audioRadius = 11, audioHMin = -8, audioHMax = 8, callForHelpDist = 15, callForHelpHMin = -5, callForHelpHMax = 5,
          visionDist = 7, visionDistCombat = 20, visionFov = 25, visionHMin = -3.5f, visionHMax = 0;
    // reads every property through the chain: find(key hash) -> the nearest setting that has it
    void Read(const std::function<ape::XmbNode(uint32_t)>& find);
};

// a ScriptedPathSetting (the AI component Type="ScriptedPath", FUN_000179c0's 0x4908bdcf: vtable 0xb0e870,
// 0x150 bytes; El Jefe in Photo Op, the cutscene walkers): its schema's properties (FUN_00067738, descriptors 0xf952c4 ..
// 0xf95488) with their defaults
struct ScriptedPathSetting {
    std::string name;
    std::string idleAnim = "Idle";          // IdleAnimClip (0xf952c4)
    float formationOffset[3]{0, 0, 0};      // FormationOffset (Follow's point in the followed entity's frame)
    bool awareness = true, audioWhileAlertFail = false, sneakAllowed = true;
    float audioRadius = 11, audioHMin = -8, audioHMax = 8;
    float visionDist = 7, visionFov = 25, visionHMin = -3.5f, visionHMax = 0;
    std::string visionBone = "Head";
    float cylinderRadius = 2, cylinderHeight = 4.2f, cylinderYOffset = -1;   // DetectionCylinder*
    void Read(const std::function<ape::XmbNode(uint32_t)>& find);
};

// the proxy points' paths (the AI manager's DAT_00f557f4 graph, linked by FUN_000190b4: a path's root point and its
// child points in a ring; the point's gameplay tag Sly_AIProxyPoint: PathType Loop / PingPong / Random, Reversible,
// Filter, Script, Anim)
struct PathNode {
    V3 pos{};
    float yaw = 0;
    int next = -1, prev = -1, root = -1;
    int mode = 0;   // 0 Loop, 1 PingPong, 2 Random
    bool reversible = false;
    std::string name, script, anim;
};

class Actors {
public:
    struct Host {
        world::World* world = nullptr;
        Player* player = nullptr;
        const Tuning* tuning = nullptr;
        const NavGraph* nav = nullptr;
        // a goal event (scoreType, entity name, type name)
        std::function<void(const std::string&, const std::string&, const std::string&)> event;
        std::function<void(const std::string& name, const std::string& instance, int state, bool final, bool destroy)> propDamage;
        // the goals' wanted "destroy" entities (their names): what an attack or bomb may break
        std::function<std::vector<std::string>()> destroyTargets;
        std::function<void(const std::string&)> trace;
        std::function<void(const char*)> sound;
        std::function<bool(const std::string&, uint8_t*)> characterColour;
        // (P1) the level's Inventory data and the game's generator: a guard's pockets (FUN_00267058); a pickpocket's
        // loot spawned at a point (Collectibles::SpawnDrops: the dynamic ItemCollects fly to the player)
        const LootLibrary* loot = nullptr;
        ape::Rng* rng = nullptr;
        std::function<void(const std::string& def, int count, const world::Mat4& at, const Player* who, int source, float clipRest)> drop;
        // FUN_00268cc8's coin throw at a guard's death (FUN_004aedd0): count min..max from the entity's part
        std::function<void(int entity, int minimum, int maximum, const std::string& part)> deathLoot;
        std::function<float()> unit;      // the game's generator, [0, 1)
        // a director script with "This" bound to the entity (a proxy point's Script)
        std::function<void(const std::string& script, int entity)> script;
        // the point is in the camera's view (the attack token's test, FUN_00033568)
        std::function<bool(const float p[3])> onScreen;
        // a guard's projector light record (Searchlights::Projector: its place, its width)
        std::function<bool(int entity, float at[3], float* width)> projector;
        // (the local split screen, game/localcoop.h) the other players in the world: a guard notices and chases the
        // nearest player he can see (the original's AI target, FUN_0002dc20: the slots' controllables by distance)
        std::vector<Player*> others;
        // (game/carry.cpp) the collision owner (player 1: the props' bodies are his), a placed
        // breakable instance as a movable entity (Job's adoptIProp; -1: none), a BREAKABLE Item spawned and registered
        // (a dispenser's barrel: its fixed body, its breakable record; the entity id, -1: none)
        Player* collision = nullptr;
        std::function<int(const std::string& instance)> adopt;
        std::function<int(const std::string& def, const world::Mat4& at)> spawnItem;
        // an effect director by name, "This" the guard and "localMatrix" his matrix (the level's library, else
        // EpisodeDirScriptLib): FUN_00014004 a one-shot (flag 0x200: deleted when finished); FUN_000143c8 `keep`: held
        // at [0x12] and returned. endEffect: a held one let go (`stop` false: flag 0x200, it ends when finished, its
        // spawns with it; true: FUN_004d0300, stopped now)
        std::function<void*(const std::string& name, int entity, bool keep)> effect;
        std::function<void(void* effect, bool stop)> endEffect;
        // FUN_000daec8 / the entity's vf 0x80: a state of the entity's lifetime script (nothing when it has no such state)
        std::function<void(int entity, const char* state)> lifetime;
        // the guard's projector (FUN_000d956c type 0x14) vf 0x30 (FUN_0028bb84): the lamp on / off
        std::function<void(int entity, bool on)> lamp;
        // the custom takedown's director (FUN_000dce6c: "%s_Stealth_Takedown", This the player, its "Enemy"
        // object the guard; false: none); its "input" int set (FUN_0013d618: 1 on Square); its state's name, empty
        // when it is gone or finished (FUN_004cf6a0)
        std::function<bool(const std::string& script, int player, int guard)> takedownScript;
        std::function<void(const std::string& script, int input)> takedownInput;
        std::function<std::string(const std::string& script)> takedownState;
        // the TriggerDeath a body is in: 0 none, 1 water, 2 another DeathType (FUN_0021c8b8)
        std::function<int(bphys::BodyId body)> deathTrigger;
        // the entity is in a running IGC's entity list (SetEntity: FUN_000a4bb8 -> FUN_0042c328 counts it at
        // +0xb2): a ScriptedPath AI's frame FUN_0003c1bc skips the base frame while its entity is held so
        std::function<bool(int entity)> inSequence;
    };
    void SetHost(Host h) { m_host = std::move(h); }
    // (the local split screen) the player whose actions come next (pickpocket, takedown, bombs, barrels): another
    // player's for its own; returns the one before
    Player* SetPlayer(Player* p) { return std::exchange(m_host.player, p); }
    void SetOthers(std::vector<Player*> others) { m_host.others = std::move(others); }
    void SetNav(const NavGraph* nav) { m_host.nav = nav; }
    void Clear();
    void SetPaths(std::vector<PathNode> paths) { m_paths = std::move(paths); }
    // an AI guard spawned (entity id, its object name, its definition), its setting and its path's point (-1: the
    // nearest point of every path, FUN_00011d08)
    void AddGuard(int entity, const std::string& name, const std::string& def, const EnemySetting& s, int pathNode = -1);
    // a ScriptedPath AI (vtable 0xb0e870: setup FUN_0003c090, states 0 idle / 1 FollowPath / 2 Follow / 3 heard
    // something / 4 alerted / 5 after the alert); driven by the directors' SetAistate (ScriptState) like a guard
    void AddScriptedPath(int entity, const std::string& name, const std::string& def, const ScriptedPathSetting& s);
    bool IsScriptedPath(int entity) const;
    // a director put the entity somewhere (SetPosition): a ScriptedPath AI's own place follows (the AI reads its entity's)
    void Placed(int entity, const world::Mat4& at);
    void Removed(int entity);
    bool Alive(int entity) const;   // false: a knocked-out guard (anything else: true)
    bool IsGuard(int entity) const;
    // (h_b39d2c46, FUN_000a3700 -> task FUN_00437a3c) a director sets a guard's AI state by its name (the AI
    // component's vf a4); Done: the AI's vf a0, the state left (false: no such guard or state)
    bool ScriptState(int entity, const std::string& state);
    bool ScriptStateDone(int entity) const;
    // h_b39d2c46's full form (vf a4, FUN_00032a78): the state's name with its clip, target entity (-1: none),
    // the target's point and Value (Turn's angle, Follow's distance)
    bool ScriptState(int entity, const std::string& state, const std::string& clip, int target, const float* targetPos, float value);
    // a director's inventory component on an entity (h_44873509 GiveInventory: the tutorial's key rat): his pockets
    // from that component (FUN_00267058)
    void SetInventory(const std::string& entity, const std::string& component);
    // a breakable prop (a BREAKABLE entity definition's iProp instance: the wall grates, the pump station, the fuse
    // boxes; a frame's breakable child, the floor grate): its goal name, the level instance to hide, where, health
    void AddBreakable(const std::string& name, const std::string& instance, const float pos[3], ape::XmbNode def);
    void RemoveBreakable(const std::string& instance);
    void Update(float dt, bool control);
    // an AnimEvent of any entity (the level's world): the guards' RStartMeleeAttack / REndMeleeAttack / RFireProjectile
    // / RSetMaxRotationRate; anyone's RCreateSoundAlert (the player's footsteps) -> the guards' AudioAlert
    void AnimEvent(int entity, const ape::XmbNode& event);
    // a sound alert at a point (FUN_0001b4a0: 0 Normal 15 m, 1 Footsteps AI.AudioAlertRangeFootsteps, 2 Bottle
    // AI.AudioAlertRangeBottle; always: the message 0x39ee3e3a that skips the height test)
    // Queued like the original's FUN_0048f92c (the message queue at DAT_010ba134, up to 0x80): delivered after this
    // frame's guard updates, so a guard hit on the same frame (a bomb's blast) reacts to the hit first
    void SoundAlert(const float at[3], int type, bool always = false);
    // the player's actions this frame (from the player's input): Circle (pickpocket), Square (a takedown from behind
    // first), Bentley's Triangle (drop a bomb) and L1 (throw one); true when consumed
    bool Pickpocket();
    void PickpocketReady();   // (each frame, before Pickpocket) Bentley's arm up while a pocket is there to take
    // the takedown (FUN_001978f0's line 223 / 777 -> the player's state 4, FUN_0013d618): Square at the sneak
    // record's sticky target in SneakHitReact (0x2b) within Sneak.TakedownDist (Triangle with LoudTakedown: the coin
    // ripper); Triangle at a takedown target (bit 17) with CustomTakedown: the character's "%s_Stealth_Takedown"
    // director. Consumes the button; *square: it was Square (the goals' AttackPri)
    bool Takedown(PlayerInput& input, bool* square = nullptr);
    bool TakingDown(const Player* p) const;
    // the sneak record's target with the Sneak ability (the entity's +0xb8 bit 3: the music's sneak state,
    // FUN_0047be80) / its bit 29 (the sneak move: the stealth footsteps)
    bool SneakTarget(const Player* p) const;
    bool SneakMove(const Player* p) const;
    // the ground state's sneak record (FUN_001978f0 600-800) for the current player: its targets from the
    // targeting's Visual channel, input.sneak (bit 29: the sneak move) and input.sneakAttack (bit 17)
    void Sneak(PlayerInput& input);
    // a director's SendEvent to a guard (the AI's message handler FUN_00031008: SneakAttackStart / Fail,
    // SilentObliteration, PlayerKill, Kill, Slam); false: not a guard or not one of these
    bool Message(int entity, const std::string& event);
    void BombInput(PlayerInput& input, float dt, bool control);
    void StepPhysics(float dt);
    void ViewBombPreview(int player);
    bool CanReachPlayer(const float from[3]) const;
    // (game/carry.cpp) Murray's carry: Circle stomps and picks up the nearest carryable Item in
    // reach (the ground state FUN_001978f0, the stomp state 0xb FUN_00142ba0), Square throws it at the throw channel's
    // target (state 0xc FUN_001440c0), Triangle slams it (state 0xe FUN_00146230); a hit makes him drop it
    void Carry(PlayerInput& input);
    // a barrel dispenser (the h_b47d3a95 entity class: PARBarrelDispenserA, FUN_001ac1e8 / FUN_001acaa8): its entity
    void AddDispenser(int entity);
    // (the local split screen: each Murray carries his own)
    bool Carrying() const { return carryOf(m_host.player) != nullptr; }
    // (the local split screen) a player gone from the world: what he carries is dropped
    void Forget(const Player* p, const Player* remaining = nullptr) {
        cancelBomb(p->EntityId());
        m_sneak.erase(p);
        m_visionBlock.erase(p);
        endTakedown(p);
        m_bombTriggers.erase(p->EntityId());
        m_bombAimSpeeds.erase(p->EntityId());
        forgetCarry(p);
        if (remaining)
            for (auto& loot : m_pendingLoot)
                if (loot.who == p) loot.who = remaining;
    }
    enum class PropDamage { Melee, Blast, Projectile, Impact };
    // an attack's collider (Player::HitVolume): each target once per attack id unless multiHit
    int Hit(const Player::HitVolume& v, const float attacker[3] = nullptr, size_t seat = 0,
            PropDamage kind = PropDamage::Melee);
    void HitSpringImpacts(const Player& player);
    // FUN_0026e6c0 -> FUN_001fb910: the character's contacts this frame destroy an Item with
    // destroyOnCharacterImpact, or h_88d0410d for a player (the clue bottles)
    void HitCharacterImpacts(const Player& player);
    // FUN_00436ab0: the Paris chase van's phantom swept between two positions (a capsule of the phantom's
    // radius); every gameplay entity it meets takes a hit of its whole health through vf 0x160 (the Items destroyed);
    // returns how many it met
    int VanHit(const Player::HitVolume& v);
    bool AnyAlerted() const;
    // (the local split screen) a guard is after this player (alerted, his target): the player's alert flag (the
    // entity's +0xb8 bit 4, FUN_001305c0), shown by its meter's alert lights
    bool AlertedOn(const Player* p) const;
    size_t GuardCount() const { return m_guards.size(); }
    // the guards still up (positions)
    // (the radar's enemies; `offRadar`: the entities h_90f19cf0 visible="0" took off it, entity +0xb8 bit 37)
    std::vector<std::array<float, 3>> Foes(const std::set<int>* offRadar = nullptr) const;

private:
    // the Enemy AI component (the comments name the original's word offsets in the 0x1e0-byte object)
    struct Guard {
        int entity = -1;
        std::string name, def;
        Inventory inventory;   // (P1) his pockets
        struct PocketVisual {
            Inventory::Visual visual;
            int entity = -1;
        };
        std::vector<PocketVisual> pocketVisuals;
        EnemySetting s;
        int state = -1;                 // [1]
        int scripted = -1;              // the state a director set (h_b39d2c46)
        int defaultState = -1;          // [7] the state a finished one returns to
        int nextState = -1;             // [0x51]
        int sameCount = 0;              // [0xb] the times the same state was entered again
        float stateTime = 0;            // [9]
        float stateTimeAdd = 0;         // [10] (the ranged attack's chase timer: a random part)
        float pos[3]{}, yaw = 0;        // [0x2c] the position, the facing (the matrix's z row [0x28])
        float home[3]{}, homeYaw = 0;   // [0x3c] / [0x14] at the spawn
        float move[3]{};                // [0x18] the point to walk to (the path's next corner when navigating)
        float goal[3]{};                // (the move target before the path)
        float arrive = 1;               // [0x34] the arrival radius
        bool moving = false;            // [0x4c] bit 2
        bool navigating = false;        // [0x4c] bit 4
        float faceDir[3]{0, 0, 1};      // [0x30] the facing it turns to
        float noise[3]{};               // [0x3c] the investigation's centre (a sound, the target's last place)
        int searchCount = 0;            // [0x72]
        Player* target = nullptr;       // [0x40]
        float targetDist = 1e9f;        // [0x48]
        float toTarget[3]{0, 0, 1};     // [0x44]
        bool alerted = false;           // [0x4c] bit 0
        bool turretKind = false;        // [0x1d1] bit 1 (Turret)
        float health = 100;             // the entity's [+0x15c] (max [+0x158])
        bool hit = false, hitByPlayer = false;   // [0x131] bits 7 / 3: a hit to handle this frame
        // (FUN_00031e58) the hit's ReactType ([0x4a]); [0x60] a sneak attack's hit (the attack's Type sneak);
        // [0x74] bit 5 knocked down (-> Stunned), bit 3 confused, bit 7 the sneak attack's follow-up; [0x1d1] bit 6 a
        // projectile's hit, bit 7 the B reaction (the generator's draw); [0x131] bit 4: no hits (a counter, until the
        // next state); [0x6a] the shrink's timer; [0x69] the fall's timer; [0x12] the held effect director
        uint32_t reactType = 0;
        bool sneakHit = false, knockStun = false, confused = false, sneakFollow = false, taunt = false, projectileHit = false, hitB = false,
             counterImmune = false, lampOn = true, killed = false;
        float shrink = 0;
        void* effect = nullptr;
        // (vf a4) Follow's entity and distance ([0x4e], [0x50]: 5 at the setup, the script's Value when
        // positive); the scripted Turn's root rotation scale (entity +0xf0: |Value| / 120; -1 none) and its clip time
        int follow = -1;
        float followDist = 5;
        float followLast[3]{};
        float turnScale = -1, turnClipTime = 0;
        uint32_t hitBy = 0;             // (the attack id that hit him last: the colliders hit once per attack)
        float hitFrom[3]{};
        bool reactionMotion = false;
        bool noGravity = false;         // RSetGravity Value 0 (FUN_003957dc: the entity's +0xb8 bit 0x4000)
        float turretTimer = 0;          // [0x66]
        float attackTimer = 0;          // [0x67] (the patrol's idle timer too)
        float costumeTimer = 0;         // [0x68]
        float frustration = 0;          // [0x6e] no combat slot
        float panic = 0;                // [0x6b]
        float invulnerable = 0;         // [0x6c]
        int pathNode = -1;              // [0x38]
        bool pingBack = false;          // [0x4c] bit 1
        int slot = -1;                  // [0x49] the combat slot
        std::string anim;               // [8] the clip asked for last
        std::string idleAnim;           // [0x61]
        std::string moveAnim = "Walk";  // [0x62]
        bool clipDone = false, stateDone = false;   // (the clip ended; [0x131] bit 2)
        bool clipLoops = false;
        float turnRate = 360;           // RSetMaxRotationRate (degrees / s)
        float speed = 0;                // the clip's root motion speed
        NavPath path;                   // [0x35] the bfx navigator
        // RStartMeleeAttack .. REndMeleeAttack (the AI manager's records, FUN_0001b8c0, +0xe94, up to 16): a sphere at
        // the bone's matrix times (XOffset, YOffset, ZOffset), its Radius, Damage and ReactType, made for the AI's
        // target only (FUN_0039724c); swept from its last centre (+0x20) each frame and gone once it hits
        // (FUN_000193c0); REndMeleeAttack with an AttachBoneName ends that bone's (FUN_0001bcf4), without one all;
        // a new state ends all (FUN_000149e0)
        struct Melee {
            std::string bone;
            float off[3]{};
            float radius = 1, damage = 10;
            Player::DamageType type = Player::DamageType::Impact;
            Player* target = nullptr;   // (+4)
            float centre[3]{};          // (+0x20: the centre last frame)
        };
        std::vector<Melee> melees;
        bool picked = false, dead = false;
        // a player's takedown holds him (FUN_0013d618 sets his matrix: no movement of his own); his
        // EntityComp.Physics body (FUN_00261fe0's proxy on the enemy layer 9, keyframed to his matrix) and whether it
        // is on (FUN_00260c14)
        int heldBy = -1;
        bphys::BodyId body = bphys::kNoBody;
        bool bodyOn = true;
        float deadTime = 0;
        float interactTime = 0;         // [0x6d] since the last patrol interaction
        bool distress = false;          // [0x181] a distress call heard
        float lastClipTime = 0;         // (a looping clip's wrap: its end, FUN_0029879c)
        bool longChase = false;         // [0x1d1] bit 6: the path may be 500 m, else 50 (vf f0)
        // (a jump link: [0x1c] the landing; the flight, the state it resumes after the landing)
        float jumpFrom[3]{}, jumpTo[3]{}, jumpT = 0, jumpDur = 0;
        float jumpScale[3]{1, 1, 1};   // (entity +0xe0: the jump clip's root motion scaled per axis, FUN_00734ea0)
        float jumpYaw = 0, fallSpeed = 0;
        bool jumping = false;
        int jumpResume = 0;
        // a ScriptedPath AI (vtable 0xb0e870): its setting ([0x4d]), vision on ([0x13e]: messages 0xc2b9c8b0 /
        // 0x60adfb2b), heard while investigating ([0x13d]), the root motion's scale while following (entity +0xe0)
        ScriptedPathSetting sp;
        bool spVision = true, spHeard = false, spDone = false;
        float followScale = 1;
    };
    // the AI manager's shared state (DAT_00f557f0): the time since a guard saw the player ([+0x2c]), where he was last
    // seen ([+0x30]), the attack token's cooldown ([+0x44], AI.AttackFrequency), the eight combat slots ([+0x50])
    struct Slot {
        int owner = -1;   // the guard's entity
        float pos[3]{};
        bool valid = false;
    };
    float m_lostTime = 1e9f, m_lastSeen[3]{}, m_attackCool = 0;
    std::map<const Player*, float> m_visionBlock;   // the manager's +0x28 per player
    float m_chaseVO = -1;   // [+0x48] the chase VO's timer (FUN_0001be50: below 0 it fires and restarts at AI.ChaseVOFrequency)
    bool m_seenThisFrame = false;
    // (the local split screen; not in the original, which tracks the first player only) the other players' own
    // last-seen point and time since seen, kept by the same rules as the manager's +0x2c / +0x30
    struct Sighting {
        float pos[3]{};
        float lost = 1e9f;
        bool seen = false;
    };
    std::map<const Player*, Sighting> m_sightOther;
    void sighted(const Player& p);                  // a guard sees the player this frame
    const float* lastSeen(const Player* p) const;   // the manager's +0x30 (the player's own for the others)
    float lostTime(const Player* p) const;          // the manager's +0x2c (the player's own for the others)
    void unalert(Guard& g);                         // FUN_0002ec04
    void bombAttached(Guard& g);                    // FUN_00031008's "BombAttached" (0xf0ddde46)
    // the player's place on the navigation graph (DAT_00f557ec, FUN_000104c8 each frame): on the graph when the graph's
    // nearest point is less than 1 m across and -1..0.5 m in height from his feet; the flag follows after 1 s of the
    // other answer; while on it, his last place on the graph (+0xc, +0x14 the flag, +0x18 the timer)
    struct PlayerOnGraph {
        float at[3]{};
        bool valid = false, on = false;
        float timer = 0;
    } m_playerNav;
    void trackPlayerNav(float dt);
    Slot m_slots[8];

    // the Enemy AI's methods (the original's)
    void setState(Guard& g, int s);                 // vf dc
    void enter(Guard& g);                           // vf e0
    void stateDone(Guard& g);                       // vf d4
    void updateState(Guard& g, float dt);           // vf e4
    bool damage(Guard& g);                          // vf d8
    bool moveReaction(Guard& g, const world::Entity& e);
    void perceive(Guard& g, float dt);              // vf 118
    void setTarget(Guard& g, Player* p);            // vf 11c
    void alert(Guard& g, Player* p);                // (the alert block shared by the perception / damage / distress)
    void alertMessage(const Guard& g);              // FUN_00464fa8 -> FUN_00482d34: the game's alert message
    void callForHelp(const Guard& g);               // FUN_00035d44 (the message 0x752ca457 to "Enemies")
    void loseTarget(Guard& g);                      // vf ac (FUN_000329a8)
    void pickAttack(Guard& g);                      // (states 3 / 20 / 21's enter: the attack by range)
    void searchPoint(Guard& g);                     // FUN_00030ce0
    void nextPathPoint(Guard& g);                   // FUN_0001574c
    void advancePath(Guard& g);                     // (FUN_0001574c after the point's vf 108: the next point)
    void startMove(Guard& g);                       // FUN_00014da8
    void setGoal(Guard& g, const float p[3]);       // FUN_00015944 (the path's next point when navigating)
    bool arrived(const Guard& g) const;             // FUN_00012d60
    bool canSee(Guard& g);                          // FUN_000164d4 (the target in sight: the line test)
    bool attackToken(Guard& g);                     // FUN_00033568
    bool attackInReach(Guard& g);                   // FUN_00034444
    void updateSlots(Guard& g, float dt);           // the frame's combat slot (FUN_0002f9c0)
    void releaseSlot(Guard& g);                     // (FUN_0002ec04's slot part)
    void patrolInteract(Guard& g);                  // FUN_00039470 (two guards face each other and talk)
    void kill(Guard& g, const char* why);           // FUN_00030ad0
    // FUN_00031e58: a hit received (the damage message: msg+0xe >> 13 its kind (0 a thrown object, 1 an
    // attacker, 2 a point, 3 a direction, 4 a projectile), bit 12 from a player, +8 the ReactType); false: not taken
    enum class HitKind { Thrown = 0, Attacker = 1, Point = 2, Direction = 3, Projectile = 4 };
    bool receive(Guard& g, float damage, const float from[3], HitKind kind, uint32_t reactType, bool fromPlayer,
                 bool sneakAttack = false, bool knock = false);
    void effect(Guard& g, const char* name);        // FUN_00014004
    void holdEffect(Guard& g, const char* name);    // FUN_000143c8
    void endEffect(Guard& g, bool stop);
    void lifetime(const Guard& g, const char* state);   // FUN_000daec8
    void lamp(Guard& g, bool on);                   // the projector's vf 0x30
    void fall(Guard& g);                            // (Falling, 0x20, without a jump link)
    bool hasClip(const Guard& g, const std::string& clip) const;   // FUN_00298b44
    void play(Guard& g, const std::string& clip);   // FUN_00013f78
    void move(Guard& g, float dt);                  // vf 18 (the base's movement: the clip's speed toward [0x18])
    world::Mat4 placement(const Guard& g) const;   // (his matrix: FUN_000d7904's scale)
    bool lineClear(const float a[3], const float b[3]) const;   // FUN_000138b0
    bool eye(const Guard& g, float out[3]) const;   // the VisionAttachBone
    bool eyeAxis(const Guard& g, float out[3]) const;
    bool bone(int entity, const std::string& name, float out[3]) const;
    bool boneMatrixPoint(int entity, const std::string& name, const float local[3], float out[3]) const;
    void meleeCentre(const Guard& g, const Guard::Melee& m, float out[3]) const;
    void syncInventoryVisuals(Guard& g);
    float random(float lo, float hi);
    void trace(const Guard& g, const char* what);

    void updateBombs(float dt);
    void cancelBomb(int owner);
    Guard* behind(float maxDist);
    Player& nearest(Guard& g, Player& first);
    Guard* find(int entity);
    Host m_host;
    std::vector<Guard> m_guards;
    // (game/scriptedpath.cpp) the ScriptedPath AIs: apart from the guards (none of the guards' combat, pockets,
    // takedowns, slots or radar), on the base's movement and clips
    std::vector<Guard> m_scripted;
    Guard* findScripted(int entity);
    void updateScripted(float dt, bool control);
    void spSetState(Guard& g, int s);         // vf dc: exit FUN_0003de48, enter FUN_0003d350
    void spStateDone(Guard& g);               // vf d4 FUN_0003d0d8
    void spFollow(Guard& g);                  // vf e4 FUN_0003d7c8 (Follow's frame)
    void spPerceive(Guard& g);                // vf 118 FUN_0003c208
    void spPathPoint(Guard& g);               // FUN_0001574c with this AI's vf 108 FUN_0003ded8
    bool spScriptState(Guard& g, uint32_t state, const std::string& clip, int target, const float* targetPos);   // vf a4
    void spSoundAlert(Guard& g, const float at[3], bool always);   // vf 30 FUN_0003c990's audio messages
    struct QueuedAlert {
        float at[3];
        int type;
        bool always;
    };
    std::vector<QueuedAlert> m_alerts;   // (FUN_0048f92c's queue; delivered by deliverAlert)
    void deliverAlert(const QueuedAlert& a);
    // FUN_00268300 spawns the outgoing loot at the stationary reach's authored time.
    struct PendingLoot {
        int guard = -1;
        const Player* who = nullptr;
        std::string def;
        size_t pocket = 0;
        int count = 0;
        float wait = 0;
        float clipRest = 0;   // the clip's time left after the spawn (a scripted item is taken at its end)
    };
    std::vector<PendingLoot> m_pendingLoot;
    // Bentley's pickpocket (FUN_0013e6f8 with the wheelchair component): his arm reaching for a guard's pocket
    struct ArmPick {
        int guard = -1;
        Player* who = nullptr;
        int sub = 0;            // FUN_0013e6f8's substate
        float time = 0;         // the substate's time
        bool first = true, done = false;
    };
    std::vector<ArmPick> m_armPicks;
    std::map<int, bool> m_pocketArm;   // (PickpocketReady) arm 1 asked for, per player entity
    bool armPickpocket(Guard& g);
    void updateArmPicks(float dt);
    bool pocketAt(const Guard& g, float out[3]) const;
    std::vector<PathNode> m_paths;
    // the ground state's sneak record (the state data puVar32: [0] the flags, [1] the target, [2] the sticky
    // target), per player
    struct SneakRecord {
        int target = -1, sticky = -1;   // guard entities
        bool takedown = false;          // bit 17
        bool pocket = false;            // bit 18
        bool move = false;              // bit 29
    };
    std::map<const Player*, SneakRecord> m_sneak;
    // FUN_0013d618: a takedown (the player's state 4) and its substates: 0 the meeting (Sneak_Attack_Slam_Start,
    // both turned / moved over Move.Ground.Takedown.InterpTime until the guard is in SneakAttack), 1 the slam (the
    // guard at the meeting frame x Takedown.Offset; Sneak_Attack_Slam / CoinRipper), 2 the end; 5 / 6 the custom
    // takedown's director
    struct TakedownRun {
        Player* player = nullptr;
        int guard = -1, sub = 0;
        float t = 0;                       // the substate's time
        bool loud = false;                 // state data +0x6c bit 31 (Triangle with LoudTakedown)
        bool attached = false;             // SneakAttackAttach: the guard on the player's Crook
        float startYaw = 0, meetYaw = 0;   // [0..3] / [0x10..0x13] (the turns about the vertical)
        float meet[3]{};                   // [0x14] the meeting frame's place (the player's)
        float guardStart[3]{}, guardStartYaw = 0;   // [8..14]
        std::string director;              // [0x19] the custom takedown's director
        bool fresh = true;                 // the substate's first frame
    };
    std::vector<TakedownRun> m_takedowns;
    void beginTakedown(Player& p, Guard& g, bool loud);
    void updateTakedowns(float dt);
    void endTakedown(const Player* p);
    void attachToCrook(TakedownRun& r, Guard& g);
    void setBody(Guard& g, bool on);
    void placeBody(Guard& g, const world::Mat4* at = nullptr);
    void removeBody(Guard& g);
    struct Projectile {
        int entity = -1;
        float pos[3]{}, vel[3]{};
        float life = 1, damage = 8, gravity = 0;
    };
    std::vector<Projectile> m_projectiles;
    struct Bomb {
        int entity = -1, owner = -1;
        bphys::BodyId body = bphys::kNoBody, surface = bphys::kNoBody;
        bphys::Transform attachment, lastPose;
        float radius = 0, fuse = -1, triggerTime = -1;
        unsigned type = 0;
        bool super = false;
        int guard = -1;              // (the pocket bomb) stuck to this guard, held at `onGuard` in his frame
        world::Mat4 onGuard;
        bool onGuardTold = false;    // (its lifetime sent "attach")
    };
    std::vector<Bomb> m_bombs;

    struct BombHand {
        enum Stage { RaisePlant, HoldPlant, Plant, RaiseAim, Aim, Throw, Recover };
        Stage stage = RaisePlant;
        int held = -1, arc = -1, indicator = -1;
        bool release = false, impact = false;
        bool armAsked = false;   // (the plant) arm 1 asked for (FUN_00254168)
        unsigned type = 0;
        float yaw = 0, pitch = 0, yawRate = 0, pitchRate = 0;
        float speed = 0, targetSpeed = 0;
        bphys::Vec3 origin, velocity;
    };
    std::map<int, BombHand> m_bombHands;
    std::map<int, float> m_bombTriggers;
    std::map<int, float> m_bombAimSpeeds;
    void updateBombAim(Player& p, BombHand& hand, const PlayerInput& in, float dt);
    void releaseBomb(Player& p, BombHand& hand, bool thrown);
    bool pocketBomb(Player& p, BombHand& hand);
    void countPocketBomb();
    void triggerBomb(Bomb& bomb);
    std::vector<std::string> m_broken;   // the level instances an attack broke (hidden)
    struct Breakable {
        std::string name, instance;
        float pos[3]{}, health = 0, maxHealth = 0;
        std::array<float, 5> thresholds{};
        std::array<float, 4> damageScales{};
        float impactSpeedMin = 0, impactDamageMax = 0;
        uint16_t requiredDamageTypes = 0;
        bool destroyOnCharacterImpact = false;
        bool playerImpact = false;   // h_88d0410d (def+0x12c bit 29): destroyed when a player character touches it
        // the Item's carry channel (FUN_001fc6e8 channel 4: none of the definition's flags
        // h_9eb9a73d / NoCarry / destroyOnCharacterImpact / h_88d0410d, no positive AngularDamping) and throw channel
        // (channel 2: none of h_9eb9a73d / h_1667c898); held: a dispenser holds it (the entity's flag 0x10000)
        bool carryable = false, throwTarget = false, held = false;
        float mass = 0, gravityScalar = 1;   // (the definition's Mass, GravityScalar)
        float throwBias = 1;                 // (h_bc97ef2b, def+0x114: the throw channel's score scale)
        int states = 0, damageState = 0;
        bool broken = false, noDestroy = false, noTarget = false, countHits = false;
        std::array<uint32_t, 4> hitBy{};
    };
    std::vector<Breakable> m_breakables;
    void applyPropDamage(Breakable& prop, float damage);
    int hit(const std::function<bool(const float p[3], float r)>& inside, const float from[3], float damage, PropDamage kind,
            uint32_t id, bool multi,
            const std::function<std::optional<bool>(uint32_t)>& propHit,
            const Player::HitVolume* volume = nullptr, size_t seat = 0);
    // (game/carry.cpp) a Murray's carry state machine (states 0xb / 0xc / 0xe and the carrying
    // ground state): one per player (each Murray of the local split screen carries his own)
    struct CarryState {
        enum Phase { Stomp, Arc, Finish, Held, ThrowStart, ThrowFinish, SlamStart, SlamFinish };
        Player* who = nullptr;
        Phase phase = Stomp;
        std::string instance;           // the item's breakable record (empty: the stomp found nothing)
        int entity = -1;
        float start[3]{};               // the arc's start (the item's place, state +0x40)
        float qStart[4]{0, 0, 0, 1};    // its turn then (+0x00)
        float qTarget[4]{0, 0, 0, 1};   // Carry.TargetRotation in Murray's frame (+0x20)
        float offset[3]{};              // its centre over the hands + Carry.TargetOffset, in Murray's frame (+0x30)
        float mass = 1;
        bool attached = false, setDown = false, released = false;
        int hurts = -1;                 // (his hits when it started: a new one drops the item)
        float vel[3]{};                 // the throw's launch velocity (+0x20 of the throw state)
        int target = -1;                // the throw's target guard entity (-1: none)
        std::string targetInstance;
    };
    std::vector<CarryState> m_carry;
    const CarryState* carryOf(const Player* p) const {
        for (const CarryState& c : m_carry)
            if (c.who == p && !c.instance.empty() && c.phase != CarryState::Stomp) return &c;
        return nullptr;
    }
    // a thrown / slammed / dropped item flying on its own rigid body until it breaks or rests
    struct Flying {
        std::string instance;
        int entity = -1;
        bphys::BodyId body = bphys::kNoBody;
        float mass = 1, age = 0, lifetime = -1, rest = 0;
        float prevVel[3]{};
        const Player* thrower = nullptr;
        std::vector<int> hitGuards;
    };
    std::vector<Flying> m_flying;
    std::map<std::string, std::array<float, 6>> m_proxyOf;   // a guard definition's proxy Size, Offset
    const std::array<float, 6>& guardProxy(const Guard& g);
    struct Dispenser {
        int entity = -1, item = -1;
        std::string itemDef, bone, itemInstance;
        float delay = 3, time = 0;
        bool keepAttached = false, detachOnRelease = true;
        int state = 0;                  // machine 0: 0 idle, 1 dispensing (FUN_001acaa8)
        int sub = 0;
    };
    std::vector<Dispenser> m_dispensers;
    Breakable* breakable(const std::string& instance);
    void readCarry(Breakable& b, const ape::XmbNode& def) const;
    void forgetCarry(const Player* p);
    void updateCarry(float dt);
    void updateFlying(float dt);
    void updateDispensers(float dt);
    void carryContacts(const bphys::ContactEvent& contact);
    void releaseCarry(CarryState& c, const float vel[3], const float spin[3], float lifetime);
    void dropCarry(CarryState& c);
    bool carryTargetPose(const CarryState& c, float t, world::Mat4* out) const;
    uint32_t m_seed = 0x2545f491u;
};

}  // namespace cane::sly4
