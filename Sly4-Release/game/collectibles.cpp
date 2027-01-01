// An episode's masks and clue bottles in its levels. See collectibles.h.
#include "collectibles.h"

#include "xmbl.h"

#include "name_hash.h"
#include "loot.h"
#include "navgraph.h"
#include "progress.h"

#include "director.h"
#include "world/hud.h"
#include "world/world.h"
#include "gui/gui_widget.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace cane::sly4 {

namespace {
constexpr int kBottles = 30;   // (the original's constant 0x1e)
constexpr float kPickpocketNoCollect = 0.4f;

// Pickpocket_SpawnParams, parsed by FUN_000d5330 and applied by FUN_000f6630.
struct PickpocketLaunch {
    float rotation[3]{}, spread[3]{};
    float min = 1, max = 1;

    explicit PickpocketLaunch(ape::XmbNode node) {
        constexpr float zero[3]{};
        node.GetVec3(ape::HashName("DirROT"), rotation, zero);
        node.GetVec3(0xee79e14fu, spread, zero);
        node.GetFloat(0x156efe9au, &min, min);
        node.GetFloat(0x156efdacu, &max, min);
        min = std::max(0.0f, min);
        max = std::max(min, max);
    }

    bphys::Vec3 velocity(bphys::Vec3 direction, const std::function<float()>& unit) const {
        constexpr float radians = 3.14159265358979323846f / 180.0f;
        float angles[3];
        for (int i = 0; i < 3; ++i) angles[i] = (rotation[i] + spread[i] * (2 * unit() - 1)) * radians;
        if (bphys::len2(direction) < 1e-5f) return {};
        direction = bphys::normalized(direction);
        const bphys::Vec3 pitch{-direction.z, 0, direction.x};
        const bphys::Quat turn = bphys::axisAngle(direction, angles[2]) * bphys::axisAngle({0, 1, 0}, angles[1])
                               * bphys::axisAngle(pitch, angles[0]);
        return bphys::rotate(turn, direction) * std::lerp(min, max, unit());
    }
};

bool startsWith(const std::string& s, const char* p) {
    const size_t n = std::char_traits<char>::length(p);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(p[i]))) return false;
    return true;
}
}  // namespace

void Collectibles::Start(Host host, const std::string& levelName, const std::vector<std::string>& spawnerNames) {
    m_host = std::move(host);
    m_items.clear();
    m_drops.clear();
    m_safeMessages.clear();
    m_thrownLoot.clear();
    m_healthDropDelay = 0;
    m_episode.clear();
    const auto tune = [&](const char* key, float fallback) {
        return m_host.tuning ? m_host.tuning->Float(key, fallback) : fallback;
    };
    m_initialCollectDist = tune("Entity.ItemCollect.AutoCollect.InitialCollectDist", 6.0f);
    m_minApproachScale = tune("Entity.ItemCollect.MinApproachScale", 0.6f);
    const float safetyDistance = tune("Entity.ItemCollect.AutoCollect.SafetyCollectDist", 1.5f);
    m_safetyDistSquared = safetyDistance * safetyDistance;
    m_forceApproach = tune("Entity.ItemCollect.AutoCollect.ForceOn", 1.0f) != 0.0f;
    if (!progress::Ready()) return;
    const progress::EpisodeInfo* ep = nullptr;
    for (const progress::EpisodeInfo& e : progress::Data().episodes)
        for (const std::string& l : e.levels)
            if (ape::HashName(l) == ape::HashName(levelName)) ep = &e;
    if (!ep) return;
    m_episode = ep->id;
    const progress::EpisodeProgress* saved = nullptr;
    if (progress::Loaded())
        if (auto it = progress::Current().episodes.find(ep->id); it != progress::Current().episodes.end()) saved = &it->second;
    auto has = [&](const std::string& n) {
        return std::any_of(spawnerNames.begin(), spawnerNames.end(), [&](const std::string& s) { return ape::HashName(s) == ape::HashName(n); });
    };
    for (const std::string& m : ep->masks) {
        if (!has(m) || (saved && saved->masks.count(m))) continue;
        m_items.push_back({Item::Mask, m, -1, -1, false});
    }
    for (const std::string& t : ep->treasures) {
        if (!m_host.treasures || !has(t) || (saved && saved->treasures.count(t))) continue;
        m_items.push_back({Item::Treasure, t, -1, -1, false});
    }
    // the hub's bottles (SentitySpawner_Bottle01..30)
    if (ep->bottles > 0)
        for (const std::string& s : spawnerNames) {
            if (!startsWith(s, "SentitySpawner_Bottle")) continue;
            const int n = std::atoi(s.c_str() + 21);
            if (n < 1 || n > kBottles || (saved && (saved->bottles >> (n - 1)) & 1u)) continue;
            m_items.push_back({Item::Bottle, s, n - 1, -1, false});
        }
    for (Item& it : m_items) {
        it.entity = m_host.spawn ? m_host.spawn(it.spawner) : -1;
        const world::Entity* entity = m_host.world ? m_host.world->Get(it.entity) : nullptr;
        if (!entity || !entity->def || !entity->def->node) continue;
        const auto def = entity->def->node;
        if (it.kind == Item::Treasure && m_host.trace) {
            char line[200];
            std::snprintf(line, sizeof line, "treasure %s at %.2f %.2f %.2f", it.spawner.c_str(), entity->world.at(0, 3),
                          entity->world.at(1, 3), entity->world.at(2, 3));
            m_host.trace(line);
        }
        if (it.kind == Item::Mask) {
            bool disableApproach = false;
            def.GetBool(0x49eee8b3u, &disableApproach, false);
            it.safetyCollect = disableApproach || !m_forceApproach;
            def.GetFloat(ape::HashName("NoCollectTime"), &it.noCollectTime, 0.5f);
        }
    }
    if (m_host.trace)
        m_host.trace("collectibles " + m_episode + " in " + levelName + ": " + std::to_string(m_items.size()) + " (masks, treasures and bottles not taken yet)");
}

