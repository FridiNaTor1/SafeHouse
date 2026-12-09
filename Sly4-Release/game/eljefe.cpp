// El Jefe, Japan's boss: see eljefe.h. The EBOOT's functions named in the comments are the original's
// (BCUS98247 01.00; the decompiler's output is not in the repository).
#include "eljefe.h"

#include "player.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#include "director.h"
#include "name_hash.h"
#include "world/world.h"
#include "xmbl.h"

namespace cane::sly4 {

namespace {
constexpr float kPi = 3.14159265f;
const uint32_t kTower1 = ape::HashName("Tower1"), kTower2 = ape::HashName("Tower2"), kTower3 = ape::HashName("Tower3");
float dist2(const float* a, const float* b) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return dx * dx + dy * dy + dz * dz;
}
float distXZ2(const float* a, const float* b) {
    const float dx = a[0] - b[0], dz = a[2] - b[2];
    return dx * dx + dz * dz;
}
}  // namespace

float ElJefe::tf(const char* key, float def) const { return m_host.tuning ? m_host.tuning->Float(key, def) : def; }
std::string ElJefe::ts(const char* key) const { return m_host.tuning ? m_host.tuning->String(key) : std::string(); }

void ElJefe::trace(const char* fmt, ...) const {
    if (!m_host.trace) return;
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    m_host.trace(line);
}

void ElJefe::Clear() {
    world::World* w = m_host.world;
    for (Ball& b : m_balls)
        if (w && w->Get(b.entity)) w->Remove(b.entity);
    for (Cell& c : m_cells)
        if (w && c.entity >= 0 && w->Get(c.entity)) w->Remove(c.entity);
    m_balls.clear();
    for (const auto& [id, t] : m_dying)
        if (w && w->Get(id)) w->Remove(id);
    m_dying.clear();
    for (Cell& c : m_cells) c = Cell{};
    for (Ring& r : m_rings) r = Ring{};
    m_collected.clear();
    m_broken.clear();
    m_restoredTo = 0;
    m_pendingGoal.clear();
    m_entity = -1;
    m_state = -1;
    m_throwRadius = false;
    m_slots.clear();
}

// the storm's next strike: LightningMinTime .. LightningMaxTime from now (FUN_0004a5a8 / FUN_0004b4a8; their RNG is the
// game's shared one, ours a private xorshift: the same spread, repeatable)
float ElJefe::nextLightning() {
    m_rng ^= m_rng << 13, m_rng ^= m_rng >> 17, m_rng ^= m_rng << 5;
    const float lo = tf("Entity.ElJefe.LightningMinTime", 2), hi = tf("Entity.ElJefe.LightningMaxTime", 4);
    return lo + (hi - lo) * float(m_rng & 0xffff) / 65536.0f;
}

// a tower's fight begins (FUN_0004ccf8 on its start trigger, FUN_0004979c / FUN_00049c58 / FUN_00049e78 at its goal):
// the pole at its edge is hidden (vf58(0): INST_BannerPoleA1000 / 1001 / 1002; Tower1 also INST_FallingWalkwayA1000;
// RPCS3's Tower1 fight has no banner pole at the camera's left, build/ref/j6)
void ElJefe::towerBegins(int tower) {
    if (!m_host.visible) return;
    m_host.visible("INST_BannerPoleA100" + std::to_string(tower - 1), false);
    if (tower == 1) m_host.visible("INST_FallingWalkwayA1000", false);
    trace("eljefe: Tower%d's fight begins", tower);
}

int ElJefe::towerOf(uint32_t stage) const { return stage == kTower1 ? 1 : stage == kTower2 ? 2 : stage == kTower3 ? 3 : 0; }

// FUN_0004a5a8: the stage triggers, the health, where the job's goal puts him
void ElJefe::Start(int entity, const std::string& goal) {
    const int restored = entity == m_entity ? m_restoredTo : 0;   // (caught up with a goal: the boxes already ran)
    Clear();
    m_restoredTo = restored;
    m_entity = entity;
    m_healthMax = m_health = tf("Entity.ElJefe.Health", 900);
    m_hits = 0, m_patternPos = 0, m_slot = -1, m_stage = 0, m_traverse = 0, m_arrived = false;
    for (bool& b : m_towerStarted) b = false;
    m_tower3Grid = false;
    m_lightning = nextLightning();
    m_slots.assign(32, Slot{});
    // Trigger_EJA_S<nn>_<mm>: the section (nn - 1) it belongs to, its stage Entity.ElJefe.Stage<mm>
    if (m_host.player)
        for (const std::string& t : m_host.player->TriggerNames("Trigger_EJA_S")) {
            if (t.size() < 18) continue;
            const int nn = std::atoi(t.substr(13, 2).c_str()), mm = std::atoi(t.c_str() + 16);
            if (mm < 1 || mm > 32) continue;
            char key[64];
            std::snprintf(key, sizeof key, "Entity.ElJefe.Stage%d", mm);
            Slot& s = m_slots[size_t(mm - 1)];
            s.trigger = t, s.section = nn - 1, s.stage = ape::HashName(ts(key));
        }
    // (the goal: Defeat El Jefe -> Tower3's fight, (Tower2), (Tower1); Get to Tower3 / Tower2: the sections between)
    auto slotOf = [&](uint32_t stage) {
        for (size_t i = 0; i < m_slots.size(); ++i)
            if (m_slots[i].stage == stage) return int(i);
        return -1;
    };
    const uint32_t g = ape::HashName(goal);
    if (g == ape::HashName("Defeat El Jefe")) {
        m_towerStarted[0] = m_towerStarted[1] = m_towerStarted[2] = true, m_arrived = true;
        m_traverse = 7, m_slot = slotOf(kTower3), m_stage = kTower3;
        m_health = m_healthMax * tf("Entity.ElJefe.Tower2Threshold", 0.2f);
    } else if (g == ape::HashName("Defeat El Jefe (Tower2)")) {
        m_towerStarted[0] = true, m_arrived = true;
        m_traverse = 5, m_slot = slotOf(kTower2), m_stage = kTower2;
        m_health = m_healthMax * tf("Entity.ElJefe.Tower1Threshold", 0.66f);
    } else if (g == ape::HashName("Defeat El Jefe (Tower1)")) {
        m_towerStarted[0] = true, m_arrived = true;
        m_traverse = 2, m_slot = slotOf(kTower1), m_stage = kTower1;
    } else if (g == ape::HashName("Get to Tower3")) {
        m_towerStarted[0] = m_towerStarted[1] = true, m_arrived = true;
        m_traverse = 6;
        m_health = m_healthMax * tf("Entity.ElJefe.Tower2Threshold", 0.2f);
    } else if (g == ape::HashName("Get to Tower2")) {
        m_towerStarted[0] = true, m_arrived = true;
        m_traverse = 3;
        m_health = m_healthMax * tf("Entity.ElJefe.Tower1Threshold", 0.66f);
    }
    placeAtNode();
    for (int t = 1; t <= 3; ++t)
        if (m_towerStarted[t - 1]) towerBegins(t);
    {
        const int upTo = g == ape::HashName("Defeat El Jefe") || g == ape::HashName("Get to Tower3") ? 4
                         : g == ape::HashName("Defeat El Jefe (Tower2)")                             ? 3
                         : g == ape::HashName("Get to Tower2")                                       ? 2
                         : g == ape::HashName("Defeat El Jefe (Tower1)")                             ? 1 : 0;
        if (upTo > m_restoredTo) restoreTowers(upTo), m_restoredTo = upTo;
    }
    // (FUN_0004a5a8 ends in state 4, FireBall_Idle, whatever the goal: RPCS3 at Defeat El Jefe (Tower1) starts its
    // small ring at 0.95 s, after that clip)
    setState(FireIdle);
    trace("eljefe: start at %s, traverse %d, health %.0f / %.0f", goal.c_str(), m_traverse, m_health, m_healthMax);
}

