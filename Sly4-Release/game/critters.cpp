// The Critter AI: see critters.h.
#include "critters.h"

#include "player.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace cane::sly4 {
namespace {
float wrapPi(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}
std::string attr(const ape::XmbNode& n, const char* a) {
    const char* v = n.GetString(a);
    return v ? v : "";
}
bool debugOn() {
    static const bool on = std::getenv("SLY4_CRITTER_DEBUG") != nullptr;
    return on;
}
// the states (FUN_000215d8)
enum : int {
    kSpawn = 0, kIdle = 1, kWander = 3, kToPoi = 5, kPoi = 6, kFromPoi = 7, kFlee = 8, kQuickTurn = 9, kCharge = 10,
    kAttack = 11, kSpook = 12, kDeath = 13, kFleeAnim = 14,
};
// the clips the states ask the AnimSet for by name hash (FUN_002775a8's names); the two unnamed ones by their hash
constexpr const char* kToPoiClip = "#376e1de7";
constexpr const char* kFromPoiClip = "#9c2d2710";
}  // namespace

// (the schema's defaults, FUN_00067738)
CritterSetting CritterSetting::From(const ape::XmbNode& n) {
    CritterSetting s;
    if (!n) return s;
    n.GetFloat(ape::HashName("BoundingRadius"), &s.boundingRadius, 10);
    n.GetFloat(ape::HashName("ScaleMin"), &s.scaleMin, 1);
    n.GetFloat(ape::HashName("ScaleMax"), &s.scaleMax, 1);
    n.GetFloat(ape::HashName("IdleDelayMin"), &s.idleDelayMin, 0);
    n.GetFloat(ape::HashName("IdleDelayMax"), &s.idleDelayMax, 0);
    n.GetFloat(ape::HashName("POIDelayMin"), &s.poiDelayMin, 0);
    n.GetFloat(ape::HashName("POIDelayMax"), &s.poiDelayMax, 0);
    n.GetFloat(ape::HashName("QuickTurnDelayMin"), &s.quickTurnDelayMin, 0);
    n.GetFloat(ape::HashName("QuickTurnDelayMax"), &s.quickTurnDelayMax, 0);
    n.GetFloat(ape::HashName("QuickTurnAngleMin"), &s.quickTurnAngleMin, 0);
    n.GetFloat(ape::HashName("QuickTurnAngleMax"), &s.quickTurnAngleMax, 0);
    n.GetFloat(ape::HashName("POITargetDist"), &s.poiTargetDist, 1);
    n.GetFloat(ape::HashName("FleePlayerDist"), &s.fleePlayerDist, 0);
    n.GetFloat(ape::HashName("StopFleeingPlayerDist"), &s.stopFleeingPlayerDist, 0);
    n.GetFloat(ape::HashName("ChargePlayerDist"), &s.chargePlayerDist, 0);
    n.GetFloat(ape::HashName("AttackPlayerDist"), &s.attackPlayerDist, 0);
    n.GetFloat(ape::HashName("NoticePlayerDist"), &s.noticePlayerDist, 0);
    n.GetFloat(ape::HashName("SpeedScale"), &s.speedScale, 1);
    s.idleClip = attr(n, "IdleAnimClip"), s.spawnClip = attr(n, "SpawnAnimClip"), s.fleeClip = attr(n, "FleeAnimClip");
    s.attackBone = attr(n, "AttackBone");
    n.GetBool(ape::HashName("UseNavigation"), &s.useNavigation, false);
    n.GetBool(ape::HashName("PerchOnRails"), &s.perchOnRails, false);
    n.GetBool(ape::HashName("IsFlyer"), &s.isFlyer, false);
    n.GetBool(ape::HashName("OneHitKill"), &s.oneHitKill, true);
    n.GetBool(ape::HashName("AlwaysUseBoundingRadius"), &s.alwaysUseBoundingRadius, false);
    n.GetBool(ape::HashName("SnapToGround"), &s.snapToGround, false);
    return s;
}

float Critters::random(float lo, float hi) {
    return m_host.unit ? lo + (hi - lo) * m_host.unit() : lo;
}

