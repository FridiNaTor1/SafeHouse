// The level's other actors: the guards (the original's Enemy AI), breakables, Bentley's bombs, Murray's
// barrels, pickpocketing. See actors.h.
#include "actors.h"

#include "director.h"
#include "player.h"

#include "name_hash.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace cane::sly4 {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kDeg = kPi / 180.0f;

float wrapPi(float a) {
    while (a > kPi) a -= 2 * kPi;
    while (a < -kPi) a += 2 * kPi;
    return a;
}
float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float dist2(const float a[3], const float b[3]) {
    return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
}
bool debugOn() {
    static const bool on = std::getenv("SLY4_GUARD_DEBUG") != nullptr;
    return on;
}

// the original's states (vf e0 / e4 / d4); names from the clips they play
enum : int {
    kIdle = 0, kReturnHome = 1, kTurret = 2, kTurretAttack = 3, kCoverJumpA = 4, kCoverJumpB = 5, kRunHome = 6,
    kAudioDetection = 7, kInvestigate = 8, kSearch = 9, kLostTrail = 10, kFailCapture = 11, kPatrol = 12,
    kIdleAnim = 13, kCostumeStart = 14, kCostumeLoop = 15, kCostumeEnd = 16, kVisualDetection = 17,
    kLOSLossFrustrated = 18, kChase = 19, kAttack = 20, kCounterAttack = 21, kCombatRecover = 22, kBackpedal = 23,
    kCombatIdle = 24, kCombatWait = 25, kTaunt = 27, kVictory = 28, kPlayAnim = 29, kSpawn = 30, kJump = 31, kFalling = 32,
    kLand = 33, kTurn = 34,
    kParachute = 36, kParachuteDisconnect = 37, kPanicIdle = 38, kPanic = 39, kFlail = 40, kHitReactHeavy = 41, kHitReact = 42, kSneakHitReact = 43,
    kSneakAttack = 44, kEndSneakHitReact = 45, kImpactGround = 46, kStunned = 49, kSleepHit = 50, kSleep = 51,
    kSleepRecover = 52, kDamageElectric = 53, kGetUp = 54, kDeathHitReact = 55, kDeath = 56, kDeathFalling = 57,
    kDead = 58, kScriptedWalk = 59,
};
// the states nothing interrupts (the original's range tests in vf d8 / vf 118 / vf 30: 0x1c..0x1e, 0x24..0x27, 0x28,
// 0x2b..0x2c, 0x37..0x3e)
bool busy(int s) {
    return (s >= 0x1c && s < 0x1f) || (s >= 0x24 && s < 0x26) || s == 0x28 || (s >= 0x2b && s < 0x2d) || (s >= 0x37 && s < 0x3f);
}

}  // namespace

// ---------------------------------------------------------------- the setting
void EnemySetting::Read(const std::function<ape::XmbNode(uint32_t)>& find) {
    auto f = [&](const char* key, float* out) {
        if (const ape::XmbNode n = find(ape::HashName(key))) n.GetFloat(ape::HashName(key), out, *out);
    };
    auto b = [&](const char* key, bool* out) {
        if (const ape::XmbNode n = find(ape::HashName(key))) n.GetBool(ape::HashName(key), out, *out);
    };
    // (a name: a string, or the stored hash of one: "#hash", resolved against the AnimSet when played)
    auto s = [&](const char* key, std::string* out) {
        const ape::XmbNode n = find(ape::HashName(key));
        if (!n) return;
        if (const char* v = n.GetString(ape::HashName(key))) {
            *out = v;
            return;
        }
        uint32_t h = 0;
        if (n.GetU32(ape::HashName(key), &h, 0) == 0 && h) {
            char t[16];
            std::snprintf(t, sizeof t, "#%08x", h);
            *out = t;
        }
    };
    auto a = [&](const char* prefix, Attack* at) {
        const std::string p = prefix;
        f((p + "Range").c_str(), &at->range), f((p + "Angle").c_str(), &at->angle);
        f((p + "HeightMin").c_str(), &at->hMin), f((p + "HeightMax").c_str(), &at->hMax);
    };
    s("EntityDefName", &entityDef);
    f("Health", &health);
    b("Heavy", &heavy), b("RatTrooper", &ratTrooper), b("Turret", &turret), b("Cover", &cover), b("Patrol", &patrol);
    b("NoTarget", &noTarget), b("CombatAlways", &combatAlways), b("Awareness", &awareness);
    b("RespondToDistressCall", &respondToDistress), b("AudioAlertInvestigate", &audioInvestigate);
    b("AttackRequiresLOS", &attackRequiresLOS), b("AttackControllerUseTimer", &attackUsesTimer);
    b("PlayerDamageOnly", &playerDamageOnly), b("VisionHeightsRelativeToBase", &visionRelativeToBase);
    f("TurretAttackMinTime", &turretAttackMin), f("TurretAttackMaxTime", &turretAttackMax);
    f("PatrolIdleMinTime", &patrolIdleMin), f("PatrolIdleMaxTime", &patrolIdleMax);
    f("PatrolInteractionMinTime", &patrolInteractionMinTime), f("PatrolInteractionMinDist", &patrolInteractionMinDist);
    f("PatrolInteractionMaxDist", &patrolInteractionMaxDist), f("Scale", &scale);
    s("IdleAnimClip", &idleAnim), s("SpawnAnimClip", &spawnAnim), s("MovementAnim", &movementAnim);
    s("CombatAttackCloseAnim", &attackCloseAnim), s("CombatAttackMidAnim", &attackMidAnim);
    s("CombatAttackFarAnim", &attackFarAnim), s("CombatAttackRangedAnim", &attackRangedAnim);
    s("CombatOtherAnim", &otherAnim), s("CombatMovementAnim", &combatMovementAnim), s("VisionAttachBone", &visionBone);
    if (movementAnim.empty()) movementAnim = "Walk";   // (the setup: an empty MovementAnim walks, FUN_0002ee28)
    f("OptimalTargetRangeMin", &optimalMin), f("OptimalTargetRangeMax", &optimalMax);
    a("CloseAttack", &closeA), a("MidAttack", &midA), a("FarAttack", &farA), a("RangedAttack", &rangedA);
    f("RangedAttackChaseFrequency", &rangedChaseFrequency), f("CounterAttackRange", &counterAttackRange);
    f("SearchRange", &searchRange), f("DodgeRate", &dodgeRate), f("TauntRate", &tauntRate), f("StunTime", &stunTime);
    f("SleepTime", &sleepTime), f("ThrowDamage", &throwDamage), f("KnockbackDamage", &knockbackDamage);
    f("InitialAttackTime", &initialAttackTime), f("LoseTargetTime", &loseTargetTime), f("LoseTargetDist", &loseTargetDist);
    f("TooCloseCylinderRadius", &tooCloseRadius), f("TooCloseCylinderHeight", &tooCloseHeight);
    f("LightCylinderRadius", &lightRadius), f("LightCylinderHeight", &lightHeight);
    f("AudioAlertRadius", &audioRadius), f("AudioAlertHeightMin", &audioHMin), f("AudioAlertHeightMax", &audioHMax);
    f("CallForHelpDist", &callForHelpDist), f("CallForHelpHeightMin", &callForHelpHMin), f("CallForHelpHeightMax", &callForHelpHMax);
    f("VisionDistance", &visionDist), f("VisionDistanceCombat", &visionDistCombat), f("VisionFOVAngle", &visionFov);
    f("VisionHeightMin", &visionHMin), f("VisionHeightMax", &visionHMax);
}

// ---------------------------------------------------------------- setup
void Actors::Clear() {
    for (Guard& g : m_guards) removeBody(g);
    m_guards.clear();
    m_scripted.clear();
    m_sneak.clear();
    m_takedowns.clear();
    m_pendingLoot.clear();
    m_alerts.clear();
    m_armPicks.clear();
    m_pocketArm.clear();
    m_paths.clear();
    m_projectiles.clear();
    while (!m_bombHands.empty()) cancelBomb(m_bombHands.begin()->first);
    if (m_host.player && m_host.player->CollisionWorld() && m_host.world)
        for (const Bomb& bomb : m_bombs) {
            if (bomb.body != bphys::kNoBody) m_host.player->CollisionWorld()->removeBody(bomb.body);
            if (m_host.world->Get(bomb.entity)) m_host.world->Remove(bomb.entity);
        }
    m_bombs.clear();
    m_bombTriggers.clear();
    m_broken.clear();
    m_breakables.clear();
    m_dispensers.clear();
    m_flying.clear();
    m_carry.clear();
    m_lostTime = 1e9f, m_attackCool = 0, m_chaseVO = 0;
    m_sightOther.clear();
    m_visionBlock.clear();
    for (Slot& s : m_slots) s = Slot{};
}

float Actors::random(float lo, float hi) {
    float u;
    if (m_host.unit) u = m_host.unit();
    else m_seed = m_seed * 1664525u + 1013904223u, u = float(m_seed >> 8) / float(1u << 24);
    return lo + (hi - lo) * u;
}

void Actors::trace(const Guard& g, const char* what) {
    if (!m_host.trace) return;
    char line[256];
    std::snprintf(line, sizeof line, "guard %s %s (state %d at %.2f %.2f %.2f)", g.name.c_str(), what, g.state, g.pos[0], g.pos[1], g.pos[2]);
    m_host.trace(line);
}

Actors::Guard* Actors::find(int entity) {
    for (Guard& g : m_guards)
        if (g.entity == entity) return &g;
    return nullptr;
}

bool Actors::Alive(int entity) const {
    for (const Guard& g : m_guards)
        if (g.entity == entity) return !g.dead;
    return true;   // (not a guard)
}

bool Actors::IsGuard(int entity) const {
    return std::any_of(m_guards.begin(), m_guards.end(), [&](const Guard& g) { return g.entity == entity; }) || IsScriptedPath(entity);
}

bool Actors::ScriptState(int entity, const std::string& state) {
    return ScriptState(entity, state, "", -1, nullptr, 0);
}

// vf a4 (FUN_00032a78): a director's state by its name hash, with the action's Clip, target and Value; the entity's
// vf b0(0) first. Names the original does not know do nothing.
bool Actors::ScriptState(int entity, const std::string& state, const std::string& clip, int target, const float* targetPos, float value) {
    if (Guard* sp = findScripted(entity)) return spScriptState(*sp, ape::HashName(state), clip, target, targetPos);
    Guard* gp = find(entity);
    if (!gp || gp->dead) return false;
    Guard& g = *gp;
    Player* targetPlayer = nullptr;
    if (target >= 0) {
        if (m_host.player && m_host.player->EntityId() == target) targetPlayer = m_host.player;
        for (Player* q : m_host.others)
            if (q && q->EntityId() == target) targetPlayer = q;
    }
    auto attackOn = [&](Player* p) {
        // (FUN_0003094c's block: alerted on the target, [0x131] bit 1 the scripted attack)
        alert(g, p);
    };
    const uint32_t h = ape::HashName(state);
    switch (h) {
    case 0x04b536b7u:   // Sleep
        g.scripted = kSleep;
        setState(g, kSleep);
        return true;
    case 0x0027787du: {   // Turn: state 0x1e playing the clip, its root rotation scaled |Value| / 120
        g.scripted = kSpawn;
        setState(g, kSpawn);
        if (!clip.empty()) play(g, clip);
        g.turnScale = std::fabs(value) / 120.0f;
        g.turnClipTime = 0;
        return true;
    }
    case 0x002237d4u:   // Idle: home here (vf 34), [0x61] the clip or IdleAnimClip, the default state Idle
        std::copy(g.pos, g.pos + 3, g.home);
        g.homeYaw = g.yaw;
        g.idleAnim = clip.empty() ? g.s.idleAnim : clip;
        g.defaultState = kIdle;
        g.scripted = kIdle;
        setState(g, kIdle);
        return true;
    case 0x7bf02fb1u:   // Follow: the target entity at Value metres (5 at the setup), walking the clip (Walk)
        if (target < 0) return false;
        g.follow = target;
        if (value > 0) g.followDist = value;
        g.moveAnim = clip.empty() ? "Walk" : clip;
        g.defaultState = kPatrol;
        g.scripted = kPatrol;
        setState(g, kPatrol);
        return true;
    case 0x73b1e248u:   // Attack: alerted on the target, the chase
        if (targetPlayer) attackOn(targetPlayer);
        if (!g.target) return true;
        g.defaultState = kChase;
        g.scripted = kChase;
        setState(g, kChase);
        return true;
    case 0x04102685u:   // (Guard) and GotoPos: home at the target's point, walk there (the clip, else Walk)
    case 0x376e1df1u:
        if (targetPos) std::copy(targetPos, targetPos + 3, g.home);
        g.defaultState = kIdle;
        g.moveAnim = clip.empty() ? "Walk" : clip;
        g.scripted = kReturnHome;
        setState(g, kReturnHome);
        return true;
    case 0x146d7244u:   // (drowned) knocked out, Death_Drown_Light / _Heavy, Dead
        if (g.state == kDead) return true;
        kill(g, "drown");
        effect(g, g.s.heavy ? "Death_Drown_Heavy" : "Death_Drown_Light");
        g.scripted = kDead;
        setState(g, kDead);
        return true;
    case 0xa4244b56u: {   // FollowPath: the proxy point named by the target, the patrol from it (the clip, else Walk)
        g.moveAnim = clip.empty() ? "Walk" : clip;
        int node = -1;
        if (target >= 0 && m_host.world)
            if (const world::Entity* t = m_host.world->Get(target))
                for (size_t i = 0; i < m_paths.size(); ++i)
                    if (ape::HashName(m_paths[i].name) == ape::HashName(t->name)) node = int(i);
        // (a point that is no entity: the path point at the target's place)
        if (node < 0 && targetPos)
            for (size_t i = 0; i < m_paths.size() && node < 0; ++i)
                if (dist2(m_paths[i].pos.data(), targetPos) < 1e-4f) node = int(i);
        if (node < 0) return false;
        g.pathNode = node;
        g.defaultState = kPatrol;
        g.scripted = kPatrol;
        setState(g, kPatrol);
        return true;
    }
    case 0x9ea78345u:   // playAnim: [0x61] the clip (or IdleAnimClip) looped, the default state PlayAnim (0x1d)
        g.idleAnim = clip.empty() ? g.s.idleAnim : clip;
        g.defaultState = kPlayAnim;
        g.scripted = kPlayAnim;
        setState(g, kPlayAnim);
        return true;
    case 0x942b64f0u:   // Turret: alerted on the target, a turret (default 2), its attack (3)
        if (!targetPlayer) return false;
        attackOn(targetPlayer);
        g.turretKind = true;
        g.defaultState = kTurret;
        g.scripted = kTurretAttack;
        setState(g, kTurretAttack);
        return true;
    case 0x8fe13130u:   // Return: the clip stopped, the default state
        g.scripted = g.defaultState;
        setState(g, g.defaultState);
        return true;
    case 0xfb74b593u:   // DeathFalling
        if (g.state != kDeathFalling) setState(g, kDeathFalling);
        g.scripted = kDeathFalling;
        return true;
    case 0xf80f8020u:   // DeathHitReact
        g.scripted = kDeathHitReact;
        setState(g, kDeathHitReact);
        return true;
    case 0xe0f679ccu:   // HitReact
        g.scripted = kHitReact;
        setState(g, kHitReact);
        return true;
    case 0xbaceba73u:   // Stunned
        g.scripted = kStunned;
        setState(g, kStunned);
        return true;
    default:
        return false;
    }
}

bool Actors::ScriptStateDone(int entity) const {
    // a ScriptedPath AI's vf a0 (FUN_0003d044): not idle, or idle and done ([0x13c])
    for (const Guard& g : m_scripted)
        if (g.entity == entity) return g.state != 0 || g.spDone;
    for (const Guard& g : m_guards)
        if (g.entity == entity) return g.dead || g.state != g.scripted;
    return true;
}

// FUN_0002ee28 (the setup) over the base's FUN_00011d08
void Actors::AddGuard(int entity, const std::string& name, const std::string& def, const EnemySetting& s, int pathNode) {
    world::Entity* e = m_host.world ? m_host.world->Get(entity) : nullptr;
    if (!e) return;
    Guard g;
    g.entity = entity, g.name = name, g.def = def, g.s = s;
    for (int i = 0; i < 3; ++i) g.pos[i] = g.home[i] = g.noise[i] = g.move[i] = g.goal[i] = e->base.at(i, 3);
    g.yaw = g.homeYaw = std::atan2(e->base.at(0, 2), e->base.at(2, 2));
    // (the character's physics settles him on the ground under the spawn point)
    if (float gy; m_host.player && m_host.player->GroundAt(g.pos[0], g.pos[2], g.pos[1] + 0.5f, &gy) && std::fabs(gy - g.pos[1]) < 1.0f)
        g.pos[1] = g.home[1] = gy;
    g.faceDir[0] = std::sin(g.yaw), g.faceDir[2] = std::cos(g.yaw);
    g.health = s.health;   // (the entity's +0x158 / +0x15c from the setting's Health)
    // (P1) his Inventory component's pockets (FUN_00267058 at the component's init)
    if (m_host.loot && m_host.rng && e->def && e->def->node)
        if (const std::string comp = Inventory::ComponentOf(e->def->node, *m_host.loot); !comp.empty())
            g.inventory.Build(*m_host.loot, comp, *m_host.rng);
    g.moveAnim = s.movementAnim;
    // the path: the spawner's PartrolProxyPointName, else the nearest point of every path (FUN_00011d08)
    g.pathNode = pathNode;
    if (g.pathNode < 0) {
        float best = 3.4e38f;
        for (size_t i = 0; i < m_paths.size(); ++i) {
            const float d = dist2(g.pos, m_paths[i].pos.data());
            if (d < best) best = d, g.pathNode = int(i);
        }
    }
    // a Reversible path: the direction drawn (bit 1 of the generator's draw)
    if (g.pathNode >= 0 && m_paths[size_t(m_paths[size_t(g.pathNode)].root)].reversible) g.pingBack = random(0, 1) < 0.5f;
    // the starting state: Turret -> 2, CombatAlways -> 19 (alerted), Patrol with a path -> 12, else 0
    g.turretKind = s.turret;
    if (s.turret) g.defaultState = kTurret, g.alerted = true;
    else if (s.combatAlways) g.defaultState = kChase, g.alerted = true;
    else g.defaultState = s.patrol && g.pathNode >= 0 ? kPatrol : kIdle;
    g.state = g.defaultState;
    if (m_host.trace) {
        char line[320];
        std::snprintf(line, sizeof line, "guard %s (%s, %s) at %.2f %.2f %.2f facing %.0f, health %.0f, %s, path point %s, sees %.1f m %.0f deg",
                      name.c_str(), def.c_str(), s.name.c_str(), g.pos[0], g.pos[1], g.pos[2], g.yaw / kDeg, g.health,
                      s.heavy ? "heavy" : "light", g.pathNode >= 0 ? m_paths[size_t(g.pathNode)].name.c_str() : "-", s.visionDist, s.visionFov);
        m_host.trace(line);
    }
    m_guards.push_back(std::move(g));
    Guard& n = m_guards.back();
    syncInventoryVisuals(n);
    n.state = -1;
    // a SpawnAnimClip (the paratroopers' Parachute: 36, else 30) plays first
    if (!n.s.spawnAnim.empty() && ape::HashName(n.s.spawnAnim) == ape::HashName("Parachute")) setState(n, kParachute);
    else if (!n.s.spawnAnim.empty()) setState(n, kSpawn), play(n, n.s.spawnAnim);   // (0x1e, the clip at rate 1)
    else setState(n, n.defaultState);
}

