#pragma once
// The treasure heist: the original's Microgame_ReturnTreasure, the object GameApp +0x12847c (0xb0 bytes, made
// by FUN_00491730 for a level whose registry entry has +0x15c4 bit 27: the episode hubs; FUN_00424d78 / FUN_00424f24).
//  - the take: the treasure's Interact (an ItemCollect with h_3c3c51d9 = 1, +0x1c4 bit 27; FUN_00201ea4 = its vf 0xf8)
//    asks "$STR_TREASURE_OBJECTIVE" in the Yes / No box (FUN_00489a80) when no job runs; Yes runs FUN_002025b0: the
//    heist starts (FUN_00424fb8) with the item definition's h_cf1529c8 (+0x1b8, LuckyNeco 15 s) as its time and the
//    collector character definition's carry place (+0x5f0 bone, +0x600 offset, +0x610 turn in radians; RPCS3 h1)
//  - the start (FUN_00424fb8): the MGReturnTreasure_Lifetime director (Scripts\Props\Treasures\Director.xmb, made once
//    by FUN_00424d78) gets Treasure / TreasureCollector and "MoveToBackStart"; the item's lifetime
//    "treasureCollectStart" (0xded3f9a7: the sparkle and the wiggle stop), its Interact off (+0x7c bit 21, state 3), its
//    body out of the world (vf 0x5c), item state 10; it hangs on the collector's bone: a cubic Bezier from where it was
//    (in the bone's frame) over its place lifted by Microgame.ReturnTreasure.PosMoveYOffset (2) to the carry place,
//    eased 0.5 - 0.5 cos(pi t) over PosInterpTime (1.5 s), its turn lerped (FUN_00425f18); then "MoveToBackEnd" and its
//    scale eased to the end scale over ScaleInterpTime (1.5 s, FUN_00426380 phase 1, FUN_000d7904)
//  - the Timer HUD: "%2.2f" of the time left, shown with display time -1; at or under CountDownStartTime (10 s) each
//    new whole second shows it again (FUN_00363890 on a shown HUD: its lifetime's onUpdate, Timer_Lifetime's .Scroll)
//  - lost (FUN_00425ba8(1)): the time out, or the collector hurt (FUN_001275b8 -> FUN_0047bc88 -> FUN_0042681c: any
//    damage taken by that player), or every root goal done (FUN_002e4750): "OnTreasureKill", the item takes damage of
//    its own +0x158 (vf 0x160: destroyed; its spawner, IsKeepRespawn, brings it back after RespawnDelayTime), the Timer
//    and the Ticker go, the Tip "$STR_TREASURE_LOST" for 3 s (FUN_0036735c)
//  - delivered (the action h_27d06d5b, TriggerTreasure_Lifetime's onEnter -> FUN_000817d4 -> FUN_00425e54):
//    "OnTreasureSuccess" (the collector put at Spawn_TreasureEnd), the episode's treasure bit and the spawner off
//    (FUN_002e66f4), the item's pending collect (+0x250 bit 30 -> FUN_001fff58: its Collect_<Name> script); the end
//    without the Tip (FUN_00425ba8(0))
//  - paused (FUN_004269e4, while the binocucom or the safe is up): no time runs, the Timer hidden, the item hidden
// The treasure's item record (which spawner, taken, the respawn) stays in Collectibles; this is the run itself.
#include <functional>
#include <string>

#include "agl/agl.h"

namespace world { class World; struct Entity; }
namespace ape { class DirectorRuntime; class Director; }

namespace cane::sly4 {

class Player;
class Tuning;

class TreasureHeist {
public:
    struct Host {
        world::World* world = nullptr;
        ape::DirectorRuntime* directors = nullptr;
        const Tuning* tuning = nullptr;
        std::function<void(const std::string&)> trace;
        // the item lost (vf 0x160 with its own HealthMax: destroyed, the spawner brings it back)
        std::function<void(int treasure)> destroy;
        // the item delivered (FUN_002e66f4 and the pending collect, FUN_001fff58)
        std::function<void(int treasure, const Player* collector)> deliver;
    };
    // the level's start (FUN_00424d78: the object and its director); a level without the director has no heist
    void Start(Host host);
    void Stop();   // (FUN_00425ba8(0) + FUN_00424f24: the level's end)
    bool Active() const { return m_active; }
    int Treasure() const { return m_active ? m_treasure : -1; }
    const Player* Collector() const { return m_active ? m_collector : nullptr; }
    // the collector's carry place (FUN_002025b0: its character definition's +0x5f0 bone (0: the entity's own frame),
    // +0x600 offset, +0x610 turn in radians; the end scale is the static vector at 0x10549d0, the same for every
    // collector: (0.4, 0.4, 0.4) in RPCS3 build/ref/h1, filled at startup (bss), its writer not found)
    struct Carry {
        std::string bone;
        float offset[3]{0, 0, 0}, rot[3]{0, 0, 0}, scale[3]{0.4f, 0.4f, 0.4f};
    };
    // FUN_002025b0 -> FUN_00424fb8: the collector (a player and its entity) takes the treasure entity; lifetime: the
    // item definition's h_cf1529c8 (<= 0: no time limit, no Timer)
    bool Begin(Player& collector, int collectorEntity, int treasure, float lifetime, const Carry& carry);
    // FUN_00426380 (the game's frame, not under a menu / box / freeze) and the hanging place (FUN_0042685c)
    void Update(float dt);
    void Hurt(const Player& who);   // FUN_0042681c: the collector took damage -> lost
    void Lose();                    // FUN_00489f5c(1): lost (the Tip)
    bool Deliver();                 // FUN_00489ecc -> FUN_00425e54 (false: no heist)
    void Pause(bool paused);        // FUN_004269e4
    bool Paused() const { return m_paused; }

private:
    void end(bool lost);   // FUN_00425ba8
    void pose();           // FUN_00425f18 -> the attachment's local transform
    void message(const char* state);
    void timerText(bool show, bool trigger);
    float tune(const char* key, float def) const;

    Host m_host;
    ape::Director* m_script = nullptr;   // MGReturnTreasure_Lifetime (+0x9c)
    bool m_active = false, m_paused = false;   // (+0xa4 bits 31 / 30)
    Player* m_collector = nullptr;       // (+0x84)
    int m_collectorEntity = -1;
    int m_treasure = -1;                 // (+0x88)
    int m_phase = 0;                     // (+0xa0: 0 moving to the back, 1 scaling, 2 carried)
    float m_lifetime = 0, m_left = 0, m_time = 0;   // (+0x8c, +0x90, +0x94)
    int m_hurts = 0;                     // the collector's hits when it began (Player::Hurts)
    std::string m_bone;                  // (+0x80: the carry bone; empty: the entity's own frame)
    // (+0x00 .. +0x30) the Bezier's points, (+0x40 / +0x50) the turns, (+0x60 / +0x70) the scales, in the bone's frame
    float m_p[4][3]{}, m_q0[4]{0, 0, 0, 1}, m_q1[4]{0, 0, 0, 1}, m_s0[3]{1, 1, 1}, m_s1[3]{1, 1, 1};
    float m_scale[3]{1, 1, 1};           // the item's scale now (FUN_000d7904)
};

}  // namespace cane::sly4
