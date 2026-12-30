#pragma once
#include "npc.h"

namespace sly::boss {
// Descending, inclusive HP thresholds. First row must start at 100.
struct Phase {
    unsigned atHealth;
    npc::Behavior behavior;
    float pause = 0;
};
struct Fight {
    npc::Agent agent{};
    unsigned phase = 0;
    bool changed = false;
};

// A phase change cancels any attack that has not been submitted. Damage already
// sent to the game is polled first. Skipped thresholds enter the final row once.
template<class Host, unsigned N>
int update(Host& host, Fight& fight, const Phase (&phases)[N], const npc::Orders& order, float seconds) {
    namespace d = npc::detail;
    static_assert(N >= 1 && N <= 100);
    fight.changed = false;
    if (phases[0].atHealth != 100 || fight.phase >= N) return d::invalid;
    for (unsigned i = 0; i < N; ++i) {
        const auto& row = phases[i];
        if (!row.atHealth || (i && row.atHealth >= phases[i-1].atHealth) ||
            !(row.pause >= 0 && row.pause <= 60) || !d::valid(row.behavior)) return d::invalid;
    }
    auto& agent = fight.agent;
    if (const int rc = d::begin(host, agent, order, seconds); rc != d::ok) return rc;
    unsigned next = fight.phase;
    while (next + 1 < N && agent.health <= phases[next + 1].atHealth) ++next;
    const auto& row = phases[next];
    if (next != fight.phase) {
        fight.phase = next;
        fight.changed = true;
        agent.state = npc::State::Transition;
        agent.timer = row.pause;
        agent.target = 0;
    }
    if (agent.state == npc::State::Transition) {
        if (!fight.changed) agent.timer -= seconds;
        if (agent.timer > 0) return d::ok;
        agent.state = npc::State::Idle;
    }
    return d::advance(host, agent, row.behavior, order, seconds);
}
#ifdef __wasm32__
template<unsigned N>
int update(Fight& fight, const Phase (&phases)[N], const npc::Orders& order, float seconds) {
    npc::detail::Guest host;
    return update(host, fight, phases, order, seconds);
}
#endif
}