void Actors::Removed(int entity) {
    std::erase_if(m_scripted, [&](const Guard& g) { return g.entity == entity; });
    cancelBomb(entity);
    m_bombTriggers.erase(entity);
    for (Guard& g : m_guards)
        if (g.entity == entity) releaseSlot(g), removeBody(g);
    m_guards.erase(std::remove_if(m_guards.begin(), m_guards.end(), [&](const Guard& g) { return g.entity == entity; }), m_guards.end());
}

void Actors::SetInventory(const std::string& entity, const std::string& component) {
    if (!m_host.loot || !m_host.rng) return;
    const uint32_t hash = ape::HashName(entity);
    for (Guard& g : m_guards) {
        if (ape::HashName(g.name) != hash) continue;
        g.inventory.Build(*m_host.loot, component, *m_host.rng);
        g.picked = false;
        syncInventoryVisuals(g);
    }
}

void Actors::syncInventoryVisuals(Guard& g) {
    if (!m_host.world) return;
    world::World& w = *m_host.world;
    world::Entity* parent = w.Get(g.entity);
    if (!parent) return;
    const auto visuals = g.inventory.Visuals();
    for (size_t i = visuals.size(); i < g.pocketVisuals.size(); ++i)
        if (g.pocketVisuals[i].entity >= 0) w.Remove(g.pocketVisuals[i].entity);
    g.pocketVisuals.resize(visuals.size());
    for (size_t i = 0; i < visuals.size(); ++i) {
        const Inventory::Visual& visual = visuals[i];
        auto& current = g.pocketVisuals[i];
        if (current.visual == visual) continue;
        if (current.entity >= 0) w.Remove(current.entity);
        current = {visual};
        if (visual.def.empty()) continue;
        world::Entity* child = w.Spawn(visual.def, parent->world, visual.name);
        if (!child) continue;
        current.entity = child->id;
        // Inventory attaches the authored offset in the pocket part's frame,
        // with the local rotations applied X, Z, then Y.
        const float x = visual.rotation[0] * kDeg * 0.5f;
        const float y = visual.rotation[1] * kDeg * 0.5f;
        const float z = visual.rotation[2] * kDeg * 0.5f;
        const float cx = std::cos(x), cy = std::cos(y), cz = std::cos(z);
        const float sx = std::sin(x), sy = std::sin(y), sz = std::sin(z);
        world::Qs offset;
        offset.t = visual.position;
        offset.r = {cy * cz * sx + sy * sz * cx, sy * cz * cx + cy * sz * sx,
                    cy * sz * cx - sy * cz * sx, cy * cz * cx - sy * sz * sx};
        w.Attach(*child, *parent, visual.part, visual.part, world::FromQs(offset));
        child->entityChild = true, child->childOf = parent->id;
        w.SetVisible(*child, parent->visible, true);
        if (debugOn() && m_host.trace) {
            m_host.trace("pocket visual " + g.name + ": " + visual.def + " -> " + visual.part
                         + " (bone " + std::to_string(child->attachBone) + ")");
        }
    }
}

// ---------------------------------------------------------------- the clips
bool Actors::hasClip(const Guard& g, const std::string& clip) const {
    const world::Entity* e = m_host.world ? m_host.world->Get(g.entity) : nullptr;
    if (!e || !e->animSet || clip.empty()) return false;
    const uint32_t h = clip[0] == '#' ? uint32_t(std::strtoul(clip.c_str() + 1, nullptr, 16)) : ape::HashName(clip);
    for (const world::AnimSet* s = e->animSet; s; s = s->parent)
        if (s->clips.count(h)) return true;
    return false;
}

// FUN_00013f78: the AnimSet's clip by name (the graph keeps playing the old one when the set has none)
void Actors::play(Guard& g, const std::string& name) {
    world::Entity* e = m_host.world->Get(g.entity);
    if (!e || name.empty()) return;
    std::string clip = name;
    if (clip[0] == '#') {
        const uint32_t h = uint32_t(std::strtoul(clip.c_str() + 1, nullptr, 16));
        clip.clear();
        for (const world::AnimSet* s = e->animSet; s && clip.empty(); s = s->parent)
            if (const auto it = s->clips.find(h); it != s->clips.end()) clip = it->second.name;
        if (clip.empty()) return;
    }
    float duration = 0;
    if (!m_host.world->PlayAnim(*e, clip, 1.0f, e->setClip ? std::max(0.1f, e->setClip->blendIn) : 0.2f, world::EndState::Authored, false, &duration))
        return;
    g.anim = name;
    switch (g.state) {
    case kHitReactHeavy:
    case kHitReact:
    case kImpactGround:
    case kDeathHitReact:
    case kDeath:
    case kDeathFalling:
    // the counter's PostHitReactCounter (GetUp / CounterAttack) leaps: its root motion takes the body up
    // (RPCS3 gs2: RatTrooperM01's entity at 0.44 -> 3.64 m and back in 1.1 s), the gas spheres along the Crook from up
    // there reach the player below
    case kGetUp:
    case kCounterAttack:
        g.reactionMotion = true;
        g.jumping = false;
        break;
    default:
        g.reactionMotion = false;
        break;
    }
    g.clipDone = false;
    g.lastClipTime = 0;
    g.clipLoops = e->player.end == world::EndState::Loop;
    g.melees.clear();
    // the clip's own speed (its root motion over its length) and its RSetMaxRotationRate at the start
    g.speed = 0;
    if (const world::AnimClip* a = e->player.clip; a && a->duration > 0) {
        const auto m = a->Motion(a->duration);
        g.speed = std::sqrt(m[0] * m[0] + m[2] * m[2]) / a->duration * g.s.scale;
    }
    if (debugOn()) trace(g, ("clip " + clip + (e->player.clip ? " = " + e->player.clip->name : std::string())).c_str());
}

bool Actors::bone(int entity, const std::string& name, float out[3]) const {
    const world::Entity* e = m_host.world ? m_host.world->Get(entity) : nullptr;
    if (!e || !e->skeleton || name.empty()) return false;
    for (size_t i = 0; i < e->skeleton->bones.size() && i < e->model.size(); ++i)
        if (ape::HashName(e->skeleton->bones[i]) == ape::HashName(name)) {
            const world::Mat4 w = e->world * e->model[i];
            for (int k = 0; k < 3; ++k) out[k] = w.at(k, 3);
            return true;
        }
    return false;
}

// a point in a bone's frame (the bone's world matrix times `local`)
bool Actors::boneMatrixPoint(int entity, const std::string& name, const float local[3], float out[3]) const {
    const world::Entity* e = m_host.world ? m_host.world->Get(entity) : nullptr;
    if (!e || !e->skeleton || name.empty()) return false;
    const uint32_t h = ape::HashName(name);
    for (size_t i = 0; i < e->skeleton->bones.size() && i < e->model.size(); ++i)
        if (ape::HashName(e->skeleton->bones[i]) == h) {
            const auto p = (e->world * e->model[i]).point({local[0], local[1], local[2]});
            std::copy(p.begin(), p.end(), out);
            return true;
        }
    return false;
}

// a melee record's centre (FUN_000193c0): the bone's matrix (FUN_000ce688) times the offset, or the entity's matrix's
// when the record has no bone (+0xc below 0)
void Actors::meleeCentre(const Guard& g, const Guard::Melee& m, float out[3]) const {
    if (boneMatrixPoint(g.entity, m.bone, m.off, out)) return;
    const float c = std::cos(g.yaw), s = std::sin(g.yaw), k = g.s.scale;
    if (const world::Entity* e = m_host.world ? m_host.world->Get(g.entity) : nullptr) {
        const auto p = e->world.point({m.off[0], m.off[1], m.off[2]});
        std::copy(p.begin(), p.end(), out);
        return;
    }
    out[0] = g.pos[0] + (c * m.off[0] + s * m.off[2]) * k;
    out[1] = g.pos[1] + m.off[1] * k;
    out[2] = g.pos[2] + (-s * m.off[0] + c * m.off[2]) * k;
}

bool Actors::eye(const Guard& g, float out[3]) const {
    if (bone(g.entity, g.s.visionBone, out)) return true;
    out[0] = g.pos[0], out[1] = g.pos[1] + 1.5f * g.s.scale, out[2] = g.pos[2];
    return false;
}

// the VisionAttachBone's z axis (its facing: the head turns with the clips, a sleeper's eyes look down)
bool Actors::eyeAxis(const Guard& g, float out[3]) const {
    const world::Entity* e = m_host.world ? m_host.world->Get(g.entity) : nullptr;
    if (!e || !e->skeleton) return false;
    for (size_t i = 0; i < e->skeleton->bones.size() && i < e->model.size(); ++i)
        if (ape::HashName(e->skeleton->bones[i]) == ape::HashName(g.s.visionBone)) {
            const world::Mat4 w = e->world * e->model[i];
            float z[3]{w.at(0, 2), w.at(1, 2), w.at(2, 2)};
            const float l = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
            if (l < 1e-5f) return false;
            for (int k = 0; k < 3; ++k) out[k] = z[k] / l;
            return true;
        }
    return false;
}

// FUN_000138b0: a ray from a to b that hits nothing but the two ends' own bodies; vf 0x120 (FUN_0001647c) lets only
// the layers 1-4, 8, 12 and 28 block it (the level, placed and moving props, chunks, the players, ...; not the
// projectiles, proxies, the guards themselves or the climb helpers 23 / 26)
bool Actors::lineClear(const float a[3], const float b[3]) const {
    constexpr uint32_t kSight = 1u << 1 | 1u << 2 | 1u << 3 | 1u << 4 | 1u << 8 | 1u << 12 | 1u << 28;
    return m_host.player && !m_host.player->Blocked(a, b, kSight);
}

// ---------------------------------------------------------------- the state machine
// vf dc (FUN_000149e0): leave the state, enter the new one (the same one again counts [0xb])
void Actors::setState(Guard& g, int s) {
    if (debugOn() && m_host.trace) {
        char line[96];
        std::snprintf(line, sizeof line, "state %d -> %d", g.state, s);
        trace(g, line);
    }
    // vf e8 (FUN_00038bd0): the exit: [0x51] cleared, a finished interaction's clip back to the IdleAnimClip
    g.melees.clear();
    g.nextState = -1;
    switch (g.state) {
    case kIdleAnim:
        if (g.idleAnim == "PatrolInteract") g.idleAnim = g.s.idleAnim;
        break;
    case kParachute:
        lifetime(g, "ReleaseParachute");
        break;
    case kTurn:
        // (0x22: the facing set to the turn's way, [0x30])
        if (g.faceDir[0] != 0 || g.faceDir[2] != 0) g.yaw = std::atan2(g.faceDir[0], g.faceDir[2]);
        break;
    case kVisualDetection:
        callForHelp(g);
        break;
    case kStunned:
        // (the knockdown's bits cleared, the held Daze_Heavy let go, the lamp back on unless a turret)
        g.knockStun = false;
        endEffect(g, false);
        if (!g.turretKind) lamp(g, true);
        break;
    case kImpactGround:
    case kHitReact:
    case kFlail:
        if (!g.turretKind) lamp(g, true);
        break;
    case kDeath:
        // (leaving Death, 0x38, is when the knockout counts: the death message and the goals' destroy score come
        // after the Death clip, not at the hit; DeathHitReact 0x37 only plays its clip)
        kill(g, "hit");
        break;
    case kDamageElectric:
        // (alive: alerted on the player; "end_electric_damage"; knocked out by it: Death_Poof_A, the knockout and
        // the entity gone, as the Dead state's FUN_00030a70)
        if (g.health > 0 && m_host.player) alert(g, m_host.player);
        lifetime(g, "end_electric_damage");
        if (g.health <= 0) {
            effect(g, "Death_Poof_A");
            kill(g, "electric");
            g.deadTime = 0;
            g.killed = true;
        }
        break;
    case kSleep:
        endEffect(g, false);
        break;
    default:
        break;
    }
    // FUN_000149e0: a held effect still running stopped (FUN_004d0300), ClearAnimEffects to the lifetime on a new
    // state, no hits' immunity ([0x131] bit 4) past the state
    if (g.effect) endEffect(g, true);
    if (g.state != s && g.state >= 0) lifetime(g, "ClearAnimEffects");
    g.counterImmune = false;
    g.turnScale = -1;
    g.sameCount = g.state == s ? g.sameCount + 1 : 0;
    g.state = s;
    g.reactionMotion = false;
    g.noGravity = false;   // (FUN_000149e0: +0xb8 &= ~0x4000)
    // (FUN_00014c78, the start of every vf e0: [9] 0, [10] a draw of the game's generator in 0..1: the timed states
    // (Stunned's StunTime, Sleep's SleepTime, the chase's RangedAttackChaseFrequency) end up to 1 s early; RPCS3 mr1:
    // Stunned 3.47 / 3.54 s of StunTime 4)
    g.stateTime = 0;
    g.stateTimeAdd = random(0, 1);
    g.stateDone = false;
    g.moving = false;
    enter(g);
}

// FUN_00014da8: start walking to [0x18] (the navigator plans; the facing toward the way)
void Actors::startMove(Guard& g) {
    g.moving = true;
    g.navigating = m_host.nav && !m_host.nav->Empty();
    g.path.Reset();
    setGoal(g, g.goal);
}

// FUN_00015944 / FUN_000159ec: the point to walk to; the navigator's next corner toward it when it navigates
void Actors::setGoal(Guard& g, const float p[3]) {
    if (p != g.goal) std::copy(p, p + 3, g.goal);
    if (g.navigating) g.path.Steer(m_host.nav, g.pos, g.goal, g.move);
    else std::copy(g.goal, g.goal + 3, g.move);
}

// FUN_00012d60: moving and within [0x34] of the goal
bool Actors::arrived(const Guard& g) const {
    if (!g.moving || g.arrive <= 0) return false;
    const float dx = g.goal[0] - g.pos[0], dz = g.goal[2] - g.pos[2], dy = g.goal[1] - g.pos[1];
    return dx * dx + dy * dy * 0 + dz * dz < g.arrive * g.arrive && std::fabs(dy) < 2.5f;
}

void Actors::setTarget(Guard& g, Player* p) {
    if (g.s.noTarget) return;
    g.target = p;
}

// the alert (the block the perception, the damage and a distress call share): the game's alert message (the goals'
// "alert" scores) unless CombatAlways, alerted, the default state combat (19) unless a turret
void Actors::alertMessage(const Guard& g) {
    if (m_host.event) m_host.event("alert", g.name, g.def);
    if (m_host.sound) m_host.sound(".Alert");
    trace(g, "alerted");
}

void Actors::alert(Guard& g, Player* p) {
    if (!g.alerted) {
        if (!g.s.combatAlways) alertMessage(g);
        g.alerted = true;
        if (!g.turretKind) g.defaultState = kChase;
    }
    setTarget(g, p);
    g.frustration = 0;
}

// vf ac (FUN_000329a8): in combat, he is lost: the lifetime's state 0x39f5f435, out of combat (FUN_0002ec04: the alert
// and the target dropped, the slot freed), the frustrated look (18) toward where he was last seen
void Actors::loseTarget(Guard& g) {
    if (!g.alerted || g.state == kFailCapture) return;
    lifetime(g, "#39f5f435");
    unalert(g);
    setState(g, kLOSLossFrustrated);
}

// FUN_0002ec04: out of combat: [0x4c] bit 0 cleared; the target ([0x40]) dropped (its alert flag through its vf 28 (0)
// unless a turret, the entity's vf 60 (0)); the combat slot ([0x49]) given back. Nothing when not alerted.
void Actors::unalert(Guard& g) {
    if (!g.alerted) return;
    g.alerted = false;
    g.target = nullptr;
    releaseSlot(g);
    trace(g, "out of combat");
}

// FUN_00031008's 0xf0ddde46 ("BombAttached", sent by the bomb's FUN_00206580 with its "attach"): not in the states
// nothing interrupts (PanicIdle / Panic excepted), nor stunned / asleep (vf 98), nor a turret (vf 94): PanicIdle (0x26),
// whose end sends him running (0x27 with [0x6b] 0: walks to random points within 5 m) until the bomb goes off
void Actors::bombAttached(Guard& g) {
    if (g.dead || (busy(g.state) && g.state != kPanicIdle && g.state != kPanic) || (g.state > 0x30 && g.state < 0x35) || g.turretKind) return;
    setState(g, kPanicIdle);
}

// the AI manager's sighting (FUN_00019af0, +0x2c / +0x30): a guard seeing the player zeroes the time since seen
// (vf 11c, FUN_00016218); the last-seen point follows the player while that time is under 1 s
void Actors::sighted(const Player& p) {
    if (&p == m_host.player) {
        m_seenThisFrame = true;
        std::copy(p.Position(), p.Position() + 3, m_lastSeen);
        return;
    }
    Sighting& o = m_sightOther[&p];
    o.seen = true;
    std::copy(p.Position(), p.Position() + 3, o.pos);
}

const float* Actors::lastSeen(const Player* p) const {
    if (!p || p == m_host.player) return m_lastSeen;
    const auto it = m_sightOther.find(p);
    return it != m_sightOther.end() ? it->second.pos : p->Position();
}

float Actors::lostTime(const Player* p) const {
    if (!p || p == m_host.player) return m_lostTime;
    const auto it = m_sightOther.find(p);
    return it != m_sightOther.end() ? it->second.lost : 1e9f;
}

// FUN_00035d44: the distress call (the message 0x752ca457 within CallForHelpDist to the "Enemies" group): a listener
// with RespondToDistressCall whose height difference to the caller is within its CallForHelpHeightMin..Max takes it
// ([0x181], handled in its damage frame)
void Actors::callForHelp(const Guard& g) {
    for (Guard& o : m_guards) {
        if (&o == &g || o.dead || o.alerted || !o.s.respondToDistress) continue;
        const float dy = g.pos[1] - o.pos[1];
        if (debugOn() && dist2(o.pos, g.pos) < 400) {
            char t[160];
            std::snprintf(t, sizeof t, "distress from %s: %.2f m (CallForHelpDist %.1f), dy %.2f (%.2f..%.2f)", g.name.c_str(), std::sqrt(dist2(o.pos, g.pos)),
                          g.s.callForHelpDist, dy, o.s.callForHelpHMin, o.s.callForHelpHMax);
            trace(o, t);
        }
        if (dist2(o.pos, g.pos) > g.s.callForHelpDist * g.s.callForHelpDist) continue;
        if (dy < o.s.callForHelpHMin || dy > o.s.callForHelpHMax) continue;
        o.distress = true;
    }
}

// FUN_00030ce0: the next place to search: a light guard picks a point SearchRange (FUN_000147b8) around the
// investigation's centre in a random direction, then 90 degrees on; a heavy one walks to the centre (5 m)
void Actors::searchPoint(Guard& g) {
    float at[3]{g.noise[0], g.noise[1], g.noise[2]};
    if (!g.s.heavy) {
        g.arrive = 1;
        if (g.searchCount > 0) {
            float dx, dz;
            if (g.searchCount == 1) {
                dx = random(-1, 1), dz = random(-1, 1);
                const float l = std::max(1e-4f, std::hypot(dx, dz));
                g.faceDir[0] = dx / l, g.faceDir[2] = dz / l;
            } else {
                const float x = g.faceDir[0];
                g.faceDir[0] = -g.faceDir[2], g.faceDir[2] = x;   // (a quarter turn, FUN_0056a490(pi / 2))
            }
            dx = g.faceDir[0], dz = g.faceDir[2];
            at[0] += dx * g.s.searchRange, at[2] += dz * g.s.searchRange;
        }
    } else {
        g.arrive = 5;
    }
    if (m_host.nav) {
        float on[3];
        if (m_host.nav->Closest(at, on)) std::copy(on, on + 3, at);
    }
    std::copy(at, at + 3, g.goal);
}

