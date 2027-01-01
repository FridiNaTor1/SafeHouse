// Murray's carry: Circle stomps and picks up the Item in reach, Square throws it, Triangle slams
// it, a hit makes him drop it; the barrel dispensers that hand out the warehouse's barrels.
//
// The original (EBOOT, notes/PROGRESS.md): the player's state machine at 0x00f64780 runs the
// ground state FUN_001978f0 (the carry block: the Targeting component's Carry channel, the first candidate within
// Carry.TargetRadiusMax[CombatUp8] whose AI (if any) allows it; Circle -> state 0xb with that target, also with none),
// the stomp state 0xb FUN_00142ba0 (sub 0 Attack_Stomp_Start turning to the target; sub 1 the item detached from its
// owner, given mass and Carry.ObjGravityScalar, flown on a cubic Bezier to the attach bone over Attack_Stomp_Arc;
// sub 2 FUN_00121fa8 attaches it where it arrived, Attack_Stomp_Finish), the throw state 0xc FUN_001440c0 (the throw
// channel's target, the ballistic launch at the character's ThrowVelocity; SetDown_ instead of Throw_ without the
// CarryThrow ability), the slam state 0xe FUN_00146230 (Slam_Start until Move.Ground.Slam.ReleaseTime, the item
// pushed at Slam.ReleaseVel with Slam.ItemLifetimeMax left). The thrown Item breaks itself on impact (its collision
// handler FUN_001fb910: impactSpeedMin, ImpactDamageScalar, impactDamageMax) and a character it hits takes the
// speed x mass x Entity.Character.Damage.ImpactScalarDyn (FUN_00126e04). The dispenser class h_b47d3a95
// (FUN_001ac1e8 / FUN_001acaa8) spawns its Item on its bone, holds it for its delay, and dispenses another when its
// item is carried away (h_91863f0b: it listens to the carry broadcast 0x600ae700) or destroyed (0xabb250ae).
#include "actors.h"

#include "agl/agl_internal.h"

#include "director.h"
#include "name_hash.h"
#include "player.h"
#include "world/targeting.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>