void Critters::Add(int entity, const CritterSetting& s, const SpawnField* field) {
    world::Entity* e = m_host.world ? m_host.world->Get(entity) : nullptr;
    if (!e) return;
    if (debugOn() && m_host.trace && e->animSet) {
        std::string names;
        for (const world::AnimSet* set = e->animSet; set; set = set->parent)
            for (const auto& [h, clip] : set->clips) {
                char hx[16];
                std::snprintf(hx, sizeof hx, "%08x=", h);
                names += std::string(" ") + hx + clip.name;
            }
        m_host.trace("critter " + std::to_string(entity) + ": " + (e->def ? e->def->name : std::string("?")) + " set " + e->animSet->name + ":" + names);
        char line[200];
        std::snprintf(line, sizeof line, "critter %d: bound %.1f nav %d flyer %d idle %.1f..%.1f flee %.1f speed %.2f", entity, s.boundingRadius,
                      s.useNavigation, s.isFlyer, s.idleDelayMin, s.idleDelayMax, s.fleePlayerDist, s.speedScale);
        m_host.trace(line);
    }
    Critter c;
    c.entity = entity;
    c.s = s;
    if (field && !s.alwaysUseBoundingRadius) c.field = *field;
    for (int k = 0; k < 3; ++k) c.home[k] = c.pos[k] = e->world.at(k, 3);
    c.yaw = std::atan2(e->world.at(0, 2), e->world.at(2, 2));
    float ground = 0;   // (on the ground under its spawn point)
    if ((!c.field || s.snapToGround || s.useNavigation) && m_host.player &&
        m_host.player->GroundAt(c.pos[0], c.pos[2], c.pos[1] + 0.5f, &ground) &&
        std::fabs(ground - c.pos[1]) < 2.0f)
        c.home[1] = c.pos[1] = ground;
    // FUN_0001d670: its size drawn in ScaleMin..Max (FUN_000d7904), then the idle delay (+0x138), the POI delay (+0x148)
    // and the quick turn's delay (+0x140); a SpawnAnimClip plays first; else a delay (or no Idle clip) starts it
    // wandering, else idle
    c.scale = random(s.scaleMin, s.scaleMax);
    c.idleDelay = random(s.idleDelayMin, s.idleDelayMax);
    c.poiDelay = random(s.poiDelayMin, s.poiDelayMax);
    c.quickTurnDelay = random(s.quickTurnDelayMin, s.quickTurnDelayMax);
    m_critters.push_back(std::move(c));
    Critter& n = m_critters.back();
    if (!s.spawnClip.empty()) enter(n, kSpawn);
    else enter(n, n.idleDelay > 0 || !hasClip(n, s.idleClip.empty() ? "Idle" : s.idleClip) ? kWander : kIdle);
}

void Critters::Removed(int entity) {
    m_critters.erase(std::remove_if(m_critters.begin(), m_critters.end(), [&](const Critter& c) { return c.entity == entity; }),
                     m_critters.end());
}

void Critters::OnEvent(int listener, uint32_t event, int sender) {
    constexpr uint32_t kSwarmToLight = ape::HashName("SwarmToLight");
    constexpr uint32_t kSwarmBack = ape::HashName("SwarmBack");
    if (event != kSwarmToLight && event != kSwarmBack) return;

    const auto it = std::find_if(m_critters.begin(), m_critters.end(),
                                 [listener](const Critter& c) { return c.entity == listener; });
    if (it == m_critters.end()) return;

    // FUN_0001e7f0: approaching and attending critters keep their current point of interest.
    Critter& c = *it;
    if (event == kSwarmToLight) {
        const world::Entity* from = m_host.world->Get(sender);
        if (!from || c.state == kToPoi || c.state == kPoi) return;
        for (int axis = 0; axis < 3; ++axis) c.poi[axis] = from->world.at(axis, 3);
        c.poi[1] += random(0.5f, 3.5f);
    } else if (c.state == kWander) {
        return;
    }
    c.poiDelay = random(0.1f, 2.0f);
    if (debugOn() && m_host.trace) {
        char line[160];
        std::snprintf(line, sizeof line, "critter %d: %s from %d state %d point (%.3f %.3f %.3f) delay %.3f",
                      listener, event == kSwarmToLight ? "SwarmToLight" : "SwarmBack", sender, c.state,
                      c.poi[0], c.poi[1], c.poi[2], c.poiDelay);
        m_host.trace(line);
    }
}

int Critters::StateOf(int entity) const {
    for (const Critter& c : m_critters)
        if (c.entity == entity) return c.state;
    return -1;
}