void ElJefe::GoalActivated(const std::string& goal) {
    if (m_entity < 0) return;
    static const char* order[] = {"Get to Tower1", "Defeat El Jefe (Tower1)", "Get to Tower2", "Defeat El Jefe (Tower2)", "Get to Tower3", "Defeat El Jefe"};
    static const int traverse[] = {0, 2, 3, 5, 6, 7};
    for (int i = 0; i < 6; ++i)
        if (ape::HashName(goal) == ape::HashName(order[i]) && m_traverse < traverse[i]) {
            if (m_state == Traverse) {
                m_pendingGoal = goal;   // (his jump / IGC ends first: Update takes it up then)
                return;
            }
            const float health = m_health;
            const int entity = m_entity;
            Start(entity, goal);
            m_health = std::min(m_health, health);
            trace("eljefe: caught up with %s", goal.c_str());
        }
}

// his node on the path: SAIProxyPt_ElJefe<traverse + 1>
void ElJefe::placeAtNode() {
    world::World* w = m_host.world;
    world::Entity* e = w ? w->Get(m_entity) : nullptr;
    if (!e) return;
    char name[40];
    std::snprintf(name, sizeof name, "SAIProxyPt_ElJefe%02d", std::min(m_traverse, 7) + 1);
    world::Mat4 at;
    if (!w->PointWorld(name, &at)) return;
    // (he stands on the floor under the point, as his character body does: RPCS3 has him at y 329.157 on Tower1's
    // tiles, SAIProxyPt_ElJefe03 is at 329.07 -- his throw radius marker at his feet was under the floor)
    float ground = 0;
    if (m_host.player && m_host.player->GroundAt(at.at(0, 3), at.at(2, 3), at.at(1, 3) + 1.0f, &ground) && std::fabs(ground - at.at(1, 3)) < 1.0f)
        at.at(1, 3) = ground;
    w->SetTransform(*e, at);
    trace("eljefe: at %s (%.2f %.2f %.2f)%s", name, at.at(0, 3), at.at(1, 3), at.at(2, 3), e->visible ? "" : " (hidden)");
    for (int i = 0; i < 3; ++i) m_jefePos[i] = at.at(i, 3);
}

bool ElJefe::play(const std::string& clip, bool loop, float speed) {
    world::World* w = m_host.world;
    world::Entity* e = w ? w->Get(m_entity) : nullptr;
    if (!e) return false;
    m_clip = clip;
    // (every clip extracts its motion, the original's ExtractMotion default: the sweeps' 270-degree turn is the
    // clip's extracted yaw, the bolts on his Root bone turn with it; the motion so far stays when the next clip starts)
    if (e->player.clip && e->player.extractMotion) w->SetTransform(*e, e->world);
    return w->PlayAnim(*e, clip, speed, 0.15f, loop ? world::EndState::Loop : world::EndState::Hold, true);
}

bool ElJefe::clipDone() const {
    world::World* w = m_host.world;
    const world::Entity* e = w ? w->Get(m_entity) : nullptr;
    if (!e || !e->player.clip) return true;
    return e->player.end != world::EndState::Loop && (e->player.done || e->player.time >= e->player.clip->duration);
}

// FUN_0004b200: the player is up, he is not moving on, the player is in the current stage's trigger and that tower's
// fight has started
bool ElJefe::fighting() const {
    if (!m_host.player || anyDead() || m_state == Traverse || m_state == Paired) return false;
    const int tower = towerOf(m_stage);
    if (!tower || m_slot < 0) return false;
    if (m_slots[size_t(m_slot)].section != m_traverse) return false;
    return m_towerStarted[tower - 1];
}

// FUN_0004f7a8: entering a state
void ElJefe::setState(int s) {
    m_state = s;
    m_stateTime = 0;
    switch (s) {
        case Idle: play(m_traverse == 2 ? "Sitting_Idle" : "Idle", true); break;
        case IdleToCombat: play("IdleToCombat", false); break;
        case TowerIdle: play("TowerCombat_Idle", false); break;
        case FireStartup: play("FireBall_Startup", false); break;
        case FireIdle: play("FireBall_Idle", false); break;
        case Fire: {
            // the stage's burst, or the tower's single reflectable fireball
            const uint32_t st = m_stage;
            if (st == ape::HashName("Burst6") || st == ape::HashName("Direct") || st == ape::HashName("Sequential") || st == ape::HashName("closest"))
                play("FireBall_Throw_Burst6", false);
            else if (st == ape::HashName("Burst5")) play("FireBall_Throw_Burst5", false);
            else if (st == ape::HashName("Burst4")) play("FireBall_Throw_Burst4", false);
            else if (st == ape::HashName("Burst3")) play("FireBall_Throw_Burst3", false);
            else if (st == ape::HashName("Burst2")) play("FireBall_Throw_Burst2", false);
            else if (st == ape::HashName("Burst5NoDirect")) play("FireBall_Throw_Burst5_ND", false);
            else if (st == ape::HashName("Burst6NoDirect")) play(m_traverse == 1 ? "FireBall_Throw_Burst6_Fast" : "FireBall_Throw_Burst6_ND", false);
            else play("FireBall_Throw", false);
            break;
        }
        case LargeRing: play("LargeFireRing", false); break;
        case SmallRing: play("SmallFireRing", false); break;
        case SweepStart: play("ElectricSweepStart", false); break;
        case Sweep: {
            // (the side the player is on: the one he targets)
            const float* p = target()->Position();
            world::Entity* e = m_host.world->Get(m_entity);
            float side = 1;
            if (e) side = (p[0] - m_jefePos[0]) * e->world.at(2, 2) - (p[2] - m_jefePos[2]) * e->world.at(0, 2);
            play(side < 0 ? "ElectricSweepLeft" : "ElectricSweepRight", false);
            m_swordL = true;
            break;
        }
        case LawnMower: play("LawnMower", false); break;
        case GridStart: play("ElectricGridStart", false); break;
        case GridLoop:
            play("ElectricGridLoop", true);
            m_gridNext = 0, m_gridCount = 0, m_gridTimer = 0;
            break;
        case GridEnd: play("ElectricGridEnd", false); break;
        case Traverse: {
            // the next node: the IGCs for 0 / 2 / 5 (Traverse1 / 3 / 6), else Traverse_<n + 1>
            m_swordL = m_swordR = false;
            // FUN_0004f7a8's state-16 entry at traverse 5 (Tower2 has fallen): FUN_0004941c shows INST_BannerPoleA1001
            // again (vf58(1)) and destroys the box under Tower3's approach
            if (m_traverse == 5) {
                if (m_host.visible) m_host.visible("INST_BannerPoleA1001", true);
                const float lo[3]{22, 250, 50}, hi[3]{60, 330, 90};
                destroyBox(lo, hi, false);
            }
            for (Ring& r : m_rings) r.on = false;
            const char* igc = m_traverse == 0 ? "AltitudeOp_IGC_Traverse1" : m_traverse == 2 ? "AltitudeOp_IGC_Traverse3"
                              : m_traverse == 5 ? "AltitudeOp_IGC_Traverse6" : nullptr;
            char clip[24];
            std::snprintf(clip, sizeof clip, "Traverse_%d", m_traverse + 1);
            trace("eljefe: traverse %d -> %d%s%s", m_traverse, m_traverse + 1, igc ? " IGC " : "", igc ? igc : "");
            if (igc && m_host.cutscene) m_host.cutscene(igc);
            else if (world::Entity* e = m_host.world->Get(m_entity)) {
                // (his jump to the next node: the clip's root motion carries him; placeAtNode at its end corrects the rest)
                m_clip = clip;
                if (e->player.clip && e->player.extractMotion) m_host.world->SetTransform(*e, e->world);
                m_host.world->PlayAnim(*e, clip, 1, 0.25f, world::EndState::Hold, true);
            }
            m_traverse++;
            m_patternPos = 0, m_slot = -1, m_stage = 0;
            break;
        }
        case Paired: {
            const int tower = towerOf(m_stage);
            const char* igc = tower == 3 ? "AltitudeOp_IGC_PairedAction3" : tower == 2 ? "AltitudeOp_IGC_PairedAction2" : "AltitudeOp_IGC_PairedAction";
            trace("eljefe: paired action %s", igc);
            for (Ring& r : m_rings) r.on = false;
            m_swordL = m_swordR = false;
            if (m_host.cutscene) m_host.cutscene(igc);
            m_pairedPending = true;
            break;
        }
        case Stunned:
            m_swordL = m_swordR = false;
            play("Dmg_Fireball_Blind", false);
            break;
        case Recover:
            play("Dmg_Fireball_Blind_Recover", false);
            m_roarTime = 0;
            break;
        case Defeated:
            play("Eljefe_Dmg_Fireball_Stunned", false);
            break;
        case Victory: play("Victory", false); break;
        default: break;
    }
    trace("eljefe: state %d (%s)", s, m_clip.c_str());
}

