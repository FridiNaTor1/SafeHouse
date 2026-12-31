#pragma once

#include <cstdint>

struct LO;
namespace slyforge {
// Extra bits of the existing 36-byte entity snapshot. A guest sees the union
// of the native simulation steps in one update. No event invokes guest code.
struct PlayerEvents {
    static constexpr uint32_t Available = 8, WaterEnter = 16, Drown = 32, Hit = 64,
        Burn = 128, Respawn = 256, Jump = 512, Land = 1024, Death = 2048;
    static constexpr uint32_t Pulses = WaterEnter | Drown | Hit | Burn | Respawn | Jump | Land | Death;

    // OnAdd gives every activation a unique serial. Never retain an actor
    // pointer or let an old occupant, NPC or another player's hit through.
    bool active{};
    uint64_t activation{};
    uint32_t pulses{};

    void observe(uint64_t current, uint32_t bits) noexcept {
        if (!active || !current) return;
        if (activation != current) pulses = 0;
        activation = current;
        pulses |= bits & Pulses;
    }

    uint32_t flags(uint64_t current) const noexcept {
        if (!active || !current) return 0;
        return Available | (activation == current ? pulses : 0u);
    }

    PlayerEvents finish(bool advanced) noexcept {
        const auto snapshot = advanced ? *this : PlayerEvents{};
        *this = {};
        return snapshot;
    }
};

void observePlayerEvent(const LO* subject, uint32_t bits) noexcept;
} // namespace slyforge