void Critters::SetMoveClip(int entity, const std::string& clip) {
    for (Critter& c : m_critters)
        if (c.entity == entity && c.moveClip != clip) {
            c.moveClip = clip;
            if (c.state == kWander) play(c, clip, true);
        }
}

void Critters::SetTurnScale(int entity, float scale) {
    for (Critter& c : m_critters)
        if (c.entity == entity) c.turnScale = scale;
}

void Critters::Release(int entity, const std::string& clip) {
    for (Critter& c : m_critters)
        if (c.entity == entity) {
            play(c, clip, false);
            break;
        }
    Removed(entity);
}

void Critters::Hit(const float centre[3], float radius) {
    for (Critter& c : m_critters) {
        if (c.state == kDeath || c.state == kFleeAnim || !c.s.oneHitKill) continue;
        const float dx = c.pos[0] - centre[0], dy = c.pos[1] - centre[1], dz = c.pos[2] - centre[2];
        if (dx * dx + dy * dy + dz * dz <= radius * radius) enter(c, kDeath);
    }
}

bool Critters::hasClip(const Critter& c, const std::string& clip) const {
    const world::Entity* e = m_host.world->Get(c.entity);
    if (!e || !e->animSet || clip.empty()) return false;
    const uint32_t h = clip[0] == '#' ? uint32_t(std::strtoul(clip.c_str() + 1, nullptr, 16)) : ape::HashName(clip);
    return e->animSet->Find(h) != nullptr;
}

// FUN_002775a8 on the critter's animation: the AnimSet's clip by name (a "#hash": by its hash); none: the old one plays on
void Critters::play(Critter& c, const std::string& name, bool loop) {
    world::Entity* e = m_host.world->Get(c.entity);
    if (!e || name.empty()) return;
    c.clipDone = false;
    c.clipTime = 0;
    if (c.clip == name && loop) return;
    std::string clip = name;
    if (clip[0] == '#') {
        const uint32_t h = uint32_t(std::strtoul(clip.c_str() + 1, nullptr, 16));
        const world::AnimSetClip* sc = e->animSet ? e->animSet->Find(h) : nullptr;
        if (!sc) return;
        clip = sc->name;
    }
    float duration = 0;
    if (!m_host.world->PlayAnim(*e, clip, 1.0f, 0.2f, loop ? world::EndState::Loop : world::EndState::Hold, false, &duration)) return;
    c.clip = name;
    if (debugOn() && m_host.trace) m_host.trace("critter " + std::to_string(c.entity) + ": clip " + clip + " (" + (e->player.clip ? e->player.clip->name : "-") + ")");
    // the clip's own speed (its root motion over its length) and its RSetMaxRotationRate event
    c.speed = 0;
    if (const world::AnimClip* a = e->player.clip; a && a->duration > 0) {
        const auto m = a->Motion(a->duration);
        c.speed = std::sqrt(m[0] * m[0] + m[2] * m[2]) / a->duration * c.s.speedScale * c.scale;
    }
    if (e->setClip)
        for (const world::AnimSetClip::Event& ev : e->setClip->events)
            for (ape::XmbNode a = ev.node.FirstChild(); a; a = a.NextSibling())
                if (a.NameHash() == ape::HashName("RSetMaxRotationRate")) a.GetFloat(ape::HashName("Value"), &c.turnRate, 90);
}

// FUN_0001e068 uses the spawner's resolved oriented box. Ground-bound critters keep their current height as target Y.
void Critters::wanderPoint(Critter& c, float out[3]) {
    if (c.field) {
        const SpawnField& field = *c.field;
        const auto point = field.frame.point({random(field.min[0], field.max[0]),
                                              random(field.min[1], field.max[1]),
                                              random(field.min[2], field.max[2])});
        out[0] = point[0];
        out[1] = c.s.isFlyer ? point[1] : c.pos[1];
        out[2] = point[2];
        return;
    }
    // With no spawn box, halve points in the corners of the BoundingRadius square.
    const float r = c.s.boundingRadius;
    float x = random(-r, r), z = random(-r, r);
    if (r * r < x * x + z * z) x *= 0.5f, z *= 0.5f;
    out[0] = c.home[0] + x, out[1] = c.pos[1], out[2] = c.home[2] + z;
}