namespace cane::sly4 {
namespace {
// FUN_000dac64 (entity vf+0xa0, local): its model instance's GeomDef box times that model's scale; no model: the
// empty box at its origin
bool modelBox(world::World& w, const world::Entity& e, float lo[3], float hi[3]) {
    const agl::Level* L = w.Render();
    if (!L) return false;
    for (const world::Part& part : e.parts) {
        if (part.instance < 0 || size_t(part.instance) >= L->instances.size()) continue;
        const agl::InstanceState& in = L->instances[size_t(part.instance)];
        if (in.model < 0 || size_t(in.model) >= L->models.size()) continue;
        const auto& m = L->models[size_t(in.model)];
        for (int k = 0; k < 3; ++k) {
            const float sc = std::sqrt(in.world.at(0, k) * in.world.at(0, k) + in.world.at(1, k) * in.world.at(1, k) +
                                       in.world.at(2, k) * in.world.at(2, k));
            lo[k] = m.bboxMin[size_t(k)] * sc, hi[k] = m.bboxMax[size_t(k)] * sc;
        }
        return true;
    }
    return false;
}


using bphys::Quat;
using bphys::Vec3;

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kDeg = kPi / 180.0f;

// the Targeting component's channels (FUN_0026f2d0's element names, table 0x00ad4dd4)
constexpr uint32_t kCarryChannel = ape::HashName("Carry");
constexpr uint32_t kThrowChannel = 0x04c1aec6u;

// the Item definition's flags (FUN_001f9078, runtime def+0x12c = parser bit + 16)
constexpr uint32_t kFlag31 = 0x9eb9a73du;            // bit 31: neither carried nor a throw target
constexpr uint32_t kFlagNoCarry = 0xa8c3d7dau;       // bit 21
constexpr uint32_t kFlagCharImpact = 0xb5d9033cu;    // bit 30: destroyOnCharacterImpact
constexpr uint32_t kFlag29 = 0x88d0410du;            // bit 29
constexpr uint32_t kFlagNoThrowTarget = 0x1667c898u; // bit 20 (channel 2)
constexpr uint32_t kThrowBias = 0xbc97ef2bu;         // def+0x114 (default 1): channel 2's score scale

// the dispenser's definition (FUN_001ac540)
constexpr uint32_t kDispenserClass = 0xb47d3a95u;
constexpr uint32_t kDispenserBone = 0xb90456d0u;     // RockAttach
constexpr uint32_t kDispenserItem = 0xb0804865u;     // ENBarrelABreakable_Dispenser
constexpr uint32_t kDispenserDelay = 0x80e60b5au;    // 3.0
constexpr uint32_t kDispenserKeep = 0x91863f0bu;     // def+0x13c bit 31: stays on its bone until carried away

// Entity.Character.Carry.* / Move.Ground.Throw|Slam.* not in Tuning.xmb: the EBOOT's defaults (FUN_0019fed0), read
// in RPCS3's memory at the vars + 0x48 / + 0x50 (build/ref/r3, r4)
struct CarryDefaults {
    float radiusMax[2]{5.0f, 10.0f};             // Carry.TargetRadiusMax (CombatUp8: the second)
    float targetRotation[3]{-5.0f, -18.0f, 3.0f};
    float targetOffset[3]{0.0f, -0.15f, 0.0f};
    float throwOffset[3]{0.0f, -0.5f, 1.25f};
    float releaseVel[3]{0.0f, -30.0f, 20.0f};
    float spinMin[3]{45.0f, -450.0f, 90.0f}, spinMax[3]{75.0f, -180.0f, 180.0f};   // Move.Ground.Throw.AVelRange
    float arcHeight = 0.35f, objGravity = 3.25f, density = 100.0f, releaseTime = 0.31f, itemLifetime = 0.25f;
    float noTargetAngle = 18.0f;
};
const CarryDefaults kDefaults;

float tuned(const Tuning* t, const char* key, float fallback) { return t ? t->Float(key, fallback) : fallback; }
void tunedVec(const Tuning* t, const char* key, const float fallback[3], float out[3]) {
    if (t && t->Has(key)) {
        const auto v = t->Vec3(key);
        std::copy(v.begin(), v.end(), out);
    } else {
        std::copy(fallback, fallback + 3, out);
    }
}

Quat yawQuat(float yaw) { return bphys::axisAngle({0, 1, 0}, yaw); }
// the Euler degrees as the directors' OffsetRot (x, then y, then z about the parent's axes)
Quat eulerQuat(const float deg[3]) {
    return bphys::axisAngle({1, 0, 0}, deg[0] * kDeg) * bphys::axisAngle({0, 1, 0}, deg[1] * kDeg) *
           bphys::axisAngle({0, 0, 1}, deg[2] * kDeg);
}
Quat slerp(Quat a, Quat b, float t) {
    float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (d < 0) b = {-b.x, -b.y, -b.z, -b.w}, d = -d;
    if (d > 0.9995f)
        return bphys::normalized({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t});
    const float th = std::acos(d), s = std::sin(th);
    const float ka = std::sin((1 - t) * th) / s, kb = std::sin(t * th) / s;
    return {a.x * ka + b.x * kb, a.y * ka + b.y * kb, a.z * ka + b.z * kb, a.w * ka + b.w * kb};
}
world::Mat4 pose(const Quat& q, const Vec3& t) {
    hp::hk::Qs qs;
    qs.t = {t.x, t.y, t.z};
    qs.r = {q.x, q.y, q.z, q.w};
    return world::FromQs(qs);
}
Vec3 at(const world::Mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }
Quat fromArr(const float q[4]) { return {q[0], q[1], q[2], q[3]}; }
void toArr(const Quat& q, float out[4]) { out[0] = q.x, out[1] = q.y, out[2] = q.z, out[3] = q.w; }
// the cosine ease the stomp state uses for its turns (FUN_00142ba0: (1 - cos(t pi)) / 2)
float ease(float t) { return (1.0f - std::cos(std::clamp(t, 0.0f, 1.0f) * kPi)) * 0.5f; }

// the character's carry bone: its definition's h_176cd103 (def+0x174, FUN_0011bd90), else Carry.AttachBone ("Crook")
std::string carryBone(const world::World& w, const world::Entity& character, const Tuning* t) {
    if (character.def && character.def->node)
        if (const char* b = character.def->node.GetString(0x176cd103u); b && *b) return b;
    (void)w;
    return t ? t->String("Entity.Character.Carry.AttachBone", "Crook") : "Crook";
}

// FUN_0074cd28 / FUN_004a2710: the launch velocity of the given speed from p that falls on t under gravity g (> 0); the
// flatter of the two arcs; false: out of reach
bool ballistic(const Vec3& p, const Vec3& t, float speed, float g, Vec3* vel) {
    const float dx = t.x - p.x, dz = t.z - p.z, dy = t.y - p.y;
    const float d = std::sqrt(dx * dx + dz * dz);
    if (d < 1e-3f) {
        *vel = {0, dy >= 0 ? speed : -speed, 0};
        return true;
    }
    const float v2 = speed * speed;
    const float disc = v2 * v2 - g * (g * d * d + 2 * dy * v2);
    if (disc < 0) return false;
    const float ang = std::atan2(v2 - std::sqrt(disc), g * d);
    const float h = std::cos(ang) * speed;
    *vel = {dx / d * h, std::sin(ang) * speed, dz / d * h};
    return true;
}

}  // namespace

Actors::Breakable* Actors::breakable(const std::string& instance) {
    for (Breakable& b : m_breakables)
        if (b.instance == instance) return &b;
    return nullptr;
}

// the Item's carry and throw channel flags (FUN_001fc6e8) and its physics (FUN_001f9078), through its FROM chain
void Actors::readCarry(Breakable& b, const ape::XmbNode& def) const {
    auto flag = [&](uint32_t key) {
        bool v = false;
        for (ape::XmbNode n = def; n;) {
            if (n.GetBool(key, &v, false) == 0) return v;
            const char* from = n.GetString("FROM");
            const world::EntityDef* d = from && m_host.world ? m_host.world->Def(from) : nullptr;
            n = d ? d->node : ape::XmbNode();
        }
        return false;
    };
    auto value = [&](uint32_t key, float fallback) {
        float v = fallback;
        for (ape::XmbNode n = def; n;) {
            if (n.GetFloat(key, &v, fallback) == 0) return v;
            const char* from = n.GetString("FROM");
            const world::EntityDef* d = from && m_host.world ? m_host.world->Def(from) : nullptr;
            n = d ? d->node : ape::XmbNode();
        }
        return fallback;
    };
    const bool flag31 = flag(kFlag31);
    b.carryable = !flag31 && !flag(kFlagNoCarry) && !flag(kFlagCharImpact) && !flag(kFlag29) &&
                  !(value(ape::HashName("AngularDamping"), -1.0f) > 0);
    b.throwTarget = !flag31 && !flag(kFlagNoThrowTarget);
    b.throwBias = value(kThrowBias, 1.0f);
    b.mass = value(ape::HashName("Mass"), 0.0f);
    b.gravityScalar = value(ape::HashName("GravityScalar"), 1.0f);
}

// ---------------------------------------------------------------- the ground state's carry block and the input
void Actors::Carry(PlayerInput& input) {
    if (!m_host.player || !m_host.world) return;
    Player& p = *m_host.player;
    world::World& w = *m_host.world;
    const Tuning* t = m_host.tuning;
    auto it = std::find_if(m_carry.begin(), m_carry.end(), [&](const CarryState& c) { return c.who == &p; });
    if (it != m_carry.end()) {
        CarryState& c = *it;
        // the carry states take the buttons; the carrying ground state reads them (FUN_001978f0's 0x8000 branch)
        const bool square = input.square, triangle = input.triangle;
        input.square = input.squareHeld = input.triangle = input.triangleHeld = input.circle = false;
        if (c.phase != CarryState::Held || p.State() != Player::Mode::Ground) return;
        const float yaw = p.Yaw();
        // no Carry ability or Square: the throw state 0xc (the set-down variant without CarryThrow, FUN_001440c0)
        if (square || !p.HasAbility("Carry")) {
            c.setDown = !p.HasAbility("Carry") || !p.HasAbility("CarryThrow");
            // the throw channel's target (FUN_00271c08 channel 2): the guards and the Items that take it
            c.target = -1, c.targetInstance.clear();
            float target[3]{};
            bool haveTarget = false;
            if (const world::VisualTargeting* ch = p.TargetChannel(kThrowChannel); ch && !c.setDown) {
                const float* q = p.Position();
                const float* o = p.TargetOffset();
                const Vec3 off = bphys::rotate(yawQuat(yaw), {o[0], o[1], o[2]});
                const world::TargetFrame frame{{q[0] + off.x, q[1] + off.y, q[2] + off.z}, {std::sin(yaw), 0, std::cos(yaw)}};
                std::vector<world::VisualTarget> cands;
                std::vector<std::pair<int, std::string>> who;   // (guard entity | -1, breakable instance)
                // (each at its centre, vf+0x11c: a character's proxy centre, an Item's body centre of mass)
                for (const Guard& g : m_guards) {
                    if (g.dead || g.s.noTarget || g.health <= 0) continue;
                    const std::array<float, 6>& pr = guardProxy(g);
                    cands.push_back({int(who.size()), {g.pos[0] + pr[3], g.pos[1] + pr[4] + pr[1], g.pos[2] + pr[5]}});
                    who.emplace_back(g.entity, std::string());
                }
                for (const Breakable& b : m_breakables) {
                    if (b.broken || !b.throwTarget || b.instance == c.instance) continue;
                    // (FUN_001fc6e8 channel 2: an Item's score x Entity.Item.TargetingScoreBiasThrow x its h_bc97ef2b,
                    // def+0x114, default 1 -- the fuse boxes' 0.05 puts them first)
                    world::VisualTarget v{int(who.size()), {b.pos[0], b.pos[1], b.pos[2]},
                                          tuned(t, "Entity.Item.TargetingScoreBiasThrow", 1.0f) * b.throwBias};
                    if (const world::Entity* be = w.Find(b.instance)) {
                        float centre[3];
                        if (p.ItemCentre(*be, centre)) v.position = {centre[0], centre[1], centre[2]};
                    }
                    cands.push_back(v);
                    who.emplace_back(-1, b.instance);
                }
                const auto ranked = world::RankVisualTargets(*ch, frame, cands);
                if (!ranked.empty()) {
                    const auto& [entity, instance] = who[size_t(ranked.front().entityId)];
                    c.target = entity, c.targetInstance = instance;
                    std::copy(ranked.front().position.begin(), ranked.front().position.end(), target);
                    haveTarget = true;
                }
            }
            // the launch: the item's place + ThrowOffset in his frame; at the target, else ThrowDist ahead; no
            // solution: ThrowVelocity at Move.Ground.Throw.NoTgtAngle up
            float throwOffset[3];
            tunedVec(t, "Entity.Character.Carry.ThrowOffset", kDefaults.throwOffset, throwOffset);
            const Quat qm = yawQuat(yaw);
            const world::Entity* e = w.Get(c.entity);
            const Vec3 from = (e ? at(e->world) : Vec3{p.Position()[0], p.Position()[1], p.Position()[2]}) +
                              bphys::rotate(qm, {throwOffset[0], throwOffset[1], throwOffset[2]});
            const float speed = tuned(t, "Entity.Character.Carry.ThrowVelocity", 30.0f);
            const float dist = tuned(t, "Entity.Character.Carry.ThrowDist", 26.0f);
            Vec3 to = haveTarget ? Vec3{target[0], target[1], target[2]}
                                 : Vec3{p.Position()[0], p.Position()[1], p.Position()[2]} + bphys::rotate(qm, {0, 0, dist});
            const float g = -tuned(t, "Havok.Default.Gravity", -9.8f) * tuned(t, "Entity.Character.Carry.ObjGravityScalar", kDefaults.objGravity);
            Vec3 v;
            if (!ballistic(from, to, speed, g, &v)) {
                const float a = tuned(t, "Entity.Character.Move.Ground.Throw.NoTgtAngle", kDefaults.noTargetAngle) * kDeg;
                v = bphys::rotate(qm, {0, std::sin(a) * speed, std::cos(a) * speed});
            }
            c.vel[0] = v.x, c.vel[1] = v.y, c.vel[2] = v.z;
            c.released = false;
            c.phase = CarryState::ThrowStart;
            const float face = haveTarget ? std::atan2(target[0] - p.Position()[0], target[2] - p.Position()[2]) : yaw;
            if (p.PlayAction(c.setDown ? "SetDown_Start" : "Throw_Start", face) <= 0) c.phase = CarryState::ThrowFinish;
            if (m_host.trace) {
                char line[300];
                std::snprintf(line, sizeof line, "carry %s %s at %s (%.2f %.2f %.2f) from (%.2f %.2f %.2f) velocity %.2f %.2f %.2f",
                              c.setDown ? "set down" : "throw", c.instance.c_str(),
                              haveTarget ? (c.target >= 0 ? "a guard" : c.targetInstance.c_str()) : "nothing", to.x, to.y, to.z,
                              p.Position()[0], p.Position()[1], p.Position()[2], v.x, v.y, v.z);
                m_host.trace(line);
            }
            return;
        }
        // CarrySlam + Triangle: the slam state 0xe
        if (triangle && p.HasAbility("CarrySlam")) {
            c.phase = CarryState::SlamStart;
            c.released = false;
            if (p.PlayAction("Slam_Start", yaw) <= 0) c.phase = CarryState::SlamFinish;
            if (m_host.trace) m_host.trace("carry slam " + c.instance);
        }
        return;
    }
    // not carrying: Circle with the Carry ability stomps (state 0xb), with the first Carry candidate in reach, if any
    if (!input.circle || !p.HasAbility("Carry") || p.State() != Player::Mode::Ground) return;
    const world::VisualTargeting* ch = p.TargetChannel(kCarryChannel);
    const float* q = p.Position();
    const float yaw = p.Yaw();
    std::string pick;
    float pickPos[3]{};
    if (ch) {
        const float* o = p.TargetOffset();
        const Vec3 off = bphys::rotate(yawQuat(yaw), {o[0], o[1], o[2]});
        const world::TargetFrame frame{{q[0] + off.x, q[1] + off.y, q[2] + off.z}, {std::sin(yaw), 0, std::cos(yaw)}};
        std::vector<world::VisualTarget> cands;
        std::vector<const Breakable*> items;
        for (const Breakable& b : m_breakables) {
            if (b.broken || !b.carryable || b.held || b.health <= 0) continue;
            const bool busyItem = std::any_of(m_carry.begin(), m_carry.end(), [&](const CarryState& o) { return o.instance == b.instance; }) ||
                                  std::any_of(m_flying.begin(), m_flying.end(), [&](const Flying& f) { return f.instance == b.instance; });
            if (busyItem) continue;
            world::VisualTarget v{int(items.size()), {b.pos[0], b.pos[1], b.pos[2]}};
            if (const world::Entity* be = w.Find(b.instance)) {   // (its centre, vf+0x11c)
                float centre[3];
                if (p.ItemCentre(*be, centre)) v.position = {centre[0], centre[1], centre[2]};
            }
            cands.push_back(v);
            items.push_back(&b);
        }
        // the first ranked within Carry.TargetRadiusMax of his feet (FUN_001978f0: the target's centre, squared)
        const float r = kDefaults.radiusMax[p.HasAbility("CombatUp8") ? 1 : 0];
        for (const world::VisualTarget& v : world::RankVisualTargets(*ch, frame, cands)) {
            const float dx = v.position[0] - q[0], dy = v.position[1] - q[1], dz = v.position[2] - q[2];
            if (dx * dx + dy * dy + dz * dz > r * r) continue;
            pick = items[size_t(v.entityId)]->instance;
            std::copy(v.position.begin(), v.position.end(), pickPos);
            break;
        }
    }
    input.circle = false;
    CarryState c;
    c.who = &p;
    c.phase = CarryState::Stomp;
    c.instance = pick;
    toArr(yawQuat(yaw), c.qStart);
    // sub 0 turns him to the target over the stomp (the cosine-eased slerp toward it)
    const float face = pick.empty() ? yaw : std::atan2(pickPos[0] - q[0], pickPos[2] - q[2]);
    toArr(yawQuat(face), c.qTarget);
    const char* clip = p.HasAbility("CombatUp8") ? "Attack_MegaStomp_Start" : "Attack_Stomp_Start";
    if (p.PlayAction(clip, yaw) <= 0) return;
    m_carry.push_back(c);
    if (m_host.trace) m_host.trace(pick.empty() ? std::string("carry stomp") : "carry stomp at " + pick);
}

// ---------------------------------------------------------------- the carry states' frames
bool Actors::carryTargetPose(const CarryState& c, float t, world::Mat4* out) const {
    // FUN_00142ba0 sub 1: the cubic Bezier from the item's place over its own x / z at the bone's height + ArcHeight,
    // then the bone + ArcHeight, to the bone (FUN_000daabc: the character's attach bone); the turn slerped to the
    // target turn and the offset from none to the centred one, both on the cosine ease
    world::World& w = *m_host.world;
    const world::Entity* pe = w.Get(c.who->EntityId());
    if (!pe) return false;
    const Vec3 B = at(w.ObjectPose(*pe, carryBone(w, *pe, m_host.tuning), ""));
    const float arc = tuned(m_host.tuning, "Entity.Character.Carry.ArcHeight", kDefaults.arcHeight);
    const Vec3 P0{c.start[0], c.start[1], c.start[2]}, P1{c.start[0], B.y + arc, c.start[2]}, P2{B.x, B.y + arc, B.z}, P3 = B;
    const float u = 1 - t;
    const Vec3 bez = P0 * (u * u * u) + P1 * (3 * u * u * t) + P2 * (3 * u * t * t) + P3 * (t * t * t);
    const float e = ease(t);
    const Quat qm = yawQuat(c.who->Yaw());
    const Vec3 off = bphys::rotate(qm, Vec3{c.offset[0], c.offset[1], c.offset[2]} * e);
    *out = pose(slerp(fromArr(c.qStart), fromArr(c.qTarget), e), bez + off);
    return true;
}

void Actors::releaseCarry(CarryState& c, const float vel[3], const float spin[3], float lifetime) {
    world::World& w = *m_host.world;
    Player* phys = m_host.collision ? m_host.collision : m_host.player;
    world::Entity* e = w.Get(c.entity);
    if (e) e->attachTo = -1, e->attachBone = -1, e->attachPart = -1;
    c.who->SetCarryAnimSet(false);
    if (!e || !phys) return;
    Breakable* b = breakable(c.instance);
    Flying f;
    f.instance = c.instance, f.entity = c.entity, f.mass = c.mass, f.lifetime = lifetime, f.thrower = c.who;
    f.body = phys->LaunchItem(*e, {vel[0], vel[1], vel[2]}, {spin[0], spin[1], spin[2]}, 1, c.mass,
                              tuned(m_host.tuning, "Entity.Character.Carry.ObjGravityScalar", kDefaults.objGravity));
    std::copy(vel, vel + 3, f.prevVel);
    if (b) b->held = false;
    m_flying.push_back(f);
    if (m_host.trace) {
        char line[160];
        std::snprintf(line, sizeof line, "carry released %s mass %.1f velocity %.2f %.2f %.2f", c.instance.c_str(), c.mass, vel[0], vel[1], vel[2]);
        m_host.trace(line);
    }
}

void Actors::dropCarry(CarryState& c) {
    // FUN_00121fa8 with no item: detached, its physics back (it falls where it is)
    const float zero[3]{0, 0, 0};
    if (!c.instance.empty() && c.phase != CarryState::Stomp) releaseCarry(c, zero, zero, -1);
    c.instance.clear();
}

void Actors::forgetCarry(const Player* p) {
    for (CarryState& c : m_carry)
        if (c.who == p) {
            if (c.attached || c.phase == CarryState::Arc) {
                if (world::Entity* e = m_host.world ? m_host.world->Get(c.entity) : nullptr) {
                    e->attachTo = -1;
                    m_host.world->Remove(c.entity);
                }
                if (Breakable* b = breakable(c.instance)) b->broken = true;
            }
            c.instance.clear();
        }
    std::erase_if(m_carry, [&](const CarryState& c) { return c.who == p; });
    for (Flying& f : m_flying)
        if (f.thrower == p) f.thrower = nullptr;
}

void Actors::updateCarry(float dt) {
    world::World& w = *m_host.world;
    const Tuning* t = m_host.tuning;
    Player* phys = m_host.collision ? m_host.collision : m_host.player;
    for (size_t i = 0; i < m_carry.size();) {
        CarryState& c = m_carry[i];
        Player& p = *c.who;
        world::Entity* pe = w.Get(p.EntityId());
        const bool action = p.ActionTime() >= 0;
        const float progress = action && p.ActionLength() > 0 ? std::min(1.0f, p.ActionTime() / p.ActionLength()) : 1.0f;
        // another character now (a switch), dead, or gone: what he holds drops
        bool end = !pe || p.Dead() || p.Character() != Player::Kind::Murray;
        // "If Murray takes damage while carrying an item, he will drop it."
        if (c.hurts >= 0 && c.hurts != p.Hurts() && c.phase != CarryState::Stomp) end = true;
        c.hurts = p.Hurts();
        if (end) {
            dropCarry(c);
            p.SetCarryAnimSet(false);
            m_carry.erase(m_carry.begin() + long(i));
            continue;
        }
        switch (c.phase) {
        case CarryState::Stomp: {
            // sub 0: the turn toward the target on the clip's ease
            {
                const Quat q = slerp(fromArr(c.qStart), fromArr(c.qTarget), ease(progress));
                p.Face(std::atan2(2 * (q.w * q.y + q.x * q.z), 1 - 2 * (q.y * q.y + q.x * q.x)));
            }
            if (action && progress < 1) break;
            Breakable* b = c.instance.empty() ? nullptr : breakable(c.instance);
            if (!b || b->broken || b->held) {   // no target: back to the ground state
                m_carry.erase(m_carry.begin() + long(i));
                continue;
            }
            // sub 1's first frame: the item detached from its owner (a dispenser), its own entity, its body out of the
            // world while carried, its mass (bbox volume x Move.Ground.Throw.ItemDensity, at least 1, when it has none)
            int id = w.Find(c.instance) ? w.Find(c.instance)->id : -1;
            if (id < 0 && m_host.adopt) id = m_host.adopt(c.instance);
            world::Entity* e = w.Get(id);
            if (!e) {
                m_carry.erase(m_carry.begin() + long(i));
                continue;
            }
            for (Dispenser& d : m_dispensers)
                if (d.item == id) {
                    // (the carry broadcast 0x600ae700 to a listening dispenser: it dispenses the next)
                    d.item = -1, d.itemInstance.clear();
                    if (d.keepAttached) d.state = 1, d.sub = 0, d.time = 0;
                }
            e->attachTo = -1, e->attachBone = -1, e->attachPart = -1;
            if (phys) phys->RemoveProp(c.instance);
            c.entity = id;
            float lo[3], hi[3];
            toArr(world::RigidQuat(e->world), c.qStart);
            c.mass = b->mass;
            if (c.mass <= 0) {
                // (vf+0xa0 = FUN_000dac64: the model's GeomDef box -- retail's outdoor trash can: mass 466.2, RPCS3 r5)
                c.mass = 1;
                if (modelBox(w, *e, lo, hi))
                    c.mass = std::max(1.0f, (hi[0] - lo[0]) * (hi[1] - lo[1]) * (hi[2] - lo[2]) *
                                                 tuned(t, "Entity.Character.Move.Ground.Throw.ItemDensity", kDefaults.density));
            }
            const Vec3 s = at(e->world);
            c.start[0] = s.x, c.start[1] = s.y, c.start[2] = s.z;
            // the target turn (Carry.TargetRotation in his frame) and the offset that puts the item's box centred on
            // the hands, its bottom on them, + Carry.TargetOffset (in his frame)
            float rotDeg[3], tOff[3];
            tunedVec(t, "Entity.Character.Carry.TargetRotation", kDefaults.targetRotation, rotDeg);
            tunedVec(t, "Entity.Character.Carry.TargetOffset", kDefaults.targetOffset, tOff);
            // "his frame" is his entity's matrix (FUN_00142ba0 sub 1's first frame reads param_1 +0x60): sub 0
            // writes each turn step to his body and the entity takes it after the frame's physics step; sub 1 starts in
            // the frame sub 0's clip ends, so the matrix still holds the turn's previous step, not its end (RPCS3
            // carry1 at its slow frame rate: Murray at yaw 23.3 one sample before 0.2, the record's yaw +5 = -18 + 23).
            // Ours: this frame's player update placed the entity with the yaw the carry set last frame -- the same step.
            const Quat qm = pe ? world::RigidQuat(pe->world) : yawQuat(p.Yaw());
            const Quat qt = qm * eulerQuat(rotDeg);
            toArr(qt, c.qTarget);
            Vec3 off{0, 0, 0};
            if (phys && phys->ItemLocalBox(*e, lo, hi)) {
                const Vec3 centre = bphys::rotate(qt, {(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f});
                float ylo = 1e30f, yhi = -1e30f;
                for (int k = 0; k < 8; ++k) {
                    const Vec3 corner = bphys::rotate(qt, {k & 1 ? hi[0] : lo[0], k & 2 ? hi[1] : lo[1], k & 4 ? hi[2] : lo[2]});
                    ylo = std::min(ylo, corner.y), yhi = std::max(yhi, corner.y);
                }
                off = bphys::rotateInv(qm, {-centre.x, (yhi - ylo) * 0.5f - centre.y, -centre.z});
            }
            c.offset[0] = off.x + tOff[0], c.offset[1] = off.y + tOff[1], c.offset[2] = off.z + tOff[2];
            p.SetCarryAnimSet(true);
            c.phase = CarryState::Arc;
            if (p.PlayAction("Attack_Stomp_Arc", p.Yaw()) <= 0) c.phase = CarryState::Finish;
            if (m_host.trace) {
                char line[200];
                const bool box = modelBox(w, *e, lo, hi);
                std::snprintf(line, sizeof line, "carry picked up %s (box %.2f %.2f %.2f .. %.2f %.2f %.2f, mass %.1f)", c.instance.c_str(),
                              box ? lo[0] : 0, box ? lo[1] : 0, box ? lo[2] : 0, box ? hi[0] : 0, box ? hi[1] : 0, box ? hi[2] : 0, c.mass);
                m_host.trace(line);
            }
            [[fallthrough]];
        }
        case CarryState::Arc: {
            world::Entity* e = w.Get(c.entity);
            if (!e) {
                m_carry.erase(m_carry.begin() + long(i));
                continue;
            }
            world::Mat4 m;
            const bool arcing = c.phase == CarryState::Arc && p.ActionTime() >= 0 && p.ActionLength() > 0 &&
                                p.ActionTime() < p.ActionLength();
            const float u = arcing ? p.ActionTime() / p.ActionLength() : 1.0f;
            if (carryTargetPose(c, u, &m)) w.SetTransform(*e, m);
            if (arcing) break;
            // sub 2: FUN_00121fa8 attaches it to the bone where it arrived; Attack_Stomp_Finish. The local pose is taken
            // against the bone's whole frame (0x143db8: FUN_000daabc, its inverse x the item's matrix), but the record's
            // last argument 1 sets flag 0x40000000: each frame (FUN_000d7a00) the frame's turn is Murray's own, only its
            // place the bone's -- the item keeps level and turns only with him, not with the bone's swing
            if (pe) {
                const std::string bone = carryBone(w, *pe, t);
                const world::Mat4 local = w.ObjectPose(*pe, bone, "").inverseAffine() * e->world;
                w.Attach(*e, *pe, bone, "", local);
                e->attachEntityTurn = true;
                if (static const bool carryTrace = std::getenv("SLY4_CARRY_TRACE") != nullptr; carryTrace && m_host.trace) {
                    const world::Mat4 b = pe->world.inverseAffine() * w.ObjectPose(*pe, bone, "");
                    char line[260];
                    std::snprintf(line, sizeof line, "carry attach bone %s in Murray's frame x %.3f %.3f %.3f z %.3f %.3f %.3f; local x %.3f %.3f %.3f at %.2f %.2f %.2f",
                                  bone.c_str(), b.at(0, 0), b.at(1, 0), b.at(2, 0), b.at(0, 2), b.at(1, 2), b.at(2, 2), local.at(0, 0), local.at(1, 0),
                                  local.at(2, 0), local.at(0, 3), local.at(1, 3), local.at(2, 3));
                    m_host.trace(line);
                }
            }
            c.attached = true;
            c.phase = CarryState::Finish;
            if (m_host.trace) m_host.trace("carry attached " + c.instance);
            p.PlayAction("Attack_Stomp_Finish", p.Yaw());
            break;
        }
        case CarryState::Finish:
            if (!action || progress >= 1) c.phase = CarryState::Held;
            break;
        case CarryState::Held:
            break;
        case CarryState::ThrowStart:
            if (action && progress < 1) break;
            {
                // sub 1: detached and launched; the onThrow event; a spin in Move.Ground.Throw.AVelRange (degrees / s
                // in the item's frame); Throw_Finish
                Vec3 spin{0, 0, 0};
                if (const world::Entity* e = w.Get(c.entity); e && !c.setDown) {
                    float lo[3], hi[3];
                    tunedVec(t, "Entity.Character.Move.Ground.Throw.AVelRange.Min", kDefaults.spinMin, lo);
                    tunedVec(t, "Entity.Character.Move.Ground.Throw.AVelRange.Max", kDefaults.spinMax, hi);
                    const Vec3 local{lo[0] + (hi[0] - lo[0]) * random(0, 1), lo[1] + (hi[1] - lo[1]) * random(0, 1),
                                     lo[2] + (hi[2] - lo[2]) * random(0, 1)};
                    spin = bphys::rotate(world::RigidQuat(e->world), local * kDeg);
                }
                if (world::Entity* e = w.Get(c.entity); e && e->lifetime && !c.setDown) {
                    for (auto n = e->lifetime->def.FirstChild("state"); n; n = n.NextSibling("state"))
                        if (const char* name = n.GetString("Name"); name && ape::HashName(name) == 0xdce7f847u) {
                            e->lifetime->ChangeState(name);
                            break;
                        }
                }
                const float sp[3]{spin.x, spin.y, spin.z};
                const float zero[3]{0, 0, 0};
                releaseCarry(c, c.setDown ? zero : c.vel, sp, -1);
                c.instance.clear(), c.attached = false;
                c.phase = CarryState::ThrowFinish;
                p.PlayAction(c.setDown ? "SetDown_Finish" : "Throw_Finish", p.Yaw());
            }
            break;
        case CarryState::ThrowFinish:
        case CarryState::SlamFinish:
            if (!action || progress >= 1) {
                m_carry.erase(m_carry.begin() + long(i));
                continue;
            }
            break;
        case CarryState::SlamStart: {
            const float release = tuned(t, "Entity.Character.Move.Ground.Slam.ReleaseTime", kDefaults.releaseTime);
            if (action && progress < 1 && p.ActionTime() < release) break;
            // sub 1: dropped at Slam.ReleaseVel (his frame), no spin, Slam.ItemLifetimeMax left to live; Slam_Finish
            float rv[3];
            tunedVec(t, "Entity.Character.Move.Ground.Slam.ReleaseVel", kDefaults.releaseVel, rv);
            const Vec3 v = bphys::rotate(yawQuat(p.Yaw()), {rv[0], rv[1], rv[2]});
            const float vel[3]{v.x, v.y, v.z}, zero[3]{0, 0, 0};
            releaseCarry(c, vel, zero, tuned(t, "Entity.Character.Move.Ground.Slam.ItemLifetimeMax", kDefaults.itemLifetime));
            c.instance.clear(), c.attached = false;
            c.phase = CarryState::SlamFinish;
            p.PlayAction("Slam_Finish", p.Yaw());
            break;
        }
        }
        // (developers: SLY4_CARRY_TRACE: the clip and the held item's turn / place in Murray's frame each frame)
        if (static const bool carryTrace = std::getenv("SLY4_CARRY_TRACE") != nullptr; carryTrace && m_host.trace && c.attached && pe)
            if (const world::Entity* e = w.Get(c.entity)) {
                const world::Mat4 rel = pe->world.inverseAffine() * e->world;
                char line[260];
                std::snprintf(line, sizeof line, "carry held %s clip %s rel x %.3f %.3f %.3f z %.3f %.3f %.3f at %.2f %.2f %.2f",
                              p.Grounded() ? "ground" : "air", pe->player.clip ? pe->player.clip->name.c_str() : "-",
                              rel.at(0, 0), rel.at(1, 0), rel.at(2, 0), rel.at(0, 2), rel.at(1, 2), rel.at(2, 2), rel.at(0, 3), rel.at(1, 3), rel.at(2, 3));
                m_host.trace(line);
            }
        // the carried item's breakable record follows it (the throw channel, the hits)
        if (Breakable* b = c.instance.empty() ? nullptr : breakable(c.instance))
            if (const world::Entity* e = w.Get(c.entity)) b->pos[0] = e->world.at(0, 3), b->pos[1] = e->world.at(1, 3), b->pos[2] = e->world.at(2, 3);
        ++i;
    }
}

// ---------------------------------------------------------------- the flying items: impacts, lifetimes, rest
void Actors::carryContacts(const bphys::ContactEvent& contact) {
    // FUN_001fb910: an Item's impact damages itself by (speed - impactSpeedMin) x ImpactDamageScalar, at most
    // impactDamageMax (the contact's approach speed)
    const float speed = -contact.separatingVelocity;
    if (!(speed > 0)) return;
    auto impact = [&](Breakable& b, const std::string& by) {
        if (b.broken || b.health <= 0 || speed <= b.impactSpeedMin || b.requiredDamageTypes) return;
        const float damage = std::min(b.impactDamageMax, (speed - b.impactSpeedMin) * b.damageScales[size_t(PropDamage::Impact)]);
        if (!(damage > 0)) return;
        if (m_host.trace && !by.empty()) {
            char line[200];
            std::snprintf(line, sizeof line, "carry impact %s on %s: speed %.2f damage %.2f", by.c_str(), b.instance.c_str(), speed, damage);
            m_host.trace(line);
        }
        applyPropDamage(b, damage);
    };
    Player* phys = m_host.collision ? m_host.collision : m_host.player;
    for (Flying& f : m_flying) {
        if (f.body != contact.a && f.body != contact.b) continue;
        // a released item keeps the carried mode (+0x1b0 bits 8-9, set at the pick-up) until it rests: FUN_001fd7d8
        // then hands the impact to the Item it meets as well (its vf+0x14c, FUN_001fb910 with its own bounds)
        const uint32_t other = phys ? phys->PropOfBody(f.body == contact.a ? contact.b : contact.a) : 0;
        if (other)
            for (Breakable& o : m_breakables)
                if (ape::HashName(o.instance) == other) impact(o, f.instance);
        if (Breakable* b = breakable(f.instance)) impact(*b, std::string());
    }
}

const std::array<float, 6>& Actors::guardProxy(const Guard& g) {
    auto proxy = m_proxyOf.find(g.def);
    if (proxy == m_proxyOf.end()) {
        std::array<float, 6> pr{0.65f, 1.0f, 0.5f, 0, 0, 0};   // (the PHYSICS component's own defaults)
        if (m_host.player && m_host.world) m_host.player->CharacterProxy(m_host.world->Def(g.def), pr.data(), pr.data() + 3);
        proxy = m_proxyOf.emplace(g.def, pr).first;
    }
    return proxy->second;
}

void Actors::updateFlying(float dt) {
    world::World& w = *m_host.world;
    Player* phys = m_host.collision ? m_host.collision : m_host.player;
    bphys::World* physics = phys ? phys->CollisionWorld() : nullptr;
    for (size_t i = 0; i < m_flying.size();) {
        Flying& f = m_flying[i];
        f.age += dt;
        world::Entity* e = w.Get(f.entity);
        Breakable* b = breakable(f.instance);
        const bphys::Body* body = physics ? physics->body(f.body) : nullptr;
        if (!e || !b || b->broken || !body) {
            if (phys) phys->RemoveItemBody(f.body);
            m_flying.erase(m_flying.begin() + long(i));
            continue;
        }
        phys->UpdateItemTransform(w, *e, f.body);
        b->pos[0] = e->world.at(0, 3), b->pos[1] = e->world.at(1, 3), b->pos[2] = e->world.at(2, 3);
        // a guard it meets (FUN_00126e04, a dynamic body: the speed x its mass x Damage.ImpactScalarDyn); the item's
        // own impact handler sees the character too (FUN_001fb910: destroyOnCharacterImpact, the impact bounds)
        const Vec3 v = body->linVel;
        const float speed = bphys::len(v);
        const bphys::Aabb box = body->aabb;
        for (Guard& g : m_guards) {
            if (g.dead) continue;
            if (std::find(f.hitGuards.begin(), f.hitGuards.end(), g.entity) != f.hitGuards.end()) continue;
            // (his character proxy: the PHYSICS component's Size -- radius max(x, z), half height y -- over Offset)
            const std::array<float, 6>& pr = guardProxy(g);
            const float r = std::max(pr[0], pr[2]);
            const float cx = g.pos[0] + pr[3], cz = g.pos[2] + pr[5], y0 = g.pos[1] + pr[4];
            if (cx + r < box.lo.x || cx - r > box.hi.x || cz + r < box.lo.z || cz - r > box.hi.z ||
                y0 + 2 * pr[1] < box.lo.y || y0 > box.hi.y)
                continue;
            f.hitGuards.push_back(g.entity);
            const float damage = speed * f.mass * tuned(m_host.tuning, "Entity.Character.Damage.ImpactScalarDyn", 0.05f);
            if (damage > 0) {
                // (the damage message's kind 0, a thrown object: FUN_00031e58 takes AI.ThrownObjDamageAmount instead
                // when AI.ThrownObjDamageEnable)
                const float from[3]{e->world.at(0, 3), e->world.at(1, 3), e->world.at(2, 3)};
                if (m_host.trace) m_host.trace("guard " + g.name + " hit by " + f.instance + " (impact " + std::to_string(int(damage)) + ")");
                receive(g, damage, from, HitKind::Thrown, 0, f.thrower != nullptr);
            }
            const float self = b->destroyOnCharacterImpact ? b->maxHealth :
                speed > b->impactSpeedMin ? std::min(b->impactDamageMax, (speed - b->impactSpeedMin) * b->damageScales[size_t(PropDamage::Impact)]) : 0.0f;
            if (self > 0 && !b->broken) applyPropDamage(*b, self);
        }
        // the slam's lifetime (FUN_001fcab8: +0x1a8 passed: "destroy")
        if (!b->broken && f.lifetime >= 0 && f.age >= f.lifetime) applyPropDamage(*b, b->health);
        if (b->broken) {
            phys->RemoveItemBody(f.body);
            m_flying.erase(m_flying.begin() + long(i));
            continue;
        }
        // at rest again: a placed prop where it stopped (its fixed body: hit, carried, broken as before)
        f.rest = speed < 0.1f && bphys::len(body->angVel) < 0.1f ? f.rest + dt : 0.0f;
        if (f.rest > 0.5f || !body->active) {
            if (m_host.trace) {
                char line[160];
                std::snprintf(line, sizeof line, "carry rest %s at %.2f %.2f %.2f", f.instance.c_str(), b->pos[0], b->pos[1], b->pos[2]);
                m_host.trace(line);
            }
            phys->RemoveItemBody(f.body);
            phys->AddFixedItemBody(*e);
            m_flying.erase(m_flying.begin() + long(i));
            continue;
        }
        ++i;
    }
}

// ---------------------------------------------------------------- the barrel dispensers (h_b47d3a95)
void Actors::AddDispenser(int entity) {
    if (!m_host.world) return;
    const world::Entity* e = m_host.world->Get(entity);
    if (!e || !e->def || !e->def->node || e->def->node.NameHash() != kDispenserClass) return;
    const ape::XmbNode n = e->def->node;
    Dispenser d;
    d.entity = entity;
    if (const char* s = n.GetString(kDispenserItem)) d.itemDef = s;
    if (const char* s = n.GetString(kDispenserBone)) d.bone = s;
    n.GetFloat(kDispenserDelay, &d.delay, 3.0f);
    n.GetBool(kDispenserKeep, &d.keepAttached, false);
    // the constructor: machine 0 in state 1 (dispense at once)
    d.state = 1, d.sub = 0;
    if (!d.itemDef.empty()) m_dispensers.push_back(d);
}

void Actors::updateDispensers(float dt) {
    world::World& w = *m_host.world;
    Player* phys = m_host.collision ? m_host.collision : m_host.player;
    for (Dispenser& d : m_dispensers) {
        world::Entity* self = w.Get(d.entity);
        if (!self) continue;
        // its item destroyed (the broadcast 0xabb250ae): the next one
        if (d.item >= 0) {
            const Breakable* b = breakable(d.itemInstance);
            if (!w.Get(d.item) || !b || b->broken) {
                d.item = -1, d.itemInstance.clear();
                if (d.state == 0) d.state = 1, d.sub = 0;
            }
        }
        if (d.state != 1) continue;
        if (d.sub == 0) {
            // sub 0: the item spawned on its bone, held (0x10000) for the delay; onDispense (TimeInState = the delay)
            if (!m_host.spawnItem) continue;
            const world::Mat4 where = d.bone.empty() ? self->world : w.ObjectPose(*self, d.bone, "");
            d.item = m_host.spawnItem(d.itemDef, where);
            world::Entity* item = w.Get(d.item);
            if (!item) {
                d.state = 0;
                continue;
            }
            d.itemInstance = item->name;
            if (!d.bone.empty()) w.Attach(*item, *self, d.bone, "", world::Mat4{});
            if (Breakable* b = breakable(d.itemInstance)) b->held = true;
            if (self->lifetime) {
                self->lifetime->vars.floats[ape::HashName("TimeInState")] = d.delay;
                self->lifetime->ChangeState("onDispense");
            }
            d.sub = 1, d.time = 0;
            if (m_host.trace) m_host.trace("dispenser " + self->name + " dispensed " + d.itemInstance);
            continue;
        }
        // sub 1: after the delay the item may be carried (0x10000 cleared); detached unless h_91863f0b
        d.time += dt;
        if (d.time < d.delay) continue;
        if (world::Entity* item = w.Get(d.item)) {
            if (!d.keepAttached) item->attachTo = -1, item->attachBone = -1, item->attachPart = -1;
            if (Breakable* b = breakable(d.itemInstance)) {
                b->held = false;
                b->pos[0] = item->world.at(0, 3), b->pos[1] = item->world.at(1, 3), b->pos[2] = item->world.at(2, 3);
            }
            // (its fixed body where it came to rest on the bone)
            if (phys) phys->RemoveProp(d.itemInstance), phys->AddFixedItemBody(*item);
        }
        d.state = 0, d.sub = 0;
    }
}

}  // namespace cane::sly4