void Collectibles::Tick(float dt) {
    m_healthDropDelay = std::max(0.0f, m_healthDropDelay - dt);
    std::erase_if(m_thrownLoot, [&](ThrownLoot& loot) {
        loot.delay -= dt;
        if (loot.delay > 0) return false;
        if (Drop* d = spawnDrop(loot.def, loot.at, loot.collector, -1, 0)) {
            d->noCollect = loot.noCollect;
            if (const world::Entity* e = m_host.world->Get(d->entity); m_host.collision && e)
                d->body = m_host.collision->LaunchItem(*e, loot.velocity, loot.spin, loot.gravityScale);
        }
        return true;
    });
    updateDrops(dt);
    // FUN_00200d98 state 8, a delivered treasure once no cutscene runs: a player collector gets the hideout
    // message (the profile's +0x1ac bit 6 the first time: the box "$HIDEOUT_MESSAGE_TREASURE01", state 9; after that
    // the Tip "$HIDEOUT_MESSAGE_TREASURE02" for 3 s, DAT_00200d54), then the item is killed (vf 0x160 with its health
    // +0x158); its spawner was stopped at the delivery, so nothing comes back
    for (Item& it : m_items) {
        if (it.kind != Item::Treasure || !it.delivered || (m_host.busy && m_host.busy())) continue;
        it.delivered = false;
        if (it.deliveredByPlayer) {
            // (+0x1ac bit 6 is a profile word the port keeps as a named flag in the save's notify set)
            if (!progress::NotifyFlag("TreasureHideoutMessage", -1)) {
                progress::NotifyFlag("TreasureHideoutMessage", 1);
                if (m_host.messageBox) m_host.messageBox("$HIDEOUT_MESSAGE_TREASURE01", "$BUTTON_X $STR_CONTINUE");
            } else {
                ape::Hud_Show("Tip", "$HIDEOUT_MESSAGE_TREASURE02", 3.0f);
            }
        }
        it.lost = true;   // (the kill: its lifetime's "destroy", then the entity removed below; no spawner object follows)
        it.lostEntity = it.entity;
        world::Entity* e = m_host.world ? m_host.world->Get(it.entity) : nullptr;
        if (e && e->lifetime) e->lifetime->ChangeState("destroy");
        if (m_host.trace) m_host.trace("treasure " + it.spawner + " to the hideout");
    }
    for (Item& it : m_items) {
        if (it.kind != Item::Treasure || !it.lost) continue;
        if (it.lostEntity >= 0) {
            world::Entity* e = m_host.world ? m_host.world->Get(it.lostEntity) : nullptr;
            if (e && e->lifetime && !e->lifetime->ended && !e->lifetime->Finished()) continue;
            if (e && m_host.remove) m_host.remove(it.lostEntity);
            it.lostEntity = -1;
        }
        const int next = m_host.spawned ? m_host.spawned(it.spawner) : -1;
        if (next >= 0 && next != it.entity && m_host.world && m_host.world->Get(next)) {
            it.entity = next;
            it.lost = false;
            if (m_host.trace) m_host.trace("treasure " + it.spawner + " back");
        }
    }
    for (Item& it : m_items) {
        if (it.kind != Item::Mask || it.taken) continue;
        // FUN_00200d98 consumes the pending flag on the next item update.
        if (std::exchange(it.pending, false) && m_host.world->Get(it.entity)) collect(it);
        it.noCollectTime = std::max(0.0f, it.noCollectTime - dt);
    }
}

void Collectibles::MoveCollector(const Player& leaving, const Player& remaining) {
    for (Drop& drop : m_drops)
        if (drop.who == &leaving) drop.who = &remaining;
    for (ThrownLoot& loot : m_thrownLoot)
        if (loot.collector == &leaving) loot.collector = &remaining;
}

void Collectibles::Update(const float player[3]) {
    if (!m_host.world || m_items.empty()) return;
    world::World& w = *m_host.world;
    for (Item& it : m_items) {
        if (it.taken || it.kind != Item::Mask) continue;
        world::Entity* e = w.Get(it.entity);
        if (!e) continue;
        const float x = e->world.at(0, 3), y = e->world.at(1, 3), z = e->world.at(2, 3);
        if (player && it.safetyCollect && it.noCollectTime <= 0.0f && e->visible) {
            // FUN_001ff640's collect action latches a ready item inside the safety distance.
            const float dx = x - player[0], dz = z - player[2], dy = y - player[1];
            if (dx * dx + dz * dz + dy * dy <= m_safetyDistSquared) it.pending = true;
        }
    }
}

