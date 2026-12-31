// The level's teleporters and their contextual icons: see teleporters.h.
#include "teleporters.h"

#include <cstdio>

#include "director.h"
#include "name_hash.h"
#include "tuning.h"
#include "xmb.h"

#include <cmath>
#include <utility>

namespace cane::sly4 {

namespace {

// FUN_00266e6c's table 0xad4d54: the state names the Interact component sends its entity's lifetime
const char* const kStateNames[] = {"available", "inRange" /* 0x9f632718 */, "active", "disabled", "inactive"};

const char* text(const ape::XmbNode& n, const char* key) {
    const char* v = n.GetString(key);
    return v ? v : "";
}

}  // namespace

ape::XmbNode InteractOf(const world::EntityDef& def) {
    static const uint32_t kInteract = ape::HashName("Interact"), kComponent = ape::HashName("component"),
                          kComponents = ape::HashName("components"), kName = ape::HashName("Name");
    if (!def.node) return {};
    const ape::XmbNode ents = def.node.Parent().Parent();
    for (ape::XmbNode cs = def.node.FirstChild(kComponents); cs; cs = cs.NextSibling(kComponents))
        for (ape::XmbNode c = cs.FirstChild(kComponent); c; c = c.NextSibling(kComponent)) {
            const char* name = c.GetString(kName);
            if (!name || !ents) continue;
            for (ape::XmbNode all = ents.FirstChild(kComponents); all; all = all.NextSibling(kComponents))
                for (ape::XmbNode i = all.FirstChild(kInteract); i; i = i.NextSibling(kInteract))
                    if (const char* n = i.GetString(kName); n && ape::HashName(n) == ape::HashName(name)) return i;
        }
    return {};
}

InteractDef ParseInteract(const ape::XmbNode& n) {
    InteractDef d;
    if (!n) return d;
    constexpr float kDeg = 0.017453292f;
    const float zero[3]{0, 0, 0};
    n.GetVec3(0x3b6c1f30u, d.offset, zero);
    if (n.GetVec3(0x98db3873u, d.euler, zero) == 0)
        for (float& a : d.euler) a *= kDeg;
    if (n.GetFloat(0xd98b80dcu, &d.distSq, -1.0f) == 0 && d.distSq > 0) d.distSq *= d.distSq;
    if (n.GetFloat(0x7d2b8cf8u, &d.angle, -1.0f) == 0) d.angle *= kDeg * 0.5f;
    if (n.GetFloat(0x17a28676u, &d.facing, -1.0f) == 0) d.facing *= kDeg * 0.5f;
    // the definition's flags (+0x58: StartAvailable bit 31, NoReuse 30, Instant 29, h_2ec1e492 28, h_d499961c 27,
    // h_7ec7743b 26, h_10823996 25, h_efdcc30c 24, h_0cd89539 23), FUN_002587c0 copies bits 23..30 one bit up
    static const uint32_t kFlags[] = {0xa9991533u, 0x9f79b1c1u, 0x2ec1e492u, 0xd499961cu,
                                      0x7ec7743bu, 0x10823996u, 0xefdcc30cu, 0x0cd89539u};
    for (int i = 0; i < 8; ++i) {
        bool on = false;
        n.GetBool(kFlags[i], &on, false);
        if (on) d.flags |= 1u << (31 - i);
    }
    // the character list: each <h_51609aaa Name> movement kind from the table 0xad4084 (default: ground alone)
    static const uint32_t kKinds[] = {0x0024a738u /* None */, 0x7dd0cd87u /* ground */, 0x0000fd2au /* air */,
                                      0x03d3ce95u /* climb */, 0x03d66c07u /* crawl */, 0x9ea8bd98u, 0x419905dfu};
    for (ape::XmbNode c = n.FirstChild(0x51609aaau); c; c = c.NextSibling(0x51609aaau)) {
        const char* name = c.GetString(ape::HashName("Name"));
        if (!name) continue;
        for (uint32_t k = 0; k < 7; ++k)
            if (ape::HashName(name) == kKinds[k]) {
                d.moveMask |= 1u << k;
                break;
            }
    }
    if (const char* t = n.GetString(0x6e2ee341u)) d.text = t;
    n.GetFloat(0x3a20269eu, &d.minTime, 0.0f);
    return d;
}

namespace {
// FUN_002b79f8's interact frame: the quaternion of the turn (its half angles, as the code combines them) with OFFSET,
// FUN_00553b10's rows, in the entity's frame: the frame's z row and its origin
void interactFrame(const InteractDef& d, const world::Mat4& e, float z[3], float o[3]) {
    const float sx = std::sin(d.euler[0] * 0.5f), cx = std::cos(d.euler[0] * 0.5f);
    const float sy = std::sin(d.euler[1] * 0.5f), cy = std::cos(d.euler[1] * 0.5f);
    const float sz = std::sin(d.euler[2] * 0.5f), cz = std::cos(d.euler[2] * 0.5f);
    // (qy . qz . qx; FUN_00734560 / FUN_00734670 are the octant polynomial cos / sin, std::cos / std::sin to 1e-7)
    const float qx = cx * sy * sz + sx * cy * cz, qy = cx * sy * cz + sx * cy * sz;
    const float qz = cx * cy * sz - sx * sy * cz, qw = cx * cy * cz - sx * sy * sz;
    const float lz[3]{(qx * qz + qw * qy) * 2, (qy * qz - qw * qx) * 2, -((qx * qx + qy * qy) * 2 - 1)};
    for (int r = 0; r < 3; ++r) {
        z[r] = e.at(r, 0) * lz[0] + e.at(r, 1) * lz[1] + e.at(r, 2) * lz[2];
        o[r] = e.at(r, 0) * d.offset[0] + e.at(r, 1) * d.offset[1] + e.at(r, 2) * d.offset[2] + e.at(r, 3);
    }
}
}  // namespace

world::Vec3 InteractPoint(const InteractDef& def, const world::Mat4& entity) {
    return entity.point({def.offset[0], def.offset[1], def.offset[2]});
}

bool InteractTest(const InteractDef& d, const world::Mat4& entity, const float centre[3], const float forward[3],
                  int moveKind) {
    if (moveKind < 0 || moveKind > 7 || !(d.moveMask & (1u << moveKind))) return false;
    if (!(d.distSq > 0) && !(d.angle >= 0)) return true;
    float z[3], o[3];
    interactFrame(d, entity, z, o);
    const float v[3]{o[0] - centre[0], o[1] - centre[1], o[2] - centre[2]};
    const float l2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (d.distSq > 0 && !(l2 <= d.distSq)) return false;
    if (!(d.angle >= 0)) return true;
    const float k = 1.0f / std::sqrt(l2);
    const float n[3]{v[0] * k, v[1] * k, v[2] * k};
    const float dot = n[0] * z[0] + n[1] * z[1] + n[2] * z[2];
    // (the dot from the interact frame's front, unless bit 25 lets it be used from either side)
    if (!(dot < 0 || !(d.flags >> 25 & 1))) return false;
    const float c = std::fmax(-1.0f, std::fmin(1.0f, dot));
    if (!(3.1415927f - std::acos(c) <= d.angle)) return false;
    if (d.facing > 0 && n[0] * forward[0] + n[1] * forward[1] + n[2] * forward[2] < std::cos(d.facing)) return false;
    return true;
}

size_t Teleporters::Load(world::World& w, const std::vector<std::unique_ptr<ape::XmblDocument>>& gameplayDocs) {
    // (a new level's world: the last level's entities went with its world)
    m_teleporters.clear(), m_character.clear();
    static const uint32_t kTeleporterTag = ape::HashName("Sly_Teleporter");
    for (const auto& doc : gameplayDocs) {
        const ape::XmbNode root = doc->FindRoot("GAMEPLAY");
        for (ape::XmbNode n = root ? root.FirstChild("node") : ape::XmbNode(); n; n = n.NextSibling("node")) {
            if (ape::HashName(text(n, "Type")) != kTeleporterTag) continue;
            const std::string def = text(n, "TeleporterDef");
            bool spawnOnCreate = true, alwaysHide = false;
            n.GetBool(ape::HashName("SpawnOnCreate"), &spawnOnCreate, true);
            n.GetBool(ape::HashName("AlwaysHideContextual"), &alwaysHide, false);
            const world::EntityDef* d = w.Def(def);
            if (!d) continue;
            const ape::XmbNode interact = InteractOf(*d);
            for (ape::XmbNode a = n.FirstChild("association"); a; a = a.NextSibling("association")) {
                const std::string at = text(a, "Value");
                const hp::Instance* in = w.Instance(at);
                if (!in || find(at)) continue;   // ("Cannot find the teleporter object instance (%s) ...")
                world::Entity* e = w.Spawn(def, w.InstanceWorld(*in), at);
                if (!e) continue;
                // (its lifetime from the spawn, as the entity manager starts it: Teleporter_Lifetime's "spawn")
                w.StartPendingLifetime(e->id);
                Teleporter t;
                t.name = at, t.entity = e->id, t.alwaysHide = alwaysHide;
                bool startAvailable = true;
                if (interact) {
                    interact.GetBool(ape::HashName("NoReuse"), &t.noReuse, false);
                    interact.GetBool(ape::HashName("StartAvailable"), &startAvailable, true);
                    t.noContextual = (ParseInteract(interact).flags >> 26 & 1) != 0;
                }
                t.state = startAvailable ? 0 : 3;
                // the destination (FUN_0043eb68's tag fields, FUN_001eb478 into the entity)
                n.GetBool(ape::HashName("NoTeleport"), &t.noTeleport, false);
                n.GetBool(ape::HashName("DestControllableCurrentPlayer"), &t.dest.currentPlayer, false);
                t.dest.level = text(n, "DestLevel");
                t.dest.spawnPoint = text(n, "DestLevelSpawnPoint");
                t.dest.controllable = text(n, "DestControllable");
                m_teleporters.push_back(std::move(t));
                if (!spawnOnCreate) Enable(w, at, false);
            }
        }
    }
    return m_teleporters.size();
}

std::vector<std::string> Teleporters::Describe(world::World& w) const {
    std::vector<std::string> out;
    for (const Teleporter& t : m_teleporters) {
        char line[256];
        const world::Entity* e = w.Get(t.entity);
        std::snprintf(line, sizeof line, "teleporter %s at %.1f %.1f %.1f%s%s%s", t.name.c_str(), e ? e->world.at(0, 3) : 0.0f,
                      e ? e->world.at(1, 3) : 0.0f, e ? e->world.at(2, 3) : 0.0f, t.noTeleport ? " (no teleport)" : " to ",
                      t.noTeleport ? "" : t.dest.level.c_str(), t.noTeleport || t.dest.spawnPoint.empty() ? "" : (" @" + t.dest.spawnPoint).c_str());
        out.push_back(line);
    }
    return out;
}

void Teleporters::Clear(world::World& w) {
    for (const Teleporter& t : m_teleporters) {
        if (w.Get(t.contextual)) w.Remove(t.contextual);
        if (t.owned && w.Get(t.entity)) w.Remove(t.entity);
    }
    m_teleporters.clear();
    m_character.clear();
}

const Teleporters::Teleporter* Teleporters::find(const std::string& name) const {
    const uint32_t h = ape::HashName(name);
    for (const Teleporter& t : m_teleporters)
        if (ape::HashName(t.name) == h) return &t;
    return nullptr;
}

void Teleporters::setState(world::World& w, Teleporter& t, int state) {
    t.state = state;
    world::Entity* e = w.Get(t.entity);
    if (!e || !kStateNames[state]) return;
    if (e->lifetime) e->lifetime->ChangeState(kStateNames[state]);
    else if (e->lifetimePending) e->pendingLifetimeState = kStateNames[state];
}

void Teleporters::Enable(world::World& w, const std::string& name, bool on) {
    Teleporter* t = find(name);
    if (!t) return;
    world::Entity* e = w.Get(t->entity);
    if (!e) return;
    w.SetVisible(*e, on);
    t->enabled = on;
    // FUN_002b81fc: the lifetime's Contextual object
    if (e->lifetime)
        if (world::Entity* c = w.Get(e->lifetime->Object("Contextual"))) w.SetVisible(*c, on && !t->alwaysHide, true);
}

bool Teleporters::Usable(const std::string& name) const {
    const Teleporter* t = find(name);
    return !t || (t->enabled && t->state < 2);
}

bool Teleporters::Use(world::World& w, const std::string& name) {
    Teleporter* t = find(name);
    if (!t) return true;   // (not a teleporter: the goal's own use)
    if (!t->enabled || t->state >= 2) return false;
    // FUN_002b72dc: "active"; the teleport done (NoTeleport: at once), FUN_002b719c: "disabled" with NoReuse, else
    // "available" again
    setState(w, *t, 2);
    setState(w, *t, t->noReuse ? 3 : 0);
    return true;
}

void Teleporters::AddInteract(world::World& w, const std::string& name, int entity, int state) {
    const world::Entity* e = w.Get(entity);
    if (!e || !e->def || find(name)) return;
    Teleporter t;
    t.name = name, t.entity = entity, t.owned = false, t.state = state;
    if (const ape::XmbNode interact = InteractOf(*e->def)) {
        interact.GetBool(ape::HashName("NoReuse"), &t.noReuse, false);
        t.noContextual = (ParseInteract(interact).flags >> 26 & 1) != 0;
    }
    m_teleporters.push_back(std::move(t));
    // (a new character's contextuals are made by Update; this one gets the current character's at once)
    if (!m_character.empty()) m_character.clear();
}

bool Teleporters::Begin(world::World& w, const std::string& name) {
    Teleporter* t = find(name);
    if (!t || !t->enabled || t->state >= 2) return false;
    setState(w, *t, 2);
    return true;
}

void Teleporters::Done(world::World& w, const std::string& name) {
    if (Teleporter* t = find(name); t && (t->state == 2 || t->state == 0)) setState(w, *t, t->noReuse ? 3 : 0);
}

void Teleporters::Release(world::World& w, const std::string& name) {
    if (Teleporter* t = find(name)) setState(w, *t, 0);
}

void Teleporters::JobRunning(world::World& w) {
    // (the entity named Steleporter_Hideout, h_e07dd018, when its entity flag +0xc8 bit 1 is set: every teleporter)
    const Teleporter* t = find("Steleporter_Hideout");
    world::Entity* e = t ? w.Get(t->entity) : nullptr;
    if (!e) return;
    if (e->lifetime) e->lifetime->ChangeState("IsInJob");
    else if (e->lifetimePending) e->pendingLifetimeState = "IsInJob";
}

void Teleporters::ClearListed() {
    for (Teleporter& t : m_teleporters) t.listed = false;
}

void Teleporters::Listed(const std::string& name) {
    if (Teleporter* t = find(name)) t->listed = true;
}

void Teleporters::createContextual(world::World& w, Teleporter& t, const std::string& def) {
    world::Entity* e = w.Get(t.entity);
    if (!e) return;
    if (w.Get(t.contextual)) w.Remove(t.contextual);
    t.contextual = -1;
    // (an entity adopted this frame -- the safe -- starts its lifetime with the world's next update: made then)
    t.contextualPending = !e->lifetime && e->lifetimePending;
    // (only for a lifetime that has a "Contextual" object)
    if (!e->lifetime || !e->lifetime->objects.count(ape::HashName("Contextual"))) return;
    if (!def.empty() && !t.noContextual) {
        const world::Vec3 at{e->world.at(0, 3), e->world.at(1, 3), e->world.at(2, 3)};
        if (world::Entity* c = w.SpawnGeom(def, world::Translate(at), "Contextual_" + t.name)) {
            t.contextual = c->id;
            w.SetVisible(*c, t.state < 2 && t.enabled && !t.alwaysHide, true);
        }
    }
    e->lifetime->objects[ape::HashName("Contextual")] = t.contextual;
    e->lifetime->ChangeState("onContextualCreated");
}

void Teleporters::Update(world::World& w, const Tuning& tuning, const std::string& character) {
    if (character != m_character) {
        m_character = character;
        m_contextualDef = tuning.String(("Game.Contextual." + character).c_str());
        for (Teleporter& t : m_teleporters) createContextual(w, t, m_contextualDef);
    }
    for (Teleporter& t : m_teleporters)
        if (t.contextualPending)
            if (const world::Entity* e = w.Get(t.entity); e && e->lifetime) createContextual(w, t, m_contextualDef);
    // FUN_002b70bc (an enabled component's update): its state sent once at the first
    // then "inRange" while a player's Interact list holds it, "available" again when none does
    for (Teleporter& t : m_teleporters) {
        if (!t.enabled) continue;
        if (!std::exchange(t.started, true)) setState(w, t, t.state);
        if (t.state == 0 && t.listed) setState(w, t, 1);
        else if (t.state == 1 && !t.listed) setState(w, t, 0);
    }
}

}  // namespace cane::sly4