// FUN_0001574c: the path's next point (Loop: the next; PingPong: back and forth; Random), its Script on arrival
void Actors::nextPathPoint(Guard& g) {
    if (g.pathNode < 0) return;
    const PathNode& at = m_paths[size_t(g.pathNode)];
    if (!at.script.empty() && m_host.script) m_host.script(at.script, g.entity);   // (vf 108: the point's Script)
    advancePath(g);
}

void Actors::advancePath(Guard& g) {
    if (g.pathNode < 0) return;
    const PathNode& at = m_paths[size_t(g.pathNode)];
    const PathNode& root = m_paths[size_t(at.root)];
    if (root.mode == 2) {
        // FUN_000155e0: a random other point of the path
        std::vector<int> pts;
        for (size_t i = 0; i < m_paths.size(); ++i)
            if (m_paths[i].root == at.root && int(i) != g.pathNode) pts.push_back(int(i));
        if (!pts.empty()) g.pathNode = pts[size_t(std::min(float(pts.size() - 1), random(0, float(pts.size()))))];
        return;
    }
    if (root.mode == 1) {
        // at an end the direction turns (the root going back, the last point going on)
        if ((!g.pingBack && at.next == at.root) || (g.pingBack && g.pathNode == at.root)) g.pingBack = !g.pingBack;
    }
    g.pathNode = g.pingBack ? at.prev : at.next;
}

// FUN_0002ec04: the combat slot given back
void Actors::releaseSlot(Guard& g) {
    if (g.slot >= 0 && m_slots[g.slot].owner == g.entity) m_slots[g.slot].owner = -1;
    g.slot = -1;
}

// FUN_00030ad0: knocked out for good (the entity's "Death" message, the death message, the slot freed, the goals'
// destroy score, his pockets emptied and their visuals hidden (FUN_00268cc8, the inventory's vf 0x30), the lamp off)
void Actors::kill(Guard& g, const char* why) {
    if (g.dead) return;
    g.dead = true;
    g.alerted = false;
    setBody(g, false);   // (FUN_00260c14 (body, 0))
    lifetime(g, "Death");
    releaseSlot(g);
    trace(g, (std::string("knocked out (") + why + ")").c_str());
    if (m_host.event) m_host.event("destroy", g.name, g.def);
    // FUN_00268cc8 (inventory, the guard in SneakAttack): the pockets emptied, their coins thrown
    int minimum = 0, maximum = 0;
    std::string part;
    if (g.inventory.DeathDrop(g.state == kSneakAttack, &minimum, &maximum, &part) && m_host.deathLoot)
        m_host.deathLoot(g.entity, minimum, maximum, part);
    g.inventory = Inventory{};
    g.picked = true;
    for (Guard::PocketVisual& v : g.pocketVisuals)
        if (world::Entity* e = m_host.world ? m_host.world->Get(v.entity) : nullptr) m_host.world->SetVisible(*e, false, true);
    lamp(g, false);
}

// FUN_00014004 / FUN_000143c8 (the effect directors) and FUN_000daec8 (a lifetime state)
void Actors::effect(Guard& g, const char* name) {
    if (debugOn()) trace(g, (std::string("effect ") + name).c_str());
    if (m_host.effect) m_host.effect(name, g.entity, false);
}
void Actors::holdEffect(Guard& g, const char* name) {
    if (!m_host.effect) return;
    void* d = m_host.effect(name, g.entity, true);
    if (!d) return;
    if (g.effect) endEffect(g, true);
    g.effect = d;
}
void Actors::endEffect(Guard& g, bool stop) {
    if (g.effect && m_host.endEffect) m_host.endEffect(g.effect, stop);
    g.effect = nullptr;
}
void Actors::lifetime(const Guard& g, const char* state) {
    if (debugOn()) trace(g, (std::string("lifetime ") + state).c_str());
    if (m_host.lifetime) m_host.lifetime(g.entity, state);
}
void Actors::lamp(Guard& g, bool on) {
    if (g.lampOn == on) return;
    g.lampOn = on;
    if (m_host.lamp) m_host.lamp(g.entity, on);
}

// FUN_00039470 / FUN_00039314 / FUN_00039178: the patrol interaction. The AI manager's nearest other AI ([0xd], its
// distance [0xe]); both past PatrolInteractionMinTime since their last one, PatrolInteractionMinDist..MaxDist apart,
// each in front of the other, both with a "PatrolInteract" clip, in Idle / Patrol / IdleAnim: both turn to the other
// (34 when more than 45 degrees off, then 13) and play it
void Actors::patrolInteract(Guard& g) {
    static const std::string kClip = "PatrolInteract";
    Guard* o = nullptr;
    float best = 3.4e38f;
    for (Guard& q : m_guards) {
        if (&q == &g || q.dead) continue;
        const float d = dist2(q.pos, g.pos);
        if (d < best) best = d, o = &q;
    }
    if (!o) return;
    auto ok = [&](const Guard& a, const Guard& b) {
        if (a.interactTime <= a.s.patrolInteractionMinTime) return false;
        if (!(best < a.s.patrolInteractionMaxDist * a.s.patrolInteractionMaxDist && a.s.patrolInteractionMinDist * a.s.patrolInteractionMinDist < best))
            return false;
        (void)b;
        return hasClip(a, kClip) && (a.state == kIdle || a.state == kPatrol || a.state == kIdleAnim);
    };
    const float dx = o->pos[0] - g.pos[0], dz = o->pos[2] - g.pos[2];
    if (dx * std::sin(g.yaw) + dz * std::cos(g.yaw) <= 0 || dx * std::sin(o->yaw) + dz * std::cos(o->yaw) >= 0) return;
    if (!ok(g, *o) || !ok(*o, g)) return;
    for (Guard* a : {&g, o}) {
        const Guard& b = a == &g ? *o : g;
        a->interactTime = 0;
        a->idleAnim = kClip;
        float fx = b.pos[0] - a->pos[0], fz = b.pos[2] - a->pos[2];
        const float l = std::max(1e-4f, std::hypot(fx, fz));
        a->faceDir[0] = fx / l, a->faceDir[2] = fz / l;
        if (std::fabs(wrapPi(std::atan2(fx, fz) - a->yaw)) > 0.7853982f) {
            setState(*a, kTurn);
            a->nextState = kIdleAnim;
        } else {
            setState(*a, kIdleAnim);
        }
    }
    if (debugOn()) trace(g, ("patrol interaction with " + o->name).c_str());
}

// the attack by range, angle and height (the enter of 3 / 20 / 21): close, mid (needs a slot), far, ranged; a turret
// without one keeps its far clip; else back to the chase
void Actors::pickAttack(Guard& g) {
    // (shrunk, [0x6a]: the chase instead)
    if (g.shrink > 0) return setState(g, kChase);
    if (g.target) callForHelp(g);
    float to[3]{g.pos[0] + g.toTarget[0], g.pos[1] + g.toTarget[1], g.pos[2] + g.toTarget[2]};
    if (g.target) std::copy(g.target->Position(), g.target->Position() + 3, to);
    const float dy = to[1] - g.pos[1];
    float dx = to[0] - g.pos[0], dz = to[2] - g.pos[2];
    const float l = std::max(1e-4f, std::hypot(dx, dz));
    dx /= l, dz /= l;
    g.faceDir[0] = dx, g.faceDir[2] = dz;
    // (the original's measure: (1 - cos) x pi against the attack's angle)
    const float a = (1.0f - (dx * std::sin(g.yaw) + dz * std::cos(g.yaw))) * kPi;
    auto fits = [&](const EnemySetting::Attack& at) { return g.targetDist < at.range && std::fabs(a) < at.angle && at.hMin < dy && dy < at.hMax; };
    if (hasClip(g, g.s.attackCloseAnim) && fits(g.s.closeA)) return play(g, g.s.attackCloseAnim);
    if (hasClip(g, g.s.attackMidAnim) && g.slot >= 0 && fits(g.s.midA)) return play(g, g.s.attackMidAnim);
    if (hasClip(g, g.s.attackFarAnim) && fits(g.s.farA)) return play(g, g.s.attackFarAnim);
    if (hasClip(g, g.s.attackRangedAnim) && fits(g.s.rangedA)) return play(g, g.s.attackRangedAnim);
    if (g.s.turretAttackMax > 0) return play(g, g.s.attackFarAnim);
    if (g.state == kAttack) setState(g, g.s.combatAlways ? kChase : kCombatWait);
}