std::vector<int> Collectibles::TreasureEntities() const {
    std::vector<int> out;
    for (const Item& it : m_items)
        if (it.kind == Item::Treasure && !it.taken && !it.carried && !it.lost) out.push_back(it.entity);
    return out;
}

bool Collectibles::IsTreasure(int entity) const {
    return std::any_of(m_items.begin(), m_items.end(), [&](const Item& it) {
        return it.kind == Item::Treasure && !it.taken && !it.lost && it.entity == entity;
    });
}

float Collectibles::TreasureTime(int entity) const {
    float t = 0;
    if (const world::Entity* e = m_host.world ? m_host.world->Get(entity) : nullptr; e && e->def && e->def->node)
        e->def->node.GetFloat(0xcf1529c8u, &t, 0.0f);
    return t;
}

void Collectibles::TreasureCarried(int entity) {
    for (Item& it : m_items)
        if (it.kind == Item::Treasure && !it.taken && it.entity == entity) it.carried = true;
}

void Collectibles::TreasureLost(int entity) {
    for (Item& it : m_items) {
        if (it.kind != Item::Treasure || it.taken || it.entity != entity) continue;
        it.carried = false;
        it.lost = true;
        it.lostEntity = entity;
        world::Entity* e = m_host.world ? m_host.world->Get(entity) : nullptr;
        if (e && e->lifetime) e->lifetime->ChangeState("destroy");
        else if (m_host.remove) m_host.remove(entity);
        if (m_host.trace) m_host.trace("treasure " + it.spawner + " lost");
    }
}

bool Collectibles::DeliverTreasure(int entity, const Player* who) {
    for (Item& it : m_items) {
        if (it.kind != Item::Treasure || it.taken || it.entity != entity) continue;
        it.taken = true;
        it.carried = false;
        // FUN_002e66f4: the bit (the treasure info map by its spawner), the Treasures award count, the spawner off
        progress::CollectTreasure(m_episode, it.spawner);
        if (m_host.spawnerOff) m_host.spawnerOff(it.spawner);
        if (m_host.trace) m_host.trace("treasure " + it.spawner + " stolen");
        // the pending collect (+0x250 bit 30) -> FUN_001fff58 with the collector (+0x234)
        world::Entity* e = m_host.world ? m_host.world->Get(entity) : nullptr;
        if (!e) return true;
        Drop d;
        d.entity = entity;
        d.who = who;
        d.def = e->def ? e->def->name : std::string();
        readCollect(*e, d);
        collectDrop(d, *e);
        it.delivered = true;
        it.deliveredByPlayer = who != nullptr;
        return true;
    }
    return false;
}

bool Collectibles::BreakBottle(int entity) {
    const auto it = std::find_if(m_items.begin(), m_items.end(), [&](const Item& item) {
        return item.kind == Item::Bottle && item.entity == entity;
    });
    if (it == m_items.end()) return false;
    if (!it->taken) collect(*it);
    return true;
}

// (P1) FUN_000f6a68's spawn of a pickpocket's loot: the item definitions' own ItemCollect fields (FUN_001fe170)
void Collectibles::readCollect(const world::Entity& e, Drop& d) const {
    if (!e.def || !e.def->node) return;
    const ape::XmbNode n = e.def->node;
    n.GetInt(ape::HashName("CollectValue"), &d.value, 0);
    if (const char* type = n.GetString("CollectType")) {
        const uint32_t hash = ape::HashName(type);
        d.monetary = hash == ape::HashName("monetary");
        d.health = hash == ape::HashName("health");
        if (hash == ape::HashName("ability"))
            if (const char* v = n.GetString("CollectValue")) d.ability = v;
    }
    if (const char* c = n.GetString(0xefe5dfe7u)) d.collectScript = c;
    n.GetBool(0x4d058766u, &d.safeTreasure, false);   // (bit 26, a safe's treasure: FUN_00200d98 state 8)
}

void Collectibles::SpawnDrops(const std::string& def, int count, const world::Mat4& at, const Player* who, int source, float takeDelay) {
    if (!m_host.world) return;
    world::World& w = *m_host.world;
    const auto spawn = m_host.loot ? m_host.loot->Find(0x17260cb7u, ape::HashName("Pickpocket_SpawnParams")) : ape::XmbNode{};
    const PickpocketLaunch launch(spawn);
    bphys::Vec3 direction;
    if (const world::Entity* guard = w.Get(source); guard && who) {
        const float* p = who->Position();
        direction = {p[0] - guard->world.at(0, 3), 0, p[2] - guard->world.at(2, 3)};
    }
    for (int i = 0; i < count; ++i) {
        Drop* d = spawnDrop(def, at, who, source, takeDelay);
        if (!d) break;
        if (source >= 0 && d->take < 0 && spawn && m_host.collision && m_host.unit) {
            world::Entity* e = w.Get(d->entity);
            const auto velocity = launch.velocity(direction, m_host.unit);
            d->body = m_host.collision->LaunchItem(*e, velocity);
            if (std::getenv("SLY4_LOOT_DEBUG") && m_host.trace) {
                m_host.trace("loot launch " + e->name + ": " + std::to_string(velocity.x) + " "
                             + std::to_string(velocity.y) + " " + std::to_string(velocity.z)
                             + (d->body == bphys::kNoBody ? " without body" : ""));
            }
        }
    }
    if (m_host.trace) m_host.trace("drop " + std::to_string(count) + " x " + def);
}

