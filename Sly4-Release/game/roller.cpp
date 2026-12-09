#include "roller.h"

#include "director.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace cane::sly4 {
namespace {
constexpr uint32_t kRoller = 0x906a55eau;                 // "Roller"
constexpr float kDeg = 0.017453292f;
constexpr float kStep = 1.0f / 30.0f;      // (a PS3 frame)

// FUN_004a87f8: from cur towards tgt by dt -- at speed rate until the last stretch, then slowing down to stop on the
// target over time seconds (the call's {rate, start speed 0, time} block; the Roller's three pairs)
float approach(float cur, float tgt, float dt, float rate, float time) {
    if (rate == 0) return cur;
    float d = cur - tgt;
    const bool below = d < 0;
    d = std::fabs(d);
    const float ramp = rate * time * 0.5f;   // ((p1 + p0) * p2 * 0.5 with p1 = 0)
    float rem = 0;
    if (ramp <= d) {
        const float tc = (d - ramp) / rate;
        if (dt <= tc) return below ? tgt - (d - rate * dt) : tgt + (d - rate * dt);
        dt -= tc;
        d = ramp;
    }
    // the deceleration a = rate / time: the time left to stop is the root of a/2 t^2 = d
    const float a2 = rate / (time * 2.0f);
    const float disc = 4.0f * a2 * d;
    if (disc >= 0 && std::fabs(std::sqrt(disc) / (a2 * 2.0f)) >= 0.0001f) {
        const float left = std::sqrt(disc) / (a2 * 2.0f) - dt;
        if (left > 0) rem = rate * left * left / (time * 2.0f);
    }
    return below ? tgt - rem : tgt + rem;
}

template<class Reader>
void readDef(const world::World& w, const world::EntityDef* def, Reader reader) {
    for (int depth = 0; depth < 16 && def && def->node; ++depth) {
        if (reader(def->node)) return;
        const char* parent = def->node.GetString("FROM");
        def = parent && *parent ? w.Def(parent) : nullptr;
    }
}

world::Mat4 axisRotation(const float a[3], float angle) {
    const float c = std::cos(angle), s = std::sin(angle), t = 1 - c;
    world::Mat4 r;
    r.at(0, 0) = t * a[0] * a[0] + c, r.at(0, 1) = t * a[0] * a[1] - s * a[2], r.at(0, 2) = t * a[0] * a[2] + s * a[1];
    r.at(1, 0) = t * a[0] * a[1] + s * a[2], r.at(1, 1) = t * a[1] * a[1] + c, r.at(1, 2) = t * a[1] * a[2] - s * a[0];
    r.at(2, 0) = t * a[0] * a[2] - s * a[1], r.at(2, 1) = t * a[1] * a[2] + s * a[0], r.at(2, 2) = t * a[2] * a[2] + c;
    return r;
}
}  // namespace

bool Rollers::read(const world::Entity& e, Roller& r) const {
    const world::World& w = *m_host.world;
    if (!e.def || e.def->node.NameHash() != kRoller) return false;
    // the definition (FUN_001afa78; FROM chain)
    readDef(w, e.def, [&](ape::XmbNode n) {
        const float none[3]{0, 0, 1};
        if (n.GetVec3(0xb6efdee3u, r.axis, none) != 0) return false;
        return true;
    });
    if (const float l = std::sqrt(r.axis[0] * r.axis[0] + r.axis[1] * r.axis[1] + r.axis[2] * r.axis[2]); l > 1e-6f)
        for (float& c : r.axis) c /= l;
    auto f = [&](uint32_t key, float& out) { readDef(w, e.def, [&](ape::XmbNode n) { return n.GetFloat(key, &out, out) == 0; }); };
    auto b = [&](uint32_t key, bool& out) { readDef(w, e.def, [&](ape::XmbNode n) { return n.GetBool(key, &out, out) == 0; }); };
    f(0xd62f9754u, r.radius);
    f(0x8a8e31beu, r.upRate), f(0xc73b5193u, r.upTime);
    f(0x2bfe2eddu, r.downRate), f(0x53caf854u, r.downTime);
    f(0x6a4bc424u, r.progRate), f(0xdf300bedu, r.progTime);
    // (+0x15c / +0x160: given in degrees; the defaults 18.85 rad = 1080 degrees, 5 degrees a second)
    float totalDeg = -1, decayDeg = -1;
    f(0x26903f9cu, totalDeg), f(0xc3017ff2u, decayDeg);
    if (totalDeg >= 0) r.total = totalDeg * kDeg;
    if (decayDeg >= 0) r.decay = decayDeg * kDeg;
    f(0xaa8c2237u, r.relock);
    b(0x4d97c801u, r.lockOnFinish), b(0x3af62e9eu, r.noDecay), b(0x71c52c75u, r.spinBack), b(0x66b71f2eu, r.pushBack);
    int32_t index = 0;
    readDef(w, e.def, [&](ape::XmbNode n) { return n.GetInt(0xf2d444a7u, &index, 0) == 0; });
    r.spinIndex = index - 1;
    // the spin ColPart: its PartName and maxAngularVelocity (the ColPart record +0x68: FUN_001af6a0 -> entity +0x1bc)
    int col = 0;
    readDef(w, e.def, [&](ape::XmbNode n) {
        if (!n.FirstChild("ColPart")) return false;
        for (ape::XmbNode c = n.FirstChild("ColPart"); c; c = c.NextSibling("ColPart"), ++col)
            if (col == r.spinIndex) {
                if (const char* part = c.GetString("PartName")) r.spinPart = ape::HashName(part);
                c.GetFloat(ape::HashName("maxAngularVelocity"), &r.maxSpeed, 0);
            }
        return true;
    });
    // the instance record (FUN_001b0398: the definition's values its defaults)
    if (m_host.instanceRecord)
        if (const ape::XmbNode rec = m_host.instanceRecord(e.name)) {
            float v = 0;
            if (rec.GetFloat(0x26903f9cu, &v, 0) == 0) r.total = v * kDeg;
            if (rec.GetFloat(0xc3017ff2u, &v, 0) == 0) r.decay = v * kDeg;
            rec.GetFloat(0xaa8c2237u, &r.relock, r.relock);
            rec.GetBool(0x4d97c801u, &r.lockOnFinish, r.lockOnFinish);
            rec.GetBool(0x3af62e9eu, &r.noDecay, r.noDecay);
        }
    if (!r.spinPart) return false;
    // the spin part's place under the entity (its geometry part of that node name)
    if (const agl::Level* render = m_host.world->Render())
        for (size_t i = 0; i < e.parts.size(); ++i) {
            const world::Part& p = e.parts[i];
            const int ix = p.templ >= 0 ? p.templ : p.instance;
            if (p.instance < 0 || ix < 0 || size_t(ix) >= render->instances.size()) continue;
            if (render->instances[size_t(ix)].nameHash != r.spinPart) continue;
            r.part = int(i), r.rest = p.local;
            break;
        }
    return true;
}