// vf e0 (FUN_00036df0)
void Actors::enter(Guard& g) {
    auto faceHome = [&]() {
        g.faceDir[0] = std::sin(g.homeYaw), g.faceDir[2] = std::cos(g.homeYaw);
        return std::fabs(wrapPi(g.homeYaw - g.yaw)) / kDeg;
    };
    switch (g.state) {
    case kIdle: {
        g.defaultState = kIdle;
        const float d2 = (g.home[0] - g.pos[0]) * (g.home[0] - g.pos[0]) + (g.home[2] - g.pos[2]) * (g.home[2] - g.pos[2]);
        const float turn = faceHome();
        if (d2 > 0.16f) {
            g.moveAnim = "Walk";
            g.arrive = 0.4f;
            return setState(g, kReturnHome);
        }
        if (turn > 10) return setState(g, kTurn);
        play(g, !g.idleAnim.empty() ? g.idleAnim : g.s.idleAnim);
        return;
    }
    case kReturnHome:
    case kRunHome:
        g.arrive = 0.4f;
        std::copy(g.home, g.home + 3, g.goal);
        play(g, g.moveAnim);
        return startMove(g);
    case kTurret: {
        g.defaultState = kTurret;
        g.attackTimer = random(g.s.patrolIdleMin, g.s.patrolIdleMax);
        if (g.s.turretAttackMax > 0) g.turretTimer = random(g.s.turretAttackMin, g.s.turretAttackMax);
        const float d2 = (g.home[0] - g.pos[0]) * (g.home[0] - g.pos[0]) + (g.home[2] - g.pos[2]) * (g.home[2] - g.pos[2]);
        const float turn = faceHome();
        if (d2 > 0.16f && !g.s.cover) {
            g.moveAnim = g.s.combatMovementAnim;
            return setState(g, kRunHome);
        }
        if (turn > 10 && !g.s.cover) return setState(g, kTurn);
        return play(g, "CombatIdle");
    }
    case kTurretAttack:
    case kAttack:
        return pickAttack(g);
    case kCounterAttack:
        // (0x15: PostHitReactCounterB after a B reaction, else PostHitReactCounter; no hits while it plays)
        play(g, g.hitB && hasClip(g, "PostHitReactCounterB") ? "PostHitReactCounterB" : "PostHitReactCounter");
        g.counterImmune = true;
        return;
    case kCoverJumpA:
        return play(g, "CombatJumpRight");
    case kCoverJumpB:
        return play(g, "CombatJumpLeft");
    case kAudioDetection:
        return play(g, "AudioDetection");
    case kInvestigate:
        g.defaultState = kInvestigate;
        g.arrive = g.s.heavy ? 5.0f : 1.0f;
        play(g, g.s.combatMovementAnim);
        return startMove(g);
    case kSearch:
        return play(g, g.searchCount == 0 ? "Search" : "SearchQuick");
    case kLostTrail:
        return play(g, "Lost_Trail");
    case kFailCapture:
        play(g, hasClip(g, "VisualDetection_Fail") ? "VisualDetection_Fail" : "VisualDetection");
        return lifetime(g, "MissionFailVO");
    case kPatrol:
        if (g.follow >= 0) {
            // (Follow, vf a4: the frame walks after the entity)
            g.defaultState = kPatrol;
            return;
        }
        if (g.pathNode < 0) {
            g.defaultState = kIdle;
            return;
        }
        g.defaultState = kPatrol;
        std::copy(m_paths[size_t(g.pathNode)].pos.begin(), m_paths[size_t(g.pathNode)].pos.end(), g.goal);
        g.arrive = 1.5f;
        play(g, g.moveAnim);
        startMove(g);
        g.attackTimer = random(g.s.patrolIdleMin, g.s.patrolIdleMax);
        return;
    case kIdleAnim:
        return play(g, !g.idleAnim.empty() ? g.idleAnim : g.s.idleAnim);
    case kCostumeStart:
        return play(g, "ReactToCostumeStart");
    case kCostumeLoop:
        return play(g, "ReactToCostumeLoop");
    case kCostumeEnd:
        return play(g, "ReactToCostumeEnd");
    case kVisualDetection:
        g.defaultState = kChase;
        return play(g, "VisualDetection");
    case kLOSLossFrustrated: {
        g.defaultState = g.s.patrol && g.pathNode >= 0 ? kPatrol : kIdle;
        float dx = m_lastSeen[0] - g.pos[0], dz = m_lastSeen[2] - g.pos[2];
        const float l = std::max(1e-4f, std::hypot(dx, dz));
        g.faceDir[0] = dx / l, g.faceDir[2] = dz / l;
        return play(g, "LOSLossFrustrated");
    }
    case kChase:
        g.defaultState = kChase;
        play(g, g.s.combatMovementAnim);
        // (a heavy farther than OptimalTargetRangeMax: the chase VO when the manager's timer allows, FUN_0001be50)
        if (g.s.heavy && g.target && g.targetDist > g.s.optimalMax && m_chaseVO < 0) {
            m_chaseVO = m_host.tuning ? m_host.tuning->Float("AI.ChaseVOFrequency", 0.0f) : 0.0f;
            lifetime(g, "ChaseVO");
        }
        return startMove(g);
    case kCombatRecover:
        return play(g, "CombatRecover");
    case kBackpedal:
        return play(g, "CombatBackpedal");
    case kCombatIdle:
        return play(g, "CombatIdle");
    case kCombatWait:
        return play(g, hasClip(g, g.s.otherAnim) ? g.s.otherAnim : "CombatIdle");
    case kTaunt:
        return play(g, "CombatTaunt");
    case kVictory:
        return play(g, "Victory");
    case kPlayAnim:
        return play(g, g.idleAnim);
    case kSpawn:
        return;   // (0x1e: the spawn's clip, or the scripted Turn's, is started by whoever set the state)
    case kJump: {
        // FUN_00036df0's 0x1f: the jump link's take-off: JumpUp (rising more than a quarter of its length), JumpDown
        // (falling more than half), else JumpAcross; the clip's rate 2 / (a + b) within 0.8..1.5 (up: a = dy / 7.5 at
        // least 0.4, b = length / 6; down: a = 1, b = length / 2.769; across: both length / 12.34)
        const float v[3]{g.jumpTo[0] - g.pos[0], g.jumpTo[1] - g.pos[1], g.jumpTo[2] - g.pos[2]};
        const float len = std::max(1e-3f, std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
        const float hl = std::max(1e-3f, std::hypot(v[0], v[2]));
        g.faceDir[0] = v[0] / hl, g.faceDir[2] = v[2] / hl;
        float a, b;
        const char* clip;
        if (v[1] / len > 0.25f) a = std::max(v[1] / 7.5f, 0.4f), b = len / 6.0f, clip = "JumpUp";
        else if (v[1] / len < -0.5f) a = 1.0f, b = len / 2.769f, clip = "JumpDown";
        else a = b = len / 12.34f, clip = "JumpAcross";
        play(g, clip);
        const float rate = std::clamp(2.0f / (a + b), 0.8f, 1.5f);
        float dur = 0.8f;
        if (world::Entity* e = m_host.world->Get(g.entity); e && e->player.clip && e->player.clip->duration > 0) {
            e->player.speed = rate;
            dur = e->player.clip->duration / rate;
        }
        // the flight is the clip's own root motion, scaled per axis by FUN_00734ea0 (entity +0xe0 = (1, a, b) / Scale
        // on the scaled character: the clip's sideways, rise and forward motion x 1, a, b), the clip at that rate; it
        // lands on the ground's contact (33), or falls (32) when the clip ends first
        g.jumpScale[0] = 1, g.jumpScale[1] = a, g.jumpScale[2] = b;
        g.jumpYaw = std::atan2(g.faceDir[0], g.faceDir[2]);
        g.fallSpeed = 0;
        std::copy(g.pos, g.pos + 3, g.jumpFrom);
        g.jumpT = 0, g.jumpDur = dur, g.jumping = true;
        return;
    }
    case kFalling:
        return play(g, "Falling");
    case kLand:
        return play(g, "Land");
    case kTurn: {
        const float a = wrapPi(std::atan2(g.faceDir[0], g.faceDir[2]) - g.yaw) / kDeg;
        if (a < -1) play(g, "TurnLeft");
        else if (a > 1) play(g, "TurnRight");
        return;
    }
    case kParachute: {
        // (0x24: raised 0..10 m (the generator's draw), ShowParachute, the clip; the frame lets him down)
        g.pos[1] += random(0, 10);
        if (world::Entity* e = m_host.world->Get(g.entity)) m_host.world->SetTransform(*e, placement(g));
        lifetime(g, "ShowParachute");
        return play(g, "Parachute");
    }
    case kParachuteDisconnect:
        play(g, "ParachuteDisconnect");
        return lifetime(g, "ReleaseParachute");
    case kPanicIdle:
        return play(g, "PanicIdle");
    case kPanic: {
        // (0x27: confused: the held Confused effect; confused or the panic over: a walk to a point within 5 m, else
        // the run 30 m away from the player and up to 10 m aside; PanicRun)
        if (g.confused) holdEffect(g, "Confused");
        float to[3]{g.pos[0], g.pos[1], g.pos[2]};
        if (g.confused || g.panic <= 0 || !m_host.player) {
            to[0] += random(-5, 5), to[2] += random(-5, 5);
        } else {
            const float* pp = m_host.player->Position();
            to[0] -= 30.0f * (pp[0] - g.pos[0]) / std::max(1e-4f, std::sqrt(dist2(pp, g.pos)));
            to[2] -= 30.0f * (pp[2] - g.pos[2]) / std::max(1e-4f, std::sqrt(dist2(pp, g.pos)));
            to[0] += random(-10, 10), to[2] += random(-10, 10);
        }
        std::copy(to, to + 3, g.goal);
        g.arrive = 1;
        startMove(g);
        return play(g, "PanicRun");
    }
    case kFlail:
        // (0x28: the lamp off, his pockets' visuals hidden)
        play(g, "Flail");
        lamp(g, false);
        for (Guard::PocketVisual& v : g.pocketVisuals)
            if (world::Entity* pe = m_host.world ? m_host.world->Get(v.entity) : nullptr) m_host.world->SetVisible(*pe, false, true);
        return;
    case kSneakAttack:
        if (g.s.heavy) lamp(g, false);
        return;
    case kHitReactHeavy:
        play(g, g.hitB && hasClip(g, "HitReactB") ? "HitReactB" : "HitReact");
        return callForHelp(g);
    case kHitReact:
        if (g.target && g.target == m_host.player) callForHelp(g);
        return play(g, g.s.heavy ? "Knockdown" : "HitReact");
    case kSneakHitReact:
        return play(g, "SneakHitReact");
    case kEndSneakHitReact:
        return play(g, "EndSneakHitReact");
    case kImpactGround:
        play(g, "HitReactImpactGround");
        return lamp(g, false);
    case kStunned:
        // (0x31: a heavy's lamp off and Knockdown, a light's DamageStunned; Daze_Heavy held over him)
        if (g.s.heavy) {
            lamp(g, false);
            play(g, "Knockdown");
        } else {
            play(g, "DamageStunned");
        }
        return holdEffect(g, "Daze_Heavy");
    case kSleepHit:
        return play(g, "SleepHit");
    case kSleep:
        play(g, "Sleep");
        return holdEffect(g, "ZzzsA");
    case kSleepRecover:
        return play(g, "SleepRecover");
    case kDamageElectric:
        play(g, "DamageElectric");
        return lifetime(g, "start_electric_damage");
    case kGetUp:
        // (0x36: the lamp back on unless a turret; a heavy hit by a player alerted on him; a light within
        // CounterAttackRange counters at once (PostHitReactCounter, no hits while it plays))
        if (!g.turretKind) lamp(g, true);
        if (g.s.heavy && g.hitByPlayer && m_host.player) alert(g, m_host.player);
        if (debugOn()) {
            char t[96];
            std::snprintf(t, sizeof t, "get up: target %.2f m (CounterAttackRange %.2f)", g.targetDist, g.s.counterAttackRange);
            trace(g, t);
        }
        // ([0x48] < CounterAttackRange, the clip there, not a turret (vf 94))
        if (g.targetDist < g.s.counterAttackRange && hasClip(g, "PostHitReactCounter") && !g.turretKind) {
            play(g, "PostHitReactCounter");
            g.counterImmune = true;
            return;
        }
        return play(g, "HitReactGetUp");
    case kDeathHitReact:
        return play(g, "DeathHitReact");
    case kDeath:
        return play(g, "Death");
    case kDeathFalling:
        // (FUN_00036df0's 0x39: knocked out at once, then the falling clip)
        kill(g, "fall");
        return play(g, "DeathFalling");
    case kDead:
        return;
    case kScriptedWalk:
        g.defaultState = kScriptedWalk;
        g.arrive = 1;
        play(g, "Walk");
        return startMove(g);
    default:
        return;
    }
}

// vf d4 (FUN_00034598): a state's clip ended / it arrived
void Actors::stateDone(Guard& g) {
    Player* p = m_host.player;
    // (0x1d PlayAnim: its clip again, before anything else)
    if (g.state == kPlayAnim) return play(g, g.idleAnim);
    // the player dead while in combat: Victory (28)
    if (p && p->Dead() && g.alerted) return setState(g, kVictory);
    // [0x1d0] bit 6 (a hit on the player, vf c0): cleared here; at the end of an attack state (0x13 .. 0x15,
    // 0x17 .. 0x19, 2, 3) Taunt (0x1b)
    if (g.taunt) {
        g.taunt = false;
        const int s = g.state;
        if ((s >= 0x13 && s <= 0x15) || (s >= 0x17 && s <= 0x19) || s == 2 || s == 3) return setState(g, kTaunt);
    }
    switch (g.state) {
    case kJump:
        return setState(g, kFalling);   // (the clip over before the landing: Falling)
    case kFalling:
        return;
    case kLand:
        return setState(g, g.jumpResume);
    case kIdle:
    case kReturnHome:
        if (g.alerted) return setState(g, kChase);
        if (g.state == kReturnHome && !arrived(g)) return;
        return setState(g, kIdle);
    case kTurret:
        return play(g, "CombatIdle");   // (no cover: the CombatIdle again)
    case kTurretAttack:
    case kCoverJumpA:
    case kCoverJumpB:
        return setState(g, kTurret);
    case kRunHome:
        if (!arrived(g)) return;
        return setState(g, kTurret);
    case kAudioDetection: {
        if (!g.s.audioInvestigate) return setState(g, kSearch);
        searchPoint(g);
        const float d = std::hypot(g.goal[0] - g.pos[0], g.goal[2] - g.pos[2]);
        if (d > g.arrive) return setState(g, kInvestigate);
        return setState(g, kSearch);
    }
    case kInvestigate:
        if (!arrived(g)) {
            if (g.navigating && g.path.Remaining(g.pos) > (g.longChase ? 500.0f : 50.0f)) return setState(g, kLostTrail);
            return;
        }
        return setState(g, g.searchCount == 2 ? kLostTrail : kSearch);
    case kSearch:
        if (g.s.heavy) return setState(g, kLostTrail);
        if (g.searchCount < 2) {
            ++g.searchCount;
            searchPoint(g);
            return setState(g, kInvestigate);
        }
        return setState(g, kLostTrail);
    case kLostTrail:
        return setState(g, g.s.patrol && g.pathNode >= 0 ? kPatrol : kIdle);
    case kFailCapture:
        return play(g, "CombatIdle");
    case kPatrol: {
        if (g.alerted) return setState(g, kChase);
        if (!arrived(g)) return;
        nextPathPoint(g);
        if (g.pathNode >= 0) {
            std::copy(m_paths[size_t(g.pathNode)].pos.begin(), m_paths[size_t(g.pathNode)].pos.end(), g.goal);
            g.path.Reset();
            setGoal(g, g.goal);
            return;
        }
        return setState(g, kIdle);
    }
    case kCostumeStart:
    case kCostumeLoop:
        return setState(g, kCostumeLoop);
    case kVisualDetection:
        return setState(g, kAttack);
    case kChase: {
        // FUN_00034598's chase: not there yet -> a path longer than vf f0 (50 m) loses him; there -> lost for
        // LoseTargetTime: look where he was last seen (18, then 8); a ranged attack every RangedAttackChaseFrequency
        if (!arrived(g)) {
            if (g.navigating && g.path.Remaining(g.pos) > (g.longChase ? 500.0f : 50.0f)) return loseTarget(g);
        } else if (g.target && lostTime(g.target) > g.s.loseTargetTime) {
            // (the original: the first player only (FUN_007344f0); the split screen's others by their own sighting)
            g.searchCount = 0;
            std::copy(lastSeen(g.target), lastSeen(g.target) + 3, g.noise);
            searchPoint(g);
            loseTarget(g);
            g.nextState = kInvestigate;
            return;
        }
        if (g.s.farA.range > 0 && canSee(g) && g.stateTime + g.stateTimeAdd > g.s.rangedChaseFrequency && attackToken(g)) {
            if (g.s.heavy && std::fabs(wrapPi(std::atan2(g.toTarget[0], g.toTarget[2]) - g.yaw)) < 0.17453292f) {
                g.stateTime = 0, g.stateTimeAdd = random(0, 1);
                return play(g, "RunAttackRanged");
            }
            return setState(g, kAttack);
        }
        if (g.s.heavy) play(g, "Run");
        return;
    }
    case kAttack: {
        // an attack done: too close -> backpedal; a far / ranged one -> wait; farther than the optimal range -> chase
        if (g.turretKind) {
            if (g.s.cover) return setState(g, kTurret);
            g.moveAnim = g.s.combatMovementAnim;
            return setState(g, kRunHome);
        }
        if (g.targetDist < g.s.optimalMin && !g.s.heavy) return setState(g, kBackpedal);
        if (g.anim == g.s.attackFarAnim || g.anim == g.s.attackRangedAnim) return setState(g, kCombatWait);
        if (g.targetDist > g.s.optimalMax) return setState(g, kChase);
        return setState(g, g.slot < 0 ? kCombatWait : kChase);
    }
    case kCombatIdle:
    case kCombatWait:
        if (g.targetDist >= g.s.optimalMax || !canSee(g)) return setState(g, kChase);
        if (attackToken(g)) return setState(g, kAttack);
        return setState(g, g.slot < 0 ? kCombatWait : kChase);
    case kCounterAttack:
        return setState(g, g.targetDist > g.s.optimalMax ? kChase : kCombatWait);
    case kCombatRecover:
    case kBackpedal:
        if (g.targetDist >= g.s.optimalMax || !canSee(g)) return setState(g, kChase);
        if (attackToken(g)) return setState(g, kAttack);
        return setState(g, g.slot < 0 ? kCombatWait : kChase);
    case kLOSLossFrustrated:
        if (g.nextState >= 0) return setState(g, std::exchange(g.nextState, -1));
        return setState(g, g.defaultState);
    case kVictory:
        return setState(g, kVictory);
    case kTurn:
        return setState(g, g.nextState >= 0 ? std::exchange(g.nextState, -1) : g.defaultState);
    case kSpawn:
        return setState(g, g.nextState >= 0 ? std::exchange(g.nextState, -1) : g.defaultState);
    case kParachute:
        return;   // (the frame's height test ends it)
    case kParachuteDisconnect:
        g.jumpResume = g.defaultState;
        return fall(g);
    case kPanicIdle:
        return setState(g, hasClip(g, "PanicRun") ? kPanic : kPanicIdle);
    case kPanic:
        // (arrived: another panic run)
        if (arrived(g)) setState(g, kPanic);
        return;
    case kFlail:
        return;
    case kHitReactHeavy:
        return setState(g, g.targetDist < g.s.counterAttackRange ? kCounterAttack : kAttack);
    case kHitReact:
        // (the landing, FUN_00039670's 0x2a: knocked out -> Death with DeathImpact; a heavy gets up; else
        // ImpactGround)
        if (g.health <= 0) {
            setState(g, kDeath);
            if (hasClip(g, "DeathImpact")) play(g, "DeathImpact");
            return;
        }
        return setState(g, g.s.heavy ? kGetUp : kImpactGround);
    case kImpactGround:
        // (knocked down: Stunned, else GetUp)
        return setState(g, g.knockStun ? kStunned : kGetUp);
    case kSneakHitReact:
        // (the clip over without the frame's window ending it: the follow-up's flag keeps him, else the end)
        if (g.sneakFollow) return;
        return setState(g, kEndSneakHitReact);
    case kSneakAttack:
        return;
    case kEndSneakHitReact:
        alert(g, p);
        return setState(g, kAttack);
    case kSleepHit:
        return setState(g, kSleep);
    case kStunned:
    case kSleep:
        return;   // (their timers end them)
    case kSleepRecover:
        return setState(g, g.defaultState);
    case kDamageElectric:
        return fall(g);
    case kGetUp:
        // (a cover turret without its flag: the cover jump; else alerted and light: CombatRecover; else the default)
        if (g.s.cover && g.turretKind) return setState(g, kCoverJumpA);
        if (g.alerted && !g.s.heavy) return setState(g, kCombatRecover);
        return setState(g, g.defaultState);
    case kDeathHitReact:
        return setState(g, kDeath);
    case kDeath:
    case kDeathFalling:
        return setState(g, kDead);
    case kDead:
        return;
    default:
        return setState(g, g.nextState >= 0 ? std::exchange(g.nextState, -1) : g.defaultState);
    }
}

// vf e4 (FUN_00039670): the state's own frame
void Actors::updateState(Guard& g, float dt) {
    g.stateTime += dt;
    switch (g.state) {
    case kIdle:
        patrolInteract(g);
        break;
    case kCombatIdle:
        break;
    case kTurret:
        // the turret's attack timer [0x66] (TurretAttackMin..Max) -> 3, or a cover jump (4); the attack timer [0x67]
        if (g.turretTimer > 0 && (g.turretTimer -= dt) <= 0) return setState(g, g.s.cover ? kCoverJumpA : kTurretAttack);
        if (!g.s.cover || !g.target) break;
        if (g.s.attackRequiresLOS && attackInReach(g) && attackToken(g)) return setState(g, kTurretAttack);
        if ((g.attackTimer -= dt) <= 0 && g.targetDist > 7) return setState(g, kCoverJumpA);
        break;
    case kPatrol:
        if (g.follow >= 0) {
            // (Follow, FUN_00039670's 0xc with [0x4e]: toward the entity; farther than the distance + 5 m: Run at
            // rate 1; nearer than the distance and it stands (or within half): the IdleAnimClip; else Walk at the
            // distance's rate)
            const world::Entity* t = m_host.world->Get(g.follow);
            if (!t) {
                g.follow = -1;
                break;
            }
            const float to[3]{t->world.at(0, 3), t->world.at(1, 3), t->world.at(2, 3)};
            const float d = std::sqrt(dist2(to, g.pos));
            const bool standing = dist2(to, g.followLast) < 1e-5f * dt * dt;
            std::copy(to, to + 3, g.followLast);
            std::string clip = "Walk";
            float rate = g.followDist > 0 ? d / g.followDist : 1.0f;
            if (d > g.followDist + 5) clip = "Run", rate = 1;
            else if (d < g.followDist && (standing || d < g.followDist * 0.5f)) clip = g.s.idleAnim, rate = 1;
            g.arrive = 0;   // (never arrives: the frame keeps him after it)
            if (clip == g.s.idleAnim) {
                g.moving = false;
            } else {
                if (!g.moving) startMove(g);
                setGoal(g, to);
            }
            if (ape::HashName(clip) != ape::HashName(g.moveAnim)) {
                g.moveAnim = clip;
                play(g, clip);
            }
            if (world::Entity* e = m_host.world->Get(g.entity)) e->player.speed = rate;
            break;
        }
        if (g.pathNode < 0) break;
        // the patrol's idle: after PatrolIdleMin..Max of walking a stop with the IdleAnimClip (13)
        if (g.attackTimer > 0 && (g.attackTimer -= dt) < 0 && g.s.patrolIdleMax > 0) {
            g.idleAnim = g.s.idleAnim;
            return setState(g, kIdleAnim);
        }
        setGoal(g, g.goal);
        patrolInteract(g);
        break;
    case kChase: {
        // FUN_00039670's 0x13: the goal: the slot's point, else vf 38 (FUN_000137c4: where the player was last seen,
        // the manager's +0x30, not where he is); on the way: in sight within OptimalTargetRangeMax with the token ->
        // attack; there: in sight with the token -> attack; lost for longer than LoseTargetTime -> out of combat (the
        // lifetime's 0x39f5f435, FUN_0002ec04), the search from the last-seen point (8); else CombatWait (0x19)
        float to[3];
        if (g.slot >= 0) std::copy(m_slots[g.slot].pos, m_slots[g.slot].pos + 3, to);
        else if (g.target) std::copy(lastSeen(g.target), lastSeen(g.target) + 3, to);
        else std::copy(g.goal, g.goal + 3, to);
        setGoal(g, to);
        if (!arrived(g)) {
            if (canSee(g) && g.targetDist < g.s.optimalMax && attackToken(g)) return setState(g, kAttack);
            break;
        }
        if (canSee(g) && attackToken(g)) return setState(g, kAttack);
        if (g.target && lostTime(g.target) > g.s.loseTargetTime) {
            const float* seen = lastSeen(g.target);
            lifetime(g, "#39f5f435");
            unalert(g);
            g.searchCount = 0;
            std::copy(seen, seen + 3, g.noise);
            searchPoint(g);
            return setState(g, kInvestigate);
        }
        return setState(g, kCombatWait);
    }
    case kInvestigate:
    case kReturnHome:
    case kRunHome:
    case kScriptedWalk:
        setGoal(g, g.goal);
        break;
    case kStunned:
        // (StunTime over: a light one looks for the player (his target, the search point, the default state
        // Investigate), then GetUp)
        if (g.stateTime + g.stateTimeAdd >= g.s.stunTime) {
            if (!g.s.heavy && m_host.player) {
                setTarget(g, m_host.player);
                searchPoint(g);
                g.defaultState = kInvestigate;
            }
            return setState(g, kGetUp);
        }
        break;
    case kPanic:
        // (0x27: [0x6b] runs out: the held effect let go, the player his target, the default state)
        if (g.panic <= 0) break;
        if ((g.panic -= dt) > 0) break;
        g.confused = false;
        endEffect(g, false);
        if (m_host.player) setTarget(g, m_host.player);
        return setState(g, g.defaultState);
    case kSneakHitReact:
        // (0x2b: past AI.SneakAttackWindow: the follow-up (0x2c) when its flag is set, else the end (0x2d))
        if (g.stateTime > (m_host.tuning ? m_host.tuning->Float("AI.SneakAttackWindow", 0.6f) : 0.6f))
            return setState(g, g.sneakFollow ? kSneakAttack : kEndSneakHitReact);
        break;
    case kSleep:
        if (g.s.sleepTime > 0 && g.stateTime + g.stateTimeAdd >= g.s.sleepTime) return setState(g, kSleepRecover);
        break;
    case kDeathHitReact:
        break;
    case kParachute:
    case kParachuteDisconnect: {
        // (0x24 / 0x25: down at the AI's vf 128 rate, 4 m/s (FUN_0003aa00); under 4 m above the ground: the
        // disconnect (0x25); its ground contact: Land (0x21))
        float ground = -1e9f;
        const bool hasGround = m_host.player && m_host.player->GroundAt(g.pos[0], g.pos[2], g.pos[1] + 0.25f, &ground);
        g.pos[1] -= 4.0f * dt;
        if (hasGround && g.pos[1] <= ground) {
            g.pos[1] = ground;
            if (g.state == kParachuteDisconnect) {
                g.jumpResume = g.defaultState;
                return setState(g, kLand);
            }
        }
        if (g.state == kParachute && hasGround && g.pos[1] - ground > 0 && g.pos[1] - ground < 4) return setState(g, kParachuteDisconnect);
        break;
    }
    case kFalling:
        // (0x20: falling more than 2 s: DeathFalling, the fatal fall)
        if (g.stateTime > 2.0f) return setState(g, kDeathFalling);
        break;
    case kVictory:
        if (g.stateTime > 1 && m_host.player && !m_host.player->Dead()) return setState(g, g.defaultState);
        break;
    default:
        break;
    }
}

// FUN_000104c8 (the AI manager's frame): the player's place on the navigation graph
void Actors::trackPlayerNav(float dt) {
    if (!m_host.nav || m_host.nav->Empty() || !m_host.player) return;
    const float* p = m_host.player->Position();
    float at[3];
    bool on = m_host.nav->Closest(p, at, 1.0f, 1.0f);
    on = on && at[1] - p[1] > -1.0f && at[1] - p[1] < 0.5f && (at[0] - p[0]) * (at[0] - p[0]) + (at[2] - p[2]) * (at[2] - p[2]) < 1.0f;
    PlayerOnGraph& t = m_playerNav;
    if (t.on != on) {
        if (t.timer > 1.0f) t.on = on;
        else t.timer += dt;
    }
    if (on && t.on) {
        t.timer = 0;
        std::copy(at, at + 3, t.at);
        t.valid = true;
    }
}

// FUN_00015aac: a guard can get to the player: his navigator on the graph (placed at the nearest point if it is not) and
// a path from there to the player's last place on the graph while the player is on it (FUN_0063212c); a guard that
// cannot be put on the graph answers yes
bool Actors::CanReachPlayer(const float pos[3]) const {
    if (!m_host.nav || m_host.nav->Empty()) return true;
    float from[3];
    if (!m_host.nav->Closest(pos, from, 1.0f, 1.0f)) return true;
    std::vector<V3> path;
    // (the polygons' own links only: RPCS3 ref/mc4, M07's call does not bring the pallet's M012 down, though the
    // graph's jump link Spline_jumplink018 joins his island to the street he chases along in ref/mc5)
    return m_playerNav.on && m_playerNav.valid && m_host.nav->FindPath(from, m_playerNav.at, &path, nullptr, false);
}

// FUN_00031e58 (the AI's vf c4, from the character's damage FUN_00125a80; the guards' Damage scalars are all the
// tuning's 1.0, so the damage is the attack's): none in SneakAttack (0x2c), while invulnerable ([0x6c]) or immune
// ([0x131] bit 4), and a thrown object's (kind 0) only with AI.ThrownObjDamageEnable. Asleep (0x32 / 0x33) or shrunk
// ([0x6a] > 0) any hit knocks out (9999.9); a ReactType "sleep" puts him to sleep (0x32; asleep: its time again),
// "shrink" starts / renews the shrink (AI.ShrinkTime; ShrinkStart, the lamp off), "scare" panics him for AI.ScareTime,
// "confusion" confuses him for AI.ConfuseTime: those four take no damage and leave no hit to handle. A thrown object
// deals AI.ThrownObjDamageAmount. An unaware guard hit by a player (kind != 1 not needed for the alert: kind 1 only
// when it is the player's) is alerted at once; the hit's direction away from the source is kept for the reaction.
bool Actors::receive(Guard& g, float damage, const float from[3], HitKind kind, uint32_t reactType, bool fromPlayer,
                     bool sneakAttack, bool knock) {
    static const uint32_t kSleepHash = ape::HashName("sleep"), kShrink = ape::HashName("shrink"),
                          kScare = ape::HashName("scare"), kConfusion = ape::HashName("confusion"),
                          kKnockStun = 0xb9334de1u;
    if (g.state == kSneakAttack || !(damage > 0) || g.invulnerable > 0 || g.counterImmune) return false;
    const Tuning* t = m_host.tuning;
    auto tuned = [&](const char* key, float def) { return t ? t->Float(key, def) : def; };
    if (kind == HitKind::Thrown && !(t ? t->Bool("AI.ThrownObjDamageEnable", true) : true)) return false;
    g.hit = true;
    g.reactType = reactType;
    g.hitByPlayer = fromPlayer;
    bool noAlert = false;
    if (g.state == kSleepHit || g.state == kSleep || g.shrink > 0) {
        noAlert = true;
        damage = 9999.9f;
    } else if (reactType == kSleepHash || reactType == kShrink) {
        noAlert = true;
    } else if (fromPlayer && kind != HitKind::Attacker && !g.alerted && m_host.player) {
        alert(g, m_host.player);
    }
    // (the generator's draw: bit 0 of its state picks the B reactions, [0x1d1] bit 7; an attacker's hit may set it)
    g.hitB = random(0, 1) < 0.5f;
    g.projectileHit = false;
    std::copy_n(from, 3, g.hitFrom);
    switch (kind) {
    case HitKind::Projectile:
        g.projectileHit = true;
        if (knock) g.knockStun = true;
        break;
    case HitKind::Attacker:
        if (sneakAttack) g.sneakHit = true;
        if (knock && !g.s.heavy) g.knockStun = true;
        break;
    case HitKind::Thrown:
        if (const float amount = tuned("AI.ThrownObjDamageAmount", 50.0f); amount >= 0) damage = amount;
        break;
    default:
        break;
    }
    if (reactType == kKnockStun) g.knockStun = true;
    if (reactType == kSleepHash) {
        if (g.state == kSleepHit || g.state == kSleep) g.stateTime = 0;
        else setState(g, kSleepHit);
        g.hit = false;
    } else if (reactType == kShrink) {
        const float shrinkTime = tuned("AI.ShrinkTime", 10.0f), interp = tuned("AI.ShrinkInterpTime", 0.5f);
        if (g.shrink > 0) {
            if (g.shrink < interp) g.shrink = shrinkTime - g.shrink;
            else if (g.shrink < shrinkTime - interp) g.shrink = shrinkTime - interp;
        } else {
            lifetime(g, "ShrinkStart");
            g.shrink = shrinkTime;
        }
        lamp(g, false);
        g.panic = g.shrink;
        g.hit = false;
    } else if (reactType == kScare) {
        g.hit = false;
        g.panic = tuned("AI.ScareTime", 5.0f);
    } else if (reactType == kConfusion) {
        g.confused = true;
        g.panic = tuned("AI.ConfuseTime", 5.0f);
        g.hit = false;
    } else {
        // (the entity's vf 0x160: the damage taken unless PlayerDamageOnly and not a player's; a player's hit makes
        // him the target and alerts an unaware guard unless it was a sneak attack's)
        if (!g.s.playerDamageOnly || fromPlayer) g.health -= damage;
        if (fromPlayer && !noAlert && m_host.player) {
            setTarget(g, m_host.player);
            // (the game's alert message only (FUN_00464fa8): the goals' "alert" score; [0x4c] bit 0 is left to the
            // damage frame)
            if (!g.sneakHit && !g.s.combatAlways) alertMessage(g);
        }
    }
    if (m_host.trace)
        m_host.trace("guard " + g.name + " hit: " + std::to_string(int(damage)) + " (health " + std::to_string(int(g.health)) + ")");
    return true;
}

// vf d8 (FUN_00035de0): a hit taken this frame ([0x131] bit 7); true when it changed the state. FailCapture (0xb) and
// the states nothing interrupts keep a hit for later; without one: the panic's timer ([0x6b]: scare / confusion /
// shrink) -> Panic (0x27), then a distress call heard
bool Actors::damage(Guard& g) {
    if (g.state == kFailCapture) return true;
    if (busy(g.state)) return false;
    Player* p = m_host.player;
    auto stunOrSleep = [](int s) { return s > 0x30 && s < 0x35; };   // (vf 98)
    if (!g.hit) {
        if (g.panic > 0 && g.state != kPanic) {
            const bool held = g.state > 0x28 && g.state < 0x3b && !stunOrSleep(g.state);
            if (!held && g.state != 0x23 && g.state != kJump) setState(g, kPanic);
        }
        // a distress call heard: unaware and able to get to the player -> alerted, the chase (FUN_00015aac)
        if (!g.distress) return false;
        if (g.state > 0x28 && g.state < 0x3b && !stunOrSleep(g.state)) return false;
        g.distress = false;
        if (g.alerted || busy(g.state) || !p || p->Dead()) return false;
        const bool reachable = CanReachPlayer(g.pos);
        if (debugOn()) {
            char t[128];
            std::snprintf(t, sizeof t, "can reach the player: %d (player on the graph %d)", int(reachable), int(m_playerNav.on));
            trace(g, t);
        }
        if (!reachable) return false;
        alert(g, p);
        setState(g, kChase);
        return true;
    }
    g.hit = false;
    g.invulnerable = 0.25f;
    // the hit's effects: HitImpactA, HitImpactFromPlayer (a player's: the pad's rumble), the fire's
    effect(g, "HitImpactA");
    if (g.hitByPlayer) effect(g, "HitImpactFromPlayer");
    static const uint32_t kFire = ape::HashName("Fire"), kElectric = ape::HashName("Electric");
    if (g.reactType == kFire) effect(g, g.s.heavy ? "HeavyFireDamage" : "LightFireDamage");
    // FUN_00015f90: he faces the hit (FUN_00031e58 keeps the direction away from the source; negated here), so the
    // clip's backward motion takes him away from it
    auto faceHit = [&]() {
        const float dx = g.hitFrom[0] - g.pos[0], dz = g.hitFrom[2] - g.pos[2];
        if (dx == 0 && dz == 0) return;
        g.yaw = std::atan2(dx, dz);
        g.faceDir[0] = std::sin(g.yaw), g.faceDir[2] = std::cos(g.yaw);
    };
    auto done = [&]() {
        g.sneakHit = false;
        return true;
    };
    if (g.reactType == kElectric) {
        // an electric hit: the distress call, DamageElectric (0x35; knocked out while in it: Falling)
        callForHelp(g);
        if (g.health > 0 || g.state != kDamageElectric) setState(g, kDamageElectric);
        else fall(g);
        return done();
    }
    if (g.health <= 0) {
        if (g.hitByPlayer) effect(g, "DeathImpactFromPlayer");
        faceHit();
        if (g.state == kHitReact) {
            setState(g, kDeath);
            if (hasClip(g, "DeathImpact")) play(g, "DeathImpact");
        } else {
            setState(g, g.s.heavy ? kDeath : kDeathHitReact);
        }
        return done();
    }
    if (g.state == kStunned && g.s.heavy) {
        setState(g, kGetUp);
        return done();
    }
    // asleep / stunned: alerted on the player
    if ((g.state == kSleep || g.state == kStunned) && p) {
        alert(g, p);
        setTarget(g, p);
    }
    if (g.alerted) {
        if (!g.s.heavy) {
            setState(g, kHitReact);
        } else {
            if (!g.turretKind) g.defaultState = kChase;
            // (a heavy hit again in his HitReactHeavy within CounterAttackRange counters: always after the first
            // repeat, else on half the generator's draws)
            const bool counter = g.state == kHitReactHeavy && g.targetDist < g.s.counterAttackRange &&
                                 (g.sameCount != 0 || random(0, 1) < 0.5f);
            if (counter) setState(g, kCounterAttack);
            else if (g.state == kHitReact) setState(g, kHitReact);
            else if (g.knockStun) setState(g, kStunned);
            else if (g.projectileHit && hasClip(g, "HitReactProjectile")) {
                // (the upper body's reaction over the state he is in (FUN_002775a8 on the Upperbody layer), and its
                // lifetime state)
                if (world::Entity* e = m_host.world ? m_host.world->Get(g.entity) : nullptr)
                    m_host.world->PlayLayer(*e, ape::HashName("Upperbody"), "HitReactProjectile", 1.0f, 0.25f, world::EndState::Authored);
                lifetime(g, "HitReactProjectile");
            } else setState(g, kHitReactHeavy);
        }
        faceHit();
        return done();
    }
    // unaware: a sneak attack's hit -> SneakHitReact (0x2b); else knocked down (-> Stunned after the landing): a
    // heavy's Knockdown (0x31), a light's HitReact (0x2a)
    if (!g.sneakHit) {
        g.knockStun = true;
        setState(g, g.s.heavy ? kStunned : kHitReact);
        if (!g.s.heavy) faceHit();
    } else {
        setState(g, kSneakHitReact);
        faceHit();
    }
    return done();
}

// (a fall with no jump link: Falling (32) from where he is, landing on the ground under him, then the state he had)
void Actors::fall(Guard& g) {
    std::copy(g.pos, g.pos + 3, g.jumpFrom);
    std::copy(g.pos, g.pos + 3, g.jumpTo);
    g.jumpYaw = g.yaw, g.jumpT = 0, g.fallSpeed = 0, g.jumping = true;
    g.jumpResume = g.defaultState;
    setState(g, kFalling);
}

// FUN_00016a40 takes the actor's extracted animation delta and submits the resulting velocity to physics.
// HitReact and DeathHitReact leave the launch when the proxy touches ground (FUN_00039670).
bool Actors::moveReaction(Guard& g, const world::Entity& e) {
    const world::AnimClip* clip = e.player.clip;
    const float time = e.player.time;
    if (!g.reactionMotion || !clip || time <= g.lastClipTime) return false;
    const auto start = clip->Motion(g.lastClipTime), end = clip->Motion(time);
    const float c = std::cos(g.yaw), s = std::sin(g.yaw);
    const float x = (end[0] - start[0]) * g.s.scale, z = (end[2] - start[2]) * g.s.scale;
    float dy = (end[1] - start[1]) * g.s.scale;
    // FUN_00016a40: the body's vertical velocity is the clip's, plus the AI's vf 128 (FUN_0003aa00: -10 m/s; -4 in
    // the parachute states 0x24 / 0x25, which don't come here) while that is not rising (vf b0, FUN_00738710: below
    // 1e-5); Havok's contacts stop it on the ground (MurrayFlashback's RatTrooperIGC04, put 3.8 m above the floor,
    // falls in its DeathHitReact: RPCS3 build/ref/dog0)
    // (none while RSetGravity 0 holds: vf 128 tests +0xb8 bit 0x4000 first)
    if (const float step = time - g.lastClipTime; !g.noGravity && dy < 1e-5f * step) dy -= 10.0f * step;
    float next[3]{g.pos[0] + c * x + s * z, g.pos[1] + dy, g.pos[2] - s * x + c * z};
    bool landed = false, ground = false;
    if (m_host.player && (x != 0 || z != 0 || dy != 0)) {
        // the delta goes to the guard's physics body (FUN_00016a40 sets its velocity; Havok stops it at the
        // walls and props it meets and slides it along them: the guards knocked into the dumpsters and walls)
        float moved[3]{g.pos[0], g.pos[1], g.pos[2]};
        if (m_host.player->MoveCharacterBody(e.def, g.yaw, moved, next[0] - g.pos[0], next[2] - g.pos[2], g.body)) {
            next[0] = moved[0], next[2] = moved[2];
        } else {
            const float height = 0.9f * g.s.scale;
            const float from[3]{g.pos[0], g.pos[1] + height, g.pos[2]};
            const float to[3]{next[0], next[1] + height, next[2]};
            float fraction;
            if (m_host.player->RayHit(from, to, &fraction, nullptr)) {
                for (int i = 0; i < 3; ++i) next[i] = g.pos[i] + (next[i] - g.pos[i]) * fraction;
            }
        }
        float floor;
        if (dy <= 0 && m_host.player->GroundAt(next[0], next[2], g.pos[1] + 0.25f, &floor) && next[1] <= floor) {
            // The prior proxy state must have been airborne. Use the physics contact margin to distinguish it
            // from the small height difference between two supported positions.
            const float clearance = m_host.tuning ? m_host.tuning->Float("EntityComp.Physics.KeepDistance", 0.02f) : 0.02f;
            landed = g.pos[1] > floor + clearance;
            ground = true;
            next[1] = floor;
        }
    }
    std::copy(next, next + 3, g.pos);
    g.yaw = wrapPi(g.yaw + end[3] - start[3]);
    g.faceDir[0] = std::sin(g.yaw);
    g.faceDir[2] = std::cos(g.yaw);
    if (debugOn() && m_host.trace && (x != 0 || z != 0 || dy != 0)) {
        char line[128];
        std::snprintf(line, sizeof line, "reaction %s at %.3f: %.3f %.3f %.3f", g.anim.c_str(), time, g.pos[0], g.pos[1], g.pos[2]);
        trace(g, line);
    }
    // (FUN_00039670's 0x2a: on the ground and either just landed (the body airborne the frame before, [0x4b] 2) or
    // longer than 0.7 s in the state: the landing; a knock that never leaves the ground ends there, not at the clip's end)
    if (g.state == kHitReact) return ground && (landed || g.stateTime > 0.7f);
    return landed && g.state == kDeathHitReact;
}

// FUN_000164d4: the target in sight (a line from the eye to his middle)
bool Actors::canSee(Guard& g) {
    if (!g.target) return false;
    float a[3];
    eye(g, a);
    const float* p = g.target->Position();
    const float b[3]{p[0], p[1] + 1.0f, p[2]};
    return lineClear(a, b);
}

// FUN_00033568: the attack token: the target in the camera's view and the AI manager's cooldown (AI.AttackFrequency)
// run out (without AttackControllerUseTimer: a quarter chance)
bool Actors::attackToken(Guard& g) {
    if (!g.target) return false;
    if (!g.s.attackUsesTimer) return random(0, 1) < 0.25f;
    if (m_host.onScreen && !m_host.onScreen(g.pos)) {
        if (debugOn()) trace(g, "token: off screen");
        return false;
    }
    if (m_attackCool > 0) return false;
    m_attackCool = m_host.tuning ? m_host.tuning->Float("AI.AttackFrequency", 1.0f) : 1.0f;
    return true;
}

// FUN_00034444: within max(RangedAttackRange, FarAttackRange) and, with AttackRequiresLOS, in sight
bool Actors::attackInReach(Guard& g) {
    if (!g.target) return false;
    const float reach = std::max(g.s.rangedA.range, g.s.farA.range);
    if (g.targetDist >= reach) return false;
    return !g.s.attackRequiresLOS || canSee(g);
}

// FUN_0002f9c0's slot block over FUN_000182c0: the eight points round where the player was last seen (the AI manager's
// +0x30) at the mean optimal range (else 5, 12 or 16 m); a point counts when the graph has a spot within max(r / 2, 3)
// of it, the guard has a clear line to the player, and (preferred) it is on screen; the nearest free one is his. None
// for 8 s in combat (not CombatAlways): the frustrated loss (18)
void Actors::updateSlots(Guard& g, float dt) {
    if (!g.target || !g.alerted || g.turretKind || g.target != m_host.player) return;
    const float r0 = (g.s.optimalMin + g.s.optimalMax) * 0.5f;
    auto evaluate = [&](int i, float r, float out[3], bool* screen) {
        const float a = float(i) * 0.25f * kPi;
        const float ideal[3]{m_lastSeen[0] + std::sin(a) * r, m_lastSeen[1], m_lastSeen[2] + std::cos(a) * r};
        const float lim = std::max(r * 0.5f, 3.0f);
        float on[3]{ideal[0], ideal[1], ideal[2]};
        if (m_host.nav && !m_host.nav->Empty() && !m_host.nav->Closest(ideal, on, lim, lim)) return false;
        if (std::fabs(on[1] - ideal[1]) >= lim || (on[0] - ideal[0]) * (on[0] - ideal[0]) + (on[2] - ideal[2]) * (on[2] - ideal[2]) >= lim * lim)
            return false;
        float e[3];
        eye(g, e);
        const float* tp = g.target->Position();
        if (!lineClear(e, tp)) return false;
        *screen = !m_host.onScreen || m_host.onScreen(on);
        std::copy(on, on + 3, out);
        return true;
    };
    if (g.slot >= 0 && m_slots[g.slot].owner == g.entity) {
        // (the held slot follows the last-seen point while it stays usable; no longer usable (the slot's +0x39 flag:
        // no graph spot or no clear line to the player) it is given back and the search below runs: none found, the
        // chase goes to where he was last seen (vf 38) and the frustration counts; RPCS3 mc2: RatTrooperM03 runs
        // toward the teleported player and loses him on the path (18), not at his old slot)
        float p[3];
        bool screen = false;
        if (evaluate(g.slot, r0, p, &screen)) {
            if (screen) std::copy(p, p + 3, m_slots[g.slot].pos);
            return;
        }
        m_slots[g.slot].owner = -1;
    }
    g.slot = -1;
    const float radii[4]{r0, 5, 12, 16};
    const bool tryR[4]{true, r0 > 10, r0 < 6, r0 < 12};
    for (int k = 0; k < 4 && g.slot < 0; ++k) {
        if (!tryR[k]) continue;
        float best = 31337.0f * 31337.0f;
        bool bestScreen = false;
        for (int i = 0; i < 8; ++i) {
            Slot& s = m_slots[i];
            if (s.owner >= 0 && s.owner != g.entity && find(s.owner) && !find(s.owner)->dead) continue;
            float p[3];
            bool screen = false;
            if (!evaluate(i, radii[k], p, &screen)) continue;
            if (!screen && g.slot >= 0 && bestScreen) continue;
            const float d = dist2(p, g.pos);
            if (d < best || (screen && !bestScreen)) best = d, g.slot = i, bestScreen = screen, std::copy(p, p + 3, s.pos);
        }
    }
    if (g.slot >= 0) {
        m_slots[g.slot].owner = g.entity;
        g.frustration = 0;
    } else if (g.navigating && !g.s.combatAlways && (g.frustration += dt) > 8.0f) {
        // (FUN_0002f9c0: counted only while on a path, [0x4c] bit 4)
        g.frustration = 0;
        loseTarget(g);
    }
}

// vf 118 (FUN_0003aa78): the perception
void Actors::perceive(Guard& g, float dt) {
    // (not in the states nothing interrupts, Stunned / asleep (vf 98: 0x31..0x34), 0x26 / Panic, FailCapture; nor
    // with Cheat.Undetectable)
    if (busy(g.state) || (g.state > 0x30 && g.state < 0x35) || g.state == 0x26 || g.state == kPanic || g.state == kFailCapture) return;
    if (m_host.tuning && m_host.tuning->Bool("Cheat.Undetectable", false)) return;
    Player* first = m_host.player;
    if (!first) return;
    Player& p = nearest(g, *first);
    if (p.Dead()) return;
    const float* pp = p.Position();
    // the target's distance / direction ([0x48], [0x44])
    {
        const float dx = pp[0] - g.pos[0], dy = pp[1] - g.pos[1], dz = pp[2] - g.pos[2];
        g.targetDist = std::max(1e-4f, std::sqrt(dx * dx + dy * dy + dz * dz));
        g.toTarget[0] = dx / g.targetDist, g.toTarget[1] = dy / g.targetDist, g.toTarget[2] = dz / g.targetDist;
    }
    if (g.s.combatAlways || g.turretKind) {
        setTarget(g, &p);
        if (g.alerted && canSee(g)) sighted(p);
        return;
    }
    const float dx = pp[0] - g.pos[0], dy = pp[1] - g.pos[1], dz = pp[2] - g.pos[2];
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (g.alerted) {
        // in combat: within VisionDistanceCombat, under FarAttackHeightMax, a clear line -> still his target
        if (d2 >= g.s.visionDistCombat * g.s.visionDistCombat || dy >= g.s.farA.hMax) return;
        float a[3];
        eye(g, a);
        const float b[3]{pp[0], pp[1] + 1.0f, pp[2]};
        if (lineClear(a, b)) {
            setTarget(g, &p);
            sighted(p);
        }
        return;
    }
    if (!g.s.awareness) {
        if (debugOn() && d2 < 100) trace(g, "no Awareness");
        return;
    }
    const float reach = std::max(g.s.rangedA.range, g.s.farA.range);
    if (reach > 0 && d2 > reach * reach) return;
    // a costume the guards take for one of theirs (the samurai armor): FUN_00129894 -> ReactToCostume
    if (p.Samurai()) {
        if ((g.costumeTimer -= dt) <= 0 && hasClip(g, "ReactToCostume") && d2 < 144.0f && g.state != kIdleAnim) {
            g.costumeTimer = 3;
            g.idleAnim = "ReactToCostume";
            setState(g, kIdleAnim);
        }
        return;
    }
    bool seen = false;
    // (the target point: the player's vf 50, his rigid body's centre: the feet + 0.85, SLY4_COMMON "RPCS3 player
    // addresses"; with it RPCS3's M01 at 0.45 sees Murray at 0.40 and M012 on his ledge does not see him below, mc3)
    const float target[3]{pp[0], pp[1] + 0.85f, pp[2]};
    float e[3], ez[3]{std::sin(g.yaw), 0, std::cos(g.yaw)};
    eye(g, e);
    eyeAxis(g, ez);
    const auto blocked = m_visionBlock.find(&p);
    if (blocked != m_visionBlock.end() && blocked->second > 0) {
        if (debugOn() && d2 < 100) trace(g, "vision blocked (crawling)");
    } else if (!g.s.heavy) {
        // FUN_000167f0: the vision cone from the VisionAttachBone: the height (relative to his base, or of the point
        // a metre from the target toward the eye), the distance across from the eye to that point, the angle between
        // the eye bone's z axis and the way to the target (FUN_00016680: acos) within half the VisionFOVAngle; then a
        // clear line (FUN_000138b0)
        float dx = target[0] - e[0], dy = target[1] - e[1], dz = target[2] - e[2];
        const float l = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (l > 1e-5f) dx /= l, dy /= l, dz /= l;
        const float h = g.s.visionRelativeToBase ? target[1] - g.pos[1] : target[1] - dy - e[1];
        if (h >= g.s.visionHMin && h <= g.s.visionHMax) {
            const float fx = target[0] - dx - e[0], fz = target[2] - dz - e[2];
            if (fx * fx + fz * fz < g.s.visionDist * g.s.visionDist) {
                const float c = std::clamp(ez[0] * dx + ez[1] * dy + ez[2] * dz, -1.0f, 1.0f);
                if (std::acos(c) < g.s.visionFov * kDeg * 0.5f) {
                    seen = lineClear(e, target);
                    if (!seen && debugOn() && m_host.player)
                        trace(g, ("in the cone, the line blocked by " + m_host.player->RayBody(e, target)).c_str());
                } else if (debugOn() && fx * fx + fz * fz < 25) {
                    char t[96];
                    std::snprintf(t, sizeof t, "out of the cone: %.0f deg (eye z %.2f %.2f %.2f)", std::acos(c) / kDeg, ez[0], ez[1], ez[2]);
                    trace(g, t);
                }
            }
        }
    } else {
        // the heavy's flashlight (FUN_0003aa78's heavy branch): his projector's light record (+0x10 its place, +0x58 its
        // width): the target within width / 2 of the point LightCylinderHeight below the light, and no higher than the
        // light, then a clear line from the eye; no projector: no light
        // (the target point is the player's vf 50; [0x131] bit 6, set at the setup (FUN_00011d08) and never cleared,
        // makes the cylinder's test across only)
        float lp[3], width = 0;
        if (m_host.projector && m_host.projector(g.entity, lp, &width)) {
            const float H = g.s.lightHeight, r = width * 0.5f;
            const float dyl = target[1] - (lp[1] - H), fx = target[0] - lp[0], fz = target[2] - lp[2];
            if (dyl >= 0 && dyl <= H && fx * fx + fz * fz < r * r) seen = lineClear(e, target);
            if (debugOn() && fx * fx + fz * fz < 100) {
                char t[200];
                std::snprintf(t, sizeof t, "light at %.2f %.2f %.2f width %.2f height %.2f: target across %.2f, %.2f above the bottom -> %d", lp[0], lp[1], lp[2], width,
                              H, std::sqrt(fx * fx + fz * fz), dyl, int(seen));
                trace(g, t);
            }
        } else if (debugOn() && dist2(g.pos, pp) < 100) {
            trace(g, "no projector");
        }
    }
    // the too-close cylinder: no line needed
    // (from the target point, across only as the light's)
    if (!seen) {
        const float hy = target[1] - g.pos[1];
        if (hy >= 0 && hy <= g.s.tooCloseHeight && dx * dx + dz * dz < g.s.tooCloseRadius * g.s.tooCloseRadius) seen = true;
    }
    if (!seen) return;
    // (the lifetime's state 0x68b70100, then the alert)
    lifetime(g, "#68b70100");
    alert(g, &p);
    sighted(p);
    if (g.state != 0x1f) setState(g, kVisualDetection);
}

// the player a guard watches: the player (no other players: always), else the nearest one; an alerted guard keeps his
Player& Actors::nearest(Guard& g, Player& first) {
    if (m_host.others.empty()) return first;
    auto valid = [&](Player* q) { return q == &first || std::find(m_host.others.begin(), m_host.others.end(), q) != m_host.others.end(); };
    if (g.alerted && g.target && valid(g.target)) return *g.target;
    Player* best = &first;
    float bestD = 1e30f;
    auto consider = [&](Player* q) {
        if (q->Dead()) return;
        const float d = dist2(q->Position(), g.pos);
        if (d < bestD) bestD = d, best = q;   // (the earlier player on a tie, as the original's slots)
    };
    consider(&first);
    for (Player* q : m_host.others) consider(q);
    return *best;
}

// the entity's matrix: his place and facing, scaled by FUN_000d7904: the setting's Scale (the setup, FUN_0002ee28),
// while shrunk ([0x6a], FUN_0002f9c0) x (1 - t) + t x AI.ShrinkScale, t easing in and out over AI.ShrinkInterpTime
world::Mat4 Actors::placement(const Guard& g) const {
    world::Mat4 m = world::Translate({g.pos[0], g.pos[1], g.pos[2]}) * world::RotateY(g.yaw);
    float k = g.s.scale;
    if (g.shrink > 0) {
        const Tuning* tu = m_host.tuning;
        const float total = tu ? tu->Float("AI.ShrinkTime", 10.0f) : 10.0f, interp = tu ? tu->Float("AI.ShrinkInterpTime", 0.5f) : 0.5f;
        const float small = tu ? tu->Float("AI.ShrinkScale", 0.25f) : 0.25f;
        float t = 1;
        if (interp > 0 && g.shrink < interp) t = g.shrink / interp;
        else if (interp > 0 && total - g.shrink < interp) t = (total - g.shrink) / interp;
        k *= (1 - t) + t * small;
    }
    if (k != 1)
        for (int c = 0; c < 3; ++c)
            for (int r = 0; r < 3; ++r) m.at(r, c) *= k;
    return m;
}

// vf 18: the base's movement: turn at the clip's rate toward the way ([0x30]: toward the next point while moving), and
// the clip's speed along the facing while moving (on the graph / the collision's ground)
void Actors::move(Guard& g, float dt) {
    world::World& w = *m_host.world;
    if (g.jumping) {
        g.jumpT += dt;
        world::Entity* e = w.Get(g.entity);
        const float prevY = g.pos[1];
        if (g.state == kJump && e && e->player.clip) {
            // the clip's root motion from its start, scaled per axis, in the take-off's facing
            const auto m = e->player.clip->Motion(e->player.time);
            const float lx = m[0] * g.jumpScale[0], ly = m[1] * g.jumpScale[1], lz = m[2] * g.jumpScale[2];
            const float c = std::cos(g.jumpYaw), sn = std::sin(g.jumpYaw);
            const float nx = g.jumpFrom[0] + c * lx + sn * lz, nz = g.jumpFrom[2] - sn * lx + c * lz;
            g.fallSpeed = dt > 0 ? (g.jumpFrom[1] + ly - g.pos[1]) / dt : 0;
            g.pos[0] = nx, g.pos[1] = g.jumpFrom[1] + ly, g.pos[2] = nz;
        } else {
            // Falling (32): under gravity (Havok.Default.Gravity) from where the clip left it
            const float grav = m_host.tuning ? m_host.tuning->Float("Havok.Default.Gravity", 9.8f) : 9.8f;
            g.fallSpeed -= std::fabs(grav) * dt;
            g.pos[1] += g.fallSpeed * dt;
        }
        // the ground's contact on the way down: the landing
        float ground = 0;
        const bool down = g.pos[1] < prevY - 1e-4f;
        if (down && m_host.player && m_host.player->GroundAt(g.pos[0], g.pos[2], prevY + 0.25f, &ground) && g.pos[1] <= ground + 0.02f) {
            g.pos[1] = ground;
            g.jumping = false;
            if (g.state == kJump || g.state == kFalling) setState(g, kLand);
        } else if (g.jumpT > 6.0f || g.pos[1] < g.jumpTo[1] - 30.0f) {
            // (no ground under him: put him on the link's landing, as the original's out-of-world recovery would)
            std::copy(g.jumpTo, g.jumpTo + 3, g.pos);
            g.jumping = false;
            if (g.state == kJump || g.state == kFalling) setState(g, kLand);
        }
        g.yaw = g.jumpYaw;
        if (e) w.SetTransform(*e, placement(g));
        return;
    }
    // (a jump link's take-off reached: the jump, then the state it left)
    if (float land[3]; g.moving && g.navigating && g.state >= 0 && !IsScriptedPath(g.entity) && g.path.TakeOff(g.pos, land)) {
        g.jumpResume = g.state;
        std::copy(land, land + 3, g.jumpTo);
        setState(g, kJump);
        return;
    }
    if (g.turnScale >= 0) {
        // (the scripted Turn, vf a4: the clip's root rotation x |Value| / 120 in place)
        if (world::Entity* e = w.Get(g.entity); e && e->player.clip) {
            const float t = e->player.time;
            if (t > g.turnClipTime) {
                const auto a = e->player.clip->Motion(g.turnClipTime), b = e->player.clip->Motion(t);
                g.yaw = wrapPi(g.yaw + (b[3] - a[3]) * g.turnScale);
            }
            g.turnClipTime = t;
        }
        g.faceDir[0] = std::sin(g.yaw), g.faceDir[2] = std::cos(g.yaw);
        if (world::Entity* e = w.Get(g.entity)) w.SetTransform(*e, placement(g));
        return;
    }
    if (g.moving) {
        const float dx = g.move[0] - g.pos[0], dz = g.move[2] - g.pos[2];
        const float l = std::hypot(dx, dz);
        if (l > 1e-3f) g.faceDir[0] = dx / l, g.faceDir[2] = dz / l;
    } else if (g.target && (g.alerted && (g.state == kAttack || g.state == kTurretAttack || g.state == kCombatWait || g.state == kCombatIdle ||
                                          g.state == kTurret || g.state == kVisualDetection || g.state == kBackpedal))) {
        g.faceDir[0] = g.toTarget[0], g.faceDir[2] = g.toTarget[2];
    }
    const float want = std::atan2(g.faceDir[0], g.faceDir[2]);
    const float step = g.turnRate * kDeg * dt;
    g.yaw = wrapPi(g.yaw + std::clamp(wrapPi(want - g.yaw), -step, step));
    if (g.moving && g.speed > 0 && !arrived(g)) {
        float speed = g.speed;
        const float rem = std::hypot(g.move[0] - g.pos[0], g.move[2] - g.pos[2]);
        float nx = g.pos[0] + std::sin(g.yaw) * speed * dt, nz = g.pos[2] + std::cos(g.yaw) * speed * dt;
        if (rem < speed * dt) nx = g.move[0], nz = g.move[2];
        float ground = g.pos[1];
        bool ok = false;
        const float np[3]{nx, g.pos[1], nz};
        if (g.navigating) {
            float on[3];
            if (m_host.nav->Closest(np, on, 0.75f)) {
                ok = true;
                ground = on[1];
                // (the collision's ground under the graph's height: the graph floats up to the step height)
                float gy;
                if (m_host.player && m_host.player->GroundAt(on[0], on[2], on[1] + 1.0f, &gy) && std::fabs(gy - on[1]) < 1.0f) ground = gy;
                nx = on[0], nz = on[2];
            }
        }
        if (!ok && m_host.player && m_host.player->GroundAt(nx, nz, g.pos[1] + 1.0f, &ground) && ground - g.pos[1] < 0.6f && g.pos[1] - ground < 1.0f)
            ok = true;
        if (ok) g.pos[0] = nx, g.pos[2] = nz, g.pos[1] = ground;
    }
    if (world::Entity* e = w.Get(g.entity)) w.SetTransform(*e, placement(g));
}

// ---------------------------------------------------------------- the frame
void Actors::AnimEvent(int entity, const ape::XmbNode& event) {
    static const uint32_t kStart = ape::HashName("RStartMeleeAttack"), kEnd = ape::HashName("REndMeleeAttack"),
                          kFire = ape::HashName("RFireProjectile"), kRate = ape::HashName("RSetMaxRotationRate"),
                          kAlert = ape::HashName("RCreateSoundAlert"), kGravity = ape::HashName("RSetGravity");
    static const uint32_t kSend = ape::HashName("RSendEvent"), kAttach = ape::HashName("SneakAttackAttach");
    Guard* g = find(entity);
    if (Guard* sp = g ? nullptr : findScripted(entity)) {
        // a ScriptedPath AI's clips: the turn rate (El Jefe's Walk: RSetMaxRotationRate 120)
        for (ape::XmbNode a = event.FirstChild(kRate); a; a = a.NextSibling(kRate)) a.GetFloat(ape::HashName("Value"), &sp->turnRate, sp->turnRate);
        return;
    }
    for (ape::XmbNode a = event.FirstChild(); a; a = a.NextSibling()) {
        const uint32_t k = a.NameHash();
        if (k == kSend) {
            const char* name = a.GetString("EventName");
            if (!name || !*name) continue;
            if (g) {
                // a guard's clip's event to himself (SneakSyncReact's "Kill" at 18%): the AI's message handler
                Message(entity, name);
                continue;
            }
            // the player's Sneak_Attack_Slam at 38%: SneakAttackAttach (FUN_001289b4, in state 4 with a light
            // target): the guard's SneakSyncReact (FUN_0001cca8), his body off (FUN_00260c14), hung on the Crook
            // (FUN_000d15c0)
            if (ape::HashName(name) != kAttach) continue;
            for (TakedownRun& r : m_takedowns) {
                if (!r.player || r.player->EntityId() != entity || r.sub != 1 || r.attached) continue;
                Guard* t = find(r.guard);
                if (!t || t->s.heavy) continue;
                play(*t, "SneakSyncReact");
                setBody(*t, false);
                attachToCrook(r, *t);
            }
            continue;
        }
        if (k == kAlert) {
            // RCreateSoundAlert Type= Normal / Footsteps / Bottle (FUN_0001b4a0's 0 / 1 / 2) at the entity
            const world::Entity* e = m_host.world ? m_host.world->Get(entity) : nullptr;
            if (!e || (g && !g->dead)) continue;
            const char* t = a.GetString("Type");
            const int type = t && ape::HashName(t) == ape::HashName("Footsteps") ? 1 : t && ape::HashName(t) == ape::HashName("Bottle") ? 2 : 0;
            const float at[3]{e->world.at(0, 3), e->world.at(1, 3), e->world.at(2, 3)};
            SoundAlert(at, type);
            continue;
        }
        if (!g || g->dead) continue;
        if (k == kRate) {
            a.GetFloat(ape::HashName("Value"), &g->turnRate, g->turnRate);
        } else if (k == kGravity) {
            // RSetGravity (FUN_003957dc): Value 0 sets the entity's +0xb8 bit 0x4000 (no gravity: vf 128 FUN_0003aa00
            // gives 0), else clears it; the next state clears it too (FUN_000149e0). HitReact's clip has it at 0%:
            // the knock flies on the clip's own motion (RPCS3 mr1: 7.4 m in 0.53 s)
            float v = 1;
            a.GetFloat(ape::HashName("Value"), &v, 1);
            g->noGravity = v == 0;
        } else if (k == kStart) {
            // (FUN_0077a0bc's fields: AttachBoneName, Radius, Damage, Impulse, X/Y/ZOffset, HitScript, ReactType)
            Guard::Melee m;
            a.GetFloat(ape::HashName("Damage"), &m.damage, 10);
            a.GetFloat(ape::HashName("Radius"), &m.radius, 1);
            a.GetFloat(ape::HashName("XOffset"), &m.off[0], 0);
            a.GetFloat(ape::HashName("YOffset"), &m.off[1], 0);
            a.GetFloat(ape::HashName("ZOffset"), &m.off[2], 0);
            const char* b = a.GetString("AttachBoneName");
            m.bone = b ? b : "";
            // (the react type picks the player's reaction: poison -> <Actor>_ReactPoison, Damage_Poison's cough)
            if (const char* r = a.GetString("ReactType"); r && *r) {
                switch (ape::HashName(r)) {
                case ape::HashName("poison"): m.type = Player::DamageType::Poison; break;
                case ape::HashName("fire"): m.type = Player::DamageType::Fire; break;
                case ape::HashName("electric"): m.type = Player::DamageType::Electric; break;
                case ape::HashName("ice"): m.type = Player::DamageType::Ice; break;
                default: break;
                }
            }
            if (debugOn()) {
                float c[3]{}, o[3]{};
                const float zero[3]{};
                boneMatrixPoint(g->entity, m.bone, m.off, c);
                boneMatrixPoint(g->entity, m.bone, zero, o);
                char t[200];
                std::snprintf(t, sizeof t, "melee sphere %s +(%.2f %.2f %.2f) r %.2f damage %.1f type %d at %.2f %.2f %.2f (bone at %.2f %.2f %.2f, yaw %.0f)",
                              m.bone.c_str(), m.off[0], m.off[1], m.off[2], m.radius, m.damage, int(m.type), c[0], c[1], c[2], o[0], o[1], o[2], g->yaw / kDeg);
                trace(*g, t);
            }
            // (FUN_0039724c: a record only for the AI's current target ([[entity+0xf4]+0x100]) while it is alive
            // (+0xc0 bit 1, +0xac bit 18); FUN_0001b8c0 stores the centre now)
            m.target = g->target;
            if (!m.target || m.target->Dead()) continue;
            meleeCentre(*g, m, m.centre);
            if (g->melees.size() < 16) g->melees.push_back(std::move(m));
        } else if (k == kEnd) {
            const char* b = a.GetString("AttachBoneName");
            if (!b || !*b) {
                g->melees.clear();
            } else {
                const uint32_t hb = ape::HashName(b);
                std::erase_if(g->melees, [&](const Guard::Melee& m) { return ape::HashName(m.bone) == hb; });
            }
        } else if (k == kFire && m_host.world) {
            // RFireProjectile ProjDefName at AttachBoneName toward the target: the <projectile>'s SpawnSpeed,
            // GravityScalar, LifetimeMax, ImpactDamage
            const char* def = a.GetString("ProjDefName");
            if (!def || !*def) continue;
            const world::EntityDef* d = m_host.world->Def(def);
            float from[3];
            const char* b = a.GetString("AttachBoneName");
            if (!bone(entity, b ? b : "", from)) from[0] = g->pos[0], from[1] = g->pos[1] + 1.2f, from[2] = g->pos[2];
            float to[3]{g->pos[0] + std::sin(g->yaw) * 10, from[1], g->pos[2] + std::cos(g->yaw) * 10};
            if (g->target) to[0] = g->target->Position()[0], to[1] = g->target->Position()[1] + 1.0f, to[2] = g->target->Position()[2];
            Projectile pr;
            float speed = 15;
            if (d && d->node) {
                d->node.GetFloat(ape::HashName("SpawnSpeed"), &speed, 15);
                d->node.GetFloat(ape::HashName("LifetimeMax"), &pr.life, 1);
                d->node.GetFloat(ape::HashName("ImpactDamage"), &pr.damage, 8);
                float gs = 0;
                d->node.GetFloat(ape::HashName("GravityScalar"), &gs, 0);
                pr.gravity = gs * 9.8f;
            }
            float dir[3]{to[0] - from[0], to[1] - from[1], to[2] - from[2]};
            const float l = std::max(1e-4f, std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]));
            for (int i = 0; i < 3; ++i) pr.pos[i] = from[i], pr.vel[i] = dir[i] / l * speed;
            if (world::Entity* pe = m_host.world->Spawn(def, world::Translate({from[0], from[1], from[2]}))) pr.entity = pe->id;
            m_projectiles.push_back(pr);
        }
    }
}