Collectibles::Drop* Collectibles::spawnDrop(const std::string& def, const world::Mat4& at, const Player* who,
                                            int source, float takeDelay) {
    world::Entity* e = m_host.world->Spawn(def, at);
    if (!e) {
        if (m_host.trace) m_host.trace("drop " + def + ": no definition");
        return nullptr;
    }
    Drop d;
    d.entity = e->id;
    d.who = who;
    d.source = source;
    d.def = def;
    for (int k = 0; k < 3; ++k) d.pos[k] = at.at(k, 3);
    if (e->def && e->def->node) {
        const ape::XmbNode n = e->def->node;
        static const float zero[3]{};
        n.GetFloat(ape::HashName("ApproachAccel"), &d.accel, 2.0f);
        n.GetFloat(0x84b98ebbu, &d.maxSpeed, 40.0f);
        n.GetFloat(0xa12fa1b9u, &d.interp, 2.0f);
        n.GetFloat(0x506b0524u, &d.damping, 0.125f);
        n.GetFloat(0x149d1641u, &d.lift, 0.5f);
        n.GetBool(0x0a2882d4u, &d.scaleOnApproach, false);
        n.GetBool(0x49eee8b3u, &d.disableApproach, false);
        n.GetVec3(0xaabbf852u, d.rotMin, zero);
        n.GetVec3(0xaa4fc800u, d.rotMax, zero);
        n.GetFloat(ape::HashName("NoCollectTime"), &d.noCollect, 0.0f);
        n.GetFloat(ape::HashName("LifetimeMax"), &d.lifeMax, 0.0f);
        readCollect(*e, d);
        if (const char* b = n.GetString("ApproachPart")) d.approachPart = b;
    }
    // FUN_00268300: a pickpocket's spawn gets the global no-collect time (item +0x24c = the tuning variable at
    // 0x0105c118 + 0x48; read live in RPCS3, build/ref/p1-key: 0.4 s), not the definition's NoCollectTime
    if (source >= 0) {
        d.noCollect = m_host.tuning ? m_host.tuning->Float("EntityComp.Inventory.Pickpocket.NoCollectTime", kPickpocketNoCollect)
                                   : kPickpocketNoCollect;
    }
    // (an item with a collect script -- the key -- is taken in the pickpocket's own state (2, 2): FUN_00268300 returns
    // true when a spawn's definition has one (+0x1b4), and FUN_00145f00 collects it there; RPCS3 p1-key: the key's
    // card 0.57 s after the press, no flight)
    if (source >= 0 && !d.collectScript.empty()) d.take = takeDelay;
    m_drops.push_back(std::move(d));
    return &m_drops.back();
}

// FUN_00098ea4 queues the economy action. FUN_004aedd0 picks a count,
// projects the landing points onto the navigation mesh, and computes each
// rigid body's launch velocity from its landing point and overshoot height.
void Collectibles::ThrowLoot(const world::Entity& source, ape::XmbNode action, const Player& collector, ape::Rng& rng) {
    if (!m_host.tuning || collector.Dead()) return;
    const Tuning& tuning = *m_host.tuning;
    constexpr uint32_t countGroup = 0x09cfa52du;
    constexpr uint32_t countMin = 0x4f479f4eu, countMax = 0xbbefe7fcu;
    const char* groupName = action.GetString(countGroup);
    const auto group = m_host.loot && groupName ? m_host.loot->Find(countGroup, ape::HashName(groupName)) : ape::XmbNode{};
    int32_t minimum = 0, maximum = 0;
    group.GetInt(countMin, &minimum, 0);
    group.GetInt(countMax, &maximum, minimum);
    action.GetInt(countMin, &minimum, minimum);
    action.GetInt(countMax, &maximum, maximum);
    auto offset = tuning.Vec3("Game.Economy.ThrowCollectible.FromSpawnerOffset");
    action.GetVec3(ape::HashName("FromSpawnerOffset"), offset.data(), offset.data());
    throwFrom(source, source.world.point(offset), minimum, maximum, action, collector, rng);
}

// FUN_00268cc8's throw at a character's death: the pocket group's counts, from its bone (FUN_004a0060: the
// entity's part, +0x18 of the action) at the default FromSpawnerOffset
void Collectibles::ThrowDeathLoot(const world::Entity& source, const world::Mat4& from, int minimum, int maximum,
                                  const Player& collector, ape::Rng& rng) {
    if (!m_host.tuning || collector.Dead()) return;
    const auto offset = m_host.tuning->Vec3("Game.Economy.ThrowCollectible.FromSpawnerOffset");
    throwFrom(source, from.point(offset), minimum, maximum, {}, collector, rng);
}