void Rollers::lifetimeState(world::Entity& e, const char* state) const {
    // (FUN_004cfa08: the lifetime's state of that name, if it has one)
    if (!e.lifetime) return;
    const uint32_t h = ape::HashName(state);
    for (ape::XmbNode n = e.lifetime->def.FirstChild("state"); n; n = n.NextSibling("state"))
        if (const char* name = n.GetString("Name"); name && ape::HashName(name) == h) {
            e.lifetime->ChangeState(name);
            break;
        }
    if (m_host.trace) m_host.trace("roller " + e.name + ": " + state);
}

void Rollers::Update(Player& collision, const std::vector<Player*>& riders, float dt) {
    if (!m_host.world || dt <= 0) return;
    world::World& w = *m_host.world;
    for (const auto& ent : w.Entities()) {
        world::Entity& e = *ent;
        if (!e.def || e.def->node.NameHash() != kRoller) continue;
        auto it = m_rollers.find(e.id);
        if (it != m_rollers.end() && it->second.name != e.name) m_rollers.erase(it), m_checked.erase(e.id), it = m_rollers.end();
        if (it == m_rollers.end()) {
            if (m_checked[e.id]) continue;
            m_checked[e.id] = true;
            Roller r;
            if (!read(e, r)) continue;
            r.name = e.name;
            it = m_rollers.emplace(e.id, r).first;
            if (m_host.trace) {
                char b[256];
                std::snprintf(b, sizeof b, "roller %s: axis %.2f %.2f %.2f radius %.2f max %.2f total %.3f decay %.3f relock %.2f lock %d part %d",
                              e.name.c_str(), r.axis[0], r.axis[1], r.axis[2], r.radius, r.maxSpeed, r.total, r.decay, r.relock, int(r.lockOnFinish), r.part);
                m_host.trace(b);
            }
        }
        Roller& r = it->second;
        // (FUN_000e5000 / FUN_000e4720: a disabled entity is not updated)
        if (m_host.enabled && !m_host.enabled(e.name)) continue;
        const bphys::BodyId spin = collision.ColPartBody(e.name, r.spinPart);
        // ---- FUN_001b0ac0 (vf 0x14): the drum
        // the drum's surface direction on top: the world axis x up (DAT_01164b60 = (0, 1, 0))
        const world::Mat4 node = r.part >= 0 && size_t(r.part) < e.parts.size() ? e.world * e.parts[size_t(r.part)].local : e.world;
        float a[3];
        for (int k = 0; k < 3; ++k) a[k] = node.at(k, 0) * r.axis[0] + node.at(k, 1) * r.axis[1] + node.at(k, 2) * r.axis[2];
        float t[3]{-a[2], 0, a[0]};
        const float tl = std::sqrt(t[0] * t[0] + t[2] * t[2]);
        if (tl > 1e-6f) t[0] /= tl, t[2] /= tl;
        const float surface = r.radius * r.speed;
        float target = 0;
        for (Player* p : riders) {
            if (!p || !p->StandsOn(spin)) continue;
            const float* v = p->Velocity();
            const float s = -(v[0] * t[0] + v[1] * t[1] + v[2] * t[2]);
            if (surface <= s) {
                target = std::max(target, s / r.radius);
            } else if (r.pushBack) {
                const float push[3]{(surface - s) * t[0], (surface - s) * t[1], (surface - s) * t[2]};
                p->AddPush(push);
            }
        }
        float input = target;
        if (r.maxSpeed > 1e-5f && r.maxSpeed < target) target = input = r.maxSpeed;
        // the original updates its entities once a PS3 frame (1/30 s, player.cpp's kPs3Frame): FUN_004a87f8 eases from a
        // standing start each call, so the progress' pace depends on the step (RPCS3 ur3 at ~16 fps: 3.49 rad in 2.7 s).
        // Stepped at 1/30 s here whatever the display rate; the drum is drawn between the steps.
        r.acc += dt;
        for (int guard = 0; r.acc >= kStep && guard < 8; ++guard) {
            r.acc -= kStep;
            step(e, r, target, input, kStep);
        }
        if (r.acc > kStep) r.acc = 0;   // (a long frame: the rest dropped)
        // the spin node turned about its axis (the part's rest x the turn); its ColPart is round about that axis
        if (r.part >= 0 && size_t(r.part) < e.parts.size())
            e.parts[size_t(r.part)].local = r.rest * axisRotation(r.axis, r.angle + r.speed * r.acc);
    }
}