// the AudioAlert message (FUN_00031008's 0x795bcf46 / 0x39ee3e3a): every aware guard with an AudioAlertRadius within the
// alert's range (FUN_0048f92c: Normal 15 m, Footsteps AI.AudioAlertRangeFootsteps, Bottle AI.AudioAlertRangeBottle) and
// its height range looks (7: AudioDetection) or goes to look (8). FUN_0048f92c only queues the message (DAT_010ba134,
// at most 0x80); it reaches the guards after this frame's guard updates (deliverAlert from Update)
void Actors::SoundAlert(const float at[3], int type, bool always) {
    if (m_alerts.size() >= 0x80) return;
    m_alerts.push_back({{at[0], at[1], at[2]}, type, always});
}

void Actors::deliverAlert(const QueuedAlert& a) {
    const float* at = a.at;
    const int type = a.type;
    const bool always = a.always;
    float range = 15;
    if (type == 1) range = m_host.tuning ? m_host.tuning->Float("AI.AudioAlertRangeFootsteps", 7.5f) : 7.5f;
    else if (type == 2) range = m_host.tuning ? m_host.tuning->Float("AI.AudioAlertRangeBottle", 15.0f) : 15.0f;
    for (Guard& g : m_scripted)   // (the same message to the ScriptedPath AIs in its range)
        if (dist2(at, g.pos) <= range * range) spSoundAlert(g, at, always);
    for (Guard& g : m_guards) {
        if (g.dead || !g.s.awareness || g.s.audioRadius <= 0 || g.state == kFailCapture) continue;
        if (dist2(at, g.pos) > range * range) continue;
        const float dy = at[1] - g.pos[1];
        if (!always && (dy <= g.s.audioHMin || dy >= g.s.audioHMax)) continue;
        std::copy(at, at + 3, g.noise);
        g.searchCount = 0;
        if (busy(g.state) || g.alerted) continue;
        g.defaultState = kInvestigate;
        if (g.state == 0x1f) continue;
        // 0x29..0x3a (the hit reactions, stunned, asleep, death): nothing (FUN_00031008 tests vf 98 (FUN_00032770:
        // 0x31..0x34) twice there, returning either way); stunned / asleep elsewhere: nothing
        if (g.state > 0x28 && g.state < 0x3b) continue;
        // vf 5c (FUN_00032a30): already looking (7..10): AudioDetection stays; Investigate / Search / LostTrail go
        // to look again (FUN_00030ce0, 8); otherwise AudioDetection (7)
        if (g.state >= kAudioDetection && g.state <= kLostTrail) {
            if (g.state == kAudioDetection) continue;
            if (debugOn()) trace(g, "hears a sound again");
            searchPoint(g);
            setState(g, kInvestigate);
            continue;
        }
        if (debugOn()) trace(g, "hears a sound");
        setState(g, kAudioDetection);
    }
}