void Collectibles::throwFrom(const world::Entity& source, const std::array<float, 3>& origin, int minimum, int maximum,
                             ape::XmbNode action, const Player& collector, ape::Rng& rng) {
    const Tuning& tuning = *m_host.tuning;
    minimum = std::max(0, std::min(minimum, maximum));
    maximum = std::max(minimum, maximum);
    const int count = minimum + int(rng.Mod(uint32_t(maximum - minimum + 1)));
    const float* player = collector.Position();
    auto base = origin;
    if (m_host.nav && !m_host.nav->Empty() && !m_host.nav->Closest(origin.data(), base.data(), 2.0f, 3.0f)) {
        const float adjust = tuning.Float("Game.Economy.ThrowCollectible.PlayerPosAdjustFactor");
        const bphys::Vec3 toPlayer{player[0] - origin[0], 0, player[2] - origin[2]};
        const auto shift = bphys::len2(toPlayer) > 1e-5f ? bphys::normalized(toPlayer) * adjust : bphys::Vec3{};
        const float point[3]{player[0] + shift.x, player[1], player[2] + shift.z};
        if (!m_host.nav->Closest(point, base.data())) return;
    }
    const float maxDist = tuning.Float("Game.Economy.ThrowCollectible.MaxNoSpawnDist");
    if (std::hypot(base[0] - origin[0], base[1] - origin[1], base[2] - origin[2]) > maxDist) return;
    const float gravityScale = tuning.Float("Game.Economy.ThrowCollectible.GlobalGravityScalar");
    const float gravity = tuning.Float("Havok.Default.Gravity", -9.8f) * gravityScale;
    if (gravity >= 0) return;
    const float over = tuning.Float("Game.Economy.ThrowCollectible.OverShootOffset");
    const float delayMin = tuning.Float("Game.Economy.ThrowCollectible.SpawnDelayTimeMin");
    const float delayMax = tuning.Float("Game.Economy.ThrowCollectible.SpawnDelayTimeMax");
    const float noCollect = tuning.Float("Game.Economy.ThrowCollectible.SpawnNoCollectTime");
    const float radiusMin = tuning.Float("Game.Economy.ThrowCollectible.SpawnRangeDistMin");
    const float radiusMax = tuning.Float("Game.Economy.ThrowCollectible.SpawnRangeDistMax");
    const float deltaRadius = tuning.Float("Game.Economy.ThrowCollectible.DeltaRangeDist");
    const int attempts = int(tuning.Float("Game.Economy.ThrowCollectible.MaxSpawnAttempts"));
    constexpr float pi = 3.14159265358979323846f;
    const float deltaAngle = tuning.Float("Game.Economy.ThrowCollectible.DeltaRangeAngle") * pi / 180.0f;
    const auto spinRange = tuning.Vec3("Game.Economy.ThrowCollectible.SpawnRandAngVel");
    const auto spinBase = tuning.Vec3("Game.Economy.ThrowCollectible.SpawnRandAngInstVel");
    float radius = tuning.Float("Game.Economy.ThrowCollectible.SpawnRangeDistInit");
    const float angleZ = rng.Unit() * (2 * pi) - pi;
    const float angleX = rng.Unit() * pi;
    int spawned = 0;
    for (int i = 0; i < attempts && spawned <= count; ++i) {
        const bool health = spawned == count;
        if (health) {
            bool allowHealth = true, forceHealth = false;
            action.GetBool(0xc8a764aau, &allowHealth, true);
            action.GetBool(0x6dbd11ccu, &forceHealth, false);
            if (!allowHealth && !forceHealth) break;
            if (!forceHealth) {
                if (m_healthDropDelay > 0 || collector.Health() >= collector.HealthMax()) break;
                const float fraction = collector.Health() / collector.HealthMax();
                const char* chance = fraction <= tuning.Float("Game.Economy.HealthThreshold") ?
                    "Game.Economy.LowThreshold.ChanceHealthSpawns" : "Game.Economy.HighThreshold.ChanceHealthSpawns";
                if (rng.Unit() > tuning.Float(chance)) break;
                m_healthDropDelay = tuning.Float("Game.Economy.HealthSpawnDelayTimeMax");
            }
        }
        const float p[3]{base[0] + std::cos(angleX + i * deltaAngle) * radius, base[1],
                         base[2] + std::sin(angleZ + i * deltaAngle) * radius};
        radius += deltaRadius;
        if (radius > radiusMax) radius -= radiusMax - radiusMin;
        float land[3]{p[0], p[1], p[2]};
        if (m_host.nav && !m_host.nav->Empty() && !m_host.nav->Closest(p, land)) continue;
        const float dy = land[1] - origin[1];
        const float up = std::sqrt(std::max(0.0f, -2.0f * gravity * (dy + over)));
        const float discriminant = up * up + 2 * gravity * dy;
        if (discriminant < 0) continue;
        const float duration = (up + std::sqrt(discriminant)) / -gravity;
        if (duration <= 0) continue;
        ThrownLoot loot;
        loot.def = health ? "HealthDynamic" : "CoinDynamic";  // FUN_004aedd0's definition hashes
        loot.at = world::Translate(origin);
        loot.velocity = {(land[0] - origin[0]) / duration, up, (land[2] - origin[2]) / duration};
        loot.collector = &collector;
        loot.delay = std::lerp(delayMin, delayMax, rng.Unit());
        loot.noCollect = noCollect;
        loot.gravityScale = gravityScale;
        for (int k = 0; k < 3; ++k)
            loot.spin[k] = (spinBase[k] + (2 * rng.Unit() - 1) * spinRange[k]) * pi / 180.0f;
        m_thrownLoot.push_back(std::move(loot));
        ++spawned;
    }
    if (m_host.trace) m_host.trace("prop loot " + source.name + ": " + std::to_string(spawned));
}

