// C++17 native test. Compile with -I../include. No game data required.
#include <sly/boss.h>
#include <cassert>
#include <cstdio>

using namespace sly;
using npc::State;

struct Host {
    scene::Pose poses[3]{}, next{};
    unsigned hp[3]{0, 100, 100};
    scene::Handle ticket = 0, owner = 0;
    unsigned amount = 0, submitted = 0;
    int commit = 0;
    bool wait = false;

    int pose(scene::Handle h, scene::Pose& p) {
        if (h >= 3 || !hp[h]) return -4;
        p = poses[h];
        return 0;
    }
    int health(scene::Handle h, damage::Health& value) {
        if (h >= 3 || !hp[h]) return -4;
        value = {hp[h], 0};
        return 0;
    }
    int queue(scene::Handle h, scene::Handle& t, unsigned damage) {
        if (ticket) return -9;
        if (h >= 3 || !hp[h]) return -4;
        owner = h;
        amount = damage;
        t = ticket = ++submitted;
        return 0;
    }
    int move(scene::Handle h, scene::Pose p, scene::Handle& t) {
        const int rc = queue(h, t, 0);
        if (!rc) next = p;
        return rc;
    }
    int strike(scene::Handle h, const npc::Attack& a, scene::Handle& t) {
        return queue(h, t, a.amount);
    }
    int poll(scene::Handle t, int& status) {
        if (!ticket || ticket != t) return -4;
        if (wait) return -5;
        status = commit;
        ticket = 0;
        if (status) return 0;
        if (!amount) poses[owner] = next;
        else hp[owner] = hp[owner] > amount ? hp[owner] - amount : 0;
        return 0;
    }
};

static constexpr npc::Behavior config{200, 400, 500, 60, {100, .25f, .5f, 20}};

static void escort() {
    Host host;
    npc::Agent agent{1};
    scene::Vector leader{100, 0, 50};
    npc::Orders command{0, &leader};
    for (int i = 0; i < 3; ++i) assert(!npc::update(host, agent, config, command, .1f));
    assert(agent.state == State::Idle && host.poses[1].position.x == 40);
    assert(host.poses[1].position.z == 0 && !host.ticket);
    host.poses[2].position.x = 210;
    command.threat = 2;
    assert(!npc::update(host, agent, config, command, .1f) && agent.state == State::Chase);
    host.poses[2].position.x = 650; // Leash measured from leader.
    assert(!npc::update(host, agent, config, command, .1f) && agent.target == 0);
    host.hp[2] = 0;
    leader.y = 500;
    assert(!npc::update(host, agent, config, command, .1f) && agent.state == State::Follow);
    assert(!npc::update(host, agent, config, {}, .1f) && agent.state == State::ReturnHome);
    const scene::Vector path[]{{0, 0, 0}, {-35, 0, 0}};
    for (int i = 0; i < 20; ++i) {
        assert(!npc::update(host, agent, config, {0, nullptr, path, 2}, .1f));
        if (agent.waypoint == 0 && host.poses[1].position.x == -35) return;
    }
    assert(false && "Patrol did not reach its second waypoint");
}

static void combat() {
    Host host;
    npc::Agent agent{1};
    host.poses[2].position.x = -60;
    const auto tick = [&]() { return npc::update(host, agent, config, {2}, .125f); };
    assert(!tick() && agent.state == State::Windup);
    host.wait = true;
    assert(tick() == -5 && host.submitted == 1 && !agent.hit);
    host.wait = false;
    assert(!tick() && host.poses[1].degrees.z == 180 && !host.ticket);
    host.poses[2].position.x = -160;
    assert(!tick() && agent.state == State::Chase && host.amount == 0);
    host.poses[2].position.x = -70;
    assert(!tick() && agent.state == State::Windup);
    assert(!tick() && !host.ticket);
    assert(!tick() && host.amount == 20 && !agent.hit && host.hp[2] == 100);
    host.commit = -11;
    assert(tick() == -11 && !agent.hit && host.hp[2] == 100);
    host.commit = 0;
    for (int i = 0; i < 8 && !agent.hit; ++i) assert(!tick());
    assert(agent.hit == 2 && host.hp[2] == 80 && agent.state == State::Recover);
    assert(!tick() && !agent.hit && !host.ticket && agent.state == State::Recover);
    host.hp[1] = 0;
    assert(tick() == -4 && agent.state == State::Gone && agent.health == 0);
}

static void phases() {
    Host host;
    boss::Fight fight{{1}};
    boss::Phase table[]{{100, config}, {60, config, .25f}, {25, config, .5f}};
    table[1].behavior.attack = {150, 0, .2f, 44};
    const auto tick = [&]() { return boss::update(host, fight, table, {2}, .125f); };
    assert(!tick() && fight.agent.state == State::Windup && !fight.changed);
    host.hp[1] = 60;
    assert(!tick() && fight.changed && fight.phase == 1 && !host.ticket);
    assert(!tick() && !fight.changed && fight.agent.state == State::Transition);
    assert(!tick() && host.amount == 44);
    host.hp[1] = 10;
    assert(!tick() && fight.changed && fight.phase == 2 && host.hp[2] == 56);
    fight = {{1}};
    assert(!tick() && fight.changed && fight.phase == 2); // Both thresholds crossed.
    table[2].atHealth = 65;
    assert(tick() == -3);
}

static void invalid() {
    Host host;
    npc::Agent agent{1};
    const auto invalid = [&](npc::Orders order, float dt, npc::Behavior b) {
        assert(npc::update(host, agent, b, order, dt) == -3 && !host.submitted);
    };
    invalid({1}, .1f, config);
    invalid({0, nullptr, nullptr, 1}, .1f, config);
    invalid({}, NAN, config);
    auto broken = config;
    broken.attack.amount = 101;
    invalid({}, .1f, broken);
    broken.attack.amount = 0;
    invalid({}, .1f, broken);
    broken = config;
    broken.speed = -1;
    invalid({}, .1f, broken);
    assert(!npc::update(host, agent, config, {2}, 0) && !host.ticket);
    npc::Agent otherModule{999};
    assert(npc::update(host, otherModule, config, {2}, .1f) == -4 && !host.submitted);
}

int main() {
    escort();
    combat();
    phases();
    invalid();
    std::puts("PASS NPC movement, patrol, target loss, windup, tickets, damage, cooldown, phases and invalid inputs");
}