void Actors::Update(float dt, bool control) {
    if (!m_host.world) return;
    // FUN_00268300 uses the outgoing entry visual's transform, or the guard's
    // transform when the entry has no visual.
    for (PendingLoot& l : m_pendingLoot) {
        if ((l.wait -= dt) > 0) continue;
        Guard* g = find(l.guard);
        if (!g) continue;
        const world::Entity* parent = m_host.world->Get(l.guard);
        if (!parent) continue;
        const size_t item = l.pocket * 2 + 1;
        const world::Entity* visual = item < g->pocketVisuals.size() ? m_host.world->Get(g->pocketVisuals[item].entity) : nullptr;
        const world::Mat4 at = visual ? visual->world : parent->world;
        syncInventoryVisuals(*g);
        if (l.count > 0 && m_host.drop) m_host.drop(l.def, l.count, at, l.who, g->entity, l.clipRest);
    }
    std::erase_if(m_pendingLoot, [](const PendingLoot& l) { return l.wait <= 0; });
    updateArmPicks(dt);
    if (!m_host.player) return;
    world::World& w = *m_host.world;
    Player& sly = *m_host.player;
    // the AI manager's vision block (FUN_00019af0, +0x28): counted down every frame and set to 1 s while the
    // player is crawling (machine 0 on the ground, machine 1 in state 10: the ground state's Crawl entry, ability
    // 0x2a); FUN_0003aa78 skips the cone and the light while it is up (the too-close cylinder still sees him). The
    // original watches player 1 only; each player has his own here (split screen)
    for (auto& [who, t] : m_visionBlock) t -= dt;
    {
        auto block = [&](const Player* q) { if (q && q->State() == Player::Mode::Crawl) m_visionBlock[q] = 1.0f; };
        block(&sly);
        for (const Player* q : m_host.others) block(q);
    }
    updateBombs(dt);
    // (game/carry.cpp) Murray's carry states, the thrown items, the barrel dispensers
    updateCarry(dt);
    updateFlying(dt);
    updateDispensers(dt);
    // the guards' projectiles: fly, hit the player (ImpactDamage) or the world, run out
    for (size_t i = 0; i < m_projectiles.size();) {
        Projectile& pr = m_projectiles[i];
        pr.vel[1] -= pr.gravity * dt;
        const float from[3]{pr.pos[0], pr.pos[1], pr.pos[2]};
        for (int k = 0; k < 3; ++k) pr.pos[k] += pr.vel[k] * dt;
        bool done = (pr.life -= dt) <= 0;
        auto hitPlayer = [&](Player& q) {
            const float* qp = q.Position();
            const float c[3]{qp[0], qp[1] + 0.9f, qp[2]};
            if (!done && !q.Dead() && dist2(c, pr.pos) < 0.8f * 0.8f) q.Damage(pr.damage, from), done = true;
        };
        hitPlayer(sly);
        for (Player* q : m_host.others) hitPlayer(*q);
        if (!done && sly.Blocked(from, pr.pos)) done = true;
        if (world::Entity* e = w.Get(pr.entity)) w.SetTransform(*e, world::Translate({pr.pos[0], pr.pos[1], pr.pos[2]}));
        if (done) {
            if (w.Get(pr.entity)) w.Remove(pr.entity);
            m_projectiles.erase(m_projectiles.begin() + long(i));
            continue;
        }
        ++i;
    }
    // the AI manager: the attack token's cooldown, the time since a guard saw the player
    trackPlayerNav(dt);
    m_attackCool = std::max(0.0f, m_attackCool - dt);
    m_chaseVO -= dt;
    m_seenThisFrame = false;
    for (size_t i = 0; i < m_guards.size();) {
        Guard& g = m_guards[i];
        world::Entity* e = w.Get(g.entity);
        if (!e) {
            releaseSlot(g);
            removeBody(g);
            m_guards.erase(m_guards.begin() + long(i));
            continue;
        }
        if (g.killed) {
            // (DamageElectric's knockout: Death_Poof_A and the entity gone at once, FUN_00030a70)
            releaseSlot(g);
            removeBody(g);
            w.Remove(g.entity);
            m_guards.erase(m_guards.begin() + long(i));
            continue;
        }
        if (g.state == kDead) {
            // (knocked out: the clip held, then the entity gone, FUN_00030ad0's vf 30)
            if ((g.deadTime += dt) > 2.0f) {
                removeBody(g);
                w.Remove(g.entity);
                m_guards.erase(m_guards.begin() + long(i));
                continue;
            }
            ++i;
            continue;
        }
        g.invulnerable = std::max(0.0f, g.invulnerable - dt);
        g.interactTime += dt;
        // (the shrink's timer, FUN_0002f9c0: over -> the lamp on; crossing AI.ShrinkInterpTime -> ShrinkEnd)
        if (g.shrink > 0) {
            const float interp = m_host.tuning ? m_host.tuning->Float("AI.ShrinkInterpTime", 0.5f) : 0.5f;
            const float before = g.shrink;
            g.shrink -= dt;
            if (g.shrink <= 0) {
                g.shrink = 0;
                lamp(g, true);
            } else if (g.shrink < interp && interp <= before) {
                lifetime(g, "ShrinkEnd");
            }
        }
        // (held by a takedown, his matrix is the player's to set, FUN_0013d618)
        if ((g.heldBy < 0 && moveReaction(g, *e)) || e->player.done) g.clipDone = true;
        if (g.clipLoops && e->player.time + 1e-4f < g.lastClipTime) g.clipDone = true;   // (a loop's end)
        g.lastClipTime = e->player.time;
        // FUN_0002f9c0: the combat slot, then the base frame (FUN_00012e70): damage, a finished state, the state's
        // frame, the movement, the perception
        if (control) updateSlots(g, dt);
        if (!damage(g) && (g.stateDone || g.clipDone || (g.moving && arrived(g)))) {
            g.clipDone = false;
            stateDone(g);
        }
        updateState(g, dt);
        if (g.heldBy < 0) move(g, dt);
        // his body keyframed to his matrix (FUN_00261fe0's proxy on the enemy layer; off while held / dead)
        if (g.bodyOn && !g.dead) placeBody(g, &e->world);
        // FUN_0021c8b8: a TriggerDeath his body enters sends the AI (its vf 78 allowing it) its vf a4 state:
        // water -> the splash and DeathDrown at the surface, any other DeathType -> DeathFalling
        if (g.bodyOn && !g.dead && m_host.deathTrigger) {
            const int kind = m_host.deathTrigger(g.body);
            if (kind == 1 || (kind == 2 && g.state != kDeathFalling)) {
                if (m_host.trace) m_host.trace("guard " + g.name + (kind == 1 ? " drowned" : " fell to his death"));
                ScriptState(g.entity, kind == 1 ? "DeathDrown" : "DeathFalling");
                if (g.state == kDead) {
                    ++i;
                    continue;
                }
            }
        }
        if (static const bool eyes = std::getenv("SLY4_GUARD_EYE") != nullptr; eyes && i == 0 && m_host.trace) {
            // (developers: the VisionAttachBone's axes against the facing)
            if (e->skeleton)
                for (size_t b = 0; b < e->skeleton->bones.size() && b < e->model.size(); ++b)
                    if (ape::HashName(e->skeleton->bones[b]) == ape::HashName(g.s.visionBone)) {
                        const world::Mat4 m = e->world * e->model[b];
                        char line[256];
                        std::snprintf(line, sizeof line, "eye %s yaw %.0f x(%.2f %.2f %.2f) y(%.2f %.2f %.2f) z(%.2f %.2f %.2f)", g.name.c_str(), g.yaw / kDeg,
                                      m.at(0, 0), m.at(1, 0), m.at(2, 0), m.at(0, 1), m.at(1, 1), m.at(2, 1), m.at(0, 2), m.at(1, 2), m.at(2, 2));
                        m_host.trace(line);
                    }
        }
        if (control && g.heldBy < 0) perceive(g, dt);
        // the clip's melee attacks (RStartMeleeAttack .. REndMeleeAttack, FUN_000193c0): each sphere at its bone's
        // matrix times its offset; a player's body centre within Radius + 0.5 takes its Damage (with its ReactType)
        // FUN_000193c0: each record's centre swept from last frame's (FUN_00019248: the closest point of that segment
        // to the target's vf 50 point, its position + (0, Size.y, 0)) against the target's physics box (FUN_0026a42c):
        // |dy| under Size.y / 2 + Radius and the flat distance under Size.x + Radius. A hit the target can't take now
        // (vf 144) keeps the record; one taken (vf 150) removes it. A target no longer alive drops it.
        for (size_t mi = 0; mi < g.melees.size();) {
            Guard::Melee& m = g.melees[mi];
            Player* q = m.target;
            if (!q || q->Dead()) {
                g.melees.erase(g.melees.begin() + mi);
                continue;
            }
            float old[3]{m.centre[0], m.centre[1], m.centre[2]};
            meleeCentre(g, m, m.centre);
            const float* qp = q->Position();
            const float aim[3]{qp[0], qp[1] + q->HitHeight(), qp[2]};
            float near[3]{m.centre[0], m.centre[1], m.centre[2]};
            float dir[3]{old[0] - m.centre[0], old[1] - m.centre[1], old[2] - m.centre[2]};
            if (const float len = std::sqrt(dot(dir, dir)); len >= 1e-5f) {
                for (float& v : dir) v /= len;
                const float fromNew[3]{aim[0] - m.centre[0], aim[1] - m.centre[1], aim[2] - m.centre[2]};
                if (dot(dir, fromNew) > 0) {
                    const float fromOld[3]{aim[0] - old[0], aim[1] - old[1], aim[2] - old[2]};
                    const float t = dot(dir, fromOld);
                    for (int k = 0; k < 3; ++k) near[k] = t >= 0 ? old[k] : old[k] + dir[k] * t;
                }
            }
            const bphys::Vec3 size = q->HitSize();
            const float dx = aim[0] - near[0], dy = aim[1] - near[1], dz = aim[2] - near[2];
            const float flat = size.x + m.radius;
            if (std::fabs(dy) >= size.y * 0.5f + m.radius || dx * dx + dz * dz >= flat * flat) {
                ++mi;
                continue;
            }
            if (!q->Damage(m.damage, g.pos, m.type)) {
                ++mi;
                continue;
            }
            // the character's damage (FUN_00125a80) tells an AI attacker (vf c0, FUN_000339a0): a draw
            // of the game's generator under the setting's TauntRate sets [0x1d0] bit 6, his Taunt when the
            // attack ends (FUN_00034598)
            if (m_host.unit && m_host.unit() < g.s.tauntRate) g.taunt = true;
            if (m_host.trace) {
                char t[160];
                std::snprintf(t, sizeof t, "hits a player: %.1f at %s (type %d, health %.1f, dy %.2f flat %.2f)", m.damage,
                              m.bone.c_str(), int(m.type), q->Health(), dy, std::sqrt(dx * dx + dz * dz));
                trace(g, t);
            }
            g.melees.erase(g.melees.begin() + mi);
        }
        ++i;
    }
    // the manager's +0x2c: the time since a guard saw the player; under 1 s the last-seen point (+0x30) still follows
    // him (FUN_00019af0)
    m_lostTime = m_seenThisFrame ? 0.0f : m_lostTime + dt;
    if (m_lostTime < 1.0f && m_host.player) std::copy(m_host.player->Position(), m_host.player->Position() + 3, m_lastSeen);
    for (Player* q : m_host.others) {
        Sighting& o = m_sightOther[q];
        o.lost = o.seen ? 0.0f : o.lost + dt;
        o.seen = false;
        if (o.lost < 1.0f) std::copy(q->Position(), q->Position() + 3, o.pos);
    }
    updateScripted(dt, control);   // (game/scriptedpath.cpp)
    // the players' takedowns (FUN_0013d618) after the guards' frames (substate 0 sees SneakAttack at once)
    updateTakedowns(dt);
    // the queued sound alerts (FUN_0048f92c), after the guards took this frame's hits
    std::vector<QueuedAlert> alerts;
    alerts.swap(m_alerts);
    for (const QueuedAlert& a : alerts) deliverAlert(a);
}