namespace {
// FUN_004a5818: the approach's ease (2t^2, then 1 - 2(1 - t)^2)
float ease(float t) { return t < 0.5f ? 2.0f * t * t : 1.0f - 2.0f * (1.0f - t) * (1.0f - t); }

void normalize(float v[3]) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0) v[0] /= l, v[1] /= l, v[2] /= l;
}

// FUN_004a8618: the share of the old direction kept over dt (1 - damping; inside 0.0025..0.9975 the EBOOT's table at
// 0x00aeb804: row floor(retention * 400), column the 60 Hz steps rounded, 1..6 -- the row's retention to that power)
float retained(float damping, float dt) {
    const float keep = 1.0f - damping;
    if (keep < 0.0025f || keep > 0.9975f) return keep;
    const int steps = std::clamp(int(dt * 60.0f + 0.5f), 1, 6);
    return std::pow(float(int(keep * 400.0f)) / 400.0f, float(steps));
}
}  // namespace

// FUN_00202810's entry to the approach (state 5): the way to the anchor, lifted by h_149d1641, turned by a random
// rotation between the definition's two angle sets (three draws of the game's generator: x, y, z)
void Collectibles::startApproach(Drop& d, const float anchor[3]) {
    d.approaching = true;
    d.step = d.elapsed = 0;
    float v[3]{anchor[0] - d.pos[0], anchor[1] - d.pos[1], anchor[2] - d.pos[2]};
    d.startDist2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (d.who) d.completeDist2 = d.who->ItemCollectRadiusSquared();
    if (d.startDist2 >= 1e-5f) normalize(v);
    v[1] += d.lift;
    normalize(v);
    float a[3];
    for (int k = 0; k < 3; ++k) {
        const float u = m_host.unit ? m_host.unit() : 0.0f;
        a[k] = ((d.rotMax[k] - d.rotMin[k]) * u + d.rotMin[k]) * (3.14159265f / 180.0f) * 0.5f;
    }
    const float sx = std::sin(a[0]), cx = std::cos(a[0]), sy = std::sin(a[1]), cy = std::cos(a[1]), sz = std::sin(a[2]), cz = std::cos(a[2]);
    // (the original's quaternion, w negated: q v q*)
    const float qx = cy * cz * sx + sy * sz * cx, qy = sz * cy * sx + sy * cz * cx, qz = sy * cz * sx - sz * cy * cx,
                qw = sx * sy * sz - cx * cy * cz;
    const float tx = 2 * (qy * v[2] - qz * v[1]), ty = 2 * (qz * v[0] - qx * v[2]), tz = 2 * (qx * v[1] - qy * v[0]);
    d.dir[0] = v[0] + qw * tx + (qy * tz - qz * ty);
    d.dir[1] = v[1] + qw * ty + (qz * tx - qx * tz);
    d.dir[2] = v[2] + qw * tz + (qx * ty - qy * tx);
    normalize(d.dir);
}