// FUN_0001e420 (without UseNavigation's projection): StopFleeingPlayerDist along -fromPlayer; outside the BoundingRadius
// of its spawn a wander point instead
void Critters::fleePoint(Critter& c, const float fromPlayer[3], float out[3]) {
    const float dx = -fromPlayer[0], dz = -fromPlayer[2];
    const float l = std::max(1e-4f, std::sqrt(dx * dx + dz * dz));
    out[0] = c.pos[0] + dx / l * c.s.stopFleeingPlayerDist;
    out[1] = c.pos[1];
    out[2] = c.pos[2] + dz / l * c.s.stopFleeingPlayerDist;
    const float hx = out[0] - c.home[0], hz = out[2] - c.home[2];
    if (c.s.boundingRadius * c.s.boundingRadius < hx * hx + hz * hz) wanderPoint(c, out);
}

void Critters::enter(Critter& c, int state) {
    if (debugOn() && m_host.trace) {
        char line[160];
        std::snprintf(line, sizeof line, "critter %d: state %d -> %d at (%.2f %.2f %.2f)", c.entity, c.state, state, c.pos[0], c.pos[1], c.pos[2]);
        m_host.trace(line);
    }
    c.state = state;
    c.time = 0;
    c.arriveCheck = false;
    c.path.Reset();   // (the NavGraph path: a new target)
    const float* p = m_host.player->Position();
    switch (state) {
    case kSpawn:
        play(c, c.s.spawnClip, false);
        break;
    case kIdle:
        play(c, c.s.idleClip.empty() ? "Idle" : c.s.idleClip, false);
        break;
    case kWander:
        if (c.poiDelay <= 0) c.poiDelay = random(c.s.poiDelayMin, c.s.poiDelayMax);
        wanderPoint(c, c.target);
        c.arrive = 1.0f, c.arriveCheck = true;
        play(c, c.moveClip, true);
        break;
    case kToPoi: {
        // FUN_000215d8 blends the direction from the POI towards the critter with its perpendicular.
        const world::Vec3 from{c.pos[0] - c.poi[0], c.pos[1] - c.poi[1], c.pos[2] - c.poi[2]};
        const float distance = std::hypot(from[0], from[1], from[2]);
        const float side = random(-1.0f, 1.0f);
        c.arrive = c.s.poiTargetDist, c.arriveCheck = true;
        std::copy(c.poi, c.poi + 3, c.target);
        if (distance > 0.0f) {
            const float forward = 1.0f - std::fabs(side);
            const float scale = c.arrive / distance;
            c.target[0] += (forward * from[0] - side * from[2]) * scale;
            c.target[1] += forward * from[1] * scale;
            c.target[2] += (forward * from[2] + side * from[0]) * scale;
        }
        play(c, kToPoiClip, true);
        break;
    }
    case kPoi:
        play(c, "POI", false);
        c.poiDelay = random(c.s.poiDelayMin, c.s.poiDelayMax);
        c.target[0] = c.poi[0], c.target[1] = c.poi[1], c.target[2] = c.poi[2];   // (FUN_00011c10: faces it)
        break;
    case kFromPoi:
        wanderPoint(c, c.target);
        c.arrive = 1.0f, c.arriveCheck = true;
        play(c, kFromPoiClip, true);
        break;
    case kFlee: {   // StopFleeingPlayerDist away from the player
        const float from[3]{p[0] - c.pos[0], p[1] - c.pos[1], p[2] - c.pos[2]};
        fleePoint(c, from, c.target);
        c.arrive = 0.2f, c.arriveCheck = true;
        play(c, "MoveFast", true);
        c.quickTurnDelay = random(c.s.quickTurnDelayMin, c.s.quickTurnDelayMax);
        break;
    }
    case kQuickTurn:   // (its target set by the flee's quick turn)
        c.arrive = 0.2f, c.arriveCheck = true;
        play(c, "MoveFast", true);
        break;
    case kCharge: {
        // FUN_000212b8: at the player, kept within the BoundingRadius of its spawn
        float t[3]{p[0], p[1], p[2]};
        const float hx = c.home[0] - t[0], hz = c.home[2] - t[2];
        const float l = std::sqrt(hx * hx + hz * hz);
        if (l > c.s.boundingRadius && l > 0) t[0] += hx / l * (l - c.s.boundingRadius), t[2] += hz / l * (l - c.s.boundingRadius);
        c.target[0] = t[0], c.target[1] = c.pos[1], c.target[2] = t[2];
        c.arrive = 1.0f, c.arriveCheck = true;
        play(c, "MoveFast", true);
        break;
    }
    case kAttack:
        play(c, "Attack", false);
        break;
    case kSpook:
        play(c, "Spook", false);
        break;
    case kDeath:
        play(c, "Death", false);
        break;
    case kFleeAnim:   // (FlyAway)
        play(c, c.s.fleeClip, false);
        break;
    }
}