// FUN_0004e9e8: the tower's pattern, a letter each time
void ElJefe::pattern() {
    if (!fighting()) {
        setState(Idle);
        return;
    }
    const int tower = towerOf(m_stage);
    char key[40];
    std::snprintf(key, sizeof key, "Entity.ElJefe.Tower%dPattern", tower);
    const std::string p = ts(key);
    if (p.empty()) {
        setState(Fire);
        return;
    }
    const char c = p[size_t(m_patternPos) % p.size()];
    m_patternPos = int((size_t(m_patternPos) + 1) % p.size());
    switch (c) {
        case 'S': setState(SmallRing); break;
        case 'L': setState(LargeRing); break;
        case 'E': setState(SweepStart); break;
        case 'Q': play("SwipeLeft", false), setState(Swipe); break;
        case 'W': play("SwipeRight", false), setState(Swipe); break;
        case 'M': setState(LawnMower); break;
        case 'G': setState(GridStart); break;
        case 'F': setState(Fire); break;
        case 'T': setState(FireStartup); break;
        // (I / C: the idle clip at Tower<N>IdleSpeedMul, then state 2, which plays nothing of its own; K: state 10)
        case 'I':
        case 'C': {
            std::snprintf(key, sizeof key, "Entity.ElJefe.Tower%dIdleSpeedMul", tower);
            play(c == 'I' ? "TowerCombat_Idle" : "TowerCombat_Idle_Crouch", false, tf(key, 0.8f));
            m_state = TowerIdle, m_stateTime = 0;
            trace("eljefe: state %d (%s)", m_state, m_clip.c_str());
            break;
        }
        case 'K': setState(Unused10); break;
        default: setState(TowerIdle); break;
    }
}

// FUN_0004ef38: what follows the clip that ended
void ElJefe::next() {
    if (m_state == Defeated || m_state == Victory) return;
    if (m_host.player && anyDead()) {
        setState(Victory);
        return;
    }
    switch (m_state) {
        case Stunned: play("Dmg_Fireball_Blind_Idle", true); return;   // (until StunnedTime: FUN_00050eb8)
        case GridLoop: return;
        case SweepStart: setState(Sweep); return;
        case GridStart: setState(GridLoop); return;
        default: break;
    }
    if (m_slot >= 0) {
        if (towerOf(m_stage)) pattern();
        else if (m_stage == ape::HashName("Idle")) setState(FireIdle);
        else if (m_stage) setState(Fire);
        else setState(Idle);
        return;
    }
    // (no stage: FireBall_Idle again away from the towers, the plain Idle at a tower's node 2 / 5 / 7; a started tower's
    // pattern there falls to Idle too while the player is out of its stage, FUN_0004e9e8's first test)
    setState(m_traverse == 2 || m_traverse == 5 || m_traverse == 7 ? Idle : FireIdle);
}

void ElJefe::hurtPlayer(Player& p, const std::string& name, float amount, const float from[3], bool fire) {
    if (p.Dead()) return;
    if (p.Damage(amount, from, fire ? Player::DamageType::Fire : Player::DamageType::Impact)) {
        if (&p == m_host.player) trace("eljefe: player hit %.0f%s (health %.0f)", amount, fire ? " fire" : "", p.Health());
        else trace("eljefe: %s hit %.0f%s (health %.0f)", name.c_str(), amount, fire ? " fire" : "", p.Health());
        if (m_host.event) m_host.event("entityDamaged", name);
    }
}

Player* ElJefe::target() const {
    Player* best = m_host.player;
    if (m_host.others.empty() || !best) return best;
    auto d2 = [&](const Player& p) { return dist2(p.Position(), m_jefePos); };
    float bd = d2(*best);
    for (const Host::Other& o : m_host.others)
        if (o.player && d2(*o.player) < bd) best = o.player, bd = d2(*o.player);
    return best;
}

bool ElJefe::anyDead() const {
    if (m_host.player && m_host.player->Dead()) return true;
    for (const Host::Other& o : m_host.others)
        if (o.player && o.player->Dead()) return true;
    return false;
}

