#pragma once
// The Roller entity class (h_906a55ea "Roller"; Japan's CrankA: the Dragon Gate's two rollers in Altitude Sickness,
// the Bridge's sword-gate roller): a drum the player runs on. Retail: the definition FUN_001b0120 / FUN_001afa78 (def
// +0x130 axis, +0x140 radius, the spin-up / spin-down / progress rate pairs +0x144..+0x158, the spin ColPart's index
// +0x174 byte, the flag bits 20..23), the instance record FUN_001b0398 (the progress to finish, its decay, the relock
// time, lock-on-finish, no-decay), the entity FUN_001af6a0 (vtable 0xb15d40, 0x1e0 bytes): FUN_001b0ac0 (vf 0x14) turns
// the drum from the players standing on it and accumulates the progress, FUN_001b0700 (vf 0x10) the lifetime's states
// (rollerInit, onRollerLocked / onRollerUnlocked) and the "rollerFinished" score, FUN_001b17f4 (vf 0xac) the LockRoller
// message.
#include "player.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace cane::sly4 {

class Rollers {
public:
    struct Host {
        world::World* world = nullptr;
        // the level's <instances> record of an entity (its overrides of the definition), null node: none
        std::function<ape::XmbNode(const std::string& entity)> instanceRecord;
        // the entity is enabled (the directors' h_a21a00c2 Entity enabled="0" turns it off: FUN_000e4720 / FUN_000e5000)
        std::function<bool(const std::string& entity)> enabled;
        // a score (FUN_00465414 type 0xf + FUN_00482d34: the goals' "rollerFinished" on the entity)
        std::function<void(const std::string& scoreType, const std::string& entity, const std::string& def)> score;
        std::function<void(const std::string& line)> trace;
    };
    void SetHost(Host h) { m_host = std::move(h); }
    // one frame (vf 0x14 then vf 0x10). collision: the Player that holds the ColPart bodies (player 1); riders: every
    // player (FUN_001b0ac0 walks the GameApp's players, [0xf65ca0] +0x1078 + i x 0x20c80)
    void Update(Player& collision, const std::vector<Player*>& riders, float dt);
    // FUN_001b17f4: the entity's message; true if a roller took it (LockRoller)
    bool Message(int entity, const std::string& message);
    void Clear() { m_rollers.clear(), m_checked.clear(); }

private:
    struct Roller {
        // definition (FUN_001afa78; the defaults are its locals)
        float axis[3]{0, 0, 1};
        float radius = 1;                         // +0x140 h_d62f9754
        float upRate = 6, upTime = 3.5f;          // +0x144 h_8a8e31be / +0x148 h_c73b5193 (the drum spinning up)
        float downRate = 2, downTime = 0.5f;      // +0x14c h_2bfe2edd / +0x150 h_53caf854 (spinning down)
        float progRate = 6, progTime = 3.5f;      // +0x154 h_6a4bc424 / +0x158 h_df300bed (the progress following)
        bool pushBack = true;                     // bit 20 h_66b71f2e: a slower rider is carried back along the drum
        bool spinBack = false;                    // bit 21 h_71c52c75: the drum turns back while the progress decays
        int spinIndex = -1;                       // +0x174 byte: h_f2d444a7 - 1, the ColPart that spins
        uint32_t spinPart = 0;                    // its PartName
        float maxSpeed = 0;                       // +0x1bc: that ColPart's maxAngularVelocity (rad/s)
        // instance (FUN_001b0398, the definition's values its defaults)
        float total = 18.849556f;                 // +0x1c4 h_26903f9c (degrees in the data)
        float decay = 0.08726646f;                // +0x1c8 h_c3017ff2 (degrees a second)
        float relock = 0;                         // +0x1d0 h_aa8c2237
        bool lockOnFinish = true;                 // +0x1d4 bit 31 h_4d97c801
        bool noDecay = false;                     // bit 30 h_3af62e9e
        // state
        int state = 0;                            // vf 0x20(0): 0 init, 1 rolling, 2 locked
        float angle = 0, speed = 0, progress = 0, relockTime = 0;
        float acc = 0;                            // (time not stepped yet: the steps are PS3 frames)
        bool input = false;                       // +0x1d4 bit 29: a rider drives it
        world::Mat4 rest;                         // the spin part's own place
        int part = -1;                            // that part's index in Entity::parts
        std::string name;                         // (the entity it was read from: an id reused by another is read again)
    };
    bool read(const world::Entity& e, Roller& r) const;
    void lifetimeState(world::Entity& e, const char* state) const;
    void step(world::Entity& e, Roller& r, float target, float input, float dt) const;
    Host m_host;
    std::map<int, Roller> m_rollers;
    std::map<int, bool> m_checked;   // (entities looked at)
};

}  // namespace cane::sly4
