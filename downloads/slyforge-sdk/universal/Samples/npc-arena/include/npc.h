#pragma once
#include <sly/gameplay.h>
#ifndef __wasm32__
#include <cmath>
#endif

// Flat arenas, in cm with +Z up. All mutable handles must be completed spawn
// tickets from this guest. A leader is a position only and cannot receive hits.
namespace sly::npc {
using scene::Handle;
using scene::Vector;
enum class State { Idle, Patrol, Follow, ReturnHome, Chase, Windup, Recover, Transition, Gone };

struct Attack {
    float reach = 120, windup = .35f, recovery = .6f;
    unsigned amount = 12;
    damage::Category category = damage::Impact;
};
struct Behavior {
    float speed = 220, detection = 650, leash = 900, followDistance = 145;
    Attack attack{};
};
struct Orders {
    Handle threat = 0;
    const Vector* leader = nullptr; // Follow and defend this point, e.g. player position.
    const Vector* patrol = nullptr; // Loop through these points when unoccupied.
    unsigned count = 0;
};
struct Agent {
    Handle actor = 0;
    State state = State::Idle;
    Vector home{};
    unsigned health = 100, waypoint = 0;
    // Nonzero for one update after the host confirms a hit on this handle.
    Handle hit = 0;
    Handle pending = 0, pendingTarget = 0, target = 0;
    float timer = 0;
    bool initialized = false;
};

namespace detail {
// The wire status values are also used by native simulations of the controller.
inline constexpr int ok = 0, invalid = -3, stale = -4, waiting = -5;
#ifdef __wasm32__
static_assert(ok == SLY_OK && invalid == SLY_E_INVALID_ARGUMENT &&
              stale == SLY_E_STALE_HANDLE && waiting == SLY_E_NOT_READY);
struct Guest {
    int poll(Handle t, int& status) { return command::getResult(t, status); }
    int pose(Handle h, scene::Pose& p) { return entity::getPose(h, p); }
    int health(Handle h, damage::Health& value) { return damage::getHealth(h, value); }
    int move(Handle h, scene::Pose p, Handle& t) { return entity::setPose(h, p, t); }
    int strike(Handle h, const Attack& a, Handle& t) { return damage::apply(h, a.amount, a.category, t); }
};
#endif
inline bool valid(Vector p) {
    constexpr float m = spatial::MaxCoordinate;
    return p.x >= -m && p.x <= m && p.y >= -m && p.y <= m && p.z >= -m && p.z <= m;
}
inline bool valid(const Behavior& b) {
    const auto& a = b.attack;
    return b.speed > 0 && b.speed <= 900 && b.detection >= 0 && b.detection <= b.leash &&
        b.leash <= spatial::MaxDistance && b.followDistance >= 0 && b.followDistance <= b.leash &&
        a.reach > 0 && a.reach <= spatial::MaxDistance && a.windup >= 0 && a.windup <= 60 &&
        a.recovery > 0 && a.recovery <= 60 && a.amount && a.amount <= 100 &&
        (a.category == damage::Impact || a.category == damage::Hazard);
}
inline float square(float x) { return x * x; }
inline float distance2(Vector a, Vector b) { return square(b.x - a.x) + square(b.y - a.y); }
inline float length(float d2) {
#ifdef __wasm32__
    return __builtin_sqrtf(d2); // wasm f32.sqrt, no libc import.
#else
    return std::sqrt(d2);
#endif
}
// Approximate atan2 in degrees (+X forward) without a math library import.
inline float heading(float x, float y) {
    float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (ax + ay == 0) return 0;
    float r = ax >= ay ? ay / ax : ax / ay;
    float angle = r * (45.f + 15.64f * (1.f - r));
    if (ay > ax) angle = 90.f - angle;
    if (x < 0) angle = 180.f - angle;
    return y < 0 ? -angle : angle;
}

template<class Host>
int begin(Host& host, Agent& agent, const Orders& order, float dt) {
    agent.hit = 0;
    if (!agent.actor || agent.actor == order.threat || !(dt >= 0 && dt <= 1) ||
        (order.leader && !valid(*order.leader)) || order.count > spatial::MaxWaypoints ||
        (order.count && !order.patrol)) return invalid;
    if (agent.pending) {
        int status = waiting;
        const int rc = host.poll(agent.pending, status);
        if (rc == waiting) return waiting;
        if (rc == ok && status == ok) agent.hit = agent.pendingTarget;
        agent.pending = agent.pendingTarget = 0;
        if (rc != ok) return rc;
        if (status != ok) return status;
    }
    damage::Health hp{};
    const int rc = host.health(agent.actor, hp);
    if (rc == stale) {
        agent.state = State::Gone;
        agent.health = 0;
    }
    if (rc == ok) agent.health = hp.remaining;
    return rc;
}

template<class Host>
int advance(Host& host, Agent& agent, const Behavior& b, const Orders& order, float dt) {
    scene::Pose self{};
    if (const int rc = host.pose(agent.actor, self); rc != ok) return rc;
    auto& p = self.position;
    if (!agent.initialized) {
        agent.home = p;
        agent.initialized = true;
    }
    if (dt == 0) return ok;
    const Vector anchor = order.leader ? *order.leader : agent.home;
    const auto& attack = b.attack;
    // Recovery belongs to the attacker, even if its target changed or vanished.
    if (agent.state == State::Recover && (agent.timer -= dt) > 0) return ok;
    bool engaged = false;
    scene::Pose other{};
    if (order.threat) {
        const int rc = host.pose(order.threat, other);
        if (rc != ok && rc != stale) return rc;
        const Vector q = other.position;
        engaged = rc == ok && square(q.z - p.z) <= square(attack.reach) &&
            distance2(anchor, q) <= square(b.leash) &&
            (agent.target == order.threat || distance2(p, q) <= square(b.detection));
    }
    Vector goal = anchor;
    float stop = 0;
    if (engaged) {
        goal = other.position;
        const bool winding = agent.target == order.threat && agent.state == State::Windup;
        agent.target = order.threat;
        if (distance2(p, goal) + square(goal.z - p.z) <= square(attack.reach)) {
            if (!winding) agent.timer = attack.windup;
            else agent.timer -= dt;
            agent.state = State::Windup;
            if (agent.timer > 0) {
                if (winding || distance2(p, goal) == 0) return ok;
                self.degrees.z = heading(goal.x - p.x, goal.y - p.y);
                return host.move(agent.actor, self, agent.pending);
            }
            const int rc = host.strike(order.threat, attack, agent.pending);
            if (rc == ok) {
                agent.pendingTarget = order.threat;
                agent.timer = attack.recovery;
                agent.state = State::Recover;
            }
            return rc;
        }
        agent.state = State::Chase;
        stop = .9f * length(square(attack.reach) - square(goal.z - p.z));
    } else {
        agent.target = 0;
        if (order.leader) {
            agent.state = State::Follow;
            stop = b.followDistance;
        } else if (order.count) {
            agent.state = State::Patrol;
            agent.waypoint %= order.count;
            goal = order.patrol[agent.waypoint];
            if (!valid(goal)) return invalid;
        } else agent.state = State::ReturnHome;
    }
    const float d = length(distance2(p, goal));
    if (d <= stop + .001f) {
        if (agent.state == State::Patrol) agent.waypoint = (agent.waypoint + 1) % order.count;
        else agent.state = State::Idle;
        return ok;
    }
    const float step = b.speed * (dt < .1f ? dt : .1f);
    const float scale = (step < d - stop ? step : d - stop) / d;
    self.degrees.z = heading(goal.x - p.x, goal.y - p.y);
    p.x += (goal.x - p.x) * scale;
    p.y += (goal.y - p.y) * scale;
    return host.move(agent.actor, self, agent.pending);
}
} // namespace detail

// Tick one agent per update, passing seconds since this agent's last turn.
// A pending ticket is checked before issuing a new movement or damage request.
template<class Host>
int update(Host& host, Agent& agent, const Behavior& behavior, const Orders& order, float seconds) {
    if (!detail::valid(behavior)) return detail::invalid;
    if (const int rc = detail::begin(host, agent, order, seconds); rc != detail::ok) return rc;
    return detail::advance(host, agent, behavior, order, seconds);
}
#ifdef __wasm32__
inline int update(Agent& agent, const Behavior& behavior, const Orders& order, float seconds) {
    detail::Guest host;
    return update(host, agent, behavior, order, seconds);
}
#endif
}
