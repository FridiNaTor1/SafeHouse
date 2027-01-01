#pragma once
// An episode's collectibles in its levels (M7): the Sly masks (the episode's <h_0023feec SpawnerName> list:
// SentitySpawner_Mask_JP_1..10 spread over the episode's levels, ItemCollect "SlyMask": walked into) and the clue
// bottles (the hub's SSpawnerGroup_Bottle: SentitySpawner_Bottle01..30, Item "BottleBreakable": broken by an attack;
// the safe's code). The ones not collected yet are spawned when the level starts (the original checks each mask
// spawner against the profile, FUN_002e6b8c); collecting one goes into the save (game/progress.h) and shows its HUD
// counter (MaskCounter / BottleCounter: the episode's count over its total).
#include <array>
#include <functional>
#include <string>
#include <vector>

#include "player.h"

namespace world { class World; }

namespace cane::sly4 {

class LootLibrary;
class NavGraph;

class Collectibles {
public:
    struct Host {
        world::World* world = nullptr;
        Player* collision = nullptr;
        const Tuning* tuning = nullptr;
        const LootLibrary* loot = nullptr;
        const NavGraph* nav = nullptr;
        std::function<int(const std::string& spawner)> spawn;   // the spawner's entity (-1: none)
        // the spawner's last object now (-1: none), without enabling it; the spawner stopped without its despawn
        // (FUN_00455f54(0)); an item entity removed (its body and the entity)
        std::function<int(const std::string& spawner)> spawned;
        std::function<void(const std::string& spawner)> spawnerOff;
        std::function<void(int entity)> remove;
        // FUN_00200d98 state 8 waits for no cutscene (GameApp +0x128214 == 0): true while one runs (the collect
        // card, a cinematic, a box); the hideout message box (FUN_00489a80: message, buttons)
        std::function<bool()> busy;
        std::function<void(const std::string& msg, const std::string& buttons)> messageBox;
        std::function<void(const std::string&)> trace;
        bool treasures = false;   // the hub between the jobs: the treasures are there to steal
        // (P1) a dynamic item's award: CollectType "monetary" -> coins (CollectValue), else the goals' "collect" event
        std::function<void(int)> coins;
        std::function<void(const Player*, int)> heal;
        std::function<void(const std::string& def)> collected;
        // the player's bone in the world (an item's ApproachPart: Spine_2); false: no player
        std::function<bool(const Player* who, const std::string& bone, float out[3])> playerBone;
        // (P1) an item's collect script (h_efe5dfe7: Collect_GrabSkylightKey -> Common_Collect_Item, the show-to-camera)
        // with the original's bindings (FUN_001fff58: Player, Pickpocketee, Item; MonetaryValue for a monetary one)
        std::function<void(const std::string& script, const Player* who, int item, int pickpocketee, int monetaryValue)> collectScript;
        std::function<void()> firstMask;   // (FUN_002e58c8: the profile's first Sly mask: the Extras question)
        std::function<float()> unit;   // the game's generator ([0, 1]: the previous draw / 65535, then a step)
    };
    // the level (its registry name: "Japan Village") and the spawners it has
    void Start(Host host, const std::string& levelName, const std::vector<std::string>& spawnerNames);
    // the episode's clue-bottle counter (BottleCounter: the count / 30) as the job's HUD comes up, beside the coins
    // (RPCS3, Japan Rooftops at "Defeat El Jefe (Tower1)": "0" coins and "0/30" bottles for their DisplayTime)
    void ShowCounters();
    void Tick(float dt);
    // one frame: the player's position (a ready mask inside the safety distance)
    void Update(const float player[3]);
    // the treasures are Interact entities: the job's Interact list takes them (InteractTreasure); Circle on
    // the one it picked asks for the heist 
    std::vector<int> TreasureEntities() const;
    // the treasure heist (game/treasureheist.h): a treasure of the list by its entity (false: not one);
    // its item definition's time to bring it home (h_cf1529c8, item def +0x1b8; 0 when absent: no limit)
    bool IsTreasure(int entity) const;
    float TreasureTime(int entity) const;
    // taken onto the collector's back: out of the Interact list (its Interact component state 3, FUN_00266e6c)
    void TreasureCarried(int entity);
    // lost (FUN_00425ba8(1) -> the item's vf 0x160 with its own HealthMax): its lifetime "destroy", the entity removed
    // once that state is over; the spawner (IsKeepRespawn) brings it back after RespawnDelayTime and the new entity is
    // the treasure again
    void TreasureLost(int entity);
    // delivered (FUN_00425e54): the episode's treasure bit (FUN_002e66f4: progress::CollectTreasure, the Treasures
    // award), its spawner stopped, then the item's collect (FUN_001fff58: its lifetime "collect", the Collect_<Name>
    // script with MonetaryValue: Common_Collect_Item's show to the camera)
    bool DeliverTreasure(int entity, const Player* who);
    bool BreakBottle(int entity);
    // (P1) a pickpocket's loot: count dynamic ItemCollect entities of that definition (CoinDynamic ...) at a point; each
    // approaches the player and is collected there (FUN_00200d98's approach state)
    void SpawnDrops(const std::string& def, int count, const world::Mat4& at, const Player* who, int source = -1, float takeDelay = 0);
    void ThrowLoot(const world::Entity& source, ape::XmbNode action, const Player& collector, ape::Rng& rng);
    void ThrowDeathLoot(const world::Entity& source, const world::Mat4& from, int minimum, int maximum, const Player& collector,
                        ape::Rng& rng);
    void MoveCollector(const Player& leaving, const Player& remaining);
    size_t Drops() const { return m_drops.size(); }
    size_t Count() const { return m_items.size(); }
    // (the local split screen's shared bar, game/localcoop.h) the episode's clue bottles and masks found / in all; false:
    // no episode here
    bool Counts(int* bottles, int* bottlesTotal, int* masks, int* masksTotal) const;

