#pragma once

#include "player.h"

#include <array>
#include <cstdint>
#include <map>

namespace cane::sly4 {

// DmgSwitch's lifetime phases and its pending hit (FUN_001bfa50).
class DamageSwitches {
public:
    enum class Damage { Melee, Projectile };
    bool Hit(world::World& world, const Player& collision, const Player::HitVolume& hit, Damage type, size_t seat);
    void Update(world::World& world, float dt);

private:
    enum Phase { Spawn, OffIdle, RampUp, OnStart, OnIdle, OnEnd, RampDown, PhaseCount };
    struct Switch {
        std::array<float, PhaseCount> duration{};
        std::array<uint32_t, 4> lastAttack{};
        float activationTime = -1.0f;
        float remaining = 0.0f;
        float time = 0.0f;
        Phase phase = Spawn;
        bool on = false;
        bool lockOnSwitch = false;
        bool acceptDuringCycle = false;
        bool pending = false;
        bool cycling = false;
        bool locked = false;
    };
    static Switch Read(const world::World& world, const world::EntityDef& def);
    static void Enter(Switch& sw, ape::Director& lifetime, Phase phase);
    std::map<int, Switch> m_switches;
};

}  // namespace cane::sly4