// ---------------------------------------------------------------- the player's actions

std::vector<std::array<float, 3>> Actors::Foes(const std::set<int>* offRadar) const {
    std::vector<std::array<float, 3>> out;
    for (const Guard& g : m_guards)
        if (!g.dead && !(offRadar && offRadar->count(g.entity))) out.push_back({g.pos[0], g.pos[1], g.pos[2]});
    return out;
}

bool Actors::AnyAlerted() const {
    for (const Guard& g : m_guards)
        if (g.alerted && !g.dead && !g.s.combatAlways) return true;
    return false;
}

bool Actors::AlertedOn(const Player* p) const {
    for (const Guard& g : m_guards)
        if (g.alerted && !g.dead && !g.s.combatAlways && (g.target ? g.target == p : p == m_host.player)) return true;
    return false;
}

// an unaware guard with Sly behind him (within Sneak.PickPocket.Angle of his back) and near; asleep (a Sleep state):
// any side
Actors::Guard* Actors::behind(float maxDist) {
    if (!m_host.player) return nullptr;
    const float* p = m_host.player->Position();
    const float half = (m_host.tuning ? m_host.tuning->Float("Entity.Character.Sneak.PickPocket.Angle", 120.0f) : 120.0f) * 0.5f * kDeg;
    Guard* best = nullptr;
    float bestD = maxDist;
    for (Guard& g : m_guards) {
        if (g.dead || g.alerted || busy(g.state)) continue;
        const float dx = p[0] - g.pos[0], dz = p[2] - g.pos[2];
        const float d = std::hypot(dx, dz);
        if (d > bestD || std::fabs(p[1] - g.pos[1]) > 1.5f) continue;
        const float toSly = std::atan2(dx, dz), back = wrapPi(g.yaw + kPi);
        if (std::fabs(wrapPi(toSly - back)) > half && g.state != kSleep) continue;
        best = &g, bestD = d;
    }
    return best;
}

// FUN_001978f0 (the ground state): while a pickpocket is there to take (the Pickpocket ability, the sneak target's pocket
// still holding an entry: its flag 0x40000), the wheelchair's arm 1 is asked for (flag 0x4000000 follows it:
// FUN_002540e0 / FUN_00254140), so Bentley's arm is up (ChargeUp, then ChargeLoop) before Circle; leaving the state lets
// it go. (RPCS3 `pocket`: the arm's request 1 and state 2 next to the sleeping rat before the press.)
void Actors::PickpocketReady() {
    Player* p = m_host.player;
    if (!p || !p->HasWheelchair()) return;
    bool ready = p->State() == Player::Mode::Ground && p->HasAbility("Pickpocket");
    if (ready) {
        const Guard* g = behind(2.5f);
        ready = g && !g->picked;
    }
    bool& asked = m_pocketArm[p->EntityId()];
    if (ready != asked) p->ArmRequest(1, ready), asked = ready;
}