    const std::string& Episode() const { return m_episode; }   // (the level's episode id, "" none)
private:
    void throwFrom(const world::Entity& source, const std::array<float, 3>& origin, int minimum, int maximum, ape::XmbNode action,
                   const Player& collector, ape::Rng& rng);
    struct Item {
        // Treasure: the episode's hideout treasures (<h_811b12af SpawnerName>: SEntitySpawner_DarumaStatue
        // ...; ItemCollect with an Interact component, h_d98b80dc 2.5 m: Circle takes it)
        enum Kind { Mask, Bottle, Treasure } kind = Mask;
        std::string spawner;
        int index = -1;    // a bottle's number - 1
        int entity = -1;
        bool taken = false;
        bool carried = false;   // on a collector's back
        bool lost = false;      // destroyed: waiting for its spawner's next object
        int lostEntity = -1;
        // delivered: its collect card runs (state 8), then the hideout message and the item killed
        bool delivered = false;
        bool deliveredByPlayer = false;
        bool safetyCollect = false;
        bool pending = false;
        float noCollectTime = 0.0f;
    };
    // a dynamic ItemCollect (the definition's approach: FUN_001fe170 reads it into +0x194..)
    struct Drop {
        int entity = -1;
        bphys::BodyId body = bphys::kNoBody;
        const Player* who = nullptr;   // the player it flies to (the latched collector, item +0x234)
        int source = -1;               // the pickpocketed character (item +0x1ac: Pickpocketee)
        std::string def, approachPart, collectScript;
        bool safeTreasure = false;   // h_4d058766 (the def's flag bit 26): a safe's treasure
        std::string ability;   // CollectType "ability": CollectValue names a player modifier (FUN_00483070)
        bool monetary = false, health = false, approaching = false, done = false, scaleOnApproach = false;
        bool disableApproach = false;
        float take = -1;   // direct collection when this runs out
        int value = 0;           // CollectValue
        float accel = 0;         // ApproachAccel (+0x194)
        float maxSpeed = 0;      // h_84b98ebb (+0x198)
        float interp = 1;        // h_a12fa1b9 (+0x19c)
        float damping = 0;       // h_506b0524 (+0x1a0): the direction's steering
        float lift = 0;          // h_149d1641 (+0x1a4): added to the start direction's y
        float rotMin[3]{}, rotMax[3]{};   // h_aabbf852 / h_aa4fc800 (degrees): the start direction's random turn
        float noCollect = 0;     // NoCollectTime
        float life = 0, lifeMax = 0;      // LifetimeMax
        float pos[3]{}, dir[3]{0, 1, 0};
        float step = 0, elapsed = 0;      // (+0x23c, +0x238)
        float startDist2 = 0, completeDist2 = 1;   // (+0x240, +0x244)
    };
    struct ThrownLoot {
        std::string def;
        world::Mat4 at;
        bphys::Vec3 velocity, spin;
        const Player* collector = nullptr;
        float delay = 0, noCollect = 0, gravityScale = 1;
    };
    Drop* spawnDrop(const std::string& def, const world::Mat4& at, const Player* who, int source, float takeDelay);
    void startApproach(Drop& d, const float anchor[3]);
    void updateDrops(float dt);
    void collectDrop(Drop& d, world::Entity& e);
    std::vector<Drop> m_drops;
    // collected safe treasures waiting for FUN_00200d98's state 8 (their entity ids): "OnSafeTreasureCollectedMsg"
    // to their lifetime once the game is free (SafeTreasureC_Lifetime's box $SAFE_MESSAGE_MAGNET)
    std::vector<std::pair<int, int>> m_safeMessages;   // (entity, frames waited)
    std::vector<ThrownLoot> m_thrownLoot;
    float m_initialCollectDist = 3.0f;
    float m_minApproachScale = 0.6f;
    bool m_forceApproach = true;
    float m_healthDropDelay = 0;
    void collect(Item& it);
    void readCollect(const world::Entity& e, Drop& d) const;   // the definition's CollectValue / CollectType / script
    void showCounter(bool mask, int count, int total);
    Host m_host;
    float m_safetyDistSquared = 0.0f;
    std::string m_episode;
    std::vector<Item> m_items;
};

}  // namespace cane::sly4