// FUN_00020310: the player's distance (FleePlayerDist / NoticePlayerDist / ChargePlayerDist), the countdowns
bool Critters::frame(Critter& c, float dt, float d2) {
    if (c.state == kDeath || c.state == kFleeAnim) return false;
    const auto sq = [](float v) { return v * v; };
    if (d2 < sq(c.s.fleePlayerDist)) {
        if (!c.s.perchOnRails) {
            if (c.s.fleeClip.empty()) {
                if (c.state != kQuickTurn && c.state != kFlee) {
                    enter(c, kFlee);
                    return true;
                }
            } else {
                enter(c, kFleeAnim);
                return true;
            }
        }
    } else if (d2 < sq(c.s.noticePlayerDist) && !c.s.perchOnRails && c.state != kSpook && c.state != kQuickTurn && c.state != kFlee) {
        enter(c, kSpook);
        c.target[0] = c.pos[0], c.target[1] = c.pos[1], c.target[2] = c.pos[2];
        return true;
    }
    // FUN_00020310 asks the same NavGraph reachability query as the guards (FUN_00015aac) before a charge.
    if (c.state == kWander && d2 < sq(c.s.chargePlayerDist) && !(m_host.igcQueued && m_host.igcQueued()) &&
        m_host.canReachPlayer && m_host.canReachPlayer(c.pos)) {
        enter(c, kCharge);
        return true;
    }
    switch (c.state) {
    case kPoi:
        if (c.poiDelay > 0 && (c.poiDelay -= dt) <= 0) {
            enter(c, kFromPoi);
            return true;
        }
        break;
    case kFlee:
        // the quick turn: the flee direction turned by QuickTurnAngleMin..Max one way and the other, the point
        // farther from the player, when it is at least half StopFleeingPlayerDist from him
        if (c.quickTurnDelay > 0 && (c.quickTurnDelay -= dt) < 0) {
            const float* p = m_host.player->Position();
            const float angle = random(c.s.quickTurnAngleMin, c.s.quickTurnAngleMax) * 0.017453292f;
            bool turned = false;
            if (std::fabs(angle) >= 1e-5f) {
                const float fx = p[0] - c.pos[0], fz = p[2] - c.pos[2];
                float best[3]{}, bestD = -1;
                for (const float a : {angle, -angle}) {
                    const float s = std::sin(a), co = std::cos(a);
                    const float from[3]{fx * co + fz * s, 0, -fx * s + fz * co};
                    float pt[3];
                    fleePoint(c, from, pt);
                    const float d = sq(p[0] - pt[0]) + sq(p[1] - pt[1]) + sq(p[2] - pt[2]);
                    if (d >= bestD) bestD = d, std::copy(pt, pt + 3, best);
                }
                if (sq(c.s.stopFleeingPlayerDist * 0.5f) <= bestD) {
                    enter(c, kQuickTurn);
                    std::copy(best, best + 3, c.target);
                    turned = true;
                }
            }
            c.quickTurnDelay = random(c.s.quickTurnDelayMin, c.s.quickTurnDelayMax);
            if (turned) return true;
        }
        break;
    case kWander:
        if (c.idleDelay > 0 && (c.idleDelay -= dt) <= 0) {
            enter(c, kIdle);
            return true;
        }
        if (c.poiDelay > 0 && (c.poiDelay -= dt) <= 0 && !c.s.perchOnRails) {
            enter(c, kToPoi);
            return true;
        }
        break;
    }
    return false;
}