// one PS3 frame of the roller: the rest of FUN_001b0ac0 (the progress, the spin) and FUN_001b0700 (the states)
void Rollers::step(world::Entity& e, Roller& r, float target, float input, float dt) const {
    if (r.state == 1) {
        const float before = r.progress;
        float next = before;
        if (!r.noDecay && input <= 0 && 0 < before) {
            float rate = r.decay;
            if (r.spinBack) rate = r.speed < 0 ? rate * std::fabs(r.speed) / r.maxSpeed : -(rate * r.speed / r.maxSpeed);
            next = std::max(0.0f, before - rate * dt);
        }
        if (0 < input) next += input * dt;
        if (std::fabs(next - before) >= 1e-5f) next = approach(before, next, dt, r.progRate, r.progTime);
        r.progress = next;
        const bool driven = 0 < input, was = r.input;
        r.input = driven;
        if (!was && driven) lifetimeState(e, "onRollInputStart");
        else if (was && !driven) lifetimeState(e, "onRollInputEnd");
        // (the rumble FUN_004644a8 needs both +0x16c / +0x170: CrankA gives neither)
        if (0 < before && r.progress <= 0) lifetimeState(e, "onRollInputBackToInit");
    }
    r.speed = target == 0 ? approach(r.speed, r.spinBack ? -r.maxSpeed : 0.0f, dt, r.downRate, r.downTime)
                          : approach(r.speed, target, dt, r.upRate, r.upTime);
    if (r.spinBack && r.progress == 0) r.speed = 0;
    r.angle += r.speed * dt;
    if (e.lifetime) {
        const float pct = r.maxSpeed > 0 ? r.speed / r.maxSpeed : 0.0f;
        e.lifetime->vars.floats[0x131dcb42u] = pct;   // angVelPercent
    }

    // ---- FUN_001b0700 (vf 0x10): the states
    if (r.state == 0) {
        if (!e.lifetime && e.lifetimePending) return;   // (its lifetime starts after the entity: state 0 waits for it)
        if (e.lifetime) {
            e.lifetime->vars.floats[0xff904425u] = 0;   // rollerInputPercent
            e.lifetime->vars.floats[0x131dcb42u] = 0;
            lifetimeState(e, "rollerInit");
        }
        r.state = 1;
    } else if (r.state == 1) {
        float pct = r.total > 0 ? r.progress / r.total : 0.0f;
        pct = std::clamp(pct, 0.0f, 1.0f);
        if (e.lifetime) e.lifetime->vars.floats[0xff904425u] = pct;
        if (r.lockOnFinish && pct >= 1) {
            lifetimeState(e, "onRollerLocked");
            if (m_host.score) m_host.score("rollerFinished", e.name, e.def->name);
            r.progress = r.total;
            r.state = 2;
        }
    } else if (r.state == 2 && r.relock > 0) {
        r.relockTime += dt;
        if (r.relock <= r.relockTime) {
            r.relockTime = 0;
            lifetimeState(e, "onRollerUnlocked");
            r.state = 1;
        }
    }
}

bool Rollers::Message(int entity, const std::string& message) {
    // FUN_001b17f4: LockRoller locks it for good (the relock time cleared)
    const auto it = m_rollers.find(entity);
    if (it == m_rollers.end() || ape::HashName(message) != 0x86b846d5u) return false;
    if (world::Entity* e = m_host.world ? m_host.world->Get(entity) : nullptr) lifetimeState(*e, "onRollerLocked");
    it->second.relock = 0;
    it->second.state = 2;
    return true;
}

}  // namespace cane::sly4