// FUN_00200d98: a ready item near the player (InitialCollectDist) starts its approach; the approach moves it along its
// direction by a step growing by ApproachAccel^2 dt^2 (at most the maximum speed), eases it toward the anchor over the
// interpolation time and steers its direction toward the anchor; within the completion distance it is collected
void Collectibles::updateDrops(float dt) {
    if (!m_host.world) return;
    world::World& w = *m_host.world;
    // FUN_00200d98 state 8: a collected item whose definition has bit 26 (h_4d058766: the safes' treasures)
    // sends its lifetime "OnSafeTreasureCollectedMsg" (0x6fb423b3) once the app's +0x128214 is clear (the collect
    // script's freeze screen over); bit 27 (h_3c3c51d9) is the hideout treasures' path, not this
    for (auto it = m_safeMessages.begin(); it != m_safeMessages.end();) {
        if (++it->second < 2 || (m_host.busy && m_host.busy())) {
            ++it;
            continue;
        }
        if (world::Entity* e = w.Get(it->first); e && e->lifetime) {
            e->lifetime->ChangeState("OnSafeTreasureCollectedMsg");
            if (m_host.trace) m_host.trace("drop " + e->name + ": OnSafeTreasureCollectedMsg");
        }
        it = m_safeMessages.erase(it);
    }
    if (m_drops.empty()) return;
    for (Drop& d : m_drops) {
        if (d.done) continue;
        world::Entity* e = w.Get(d.entity);
        if (!e) {
            if (m_host.collision) m_host.collision->RemoveItemBody(d.body);
            d.done = true;
            d.entity = -1;
            continue;
        }
        d.life += dt;
        if (d.take >= 0) {
            // A scripted pickpocket item is presented at the end of the clip.
            // A safety-distance pickup uses the next item update.
            if ((d.take -= dt) <= 0) d.life = d.lifeMax + 2.0f, collectDrop(d, *e);
            continue;
        }
        float anchor[3]{};
        const bool player = m_host.playerBone && m_host.playerBone(d.who, d.approachPart, anchor);
        if (!d.approaching) {
            if (m_host.collision && m_host.collision->UpdateItemTransform(w, *e, d.body)) {
                std::copy_n(e->world.m.begin() + 12, 3, d.pos);
                static const bool debug = std::getenv("SLY4_LOOT_DEBUG") != nullptr;
                if (debug && m_host.trace && int(d.life * 2) != int((d.life - dt) * 2))
                    m_host.trace("loot at " + e->name + " " + std::to_string(d.life) + " s: " + std::to_string(d.pos[0]) + " " +
                                 std::to_string(d.pos[1]) + " " + std::to_string(d.pos[2]));
            }
            d.noCollect = std::max(0.0f, d.noCollect - dt);
            // FUN_001ff640 uses the player's origin for acquisition. Pickpocket
            // drops set bit 27 in +0x250, which bypasses the initial radius.
            bool collect = false;
            if (player && d.noCollect <= 0.0f) {
                const float* p = d.who->Position();
                const float dx = p[0] - d.pos[0], dy = p[1] - d.pos[1], dz = p[2] - d.pos[2];
                const float distanceSquared = dx * dx + dy * dy + dz * dz;
                if (m_forceApproach && !d.disableApproach)
                    collect = d.source >= 0 || distanceSquared <= m_initialCollectDist * m_initialCollectDist;
                else if (distanceSquared <= m_safetyDistSquared) {
                    if (m_host.collision) m_host.collision->RemoveItemBody(d.body);
                    d.body = bphys::kNoBody;
                    d.take = 0;
                    continue;
                }
            }
            if (collect) {
                if (m_host.collision) m_host.collision->RemoveItemBody(d.body);
                d.body = bphys::kNoBody;
                startApproach(d, anchor);
                if (e->lifetime) e->lifetime->ChangeState("approach");
                if (std::getenv("SLY4_LOOT_DEBUG") && m_host.trace)
                    m_host.trace("loot approach " + e->name + ": " + std::to_string(std::sqrt(d.startDist2))
                                 + " m at " + std::to_string(d.life) + " s");
            } else if (d.lifeMax > 0 && d.life >= d.lifeMax) {
                if (m_host.collision) m_host.collision->RemoveItemBody(d.body);
                d.done = true;
                w.Remove(d.entity);
                d.entity = -1;
            }
            continue;
        }
        if (!player) continue;
        const float step = std::min(d.step + d.accel * d.accel * dt * dt, d.maxSpeed * dt);
        d.step = std::max(0.0f, step);
        d.elapsed += dt;
        const float t = ease(std::clamp(d.interp > 0 ? d.elapsed / d.interp : 1.0f, 0.0f, 1.0f));
        float to[3];
        for (int k = 0; k < 3; ++k) {
            const float base = d.pos[k] + d.dir[k] * d.step;
            d.pos[k] = (anchor[k] - base) * t + base;
            to[k] = anchor[k] - d.pos[k];
        }
        const float dist2 = to[0] * to[0] + to[1] * to[1] + to[2] * to[2];
        // Updating the base transform keeps World::Advance from resetting the
        // coin to its launch position when it evaluates the animation.
        world::Mat4 pose = world::Translate({d.pos[0], d.pos[1], d.pos[2]});
        if (d.scaleOnApproach && d.startDist2 > d.completeDist2) {
            const float t = std::clamp((dist2 - d.completeDist2) / (d.startDist2 - d.completeDist2), 0.0f, 1.0f);
            const float scale = std::lerp(m_minApproachScale, 1.0f, t);
            pose.at(0, 0) = pose.at(1, 1) = pose.at(2, 2) = scale;
        }
        w.SetTransform(*e, pose);
        if (dist2 > d.completeDist2) {
            // 0x201a60 normalizes the remaining direction before smoothing
            // it with the previous heading in FUN_004a8618.
            normalize(to);
            const float r = retained(d.damping, dt);
            for (int k = 0; k < 3; ++k) d.dir[k] = (to[k] - d.dir[k]) * (1.0f - r) + d.dir[k];
            normalize(d.dir);
            continue;
        }
        collectDrop(d, *e);
    }
    std::erase_if(m_drops, [](const Drop& d) { return d.done; });
}

// FUN_001fff58: an item collected (its lifetime's "collect"; with a collect script the script presents it, else hidden;
// the award)
void Collectibles::collectDrop(Drop& d, world::Entity& entity) {
    world::World& w = *m_host.world;
    world::Entity* e = &entity;
    d.done = true;
    if (e->lifetime) e->lifetime->ChangeState("collect");
    if (d.collectScript.empty()) w.SetVisible(*e, false, true);   // (a collect script shows it in the hand)
    // (with a collect script the script presents it: Common_Collect_Item's freeze screen with the monetary value)
    if (!d.collectScript.empty() && m_host.collectScript)
        m_host.collectScript(d.collectScript, d.who, d.entity, d.source, d.monetary ? d.value : 0);
    // FUN_00483070's "ability": the profile's modifier bit 0 (the safe treasures: SafeTreasureE ->
    // IncreaseDefense, Game.Player.Ability.IncreaseDefense.PercentDamageScaled off every hit a player takes)
    if (!d.ability.empty()) {
        progress::SetModifierBit(progress::ModifierIndex(d.ability), 0, true);
        if (m_host.trace) m_host.trace("drop " + d.def + ": player modifier " + d.ability);
    }
    if (d.safeTreasure) m_safeMessages.push_back({d.entity, 0});
    if (d.monetary) {
        if (m_host.coins) m_host.coins(d.value);
    } else if (d.health) {
        if (m_host.heal) m_host.heal(d.who, d.value);
    } else if (m_host.collected) {
        m_host.collected(d.def);
    }
    if (m_host.trace) m_host.trace("drop " + d.def + " collected" + (d.monetary ? " (+" + std::to_string(d.value) + ")" : ""));
}