// a fireball's transform: at its position, facing its flight (the projectile's z axis along its velocity: the lifetime
// attaches its smoke trail behind it and its flames ahead along z)
static world::Mat4 flightMatrix(const float pos[3], const float vel[3]) {
    world::Mat4 m = world::Translate({pos[0], pos[1], pos[2]});
    const float l = std::sqrt(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
    if (l < 1e-4f) return m;
    const float z[3]{vel[0] / l, vel[1] / l, vel[2] / l};
    float x[3]{z[2], 0, -z[0]};   // (up x z)
    float xl = std::sqrt(x[0] * x[0] + x[2] * x[2]);
    if (xl < 1e-4f) x[0] = 1, x[2] = 0, xl = 1;
    for (float& v : x) v /= xl;
    const float y[3]{z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    for (int r = 0; r < 3; ++r) m.at(r, 0) = x[r], m.at(r, 1) = y[r], m.at(r, 2) = z[r];
    return m;
}

// FUN_0004b640: the countdown fraction is one at takeoff and zero at impact.
static world::Mat4 gridArc(const world::Mat4& boss, const world::Mat4& orb, const float cell[3], float remaining) {
    const bphys::Vec3 start{boss.at(0, 3), boss.at(1, 3), boss.at(2, 3)};
    const bphys::Vec3 end{cell[0], cell[1], cell[2]};
    bphys::Vec3 point = start * remaining + end * (1.0f - remaining);
    point.y += 0.5f * len(end - start) * std::sin(kPi * remaining);
    world::Mat4 transform = boss;
    for (int i = 0; i < 3; ++i) transform.at(i, 3) = point[i];
    const bphys::Vec3 step = point - bphys::Vec3{orb.at(0, 3), orb.at(1, 3), orb.at(2, 3)};
    constexpr float epsilon = 1e-5f;
    if (std::fabs(step.x) < epsilon && std::fabs(step.y) < epsilon && std::fabs(step.z) < epsilon) return transform;
    const bphys::Vec3 z = normalized(step);
    const bphys::Vec3 bossX{boss.at(0, 0), boss.at(1, 0), boss.at(2, 0)};
    const bphys::Vec3 up = cross(z, bossX);
    if (len2(up) < epsilon * epsilon) return transform;
    const bphys::Vec3 y = normalized(up);
    const bphys::Vec3 x = cross(y, z);
    for (int i = 0; i < 3; ++i) {
        transform.at(i, 0) = x[i];
        transform.at(i, 1) = y[i];
        transform.at(i, 2) = z[i];
    }
    return transform;
}

// RFireProjectile: count projectiles of the definition from his root, at the player (a burst fans them out)
void ElJefe::fire(const std::string& def, int count) {
    world::World* w = m_host.world;
    world::Entity* e = w ? w->Get(m_entity) : nullptr;
    if (!e || !m_host.player) return;
    const float* p = target()->Position();
    const float from[3]{e->world.at(0, 3), e->world.at(1, 3) + 1.5f, e->world.at(2, 3)};
    const bool reflectable = def == "ElJefe_FireBallDeflect";
    const float speed = def == "ElJefe_FireBall_Fast" ? 30.0f : reflectable ? 10.0f : 20.0f;
    const float damage = def == "ElJefe_FireBall" ? 10.0f : 20.0f;
    float dir[3]{p[0] - from[0], p[1] + 0.9f - from[1], p[2] - from[2]};
    const float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (l < 1e-3f) return;
    for (float& d : dir) d /= l;
    const int shot = int(std::count_if(m_balls.begin(), m_balls.end(), [](const Ball& b) { return !b.reflected; }));
    for (int i = 0; i < count; ++i) {
        // (a burst: 3 at 43 % of the clip, 3 at 46 %: spread across 20 degrees, the second wave between the first's)
        const float spread = count > 1 ? (float((shot + i) % 3) - 1.0f) * 0.17f + (((shot + i) / 3) % 2 ? 0.085f : 0.0f) : 0.0f;
        const float c = std::cos(spread), s = std::sin(spread);
        Ball b;
        b.vel[0] = (dir[0] * c - dir[2] * s) * speed, b.vel[1] = dir[1] * speed, b.vel[2] = (dir[0] * s + dir[2] * c) * speed;
        std::copy(from, from + 3, b.pos);
        b.damage = damage, b.reflectable = reflectable;
        const world::Mat4 at = flightMatrix(b.pos, b.vel);
        world::Entity* be = w->Def(def) ? w->Spawn(def, at) : nullptr;
        if (!be) be = w->SpawnGeom("STATIC_FireBallProjA", at);
        b.entity = be ? be->id : -1;
        m_balls.push_back(b);
    }
}

// a reflected fireball reached him (FUN_0004e728: his own attack back at him counts a hit; FUN_0004f530: HitsToDizzy
// hits stun him)
void ElJefe::deflected() {
    if (!fighting() || m_state == Stunned || m_state == Recover) return;
    m_hits++;
    trace("eljefe: hit by his reflected fireball (%d / %.0f)", m_hits, tf("Entity.ElJefe.HitsToDizzy", 1));
    if (float(m_hits) >= tf("Entity.ElJefe.HitsToDizzy", 1)) {
        m_hits = 0;
        setState(Stunned);
    }
}

// the player's attack this frame: only a stunned El Jefe takes it (FUN_0004e728 plays Dmg_Fireball_Blind_Hit_*)
void ElJefe::Hit(const float centre[3], float radius, float damage) {
    if (m_entity < 0 || m_state != Stunned) return;
    world::Entity* e = m_host.world->Get(m_entity);
    if (!e) return;
    const float chest[3]{e->world.at(0, 3), e->world.at(1, 3) + 1.2f, e->world.at(2, 3)};
    const float reach = radius + 1.4f;
    if (dist2(centre, chest) > reach * reach) return;
    tookDamage(damage);
}

void ElJefe::tookDamage(float amount) {
    m_health = std::max(0.0f, m_health - amount);
    const float* p = target()->Position();
    world::Entity* e = m_host.world->Get(m_entity);
    float side = 0;
    if (e) side = (p[0] - m_jefePos[0]) * e->world.at(2, 2) - (p[2] - m_jefePos[2]) * e->world.at(0, 2);
    play(std::fabs(side) < 0.5f ? "Dmg_Fireball_Blind_Hit_C" : side < 0 ? "Dmg_Fireball_Blind_Hit_L" : "Dmg_Fireball_Blind_Hit_R", false);
    if (m_host.sound) m_host.sound(".ElJefe_Hit");
    // FUN_0004f530: at the tower's threshold of his health the tower falls (the goals' destroy Tower<N>) and he moves
    // on (Traverse), or after Tower3's he is beaten
    const int tower = towerOf(m_stage);
    char key[40];
    std::snprintf(key, sizeof key, "Entity.ElJefe.Tower%dThreshold", tower);
    const float threshold = tower == 3 ? 0.0f : tf(key, tower == 1 ? 0.66f : 0.2f);
    trace("eljefe: took %.0f (health %.0f / %.0f, Tower%d's threshold %.2f)", amount, m_health, m_healthMax, tower, threshold);
    if (m_health / m_healthMax <= threshold + 1e-4f) {
        m_health = m_healthMax * threshold;
        const std::string name = "Tower" + std::to_string(tower);
        trace("eljefe: %s destroyed", name.c_str());
        if (m_host.event) m_host.event("destroy", name);
        if (tower == 3) setState(Defeated);
        else setState(Traverse);
    }
}

// FUN_0004dc28: his clips' events (RSendEvent EventName); RFireProjectile ProjDefName
void ElJefe::AnimEvent(int entity, const ape::XmbNode& ev) {
    if (entity != m_entity || m_entity < 0) return;
    static const uint32_t kSend = ape::HashName("RSendEvent"), kFire = ape::HashName("RFireProjectile");
    int burst = 0;
    std::string burstDef;
    for (ape::XmbNode a = ev.FirstChild(); a; a = a.NextSibling()) {
        const uint32_t k = a.NameHash();
        if (k == kFire) {
            const char* def = a.GetString("ProjDefName");
            if (!def) continue;
            burstDef = def, ++burst;
            continue;
        }
        if (k != kSend) continue;
        const char* name = a.GetString("EventName");
        if (name) namedEvent(name);
    }
    if (burst) fire(burstDef, burst);
}

void ElJefe::Event(const std::string& name) {
    if (m_entity < 0) return;
    trace("eljefe: event %s", name.c_str());
    namedEvent(name);
}

// FUN_0004dc28: an event's name (his clips' RSendEvent, the scripts' SendEvent)
void ElJefe::namedEvent(const std::string& n) {
    {
        if (n == "SpawnFireRing" || n == "SpawnLargeFireRing") {
            for (Ring& r : m_rings)
                if (!r.on) {
                    r.on = true, r.large = n == "SpawnLargeFireRing", r.r = 0;
                    std::copy(m_jefePos, m_jefePos + 3, r.centre);
                    break;
                }
        } else if (n == "StartElectricSwordLeft") m_swordL = true;
        else if (n == "StartElectricSwordRight") m_swordR = true;
        else if (n == "StartElectricSwords") m_swordL = m_swordR = true;
        else if (n == "StopElectricSwords") m_swordL = m_swordR = false;
        else if (n == "GridAttackStart") m_tower3Grid = m_towerStarted[2];
        else if (n == "RoarKnockback") {
            // (the stun's end: the player near is thrown back, Entity.ElJefe.RoarKnockback; every player near)
            forPlayers([&](Player& pl, const std::string& name) {
                if (distXZ2(pl.Position(), m_jefePos) < 5.0f * 5.0f) hurtPlayer(pl, name, 0.01f, m_jefePos, false);
            });
        } else if (n == "Shoryuken") {
            // (the paired action's blow: FUN_0004dc28 calls the player's damage with PairedActionDamage (30, its
            // registered default) but RPCS3's health stays 100 through the grab IGC (build/ref/j5): no damage lands)
            trace("eljefe: shoryuken");
        } else if (n == "DestroyPlanksD") {
            // (0xcd260ef9: the planks under Tower2's near edge collected)
            const float lo[3]{-85, 315, -16}, hi[3]{-40, 330, 40};
            destroyBox(lo, hi, true);
        } else if (n == "DestroyPlanksB") {
            // (0xcd260ef7: Tower1's far side collected, a part of it destroyed at once; +0x715)
            const float lo[3]{-65, 310, -75}, hi[3]{-35, 325, -47};
            destroyBox(lo, hi, true);
            const float lo2[3]{-70, 310, -45}, hi2[3]{-53, 325, -26};
            destroyBox(lo2, hi2, false);
        }
    }
}

// FUN_00049060 (the boxes are the callers' immediates, read from the EBOOT's code: FUN_0004979c 0x498b0 ...): Havok's
// broadphase query over the box; each body's entity with the item flag (+0xc0 & 0x20) gets "destroy" -- or "damage1"
// when its definition says NoDestroy (+0x178 bit 28: the planks and platforms burn instead) -- or, collecting, goes on
// the list the frame function lets go of one a frame
void ElJefe::destroyBox(const float lo[3], const float hi[3], bool collect) {
    if (!m_host.breakablesIn) return;
    const auto items = m_host.breakablesIn(lo, hi);
    trace("eljefe: destroy box (%.0f %.0f %.0f)-(%.0f %.0f %.0f)%s: %zu items", lo[0], lo[1], lo[2], hi[0], hi[1], hi[2],
          collect ? " collect" : "", items.size());
    for (const auto& [name, noDestroy] : items) {
        if (collect) {
            // (the original skips a dead item (vf144) or one already held (+0x178 bit 16) and holds a reference (+0xb2))
            const bool held = std::find_if(m_collected.begin(), m_collected.end(), [&](const auto& c) { return c.first == name; }) != m_collected.end();
            if (m_collected.size() < 127 && !held && !m_broken.count(name)) m_collected.emplace_back(name, noDestroy);
            continue;
        }
        m_broken.insert(name);
        if (m_host.entityEvent) m_host.entityEvent(name, noDestroy ? "damage1" : "destroy");
        static const bool debug = std::getenv("SLY4_ELJEFE_BOX_DEBUG") != nullptr;   // (developers: each item's event)
        if (debug) trace("eljefe:   %s %s", name.c_str(), noDestroy ? "damage1" : "destroy");
    }
}

// FUN_0004a5a8's goal branch: a fight started at a later goal first does what the earlier towers' collapses did
// (each function calls the one before it): Defeat El Jefe (Tower1) FUN_0004979c, Get to Tower2 FUN_000499f8, Defeat El
// Jefe (Tower2) FUN_00049c58, Get to Tower3 / Defeat El Jefe FUN_00049e78
void ElJefe::restoreTowers(int upTo) {
    struct Box { float lo[3], hi[3]; };
    static const Box k1[] = {{{-65, 250, -80}, {65, 326, -20}}};                                         // FUN_0004979c
    static const Box k2[] = {{{-65, 326, -80}, {65, 340, -20}}};                                         // FUN_000499f8
    static const Box k3[] = {{{-85, 250, -16}, {-30, 340, 50}}, {{-90, 250, 50}, {-30, 318, 90}}};       // FUN_00049c58
    static const Box k4[] = {{{-90, 318, 50}, {-30, 340, 90}}, {{22, 250, 50}, {60, 330, 90}}};          // FUN_00049e78
    auto run = [this](const Box* b, size_t n) {
        for (size_t i = 0; i < n; ++i) destroyBox(b[i].lo, b[i].hi, false);
    };
    if (upTo >= 1 && m_restoredTo < 1) run(k1, 1);
    if (upTo >= 2 && m_restoredTo < 2) {
        run(k2, 1);
        // (FUN_000499f8 shows INST_BannerPoleA1000 again (vf58(1)); its INST_FallingWalkwayA1000 clip 0xf6531ee1 is not
        // named yet: the walkway stays as FUN_0004979c left it)
        if (m_host.visible) m_host.visible("INST_BannerPoleA1000", true);
    }
    if (upTo >= 3 && m_restoredTo < 3) {
        run(k3, 2);
        if (m_host.visible) m_host.visible("INST_BannerPoleA1001", false);   // (FUN_00049c58: vf58(0))
    }
    if (upTo >= 4 && m_restoredTo < 4) {
        restoreCraneCollapse();
        run(k4, 1);
        if (m_host.visible) m_host.visible("INST_BannerPoleA1001", true);    // (FUN_00049e78: vf58(1))
        run(k4 + 1, 1);
    }
}

// FUN_00049e78's own part, what AltitudeOp_IGC_Traverse6 left (the crane's collapse onto the platforms below
// Tower3's approach), for a fight started at Get to Tower3 / Defeat El Jefe (the hashes named from the level's
// instances and data): INST_CraneA110 moved to Spawn_CraneDone playing CraneA_Idle_Down (looped); the platforms it broke
// (INST_DamagedPlatformB100, INST_PlatformAA66 / 67 / 72 / 73 / 76 / 82 / 86; a ninth, 0x579024cd, is not named in
// this level's data) hidden and let go (vf58(0, ...), vf28(1)); the definition DamagedPlatformA spawned as
// INST_DamagedPlatformA at Spawn_SmashRoof at the end of IGC_AltitudeOp_DamagedPlatformA_Crane_Collapse_Shot1
// (FUN_000dc550(1.0))
void ElJefe::restoreCraneCollapse() {
    world::World* w = m_host.world;
    if (!w) return;
    world::Mat4 at;
    if (world::Entity* crane = w->Find("INST_CraneA110"); crane && w->PointWorld("Spawn_CraneDone", &at)) {
        w->SetTransform(*crane, at);
        crane->base = at;
        const bool ok = w->PlayAnim(*crane, "CraneA_Idle_Down", 1, 0, world::EndState::Loop, false);
        trace("eljefe: INST_CraneA110 at Spawn_CraneDone (%.1f %.1f %.1f)%s", at.m[12], at.m[13], at.m[14], ok ? "" : ", no CraneA_Idle_Down");
    }
    for (const char* n : {"INST_DamagedPlatformB100", "INST_PlatformAA72", "INST_PlatformAA66", "INST_PlatformAA67", "INST_PlatformAA73",
                          "INST_PlatformAA76", "INST_PlatformAA82", "INST_PlatformAA86"})
        if (m_host.kill) m_host.kill(n);
    if (w->PointWorld("Spawn_SmashRoof", &at))
        if (world::Entity* p = w->Spawn("DamagedPlatformA", at, "INST_DamagedPlatformA")) {
            float duration = 0;
            w->PlayAnim(*p, "IGC_AltitudeOp_DamagedPlatformA_Crane_Collapse_Shot1", 1, 0, world::EndState::Hold, false, &duration);
            if (p->player.clip) p->player.time = duration;
        }
    trace("eljefe: the crane's collapse restored");
}

// FUN_0004be50: an electric sword's beam (ElectricBeamRange along his facing, ElectricBeamRadius): the player at his
// height inside it is hit (a jump clears it)
void ElJefe::sweepHits() {
    world::Entity* e = m_host.world->Get(m_entity);
    if (!e || !m_host.player) return;
    const float range = tf("Entity.ElJefe.ElectricBeamRange", 20), radius = tf("Entity.ElJefe.ElectricBeamRadius", 1);
    // (the beam turns with the sweep clip: his facing and its root's yaw; the swords reach out to each side)
    const float fx = e->world.at(0, 2), fz = e->world.at(2, 2);
    const float yawF = std::atan2(fx, fz);
    forPlayers([&](Player& pl, const std::string& name) {
    const float* p = pl.Position();
    for (int side : {-1, 1}) {
        if ((side < 0 && !m_swordL) || (side > 0 && !m_swordR)) continue;
        const float yaw = yawF + side * kPi * 0.5f;
        const float dx = std::sin(yaw), dz = std::cos(yaw);
        const float rx = p[0] - m_jefePos[0], rz = p[2] - m_jefePos[2];
        const float along = rx * dx + rz * dz;
        if (along < 0 || along > range) continue;
        const float off = std::fabs(rx * dz - rz * dx);
        const float h = p[1] - m_jefePos[1];
        if (off < radius + 0.4f && h > -1.0f && h < 0.6f) hurtPlayer(pl, name, tf("Entity.ElJefe.ElectricBeamDamage", 30), m_jefePos, false);
    }
    });
}

void ElJefe::Update(float dt, bool control) {
    world::World* w = m_host.world;
    world::Entity* e = w && m_entity >= 0 ? w->Get(m_entity) : nullptr;
    if (!e || !m_host.player) return;
    for (int i = 0; i < 3; ++i) m_jefePos[i] = e->world.at(i, 3);
    // (the player he aims at: FUN_0002dc20's pick, player 1 with one player)
    Player* aim = target();
    const float* p = aim->Position();
    if (!m_host.others.empty() && aim != m_aimed && fighting()) {
        std::string who = "Player01_Controllable";
        for (const Host::Other& o : m_host.others)
            if (o.player == aim) who = o.name;
        trace("eljefe: targets %s", who.c_str());
    }
    m_aimed = aim;
    const bool cine = m_host.cinematic && m_host.cinematic();
    // FUN_0004ccf8: his throw radius (Eljefe_Lifetime's ThrowRadius object, STATIC_EljefeMarkerB at his feet) shown by
    // the lifetime's ShowThrowRadius while he fights at a tower, hidden (HideThrowRadius) in states 16 / 17 / 18 / 19 /
    // 20 / 6 / 1 and away from the towers (the flag at +0x712)
    {
        const bool show = fighting() && m_state != Traverse && m_state != Paired && m_state != Stunned && m_state != Recover &&
                          m_state != Defeated && m_state != LargeRing && m_state != IdleToCombat;
        if (show != m_throwRadius && e->lifetime) {
            m_throwRadius = show;
            e->lifetime->ChangeState(show ? "ShowThrowRadius" : "HideThrowRadius");
            trace("eljefe: %s", show ? "ShowThrowRadius" : "HideThrowRadius");
        }
    }
    // the paired action's / a traverse IGC's end: his node, the pattern again
    if (cine) return;
    m_stateTime += dt;
    // FUN_0004b4a8: the storm, the level script Lightning<0..9> (a thunder sound and a lightning particle in the sky; no
    // damage) every LightningMin..MaxTime
    if ((m_lightning -= dt) < 0) {
        m_lightning = nextLightning();
        char script[16];
        std::snprintf(script, sizeof script, "Lightning%u", (m_rng >> 16) % 10);
        if (m_host.cutscene) m_host.cutscene(script);
    }
    // (an IGC starts on the next frames: the state waits a little for it, then for its end)
    // (state 17 ends as his clip does, the IGC's GrabSlyNoArmor: FUN_0004ef38 on the clip's end)
    if (m_state == Paired && m_stateTime > 0.3f && clipDone()) {
        m_pairedPending = false;
        // (the grab's throw is the IGC's own: the player clip's root motion, as the original's ExtractMotion default)
        if (m_host.player) {
            const float* q = m_host.player->Position();
            trace("eljefe: grab ends, the player at (%.2f %.2f %.2f)", q[0], q[1], q[2]);
        }
        placeAtNode();
        setState(TowerIdle);
    }
    if (m_state == Traverse && m_stateTime > 0.3f && clipDone()) {
        char node[40];
        std::snprintf(node, sizeof node, "SAIProxyPt_ElJefe%02d", std::min(m_traverse, 7) + 1);
        world::Mat4 at;
        if (w->PointWorld(node, &at))
            trace("eljefe: %s ends %.2f m from %s", m_clip.c_str(),
                  std::sqrt(dist2(m_jefePos, std::array<float, 3>{at.at(0, 3), at.at(1, 3), at.at(2, 3)}.data())), node);
        placeAtNode();
        setState(Idle);
        if (!m_pendingGoal.empty()) {
            const std::string goal = std::move(m_pendingGoal);
            m_pendingGoal.clear();
            GoalActivated(goal);
            if (!(e = w->Get(m_entity))) return;
        }
    }
    // the stages the player is in (FUN_0004ccf8: the trigger of the current section with the player in it)
    for (size_t i = 0; i < m_slots.size(); ++i) {
        const Slot& s = m_slots[i];
        if (s.trigger.empty() || s.section != m_traverse || m_state == Traverse) continue;
        if (m_host.inside && m_host.inside(s.trigger)) {
            if (m_slot != int(i)) trace("eljefe: stage %s (%08x)", s.trigger.c_str(), s.stage);
            m_slot = int(i), m_stage = s.stage;
        }
    }
    if (m_host.inside) {
        if (!m_towerStarted[1] && m_host.inside("Trigger_StartBattleTower3")) m_towerStarted[1] = true, towerBegins(2);
        if (!m_towerStarted[2] && m_host.inside("Trigger_StartBattleTower4")) m_towerStarted[2] = true, towerBegins(3);
        if (!m_arrived && m_host.inside("Trigger_EJA_S03_06")) m_arrived = m_towerStarted[0] = true, towerBegins(1);
    }
    // FUN_00050eb8: away from a tower, the player reaching his next trigger sends him on
    if (!towerOf(m_stage) && m_state != Traverse && m_state != Paired && m_traverse < 7) {
        char trig[40];
        std::snprintf(trig, sizeof trig, "Trigger_ProxyPt_ElJefe%02d", m_traverse + 2);
        if (m_host.inside && m_host.inside(trig)) setState(Traverse);
    }
    // idle at a fighting tower: into combat (FUN_0004ccf8 -> state 1); idle with a stage: its action
    if (m_state == Idle && fighting()) setState(IdleToCombat);
    else if (m_state == Idle && m_slot >= 0 && m_stage && !towerOf(m_stage)) next();
    // the paired action: the player within PairedActionDist while he fights and is not stunned
    if (fighting() && control && m_state != Stunned && m_state != Recover && m_state != LargeRing && m_state != IdleToCombat &&
        m_state != Defeated && m_state != Victory && distXZ2(p, m_jefePos) < std::pow(tf("Entity.ElJefe.PairedActionDist", 4), 2.0f) &&
        std::fabs(p[1] - m_jefePos[1]) < 2.5f) {
        setState(Paired);
        return;
    }
    // the stun's time (StunnedTimeTower<N>), then the roar
    if (m_state == Stunned) {
        char key[40];
        std::snprintf(key, sizeof key, "Entity.ElJefe.StunnedTimeTower%d", std::max(1, towerOf(m_stage)));
        if (m_stateTime >= tf(key, 6)) setState(Recover);
    }
    // the grid (FUN_00050eb8 state 14): a cell of GridPatternTower2 / 3 every GridAttackRate ("C5": column C, row 5 of
    // 4.1 m cells from his position - (12.3, 8.2); "P": at the player; ".": a gap)
    if (m_state == GridLoop) {
        const std::string pat = ts(m_tower3Grid ? "Entity.ElJefe.GridPatternTower3" : "Entity.ElJefe.GridPatternTower2");
        m_gridCount = int(pat.size() / 2);
        if ((m_gridTimer -= dt) <= 0) {
            m_gridTimer = tf("Entity.ElJefe.GridAttackRate", 0.5f);
            if (m_gridNext < m_gridCount) {
                const char a = pat[size_t(m_gridNext) * 2], b = pat[size_t(m_gridNext) * 2 + 1];
                m_gridNext++;
                if (a != '.') {
                    float at[3];
                    if (a == 'P') at[0] = p[0], at[1] = m_jefePos[1], at[2] = p[2];
                    else at[0] = m_jefePos[0] - 12.3f + float(b - '0') * 4.1f, at[1] = m_jefePos[1], at[2] = m_jefePos[2] - 8.2f + float(a - 'A') * 4.1f;
                    for (Cell& c : m_cells)
                        if (c.t <= 0) {
                            c.t = tf("Entity.ElJefe.GridAttackArcDuration", 0.5f) + tf("Entity.ElJefe.GridAttackTellDuration", 0.5f) +
                                  tf("Entity.ElJefe.GridAttackDamageDuration", 10);
                            std::copy(at, at + 3, c.pos);
                            if (w->Def("ElJefe_ElectricOrb")) {
                                if (world::Entity* oe = w->Spawn("ElJefe_ElectricOrb", e->world)) c.entity = oe->id;
                            }
                            break;
                        }
                }
            } else {
                setState(GridEnd);
            }
        }
    }
    // the clip ended: the next action
    if (m_state != Traverse && m_state != Paired && m_state != GridLoop && clipDone()) next();
    // face the player while he fights or throws (not while stunned / moving on)
    if (m_state != Stunned && m_state != Recover && m_state != Traverse && m_state != Defeated && m_state != Sweep &&
        m_state != LawnMower && (fighting() || (m_slot >= 0 && m_stage))) {
        const float want = std::atan2(p[0] - m_jefePos[0], p[2] - m_jefePos[2]);
        const float have = std::atan2(e->world.at(0, 2), e->world.at(2, 2));
        float d = want - have;
        while (d > kPi) d -= 2 * kPi;
        while (d < -kPi) d += 2 * kPi;
        const float turn = std::clamp(d, -kPi * dt, kPi * dt);   // (RSetMaxRotationRate 360 at most; 180 deg/s)
        world::Mat4 at = world::Translate({e->world.at(0, 3), e->world.at(1, 3), e->world.at(2, 3)}) * world::RotateY(have + turn);
        w->SetTransform(*e, at);
    }
    // the spent fireballs' lifetimes finishing their destroy / despawn
    for (size_t i = 0; i < m_dying.size();) {
        if ((m_dying[i].second -= dt) > 0) {
            ++i;
            continue;
        }
        if (w->Get(m_dying[i].first)) w->Remove(m_dying[i].first);
        m_dying.erase(m_dying.begin() + ptrdiff_t(i));
    }
    // the fireballs: fly; a reflectable one the shield's swing meets goes back at him
    for (size_t i = 0; i < m_balls.size();) {
        Ball& b = m_balls[i];
        b.life -= dt;
        for (int k = 0; k < 3; ++k) b.pos[k] += b.vel[k] * dt;
        bool gone = b.life <= 0;
        // (every player: the first whose shield meets it or whom it reaches)
        Player* by = nullptr;
        std::string byName;
        bool reflect = false;
        if (!gone && !b.reflected)
            forPlayers([&](Player& pl, const std::string& name) {
                if (by) return;
                const float* q = pl.Position();
                const float chest[3]{q[0], q[1] + 0.9f, q[2]};
                if (b.reflectable && pl.ShieldSwinging() && dist2(b.pos, chest) < 2.6f * 2.6f) by = &pl, byName = name, reflect = true;
                else if (dist2(b.pos, chest) < 1.0f) by = &pl, byName = name;
            });
        if (!gone && !b.reflected) {
            if (by && reflect) {
                // (back at him: ElJefe_FireBallDeflect's reflectEnable)
                const float to[3]{m_jefePos[0] - b.pos[0], m_jefePos[1] + 1.5f - b.pos[1], m_jefePos[2] - b.pos[2]};
                const float l = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
                for (int k = 0; k < 3; ++k) b.vel[k] = to[k] / std::max(l, 1e-3f) * 15.0f;
                b.reflected = true;
                b.life = 5;
                if (world::Entity* be = w->Get(b.entity); be && be->lifetime) be->lifetime->ChangeState("reflect");
                trace("eljefe: fireball reflected");
                if (m_host.sound) m_host.sound(".Dmg_Impact");
            } else if (by) {
                hurtPlayer(*by, byName, b.damage, b.pos, true);
                gone = true;
            }
        } else if (!gone) {
            const float jchest[3]{m_jefePos[0], m_jefePos[1] + 1.5f, m_jefePos[2]};
            if (dist2(b.pos, jchest) < 1.5f * 1.5f) {
                deflected();
                gone = true;
            }
        }
        if (gone) {
            // (FireBallA_Lifetime: an impact runs its "destroy" (the blast and flames), the end of its life "despawn";
            // both fade out its pieces over their 3 s before the entity goes)
            world::Entity* be = w->Get(b.entity);
            if (be && be->lifetime) {
                be->lifetime->ChangeState(b.life <= 0 ? "despawn" : "destroy");
                m_dying.push_back({b.entity, 3.0f});
            } else if (be) {
                w->Remove(b.entity);
            }
            m_balls.erase(m_balls.begin() + ptrdiff_t(i));
            continue;
        }
        if (world::Entity* be = w->Get(b.entity)) w->SetTransform(*be, flightMatrix(b.pos, b.vel));
        ++i;
    }
    // FUN_0004c478: the fire rings grow at FireRingSpeed to FireRingRange; the player on the ring's edge (FireRingRadius)
    // below FireRingHeight above its base is burnt (the samurai armor is immune; a jump clears the small one)
    for (Ring& r : m_rings) {
        if (!r.on) continue;
        const char* pre = r.large ? "Entity.ElJefe.LargeFireRing" : "Entity.ElJefe.FireRing";
        auto key = [&](const char* k) { return std::string(pre) + k; };
        r.r += dt * tf(key("Speed").c_str(), r.large ? 6.0f : 10.0f);
        if (r.r > tf(key("Range").c_str(), 20)) {
            r.on = false;
            continue;
        }
        const float height = tf(key("Height").c_str(), r.large ? 6.0f : 1.0f), width = tf(key("Radius").c_str(), 1);
        forPlayers([&](Player& pl, const std::string& name) {
            const float* q = pl.Position();
            const float h = q[1] - r.centre[1];
            const float d = std::sqrt(distXZ2(q, r.centre));
            if (h > -1.0f && h < height - 0.6f && std::fabs(d - r.r) < width) hurtPlayer(pl, name, tf(key("Damage").c_str(), 20), r.centre, true);
        });
        // the items the ring passes are held (FUN_0004c478 after the player: Havok's broadphase over the ring's
        // box, each item body between (r - Radius) and (r + Radius) from the centre and -1 .. Height above it, alive and
        // not held yet, joins the list FUN_0004b33c lets go of with the Fire hit: the planks on the tower tops catch
        // fire as his rings sweep over them (RPCS3 ref/j1: PlankAA1002 / 1003 / 1023 / 1029..1031 on Tower1's
        // top burn between t 2 and t 5 s, after his first ring))
        if (m_host.breakablesIn && m_host.instancePos) {
            const float reach = r.r + width;
            const float lo[3]{r.centre[0] - reach, r.centre[1] - 1.0f, r.centre[2] - reach};
            const float hi[3]{r.centre[0] + reach, r.centre[1] + height, r.centre[2] + reach};
            for (const auto& [name, noDestroy] : m_host.breakablesIn(lo, hi)) {
                float at[3];
                if (m_broken.count(name) || m_collected.size() >= 127 || !m_host.instancePos(name, at)) continue;
                const float dy = at[1] - r.centre[1], d2 = distXZ2(at, r.centre);
                const float in = r.r - width, out = r.r + width;   // (squared as the original does)
                if (dy <= -1.0f || dy >= height || d2 <= in * in || d2 >= out * out) continue;
                if (std::find_if(m_collected.begin(), m_collected.end(), [&](const auto& c) { return c.first == name; }) == m_collected.end())
                    m_collected.emplace_back(name, noDestroy);
            }
        }
    }
    // FUN_0004b33c (each frame of FUN_0004ccf8's update): one held item is let go, the first, the last moved into its
    // place. Letting go is a hit, not a removal: the item's vf158 takes a damage record built on the stack
    // (0x4b378..: type 0x20ee36 "Fire", the source El Jefe (+0x30), 100.0 at +0x20, no impulse) and vf28(0) drops the
    // reference the collection took (FUN_000d74c0: +0xb2 - 1). Through FUN_000e1738 100 exceeds the planks' HealthMax 10:
    // a NoDestroy item stays at health 1 and reaches its damage level, any other dies; the item's frame FUN_000e0734
    // then sends its lifetime "damage" for the hit (the planks' SpawnDebris chunks) and "damage1" for the new level
    // (the fire, the charred model) or "destroy". The items stay in the level (RPCS3 ref/j1: DestroyPlanksB's
    // collect box's 40 items are still item objects at t 2 / 5 s; ours used to hide them ref/j7a: the
    // large ring sets PlankAA1002 / 1003 / 1029..1031 on Tower1's top burning between t 3.4 and 4.1 s, their chunks fly)
    if (!m_collected.empty() && !(m_host.cinematic && m_host.cinematic())) {
        const auto [name, noDestroy] = m_collected.front();
        m_collected.front() = m_collected.back();
        m_collected.pop_back();
        if (!m_broken.count(name)) {
            m_broken.insert(name);
            if (m_host.entityEvent) {
                m_host.entityEvent(name, "damage");
                m_host.entityEvent(name, noDestroy ? "damage1" : "destroy");
            }
            trace("eljefe: %s let go (damage, %s)", name.c_str(), noDestroy ? "damage1" : "destroy");
        }
    }
    if (m_swordL || m_swordR) sweepHits();
    if (fighting()) updateCamera(dt);
    else m_camInit = false;
    // FUN_0004b640: the grid's cells: the orb's arc, the tell, then GridAttackDamageDuration of GridAttackDamage within
    // 1.5 m
    // The cell's orb (ElJefe_ElectricOrb, Eljefe_ElectricOrb_Lifetime) gets its events as the timer crosses the phases
    // (FUN_0004b640: the timer starts at Arc + Tell + Damage; under Damage + Arc "impact" (the dome of electricity),
    // under Damage "StartDamage", under 0.5 "StartDamageDisabled" (its fade), at 0 it goes).
    const float dmgDur = tf("Entity.ElJefe.GridAttackDamageDuration", 10);
    const float impactAt = dmgDur + tf("Entity.ElJefe.GridAttackArcDuration", 0.5f);
    const float flight = tf("Entity.ElJefe.GridAttackTellDuration", 0.5f);
    for (Cell& c : m_cells) {
        if (c.t <= 0) continue;
        const float before = c.t;
        c.t -= dt;
        auto crossed = [&](float at) { return before >= at && c.t < at; };
        if (world::Entity* oe = c.entity >= 0 ? w->Get(c.entity) : nullptr) {
            if (before >= impactAt) {
                const bool impact = crossed(impactAt);
                const float remaining = flight > 0 && !impact ? std::clamp((before - impactAt) / flight, 0.0f, 1.0f) : 0.0f;
                w->SetTransform(*oe, gridArc(e->world, oe->world, c.pos, remaining));
                if (impact && oe->lifetime) oe->lifetime->ChangeState("impact");
            }
            if (oe->lifetime) {
                if (crossed(dmgDur)) oe->lifetime->ChangeState("StartDamage");
                if (crossed(0.5f)) oe->lifetime->ChangeState("StartDamageDisabled");
            }
        }
        // (the original's test: the player's position within 1.5 m of the cell, in 3D)
        if (c.t < dmgDur && c.t > 0)
            forPlayers([&](Player& pl, const std::string& name) {
                if (dist2(pl.Position(), c.pos) < 2.25f) hurtPlayer(pl, name, tf("Entity.ElJefe.GridAttackDamage", 20), c.pos, false);
            });
        if (c.t <= 0 && c.entity >= 0) {
            if (w->Get(c.entity)) w->Remove(c.entity);
            c.entity = -1;
        }
    }
}

float ElJefe::Incoming() const {
    if (!m_host.player) return -1;
    const float* p = m_host.player->Position();
    const float chest[3]{p[0], p[1] + 0.9f, p[2]};
    float best = -1;
    for (const Ball& b : m_balls)
        if (!b.reflected) {
            const float d = std::sqrt(dist2(b.pos, chest));
            if (best < 0 || d < best) best = d;
        }
    return best;
}

float ElJefe::RingEdge() const {
    if (!m_host.player) return -1;
    float best = -1;
    for (const Ring& r : m_rings)
        if (r.on) {
            const float d = std::sqrt(distXZ2(m_host.player->Position(), r.centre)) - r.r;
            if (d > -0.5f && (best < 0 || d < best)) best = d;
        }
    return best;
}

// the tower camera (FUN_0004ccf8): behind the player on the line from El Jefe, GimbalRadius away, Angle above, looking
// at a point TargetYOffset above between them; the attack's own numbers while he does it
void ElJefe::updateCamera(float dt) {
    // (FUN_0004ccf8's switch on the state: 6 LargeFireRing -> FireRingCam, 5 FireBall_Throw -> FireBallCam, 8 / 9 / 12 /
    // 13 / 14 the sweep, lawn mower and grid -> ElectricCam, 18 stunned -> StunnedCam blended to TowerCam by the player's
    // distance ((d^2 - 2) / 100, the Tower's from 10 m), every other state (the small ring, the swipes, the grid's end)
    // TowerCam)
    const char* cam = "Tower";
    if (m_state == LargeRing) cam = "FireRing";
    else if (m_state == Fire) cam = "FireBall";
    else if (m_state == SweepStart || m_state == Sweep || m_state == LawnMower || m_state == GridStart || m_state == GridLoop)
        cam = "Electric";
    else if (m_state == Stunned) cam = "Stunned";
    auto key = [&](const char* c, const char* k) { return std::string("Entity.ElJefe.") + c + "Cam" + k; };
    auto params = [&](const char* c, float out[3]) {
        out[0] = std::max(0.1f, tf(key(c, "GimbalRadius").c_str(), 7.4f));
        out[1] = std::clamp(tf(key(c, "Angle").c_str(), 13), -89.9f, 89.9f);
        out[2] = tf(key(c, "TargetYOffset").c_str(), 2);
    };
    float want[3];
    params(cam, want);
    if (m_state == Stunned && m_host.player) {
        float tower[3];
        params("Tower", tower);
        const float k = std::clamp((dist2(m_host.player->Position(), m_jefePos) - 2.0f) / 100.0f, 0.0f, 1.0f);
        for (int i = 0; i < 3; ++i) want[i] += (tower[i] - want[i]) * k;
    }
    // (the camera eases to the attack's numbers at its Interp a step, 60 steps a second: RPCS3 build/ref/j6, the camera
    // object's radius 9.96 of 10 1.27 s after the sweep's start at 0.05, the angle 16.99 of 17 0.91 s into a fireball)
    const float interp = std::clamp(tf(key(cam, "Interp").c_str(), 0.05f), 0.0f, 1.0f);
    const float k = m_camInit ? 1.0f - std::pow(1.0f - interp, dt * 60.0f) : 1.0f;
    for (int i = 0; i < 3; ++i) m_cam[i] += (want[i] - m_cam[i]) * k;
    m_camInit = true;
}

// FUN_00115fb0 evaluates the player's camera anchor and the target offset in the level basis facing the boss.
// GimbalRadius then moves the eye backward along the pitched view direction.
bool ElJefe::Camera(float out[16], float* fovY, const Player* who) const {
    if (m_entity < 0 || !m_host.player || !fighting() || !m_camInit) return false;
    if (tf("Entity.ElJefe.DisableDualTargetCam", 0) != 0) return false;
    const float radius = m_cam[0], angle = m_cam[1] * kPi / 180.0f, yoff = m_cam[2];
    const Player& player = *(who ? who : m_host.player);
    const float* p = player.Position();
    float dx = m_jefePos[0] - p[0], dz = m_jefePos[2] - p[2];
    const float l = std::hypot(dx, dz);
    if (l < 1e-3f) dx = 0, dz = 1;
    else dx /= l, dz /= l;
    const float ca = std::cos(angle), sa = std::sin(angle);
    const float fwd[3]{dx * ca, -sa, dz * ca}, up[3]{dx * sa, ca, dz * sa};
    const V3 anchor = player.CameraAnchor();
    const float ahead = anchor[2] + 0.45f;
    const float eye[3]{
        p[0] + dz * anchor[0] + dx * ahead - fwd[0] * radius,
        p[1] + anchor[1] + yoff - fwd[1] * radius,
        p[2] - dx * anchor[0] + dz * ahead - fwd[2] * radius
    };
    // (our camera convention: z points back from the view, x = y cross z)
    const float z[3]{-fwd[0], -fwd[1], -fwd[2]};
    const float x[3]{up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0]};
    const float m[16]{x[0], x[1], x[2], 0, up[0], up[1], up[2], 0, z[0], z[1], z[2], 0, eye[0], eye[1], eye[2], 1};
    std::copy(m, m + 16, out);
    *fovY = 53.5f;
    if (std::getenv("SLY4_BOSSCAM_DEBUG"))
        std::fprintf(stderr, "bosscam p %.2f %.2f %.2f eye %.2f %.2f %.2f r %.2f a %.2f y %.2f\n", p[0], p[1], p[2], eye[0], eye[1], eye[2], radius, m_cam[1], yoff);
    return true;
}

}  // namespace cane::sly4