// FUN_0001f408: at the state's clip end, or on arrival
void Critters::decide(Critter& c, float d2) {
    const auto sq = [](float v) { return v * v; };
    const float tx = c.target[0] - c.pos[0], ty = c.target[1] - c.pos[1], tz = c.target[2] - c.pos[2];
    const bool arrived = c.arriveCheck && c.arrive > 0 && tx * tx + ty * ty + tz * tz < c.arrive * c.arrive;
    const bool hasIdle = hasClip(c, c.s.idleClip.empty() ? "Idle" : c.s.idleClip);
    switch (c.state) {
    case kIdle:
        c.idleDelay = random(c.s.idleDelayMin, c.s.idleDelayMax);
        if (c.idleDelay > 0) enter(c, kWander);
        else enter(c, kIdle);   // (another Idle cycle: a new draw)
        break;
    case kWander:
        if (arrived || c.time > 6.0f) enter(c, kWander);
        break;
    case kToPoi:
        if (arrived) enter(c, kPoi);
        break;
    case kPoi:
        break;
    case kFromPoi:
        if (arrived) enter(c, kWander);
        break;
    case kFlee:
        if (!arrived && c.time <= 4.0f) break;
        if (sq(c.s.stopFleeingPlayerDist) < d2) {
            enter(c, hasIdle ? kIdle : kWander);
        } else {
            const float* p = m_host.player->Position();
            const float from[3]{p[0] - c.pos[0], p[1] - c.pos[1], p[2] - c.pos[2]};
            fleePoint(c, from, c.target);   // (the same state: a new point)
            c.path.Reset();
        }
        break;
    case kQuickTurn:
        if (arrived || c.time > 4.0f) enter(c, kFlee);
        break;
    case kCharge:
        if (d2 < sq(c.s.attackPlayerDist)) enter(c, kAttack);
        else if (d2 > sq(c.s.chargePlayerDist)) enter(c, kWander);
        break;
    case kAttack:
        enter(c, sq(c.s.attackPlayerDist) <= d2 ? kCharge : kAttack);
        break;
    case kSpook:
        if (sq(c.s.noticePlayerDist) < d2) enter(c, kIdle);
        break;
    default:
        enter(c, kWander);
        break;
    }
}