void Collectibles::collect(Item& it) {
    it.taken = true;
    world::World& w = *m_host.world;
    world::Entity* e = w.Get(it.entity);
    // the entity's lifetime takes it from here (SlyMask_Lifetime "collect": .Mask_PickUp; Bottle_Lifetime "destroy":
    // hidden, .BottleBreak, the debris)
    if (e && e->lifetime) e->lifetime->ChangeState(it.kind == Item::Mask ? "collect" : "destroy");
    if (e && it.kind != Item::Bottle) w.SetVisible(*e, false, true);
    int count = 0, total = 0;
    if (it.kind == Item::Mask) {
        progress::CollectMask(m_episode, it.spawner);
        if (const progress::EpisodeInfo* ep = progress::Data().Episode(m_episode)) total = int(ep->masks.size());
        if (progress::Loaded()) count = int(progress::Current().episodes[m_episode].masks.size());
    } else {
        progress::CollectBottle(m_episode, it.index);
        total = kBottles;
        if (progress::Loaded())
            for (uint32_t b = progress::Current().episodes[m_episode].bottles; b; b &= b - 1) ++count;
    }
    showCounter(it.kind == Item::Mask, count, total);
    if (m_host.trace)
        m_host.trace(std::string(it.kind == Item::Mask ? "mask " : "bottle ") + it.spawner + " collected (" + std::to_string(count) + " / " +
                     std::to_string(total) + ")");
    // the profile's notify flags (block 0x15c, DAT_00f6453c's names: bit 8 "MaskExtras", bit 9 "BottlesSafe"), set the
    // first time and kept in the save
    if (it.kind == Item::Mask) {
        // FUN_002e58c8: after the mask's bit and the masks' awards, the first one ever asks about the Extras
        if (!progress::NotifyFlag("MaskExtras", -1)) {
            progress::NotifyFlag("MaskExtras", 1);
            if (m_host.trace) m_host.trace("notify: first mask");
            if (m_host.firstMask) m_host.firstMask();
        }
    } else {
        // FUN_002e70b8: the episode's last bottle (the count reaching its total, DAT_00f64c24), then the first bottle
        // ever: the Tip HUD (FUN_0036735c, HUD hash 0x1447b "Tip") for 6 s each
        if (total > 0 && count >= total) ape::Hud_Show("Tip", "$STR_NOTIFY_LAST_BOTTLE", 6.0f);
        if (!progress::NotifyFlag("BottlesSafe", -1)) {
            progress::NotifyFlag("BottlesSafe", 1);
            if (m_host.trace) m_host.trace("notify: first bottle");
            ape::Hud_Show("Tip", "$STR_NOTIFY_FIRST_BOTTLE", 6.0f);
        }
    }
}

void Collectibles::showCounter(bool mask, int count, int total) {
    const char* hud = mask ? "MaskCounter" : "BottleCounter";
    if (ape::Hud_Find(hud)) {
        ape::Hud_Show(hud, std::to_string(count));
        const std::string frame = std::string("InGame.3DElements.Counter.") + (mask ? "Mask" : "Bottle") + ".Text.3DText_Msg_Denominator";
        if (gui::Widget* d = gui::Gui_Find(frame)) d->SetString(std::to_string(total));
    }
}

bool Collectibles::Counts(int* bottles, int* bottlesTotal, int* masks, int* masksTotal) const {
    if (m_episode.empty() || !progress::Ready()) return false;
    const progress::EpisodeInfo* ep = progress::Data().Episode(m_episode);
    if (!ep) return false;
    *bottles = *masks = 0;
    *bottlesTotal = ep->bottles, *masksTotal = int(ep->masks.size());
    if (progress::Loaded())
        if (auto it = progress::Current().episodes.find(m_episode); it != progress::Current().episodes.end()) {
            for (uint32_t b = it->second.bottles; b; b &= b - 1) ++*bottles;
            *masks = int(it->second.masks.size());
        }
    return true;
}

void Collectibles::ShowCounters() {
    if (m_episode.empty() || !progress::Ready()) return;
    const progress::EpisodeInfo* ep = progress::Data().Episode(m_episode);
    if (!ep || ep->bottles <= 0) return;
    int count = 0;
    if (progress::Loaded())
        if (auto it = progress::Current().episodes.find(m_episode); it != progress::Current().episodes.end())
            for (uint32_t b = it->second.bottles; b; b &= b - 1) ++count;
    showCounter(false, count, ep->bottles);
}

}  // namespace cane::sly4