bool Actors::Pickpocket() {
    // (the Pickpocket ability: Sly's, Rioichi's, Bentley's definitions; Murray's has none)
    if (!m_host.player || !m_host.player->HasAbility("Pickpocket")) return false;
    Guard* g = behind(2.5f);
    if (!g || g->picked) return false;
    // (FUN_0013e6f8: with the wheelchair component (0x24) the arm takes it, no clip)
    if (m_host.player->Character() == Player::Kind::Bentley) return armPickpocket(*g);
    const std::string* animation = g->inventory.PickpocketAnim();
    if (!animation || animation->empty()) return false;
    const float duration = m_host.player->BeginPickpocket(*animation, g->entity);
    if (duration <= 0) return false;
    // FUN_0013e6f8 advances the stationary reach at the authored normalized
    // time, then FUN_00268300 spawns the outgoing entry.
    std::string def;
    int count = 0;
    size_t pocket = 0;
    if (m_host.rng && g->inventory.Take(*m_host.rng, &def, &count, &pocket)) {
        if (m_host.trace) m_host.trace("pickpocket " + g->name + ": " + std::to_string(count) + " x " + def);
        const float spawnFraction = m_host.tuning ?
            m_host.tuning->Float("Entity.Character.Sneak.PickPocket.SpawnTime", 0.375f) : 0.375f;
        const float spawnAt = duration * std::clamp(spawnFraction, 0.0f, 1.0f);
        m_pendingLoot.push_back({g->entity, m_host.player, def, pocket, count, spawnAt, duration - spawnAt});
    }
    g->picked = g->inventory.Spent();
    if (m_host.sound) m_host.sound(".Pickpocket");
    return true;
}

// the guard's pocket point (FUN_002691a4 -> FUN_00268fd8(component, 0)): pocket slot 0's frame -- the owner's bone of
// the first pocket group's part (FUN_00267058 resolves h_016126a2 with FUN_000d14dc as a skeleton bone, else
// FUN_000d1454 as a part of that name; FUN_000ce688(entity, bone, 1, 1): the entity's matrix x the bone's model
// transform), no PocketPos offset; no slot, no bone and no part: the entity's own matrix (+0x60 / +0x90, his feet).
// (before, the first visible pouch visual's place -- the bone + the pouch's PocketPos, 0.1 m off the bone.)
bool Actors::pocketAt(const Guard& g, float out[3]) const {
    const world::Entity* e = m_host.world ? m_host.world->Get(g.entity) : nullptr;
    if (!e) return false;
    const std::string* part = g.inventory.SlotPart(0);
    const world::Mat4 m = part && !part->empty() ? m_host.world->ObjectPose(*e, *part, "") : e->world;
    out[0] = m.at(0, 3), out[1] = m.at(1, 3), out[2] = m.at(2, 3);
    return true;
}

// FUN_0013e6f8, Bentley (the wheelchair, component 0x24): substate 0 asks for arm 1 (FUN_002540e0), plays Idle and
// waits for the arm to be ready (FUN_002bca64: the RobotArms ChargeUp clip done, the state 2); substate 1 plays the
// pickpocket sound (FUN_0044c494), each frame sets arm 1's target at the pocket (FUN_002691a4; within SpawnDist (4.0) of
// the character's point FUN_0026a540, else pulled in to it: FUN_002bca90) at weight 1 (FUN_00254108) until the
// substate's time reaches Entity.Character.Sneak.PickPocket.SpawnTime x (0.375 s); substate 2 takes the pocket's entry
// (FUN_00268300) when the pocket is within SpawnDist of the character's point and still holds one, the weight 0, and
// ends at SpawnTime y (0.45 s); on the way out the weight 0 and the arm let go (FUN_00254140).
bool Actors::armPickpocket(Guard& g) {
    Player& p = *m_host.player;
    if (!p.BeginArmReach(g.entity)) return false;
    p.ArmRequest(1, true);
    m_armPicks.push_back({g.entity, &p});
    if (m_host.trace) m_host.trace("pickpocket " + g.name + ": Bentley's arm asked for");
    return true;
}

void Actors::updateArmPicks(float dt) {
    float times[2]{0.375f, 0.45f};
    if (m_host.tuning && m_host.tuning->Has("Entity.Character.Sneak.PickPocket.SpawnTime")) {
        const auto v = m_host.tuning->Vec3("Entity.Character.Sneak.PickPocket.SpawnTime");
        times[0] = v[0], times[1] = v[1];
    }
    const float spawnDist = m_host.tuning ? m_host.tuning->Float("Entity.Character.Sneak.PickPocket.SpawnDist", 4.0f) : 4.0f;
    for (ArmPick& a : m_armPicks) {
        Player& p = *a.who;
        Guard* g = find(a.guard);
        float pocket[3];
        if (!g || !pocketAt(*g, pocket)) {
            a.done = true;
            continue;
        }
        // (the character's point, FUN_0026a540: the feet + up x the movement kind's size y, Player::CharacterPoint)
        float point[3];
        p.CharacterPoint(point);
        const float d[3]{pocket[0] - point[0], pocket[1] - point[1], pocket[2] - point[2]};
        const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (int pass = 0; pass < 3; ++pass) {   // (a state that changes runs again in the same frame)
            const bool first = a.first;
            a.first = false;
            if (a.sub == 0) {
                if (!p.ArmReady(1)) break;
                a.sub = 1, a.time = 0, a.first = true;
                continue;
            }
            if (a.sub == 1) {
                if (first && m_host.sound) m_host.sound(".Pickpocket");
                if (a.time >= times[0]) {
                    a.sub = 2, a.time = 0, a.first = true;
                    continue;
                }
                float target[3]{pocket[0], pocket[1], pocket[2]};
                if (dist > spawnDist)
                    for (int k = 0; k < 3; ++k) target[k] = point[k] + d[k] * (spawnDist / dist);
                p.SetArmTarget(1, target);
                p.SetArmWeight(1, 1);
                break;
            }
            if (first) {
                if (dist <= spawnDist && !g->picked) {
                    std::string def;
                    int count = 0;
                    size_t slot = 0;
                    if (m_host.rng && g->inventory.Take(*m_host.rng, &def, &count, &slot)) {
                        if (m_host.trace) m_host.trace("pickpocket " + g->name + ": " + std::to_string(count) + " x " + def);
                        m_pendingLoot.push_back({g->entity, a.who, def, slot, count, 0, times[1]});
                    }
                    g->picked = g->inventory.Spent();
                }
                p.SetArmWeight(1, 0);
            }
            if (a.time >= times[1]) a.done = true;
            break;
        }
        a.time += dt;
        if (a.done) {
            p.SetArmWeight(1, 0);
            p.ArmRequest(1, false);
            p.EndArmReach();
        }
    }
    std::erase_if(m_armPicks, [](const ArmPick& a) { return a.done; });
}


void Actors::AddBreakable(const std::string& name, const std::string& instance, const float pos[3], ape::XmbNode def) {
    Breakable b;
    b.name = name, b.instance = instance;
    def.GetFloat(ape::HashName("HealthMax"), &b.maxHealth, 10.0f);
    b.health = b.maxHealth;
    int32_t states = 0;
    def.GetInt(0xb981f897u, &states, 0);
    b.states = std::clamp(states, 0, int(b.thresholds.size()));
    for (int i = 0; i < b.states; ++i)
        def.GetFloat(ape::HashName("damageStateThreshold" + std::to_string(i + 1)), &b.thresholds[size_t(i)], 0.0f);
    def.GetBool(ape::HashName("NoDestroy"), &b.noDestroy, false);
    def.GetBool(ape::HashName("NoTarget"), &b.noTarget, false);
    def.GetBool(0xeb08e801u, &b.countHits, false);
    b.requiredDamageTypes = ReadDamageTypes(def.FirstChild("DamageTypes"));
    // FUN_001fb910 applies the impact bounds and can use full health as damage.
    // (defaults, RPCS3 r7 def dump: impactSpeedMin 0.3; impactDamageMax its HealthMax -- the fuse
    // boxes 10, the chairs 10, the 2-health props 2)
    def.GetFloat(0x9ff13a0au, &b.impactSpeedMin, 0.3f);
    def.GetFloat(0x4ad59cefu, &b.impactDamageMax, b.maxHealth);
    def.GetBool(0xb5d9033cu, &b.destroyOnCharacterImpact, false);
    def.GetBool(0x88d0410du, &b.playerImpact, false);
    // The Item handlers use separate scales before calling FUN_000e1738.
    def.GetFloat(ape::HashName("MeleeDamageScalar"), &b.damageScales[size_t(PropDamage::Melee)], 1.0f);
    def.GetFloat(ape::HashName("BlastDamageScalar"), &b.damageScales[size_t(PropDamage::Blast)], 1.0f);
    // a projectile's hit: FUN_000f0e48 sends every projectile contact as message kind 4, which the Item
    // handler table (0xb18db4 + 4 x kind: impact FUN_001fb910, melee FUN_001fbc80, blast FUN_001fbf80, kind 3
    // FUN_001fc200 x h_825857b0 at def +0x104, kind 4 FUN_001fc410) takes as msg +0x34 x def +0x10c = h_86d97bf8
    // (FUN_000c85a8 r27 +0xc4; the dumps' "LollapaloozaInterp"; the DamageSwitches' and System Cracker's projectile
    // scale too). DragonGateButtonABreakable: h_825857b0 0, h_86d97bf8 1: the reflected fireball breaks it.
    def.GetFloat(0x86d97bf8u, &b.damageScales[size_t(PropDamage::Projectile)], 1.0f);
    def.GetFloat(ape::HashName("ImpactDamageScalar"), &b.damageScales[size_t(PropDamage::Impact)], 0.0f);
    readCarry(b, def);   // (game/carry.cpp)
    std::copy(pos, pos + 3, b.pos);
    std::erase(m_broken, b.name);
    const auto existing = std::find_if(m_breakables.begin(), m_breakables.end(), [&](const Breakable& entry) {
        return entry.instance == instance;
    });
    if (existing != m_breakables.end()) {
        *existing = std::move(b);
        return;
    }
    m_breakables.push_back(std::move(b));
}

void Actors::RemoveBreakable(const std::string& instance) {
    std::erase_if(m_breakables, [&](const Breakable& b) { return b.instance == instance; });
}

// an attack's collider: each target once per attack id unless multiHit
int Actors::Hit(const Player::HitVolume& v, const float attacker[3], size_t seat, PropDamage kind) {
    return hit([&](const float p[3], float r) { return v.Touches(p, r); },
               attacker ? attacker : v.centre, v.damage, kind, v.id, v.multiHit, {}, &v, seat);
}

// A charged spring marks the player's collision message. Its body contact goes
// through FUN_001fb910, which can destroy an item on character impact.
void Actors::HitSpringImpacts(const Player& player) {
    if (!player.HasSpringImpacts()) return;
    for (Breakable& b : m_breakables) {
        if (b.broken || b.health <= 0 || (kSuperSpringDamage & b.requiredDamageTypes) != b.requiredDamageTypes) continue;
        const float speed = player.SpringImpactSpeed(ape::HashName(b.instance));
        if (speed < 0) continue;
        const float damage = b.destroyOnCharacterImpact ? b.maxHealth :
            std::min(b.impactDamageMax, (speed - b.impactSpeedMin) * b.damageScales[size_t(PropDamage::Impact)]);
        if (damage > 0) applyPropDamage(b, damage);
    }
}

// FUN_001fb910's character branch: a contact from a character (+0xc0 & 8) destroys the Item with its whole health when
// the definition has destroyOnCharacterImpact (bit 30), or h_88d0410d (bit 29) and the character is a player's
// (+0xb8 & 1); the item's DamageTypes filter (FUN_000e0bcc) still applies
void Actors::HitCharacterImpacts(const Player& player) {
    if (player.Touched().empty()) return;
    for (Breakable& b : m_breakables) {
        if (b.broken || b.health <= 0 || b.held || !(b.destroyOnCharacterImpact || b.playerImpact)) continue;
        if (b.requiredDamageTypes) continue;
        if (!player.TouchedProp(ape::HashName(b.instance))) continue;
        if (m_host.trace) m_host.trace("character impact " + b.instance);
        applyPropDamage(b, b.maxHealth);  // param_1[0x56]: +0x158, the max
    }
}

int Actors::VanHit(const Player::HitVolume& v) {
    const Player* owner = m_host.collision ? m_host.collision : m_host.player;
    if (!owner) return 0;
    int hits = 0;
    // the Items (their bodies in the world, +0xc0 & 2; FUN_001fc4c8 -> FUN_000e1738 with the max health +0x158)
    for (Breakable& b : m_breakables) {
        if (b.broken || b.health <= 0 || b.held) continue;
        if (!owner->HitProp(b.instance, v) && !owner->HitColParts(b.instance, v)) continue;
        ++hits;
        if (m_host.trace) m_host.trace("van hit " + b.instance);
        applyPropDamage(b, b.maxHealth);
    }
    // the characters by their proxy bodies (the guard's vf 0x160: the damage message with his whole health)
    for (Guard& g : m_guards) {
        if (g.dead || g.health <= 0 || g.body == bphys::kNoBody || owner->HitBody(g.body, v) <= 0) continue;
        ++hits;
        if (m_host.trace) m_host.trace("van hit " + g.name);
        receive(g, g.health, v.centre, HitKind::Point, 0, false);
    }
    return hits;
}

void Actors::applyPropDamage(Breakable& b, float applied) {
    // FUN_000e1738 applies damage and advances the authored damage state.
    const int previous = b.damageState;
    if (b.countHits) {
        b.damageState = std::min(previous + 1, b.states);
        b.health = (1.0f - float(b.damageState) / float(b.states + 1)) * b.maxHealth;
        if (b.damageState == b.states && !b.noDestroy) b.health = 0;
    } else {
        b.health = std::max(0.0f, b.health - applied);
        for (int i = 0; i < b.states; ++i)
            if (b.health <= b.thresholds[size_t(i)]) b.damageState = i + 1;
    }
    const bool final = b.health == 0 || (b.damageState != previous && b.damageState == b.states);
    if (b.health == 0 && b.noDestroy) b.health = 1.0f;
    if (final) {
        b.broken = true;
        m_broken.push_back(b.name);
    }
    if (m_host.propDamage) m_host.propDamage(b.name, b.instance, b.damageState != previous ? b.damageState : 0, final, b.health == 0);
}

int Actors::hit(const std::function<bool(const float p[3], float r)>& inside, const float from[3], float damage, PropDamage kind,
                uint32_t id, bool multi, const std::function<std::optional<bool>(uint32_t)>& propHit,
                const Player::HitVolume* volume, size_t seat) {
    if (!m_host.world) return 0;
    int hits = 0;
    // the guards: the hit's damage (each once while invulnerable), handled by their damage frame (vf d8)
    // (the damage message to each guard in reach, FUN_00031e58: a melee attack's an attacker's (kind 1, its Type sneak a
    // sneak attack's), a projectile's kind 4, a blast's a point's (2); the ReactType with it)
    for (Guard& g : m_guards) {
        if (g.dead) continue;
        const float at[3]{g.pos[0], g.pos[1] + 0.9f, g.pos[2]};
        if (id && !multi && g.hitBy == id) continue;
        // a projectile's body: its contact with the guard's own rigid body (the character proxy), as Havok
        // reports it to the projectile (FUN_000ede30's body); the rest (melee, blasts) as before
        int swept = -1;
        if (volume && volume->sweep && m_host.player)
            if (const world::Entity* ge = m_host.world->Get(g.entity))
                swept = m_host.player->CharacterSwept(ge->def, ge->world, *volume->sweep, volume->sweepTurn, volume->a, volume->b);
        // a melee attack's phantom: its contact with the guard's body (FUN_002d41f0 collects the entity of
        // every body it touches); a guard without a proxy by the point as before
        if (volume && !volume->sweep && kind == PropDamage::Melee && g.body != bphys::kNoBody) {
            const Player* owner = m_host.collision ? m_host.collision : m_host.player;
            if (owner) {
                swept = owner->HitBody(g.body, *volume);
                if (swept < 0) continue;   // (its body off: held, dying)
            }
        }
        if (swept == 0 || (swept < 0 && !inside(at, 0.45f))) continue;
        const HitKind hk = kind == PropDamage::Projectile ? HitKind::Projectile : kind == PropDamage::Melee ? HitKind::Attacker : HitKind::Point;
        const uint32_t react = volume && !volume->reactType.empty() ? ape::HashName(volume->reactType) : 0;
        // an attack with HitStun (Murray's jabs, uppercuts...) knocks a light guard down into Stunned (the
        // message's flag, FUN_00031e58 kind 1: [0x1d0] bit 5 unless the setting's heavy; RPCS3 mr1: RatTrooperM01 hit by
        // the jab: 42 -> 46 -> 49 Stunned 3.5 s -> 54)
        if (!receive(g, damage, from ? from : at, hk, react, true, volume && volume->attackType == 8, volume && volume->hitStun)) continue;
        g.hitBy = id;
        ++hits;
        if (m_host.trace) m_host.trace("guard " + g.name + " (attack " + std::to_string(id) + ")");
    }
    // FUN_000e0bcc requires every flag in the Item definition's filter.
    const uint16_t damageTypes = volume ? volume->damageTypes : 0;
    for (Breakable& b : m_breakables) {
        if ((damageTypes & b.requiredDamageTypes) != b.requiredDamageTypes) continue;
        const float applied = damage * b.damageScales[size_t(kind)];
        if (b.broken || b.health <= 0 || !(applied > 0) || (id && !multi && b.hitBy[seat] == id)) continue;
        const bool touched = volume
            ? m_host.player && (m_host.player->HitProp(b.instance, *volume) || m_host.player->HitColParts(b.instance, *volume))
            : propHit && propHit(ape::HashName(b.instance)).value_or(false);
        if (!touched) continue;
        b.hitBy[seat] = id;
        ++hits;
        applyPropDamage(b, applied);
    }
    // the goals' destroy targets that are other level instances or entities
    if (!m_host.destroyTargets) return hits;
    for (const std::string& name : m_host.destroyTargets()) {
        if (std::find(m_broken.begin(), m_broken.end(), name) != m_broken.end()) continue;
        if (std::any_of(m_breakables.begin(), m_breakables.end(), [&](const Breakable& b) { return b.name == name; })) continue;
        bool guard = false;
        for (const Guard& g : m_guards) guard |= ape::HashName(g.name) == ape::HashName(name);
        if (guard) continue;
        world::Mat4 at;
        world::Entity* e = m_host.world->Find(name);
        if (e) at = e->world;
        else if (!m_host.world->PointWorld(name, &at)) continue;
        // (the prop's size: about 1.5 m round its origin, raised to its middle)
        const float mid[3]{at.at(0, 3), at.at(1, 3) + 0.75f, at.at(2, 3)};
        const auto contact = propHit ? propHit(ape::HashName(name)) : std::nullopt;
        if (!contact.value_or(inside(mid, 1.5f))) continue;
        m_broken.push_back(name);
        ++hits;
        if (e) m_host.world->SetVisible(*e, false, true);
        else m_host.world->SetInstanceTreeVisible(name, false);
        if (m_host.player) m_host.player->RemoveProp(name);
        if (m_host.trace) m_host.trace("broke " + name);
        if (m_host.event) m_host.event("destroy", name, "");
    }
    return hits;
}

}  // namespace cane::sly4
