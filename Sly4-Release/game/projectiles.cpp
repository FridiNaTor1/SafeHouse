// The level's projectiles: see projectiles.h.
#include "projectiles.h"

#include "tuning.h"

#include "director.h"
#include "world/colparts.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>

namespace cane::sly4 {
namespace {
// ReflectProj (h_a3c4677a): bit 9 of the damage flag table at 0x00ac676c (ReadDamageTypes)
constexpr uint16_t kReflectProj = 1u << 9;

// an attribute of a definition through its FROM chain (Bentley_Dart_Sleep FROM Bentley_Dart_Explosive)
template <class F>
bool chain(world::World& w, const world::EntityDef* def, F&& get) {
    for (int depth = 0; def && depth < 8; ++depth) {
        if (get(def->node)) return true;
        const char* from = def->node.GetString("FROM");
        def = from && *from ? w.Def(from) : nullptr;
    }
    return false;
}
// (by name, or by the attribute's hash where the name is not known: name null)
float chainFloat(world::World& w, const world::EntityDef* def, const char* name, uint32_t hash, float fallback) {
    float v = fallback;
    const uint32_t h = name ? ape::HashName(name) : hash;
    chain(w, def, [&](const ape::XmbNode& n) { return n.GetFloat(h, &v, fallback) == 0; });
    return v;
}
float chainFloat(world::World& w, const world::EntityDef* def, const char* name, float fallback) { return chainFloat(w, def, name, 0, fallback); }
bool chainBool(world::World& w, const world::EntityDef* def, const char* name, uint32_t hash, bool fallback) {
    bool v = fallback;
    const uint32_t h = name ? ape::HashName(name) : hash;
    chain(w, def, [&](const ape::XmbNode& n) { return n.GetBool(h, &v, fallback) == 0; });
    return v;
}
bool chainBool(world::World& w, const world::EntityDef* def, const char* name, bool fallback) { return chainBool(w, def, name, 0, fallback); }
std::string chainString(world::World& w, const world::EntityDef* def, const char* name) {
    std::string v;
    chain(w, def, [&](const ape::XmbNode& n) {
        const char* s = n.GetString(name);
        if (!s) return false;
        v = s;
        return true;
    });
    return v;
}

// a transform at p whose z axis runs along v (the projectiles' geometry and lifetimes look down +z: the dart's trail
// and smoke are attached behind it at POSZ -0.25)
world::Mat4 along(const float p[3], const float v[3]) {
    world::Mat4 m = world::Translate({p[0], p[1], p[2]});
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l < 1e-5f) return m;
    const float z[3]{v[0] / l, v[1] / l, v[2] / l};
    float x[3]{z[2], 0, -z[0]};   // (up x z)
    float xl = std::sqrt(x[0] * x[0] + x[2] * x[2]);
    if (xl < 1e-5f) x[0] = 1, x[2] = 0, xl = 1;
    for (float& c : x) c /= xl;
    const float y[3]{z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    for (int r = 0; r < 3; ++r) m.at(r, 0) = x[r], m.at(r, 1) = y[r], m.at(r, 2) = z[r];
    return m;
}

}  // namespace

void Projectiles::Clear() {
    if (m_host.world)
        for (const Shot& s : m_shots) m_host.world->Remove(s.entity);
    m_shots.clear();
    m_defs.clear();
}

const Projectiles::Def* Projectiles::Find(const std::string& name) {
    if (!m_host.world || name.empty()) return nullptr;
    auto it = m_defs.find(name);
    if (it != m_defs.end()) return it->second.valid ? &it->second : nullptr;
    Def& d = m_defs[name];
    d.name = name;
    world::World& w = *m_host.world;
    const world::EntityDef* def = w.Def(name);
    if (!def) return nullptr;
    // (FUN_000c4020's attributes; its defaults: MaxSpeed 0 = no limit, GravityScalar 1, LifetimeMax 0 = no limit)
    d.speed = chainFloat(w, def, "SpawnSpeed", 0);
    d.maxSpeed = chainFloat(w, def, "MaxSpeed", 0);
    d.gravityScalar = chainFloat(w, def, "GravityScalar", 1);
    d.lifetimeMax = chainFloat(w, def, "LifetimeMax", 0);
    d.impactDamage = std::max(0.0f, chainFloat(w, def, "ImpactDamage", 0));
    std::vector<ape::XmbNode> damageTypes;
    chain(w, def, [&](const ape::XmbNode& n) {
        if (const auto flags = n.FirstChild(0x7c28c95eu)) damageTypes.push_back(flags);
        return false;
    });
    for (auto flags = damageTypes.rbegin(); flags != damageTypes.rend(); ++flags)
        d.damageTypes = ReadDamageTypes(*flags, d.damageTypes);
    d.sticky = chainBool(w, def, "Sticky", false);
    d.reflect = chainBool(w, def, "reflectEnable", false);
    d.trackTarget = chainBool(w, def, "TrackTarget", false);
    d.reactType = chainString(w, def, "ReactType");
    d.turnRadius = chainFloat(w, def, nullptr, 0x38d66ecbu, 0);
    d.steerMinDistance = chainFloat(w, def, nullptr, 0x6c01b0dcu, 0);
    d.speedGain = chainFloat(w, def, nullptr, 0xdd16ac83u, 0);
    if (const float a = chainFloat(w, def, nullptr, 0x7dead86bu, -1); a > 0 && a < 360) d.keepCos = std::cos(a * 0.017453292f);
    d.noSteer = chainBool(w, def, nullptr, 0x92a78501u, false);
    d.colObjName = chainString(w, def, "colObjName");
    d.valid = true;
    return &d;
}

int Projectiles::Fire(const std::string& name, const float pos[3], const float dir[3], float speed, bool fromPlayer, int target) {
    const Def* d = Find(name);
    if (!d) {
        if (m_host.trace) m_host.trace("projectile " + name + ": no such definition");
        return -1;
    }
    const float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (l < 1e-6f) return -1;
    Shot s;
    s.def = d;
    s.fromPlayer = fromPlayer;
    s.id = ++m_serial;
    float v = speed > 0 ? speed : d->speed;
    if (d->maxSpeed > 0) v = std::min(v, d->maxSpeed);
    for (int i = 0; i < 3; ++i) s.pos[i] = pos[i], s.vel[i] = dir[i] / l * v;
    s.spawnSpeed = v;
    s.target = d->trackTarget ? target : -1;   // (TrackTarget, flag bit 29: the homing action only then)
    world::Entity* e = m_host.world->Spawn(name, along(s.pos, s.vel));
    if (!e) return -1;
    s.entity = e->id;
    e->lifeRemaining = -1;   // (this list ends it)
    m_shots.push_back(s);
    if (m_host.trace) {
        char b[192];
        const bool body = m_host.shape && !d->colObjName.empty() && m_host.shape(d->colObjName);
        std::snprintf(b, sizeof b, "projectile %s fired at %.2f %.2f %.2f speed %.1f dir %.3f %.3f %.3f target %d%s", name.c_str(), pos[0], pos[1], pos[2], v,
                      dir[0] / l, dir[1] / l, dir[2] / l, s.target, body ? "" : " (no body shape)");
        m_host.trace(b);
    }
    return e->id;
}

void Projectiles::place(Shot& s) {
    if (world::Entity* e = m_host.world->Get(s.entity)) {
        const float* v = s.vel;
        if (s.stuck) {   // (its last heading)
            world::Mat4 m = e->world;
            m.at(0, 3) = s.pos[0], m.at(1, 3) = s.pos[1], m.at(2, 3) = s.pos[2];
            m_host.world->SetTransform(*e, m);
        } else {
            m_host.world->SetTransform(*e, along(s.pos, v));
        }
    }
}

// the homing: the TrackTarget action's force (hkpUnaryAction vtable 0xb139d8, applyAction FUN_00748900 ->
// FUN_000ef750) and the target's upkeep after the step (FUN_000eb978). Farther than h_6c01b0dc from the target's centre
// and more than a degree off it (cos 1 deg, DAT_010321f8): mass x |v|^2 / h_38d66ecb toward normalize(n - heading), the
// pull that turns it on a circle of that radius; below its spawn speed: mass x gain x the shortfall along its velocity.
// As a force on the body of that mass: these accelerations. The heading is the body's forward (the entity's z row,
// [0x20]): ours points along the velocity (place()). The target is let go of when its centre falls behind the heading
// past h_7dead86b, or when it is gone.
void Projectiles::steer(Shot& s, float dt) {
    if (s.target < 0 || s.def->noSteer || !m_host.targetCentre) return;
    float c[3];
    if (!m_host.targetCentre(s.target, c)) {
        s.target = -1;
        return;
    }
    const float speed = std::sqrt(s.vel[0] * s.vel[0] + s.vel[1] * s.vel[1] + s.vel[2] * s.vel[2]);
    if (speed < 1e-4f) return;
    const float h[3]{s.vel[0] / speed, s.vel[1] / speed, s.vel[2] / speed};
    float n[3]{c[0] - s.pos[0], c[1] - s.pos[1], c[2] - s.pos[2]};
    const float dist2 = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
    float acc[3]{0, 0, 0};
    if (dist2 > s.def->steerMinDistance * s.def->steerMinDistance && dist2 > 1e-8f && s.def->turnRadius > 0) {
        const float inv = 1.0f / std::sqrt(dist2);
        for (float& k : n) k *= inv;
        static const float kCos1 = std::cos(0.017453292f);
        if (n[0] * h[0] + n[1] * h[1] + n[2] * h[2] < kCos1) {
            float t[3]{n[0] - h[0], n[1] - h[1], n[2] - h[2]};
            const float tl = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
            if (tl > 1e-6f)
                for (int k = 0; k < 3; ++k) acc[k] += speed * speed / s.def->turnRadius * t[k] / tl;
        }
    }
    if (const float short_ = s.spawnSpeed - speed; short_ > 0 && s.def->speedGain != 0)
        for (int k = 0; k < 3; ++k) acc[k] += s.def->speedGain * short_ * h[k];
    for (int k = 0; k < 3; ++k) s.vel[k] += acc[k] * dt;
}

void Projectiles::destroy(Shot& s, const char* why) {
    if (s.destroyed) return;
    s.destroyed = true;
    if (world::Entity* e = m_host.world->Get(s.entity); e && e->lifetime) e->lifetime->ChangeState("destroy");
    if (m_host.trace) {
        char b[160];
        std::snprintf(b, sizeof b, "projectile %s destroy (%s) at %.2f %.2f %.2f after %.2f s", s.def->name.c_str(), why, s.pos[0], s.pos[1], s.pos[2], s.age);
        m_host.trace(b);
    }
}

void Projectiles::Update(float dt) {
    if (!m_host.world) return;
    world::World& w = *m_host.world;
    const float g = m_host.tuning ? m_host.tuning->Float("Havok.Default.Gravity", -9.8f) : -9.8f;
    for (size_t i = 0; i < m_shots.size();) {
        Shot& s = m_shots[i];
        world::Entity* e = w.Get(s.entity);
        if (!e) {
            m_shots.erase(m_shots.begin() + long(i));
            continue;
        }
        s.age += dt;
        if (s.destroyed) {
            // (the item's state 5 -> 6: gone once its lifetime has run its "destroy")
            if (!e->lifetime || e->lifetime->Finished() || e->lifetime->ended) {
                w.Remove(s.entity);
                m_shots.erase(m_shots.begin() + long(i));
                continue;
            }
            if (s.stuck) place(s);
            ++i;
            continue;
        }
        if (s.def->lifetimeMax > 0 && s.age >= s.def->lifetimeMax) {
            destroy(s, "lifetime");
            ++i;
            continue;
        }
        if (s.stuck) {
            ++i;
            continue;
        }
        // the flight: moved by its speed, then gravity changes the speed (as the player's and the debris')
        float to[3];
        for (int k = 0; k < 3; ++k) to[k] = s.pos[k] + s.vel[k] * dt;
        s.vel[1] += g * s.def->gravityScalar * dt;
        steer(s, dt);
        if (s.def->maxSpeed > 0) {
            const float v = std::sqrt(s.vel[0] * s.vel[0] + s.vel[1] * s.vel[1] + s.vel[2] * s.vel[2]);
            if (v > s.def->maxSpeed)
                for (float& c : s.vel) c *= s.def->maxSpeed / v;
        }
        // a target on the way (the actors for the player's, the player for the others'), then the level
        float frac = 1, n[3]{0, 1, 0};
        const bool wall = m_host.ray && m_host.ray(s.pos, to, &frac, n);
        float end[3];
        for (int k = 0; k < 3; ++k) end[k] = s.pos[k] + (to[k] - s.pos[k]) * (wall ? frac : 1.0f);
        bool target = false;
        // (its body, the definition's colObjName, as it flies: turned along its heading, as place() turns it)
        const bphys::ConvexShape* body = m_host.shape && !s.def->colObjName.empty() ? m_host.shape(s.def->colObjName) : nullptr;
        const bphys::Quat turn = body ? world::RigidQuat(along(s.pos, s.vel)) : bphys::Quat{};
        if (s.fromPlayer && m_host.hitActors) {
            Player::HitVolume v;
            v.shape = AttackDef::Capsule;
            for (int k = 0; k < 3; ++k) v.a[k] = s.pos[k], v.b[k] = end[k], v.centre[k] = (s.pos[k] + end[k]) * 0.5f;
            v.radius = 0;
            v.damage = s.def->impactDamage;
            v.damageTypes = s.def->damageTypes | (s.reflected ? kReflectProj : 0);
            v.id = s.id;
            v.reactType = s.def->reactType;
            v.sweep = body;
            v.sweepTurn = turn;
            target = m_host.hitActors(v) > 0;
        } else if (!s.fromPlayer && s.def->reflect && m_host.reflect && m_host.reflect(s.pos, end, body, turn, s.vel)) {
            // FUN_000f0e48 -> FUN_000e9ba0 state 3: a reflectable projectile turned by a reflecting character's
            // attack does it no harm; FUN_000ec5b8 gives it the turned velocity, the character's collision group and its
            // lifetime's "reflect", and its hits then carry ReflectProj (+0x270 bit 23 -> the message's types | 0x200,
            // 0xf1130): it flies on against the others (ours: the player's side, the actors' hits; the
            // DragonGateButtonA's / GateSamuraiTarget's DamageTypes filter, FUN_000e0bcc)
            s.fromPlayer = true;
            s.reflected = true;
            if (world::Entity* re = w.Get(s.entity); re && re->lifetime)
                for (ape::XmbNode n = re->lifetime->def.FirstChild("state"); n; n = n.NextSibling("state"))
                    if (const char* nm = n.GetString("Name"); nm && ape::HashName(nm) == ape::HashName("reflect")) {
                        re->lifetime->ChangeState(nm);
                        break;
                    }
            if (m_host.trace) m_host.trace(std::string("projectile ") + s.def->name + " turned");
        } else if (!s.fromPlayer && m_host.hitPlayer) {
            target = m_host.hitPlayer(s.pos, end, s.def->impactDamage, s.def->reactType);
        }
        std::copy(end, end + 3, s.pos);
        // (FUN_000eb978) the target behind it past h_7dead86b: let go
        if (s.target >= 0 && s.def->keepCos > -1.5f && m_host.targetCentre) {
            float c[3];
            const float sp = std::sqrt(s.vel[0] * s.vel[0] + s.vel[1] * s.vel[1] + s.vel[2] * s.vel[2]);
            if (m_host.targetCentre(s.target, c) && sp > 1e-4f) {
                const float n[3]{c[0] - s.pos[0], c[1] - s.pos[1], c[2] - s.pos[2]};
                const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (nl > 1e-6f && (n[0] * s.vel[0] + n[1] * s.vel[1] + n[2] * s.vel[2]) / (nl * sp) < s.def->keepCos) s.target = -1;
            }
        }
        if (target || wall) {
            s.stuck = s.def->sticky;
            place(s);
            destroy(s, target ? "target" : "wall");
            ++i;
            continue;
        }
        place(s);
        ++i;
    }
}

}  // namespace cane::sly4
