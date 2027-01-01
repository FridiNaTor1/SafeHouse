#include "damageswitch.h"

#include "director.h"
#include "world/world.h"

#include <algorithm>
#include <utility>

namespace cane::sly4 {
namespace {
constexpr uint32_t kDmgSwitch = ape::HashName("DmgSwitch");

template<class Reader>
void readAttribute(const world::World& world, const world::EntityDef* def, Reader reader) {
    for (int depth = 0; depth < 16 && def && def->node; ++depth) {
        if (reader(def->node)) return;
        const char* parent = def->node.GetString("FROM");
        def = parent && *parent ? world.Def(parent) : nullptr;
    }
}
}

DamageSwitches::Switch DamageSwitches::Read(const world::World& world, const world::EntityDef& def) {
    Switch sw;
    // FUN_001ad1f8 reads each state's duration. The omitted phases have negative durations.
    constexpr std::array<uint32_t, PhaseCount> durationKeys{
        0xd5f932f0u, 0xeabe8e36u, 0x800acf3au, 0xf9217a56u, 0x7ba17740u, 0xa9262fcfu, 0xa88c3581u,
    };
    for (size_t i = 0; i < durationKeys.size(); ++i)
        readAttribute(world, &def, [&](ape::XmbNode n) { return n.GetFloat(durationKeys[i], &sw.duration[i], -1.0f); });
    readAttribute(world, &def, [&](ape::XmbNode n) {
        const char* initial = n.GetString("StartState");
        if (!initial) return false;
        sw.on = ape::HashName(initial) == ape::HashName("on");
        return true;
    });
    readAttribute(world, &def, [&](ape::XmbNode n) { return n.GetFloat(0xa6710c18u, &sw.activationTime, -1.0f); });
    readAttribute(world, &def, [&](ape::XmbNode n) { return n.GetBool(0xd28465e5u, &sw.lockOnSwitch, false); });
    readAttribute(world, &def, [&](ape::XmbNode n) { return n.GetBool(0xf0169515u, &sw.acceptDuringCycle, false); });
    return sw;
}

void DamageSwitches::Enter(Switch& sw, ape::Director& lifetime, Phase phase) {
    sw.phase = phase;
    sw.time = 0;
    const char* name = nullptr;
    switch (phase) {
    case OffIdle:
        name = sw.on ? "offIdle_switchOn" : "offIdle_switchOff";
        break;
    case RampUp:
        name = "rampUp";
        break;
    case OnStart:
        name = "onStart";
        break;
    case OnIdle:
        name = sw.on ? "onIdle_switchOn" : "onIdle_switchOff";
        break;
    case OnEnd:
        name = "onEnd";
        break;
    case RampDown:
        name = "rampDown";
        break;
    default:
        return;
    }
    // FUN_001c0010 selects switch-qualified idle states, and resolves the other phases in the lifetime's state table.
    const uint32_t state = ape::HashName(name);
    for (ape::XmbNode n = lifetime.def.FirstChild("state"); n; n = n.NextSibling("state")) {
        const char* authored = n.GetString("Name");
        if (!authored || ape::HashName(authored) != state) continue;
        lifetime.ChangeState(authored);
        break;
    }
}

bool DamageSwitches::Hit(world::World& world, const Player& collision, const Player::HitVolume& hit, Damage type, size_t seat) {
    bool touched = false;
    for (auto& [id, sw] : m_switches) {
        const world::Entity* e = world.Get(id);
        if (!e || sw.locked || (hit.id && !hit.multiHit && sw.lastAttack[seat] == hit.id)) continue;
        if (!sw.acceptDuringCycle && (sw.cycling || (sw.activationTime > 0 && sw.phase != OffIdle))) continue;
        const uint32_t key = type == Damage::Melee ? ape::HashName("MeleeDamageScalar") : 0x86d97bf8u;
        float scale = 1.0f;
        readAttribute(world, e->def, [&](ape::XmbNode n) { return n.GetFloat(key, &scale, 1.0f); });
        // The direct attack callbacks require an eligible attacker and a positive definition scalar.
        if (scale <= 0 || !collision.HitColParts(e->name, hit)) continue;
        sw.lastAttack[seat] = hit.id;
        sw.pending = true;
        touched = true;
    }
    return touched;
}

void DamageSwitches::Update(world::World& world, float dt) {
    for (const auto& e : world.Entities())
        if (e->def && e->def->node.NameHash() == kDmgSwitch && e->lifetime && !m_switches.contains(e->id))
            m_switches.emplace(e->id, Read(world, *e->def));
    std::erase_if(m_switches, [&](const auto& entry) { return world.Get(entry.first) == nullptr; });
    for (auto& [id, sw] : m_switches) {
        world::Entity* e = world.Get(id);
        if (!e || !e->lifetime || e->lifetime->ended) continue;
        ape::Director& lifetime = *e->lifetime;
        sw.time += dt;
        while (sw.time >= sw.duration[sw.phase]) {
            if (sw.phase == OffIdle && !sw.cycling) break;
            if (sw.phase == OnIdle && sw.remaining > 0) break;
            if (sw.phase == OnIdle && sw.activationTime >= 0) sw.on = false;
            // FUN_001bfee0 clears the hit latch on entry to OnEnd.
            if (sw.phase == OnIdle) sw.cycling = false;
            Enter(sw, lifetime, sw.phase == RampDown ? OffIdle : Phase(sw.phase + 1));
        }
        if (std::exchange(sw.pending, false) && !sw.locked) {
            // FUN_001bf8e8 restarts the timed switch at OffIdle. A negative timer instead toggles the latch.
            if (sw.activationTime >= 0) {
                sw.on = true;
                sw.remaining = sw.activationTime;
                Enter(sw, lifetime, OffIdle);
            } else {
                sw.on = !sw.on;
            }
            sw.locked = sw.lockOnSwitch;
            sw.cycling = true;
        }
        if (sw.remaining > 0) sw.remaining -= dt;
    }
}

}  // namespace cane::sly4