void Critters::Update(float dt) {
    if (!m_host.world || !m_host.player) return;
    world::World& w = *m_host.world;
    const float* p = m_host.player->Position();
    std::vector<int> gone;
    for (Critter& c : m_critters) {
        world::Entity* e = w.Get(c.entity);
        if (!e) {
            gone.push_back(c.entity);
            continue;
        }
        c.time += dt;
        // (the clip's end: a held clip's, or a loop's wrap: FUN_0029879c)
        if (e->player.done) c.clipDone = true;
        if (e->player.end == world::EndState::Loop && e->player.time + 1e-6f < c.clipTime) c.clipDone = true;
        c.clipTime = e->player.time;
        const float dx = p[0] - c.pos[0], dy = p[1] - c.pos[1], dz = p[2] - c.pos[2];
        const float d2 = dx * dx + dy * dy + dz * dz;
        // the AI base's frame (FUN_00012e70): the critter's frame, then its decisions when the clip ended or it arrived
        if (!frame(c, dt, d2)) {
            const float tx = c.target[0] - c.pos[0], ty = c.target[1] - c.pos[1], tz = c.target[2] - c.pos[2];
            const bool arrived = c.arriveCheck && c.arrive > 0 && tx * tx + ty * ty + tz * tz < c.arrive * c.arrive;
            if (c.clipDone || arrived) {
                if (c.state == kDeath || c.state == kFleeAnim) {
                    // (vf 60 / flag 0x1000: the critter is gone)
                    if (c.clipDone) {
                        gone.push_back(c.entity);
                        w.Remove(c.entity);
                        continue;
                    }
                } else {
                    c.clipDone = false;
                    decide(c, d2);
                }
            }
        }
        const float tx = c.target[0] - c.pos[0], tz = c.target[2] - c.pos[2];
        const float ty = c.target[1] - c.pos[1];
        // Flyers can follow a target above or below them, including points picked in a spawn field.
        const bool poiFlight = c.s.isFlyer && c.arrive > 0 && (c.state == kToPoi || c.state == kFromPoi);
        const bool fieldFlight = c.s.isFlyer && c.field && c.state == kWander;
        const bool arrived = tx * tx + tz * tz + (poiFlight || fieldFlight ? ty * ty : 0.0f) < c.arrive * c.arrive;
        // the facing (FUN_00022a38) and the move: turn at the clip's rate toward the target, the clip's speed along it
        if (c.state == kWander || c.state == kFlee || c.state == kQuickTurn || c.state == kCharge || c.state == kToPoi ||
            c.state == kFromPoi) {
            const float want = std::atan2(tx, tz);
            const float step = c.turnRate * c.turnScale * 0.017453292f * dt;
            const bool navigate = c.s.useNavigation && m_host.nav && !m_host.nav->Empty();
            if (!navigate || arrived) c.yaw = wrapPi(c.yaw + std::clamp(wrapPi(want - c.yaw), -step, step));
            if (!arrived && c.speed > 0 && navigate) {
                // UseNavigation: the navigator's path over the level's NavGraph (the next corner is the way)
                float to[3];
                c.path.Steer(m_host.nav, c.pos, c.target, to);
                const float wx = to[0] - c.pos[0], wz = to[2] - c.pos[2];
                if (wx * wx + wz * wz > 1e-6f) {
                    const float w2 = std::atan2(wx, wz);
                    c.yaw = wrapPi(c.yaw + std::clamp(wrapPi(w2 - c.yaw), -step, step));
                }
                const float np[3]{c.pos[0] + std::sin(c.yaw) * c.speed * dt, c.pos[1], c.pos[2] + std::cos(c.yaw) * c.speed * dt};
                float on[3];
                if (m_host.nav->Closest(np, on, 0.75f)) {
                    float gy;
                    if (m_host.player->GroundAt(on[0], on[2], on[1] + 1.0f, &gy) && std::fabs(gy - on[1]) < 1.0f) on[1] = gy;
                    c.pos[0] = on[0], c.pos[1] = on[1], c.pos[2] = on[2];
                } else if (hasClip(c, c.s.idleClip.empty() ? "Idle" : c.s.idleClip)) {
                    enter(c, kIdle);
                }
            } else if (!arrived && c.speed > 0 && poiFlight) {
                const float distance = std::hypot(tx, ty, tz);
                const float step = std::min(c.speed * dt, distance) / distance;
                c.pos[0] += tx * step;
                c.pos[1] += ty * step;
                c.pos[2] += tz * step;
            } else if (!arrived && c.speed > 0 && c.field && !c.s.snapToGround) {
                // FUN_0001dcf0 only snaps a moving critter to ground when its settings request it.
                const float travel = c.speed * dt;
                const float horizontal = std::hypot(tx, tz);
                const float distance = fieldFlight ? std::hypot(horizontal, ty) : horizontal;
                const float step = fieldFlight ? travel * horizontal / distance : travel;
                c.pos[0] += std::sin(c.yaw) * step;
                c.pos[2] += std::cos(c.yaw) * step;
                if (fieldFlight) c.pos[1] += travel * ty / distance;
            } else if (!arrived && c.speed > 0) {
                // (without UseNavigation: a straight line on the collision's ground, stopped at a step)
                const float nx = c.pos[0] + std::sin(c.yaw) * c.speed * dt, nz = c.pos[2] + std::cos(c.yaw) * c.speed * dt;
                float ground = c.pos[1];
                const bool ok = m_host.player->GroundAt(nx, nz, c.pos[1] + 0.5f, &ground);
                if (ok && std::fabs(ground - c.pos[1]) < 0.5f)
                    c.pos[0] = nx, c.pos[2] = nz, c.pos[1] = ground;
                else if (!ok)
                    c.pos[0] = nx, c.pos[2] = nz;   // (no collision under it: the fish in their pond swim at their height)
                else if (hasClip(c, c.s.idleClip.empty() ? "Idle" : c.s.idleClip))
                    enter(c, kIdle);   // (blocked: idle, the next wander draws a new point)
                else
                    c.target[0] = c.pos[0], c.target[2] = c.pos[2];
            }
        } else if (c.state == kPoi || c.state == kAttack || c.state == kSpook) {
            // (FUN_00011c10: facing the POI / the player)
            const float* at = c.state == kPoi ? c.target : p;
            const float want = std::atan2(at[0] - c.pos[0], at[2] - c.pos[2]);
            const float step = c.turnRate * 0.017453292f * dt;
            c.yaw = wrapPi(c.yaw + std::clamp(wrapPi(want - c.yaw), -step, step));
        }
        world::Mat4 m = world::Translate({c.pos[0], c.pos[1], c.pos[2]}) * world::RotateY(c.yaw);
        if (c.scale != 1.0f)
            for (int col = 0; col < 3; ++col)
                for (int row = 0; row < 3; ++row) m.at(row, col) *= c.scale;
        w.SetTransform(*e, m);
    }
    for (int id : gone) Removed(id);
}

}  // namespace cane::sly4
