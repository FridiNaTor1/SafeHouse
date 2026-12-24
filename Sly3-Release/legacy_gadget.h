#pragma once
#include <algorithm>
#include <cstdint>

// Alpha definitions have no module to drive the resource and velocity updates.
// Only use these equations for the data-only compatibility path.
namespace sly3::legacy {
template<class State, class Slots, class Actor, class Def>
void updateResource(State& state, const Slots& ab, int id, const Actor* pa, const Def* def, float dt)
{
    if (ab.activeGadget == id)
    {
        state.fuel = std::max(0.0f, state.fuel - def->fuelPerSecond * dt);
        state.heat = std::min(100.0f, state.heat + def->heatPerSecond * dt);
        state.overheated = state.heat >= 100.0f;
    }
    else
    {
        if (pa->pxpFloor) state.fuel = std::min(def->fuelCapacity, state.fuel + def->fuelRecoveryPerSecond * dt);
        state.heat = std::max(0.0f, state.heat - def->heatRecoveryPerSecond * dt);
        if (state.heat <= 25.0f) state.overheated = false;
    }
}

template<class Velocity, class Def>
void applyMotion(Velocity& velocity, const Def* def, float gravity, float dt)
{
    velocity.z = std::min(def->maxRiseSpeed, velocity.z + (gravity + def->liftAcceleration) * dt);
}

struct DefaultTrail {
    uint32_t colors[3] = {0xff284a40, 0xff4488c0, 0xb0e9fff0};
    float lifeSeconds = .26f, startSize = 4, growth = 9, stretch = .22f;
    float forwardSpeed = -95, spreadSpeed = 16, verticalSpeed = -235;
    float verticalAcceleration = -180, inheritVelocity = .2f;
};
}
