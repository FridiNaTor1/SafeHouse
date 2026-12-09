// The level's spawners as the original's spawn manager runs them. See spawners.h.
#include "spawners.h"

#include "scene.h"
#include "xmbl.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

namespace cane::sly4 {
namespace {

const char* str(const ape::XmbNode& n, const char* name) { return n.GetString(ape::HashName(name)); }

float num(const ape::XmbNode& n, const char* name, float def) {
    if (const char* s = str(n, name)) return *s ? std::strtof(s, nullptr) : def;
    float v = def;
    n.GetFloat(ape::HashName(name), &v, def);
    return v;
}

bool flag(const ape::XmbNode& n, const char* name, bool def) {
    if (const char* s = str(n, name)) return *s ? std::atoi(s) != 0 : def;
    bool v = def;
    n.GetBool(ape::HashName(name), &v, def);
    return v;
}

std::string text(const ape::XmbNode& n, const char* name) {
    const char* s = str(n, name);
    return s ? s : "";
}

// SpawnMode / its group's: 0 SpawnAtBegining (the default), 1 SpawnBaseOnTrigger, 2 SpawnBaseOnScript
int spawnMode(const ape::XmbNode& n) {
    uint32_t h = ape::HashName("SpawnAtBegining");
    if (const char* s = str(n, "SpawnMode")) h = ape::HashName(s);
    else n.GetU32(ape::HashName("SpawnMode"), &h, h);
    if (h == ape::HashName("SpawnBaseOnTrigger")) return 1;
    if (h == ape::HashName("SpawnBaseOnScript")) return 2;
    return 0;
}

}  // namespace

void Spawners::trace(const char* fmt, ...) const {
    if (!m_host.trace) return;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    m_host.trace(line);
}

void Spawners::Clear() {
    m_spawners.clear(), m_groups.clear(), m_byName.clear(), m_groupByName.clear();
}

const hp::Instance* Spawners::instanceOf(uint32_t nameHash) const {
    if (!m_host.scene) return nullptr;
    const auto it = m_host.scene->instanceByName.find(nameHash);
    if (it != m_host.scene->instanceByName.end()) return &m_host.scene->instances[size_t(it->second)];
    for (const hp::Instance& in : m_host.scene->instances)
        if (in.nameHash == nameHash) return &in;
    return nullptr;
}

size_t Spawners::Load(const std::vector<std::unique_ptr<ape::XmblDocument>>& docs) {
    Clear();
    m_debug = std::getenv("SLY4_SPAWN_DEBUG") != nullptr;
    for (const auto& doc : docs) {
        const auto root = doc->FindRoot("GAMEPLAY");
        for (auto n = root ? root.FirstChild("node") : ape::XmbNode(); n; n = n.NextSibling("node")) {
            const uint32_t type = ape::HashName(text(n, "Type"));
            const bool ai = type == ape::HashName("Sly_AISpawner"), entity = type == ape::HashName("Sly_EntitySpawner");
            if (type == ape::HashName("Sly_SpawnerGroup")) {
                // FUN_00455614 / FUN_00455748: a group per associated instance
                for (auto a = n.FirstChild("association"); a; a = a.NextSibling("association")) {
                    Group g;
                    g.instance = text(a, "Value"), g.nameHash = ape::HashName(g.instance);
                    if (!instanceOf(g.nameHash) || m_groupByName.count(g.nameHash)) continue;
                    g.maxSpawns = int(num(n, "MaxSpawns", 0)), g.limit = int(num(n, "LimitSpawnCount", 0));
                    g.minHeavies = int(num(n, "MinHeavies", 0)), g.minLights = int(num(n, "MinLights", 0));
                    g.minDist = num(n, "MinDistFromPlayer", 0), g.mode = spawnMode(n);
                    m_groupByName[g.nameHash] = int(m_groups.size());
                    m_groups.push_back(std::move(g));
                }
                continue;
            }
            if (!ai && !entity) continue;
            for (auto a = n.FirstChild("association"); a; a = a.NextSibling("association")) {
                Spawner s;
                s.instance = text(a, "Value"), s.nameHash = ape::HashName(s.instance), s.ai = ai;
                if (m_byName.count(s.nameHash)) continue;
                // FUN_004551e8
                s.def = text(n, "EntityDefName"), s.objName = text(n, "SpawnObjName");
                s.setting = text(n, "SpawnAISettingName"), s.alt1 = text(n, "AISettingNameAlt1"), s.alt2 = text(n, "AISettingNameAlt2");
                s.forceSpawnerName = flag(n, "ForceUseSpawnerNameAsObjName", false);
                s.track = flag(n, "TrackSpawnedObjects", true), s.keep = flag(n, "IsKeepRespawn", false);
                s.field = flag(n, "IsSpawnField", false), s.centerPlane = flag(n, "UseSpawnFieldCenterPlane", false);
                s.groupField = flag(n, "UseSpawnerGroupSpawnField", false), s.lockY = flag(n, "LockToWorldY", false);
                s.burst = int(num(n, "NumOfSpawnBurst", 1)), s.limit = int(num(n, "LimitSpawnCount", 1));
                if (s.limit == 0 && !s.keep) s.limit = 1;
                if (s.limit == 1 && s.keep) s.limit = 0;
                else if (s.limit > 0 && s.limit < s.burst) s.limit = s.burst;
                s.mode = spawnMode(n);
                s.probability = num(n, "SpawnProbability", 100), s.spawnDelay = num(n, "SpawnDelayTime", 0);
                s.randomTime = num(n, "RandomSpawnTime", 0), s.respawn = num(n, "RespawnDelayTime", 0.5f);
                s.spawnRadius = num(n, "SpawnRadius", 0), s.noSpawnRadius = num(n, "NoSpawnRadius", 0);
                s.groupName = text(n, "SpawnerGroup");
                m_byName[s.nameHash] = int(m_spawners.size());
                m_spawners.push_back(std::move(s));
            }
        }
    }
    // the group instances' child points first (FUN_00455748), then a spawner's SpawnerGroup, else its parent point's
    // group (FUN_00451b90); the original prepends to the group's list
    if (m_host.scene) {
        const auto& inst = m_host.scene->instances;
        for (size_t gi = 0; gi < m_groups.size(); ++gi) {
            const auto it = m_host.scene->instanceByName.find(m_groups[gi].nameHash);
            if (it == m_host.scene->instanceByName.end()) continue;
            for (const hp::Instance& in : inst)
                if (in.parent == it->second)
                    if (const auto s = m_byName.find(in.nameHash); s != m_byName.end() && m_spawners[size_t(s->second)].group < 0) {
                        m_spawners[size_t(s->second)].group = int(gi);
                        m_groups[gi].members.insert(m_groups[gi].members.begin(), s->second);
                    }
        }
        for (size_t si = 0; si < m_spawners.size(); ++si) {
            Spawner& s = m_spawners[si];
            int g = -1;
            if (!s.groupName.empty()) {
                if (const auto it = m_groupByName.find(ape::HashName(s.groupName)); it != m_groupByName.end()) g = it->second;
            } else if (s.group < 0) {
                const hp::Instance* in = instanceOf(s.nameHash);
                if (in && in->parent >= 0)
                    if (const auto it = m_groupByName.find(inst[size_t(in->parent)].nameHash); it != m_groupByName.end()) g = it->second;
            }
            if (g < 0 || g == s.group) continue;
            if (s.group >= 0) std::erase(m_groups[size_t(s.group)].members, int(si));
            s.group = g;
            m_groups[size_t(g)].members.insert(m_groups[size_t(g)].members.begin(), int(si));
        }
    }
    for (Spawner& s : m_spawners)
        if (s.group >= 0) s.mode = m_groups[size_t(s.group)].mode;   // FUN_00455bc8: a member starts with its group
    trace("spawners: %zu, groups %zu", m_spawners.size(), m_groups.size());
    return m_spawners.size();
}

size_t Spawners::Start() {
    size_t n = 0;
    // FUN_00455bc8: a spawner at the beginning activates (and runs its first frame with the manager's)
    for (Spawner& s : m_spawners)
        if (s.mode == 0 && !s.deactivated && activate(s)) ++n;
    // FUN_00454340: a group at the beginning: its members activated, MaxSpawns picks at once (every member when it has
    // neither MaxSpawns nor LimitSpawnCount), the distance to the player ignored
    for (Group& g : m_groups) {
        if (g.mode != 0) continue;
        for (int m : g.members) activate(m_spawners[size_t(m)]);
        int count = g.maxSpawns;
        if (g.limit == 0 && count == 0) count = int(g.members.size());
        for (int k = 0; k < count; ++k)
            if (const int m = pick(g, true); m >= 0) spawn(m);
    }
    for (Spawner& s : m_spawners)
        if (s.active) frame(s, 0);
    return n;
}

int Spawners::Entity(uint32_t nameHash) const {
    const auto it = m_byName.find(nameHash);
    return it == m_byName.end() ? -1 : m_spawners[size_t(it->second)].last;
}

size_t Spawners::Alive() const {
    size_t n = 0;
    for (const Spawner& s : m_spawners) n += s.objs.size();
    return n;
}

bool Spawners::point(const Spawner& s, float out[3]) const {
    const hp::Instance* in = nullptr;
    if (s.field && s.groupField && s.group >= 0) in = instanceOf(m_groups[size_t(s.group)].nameHash);
    if (!in) in = instanceOf(s.nameHash);
    if (!in || !m_host.instanceWorld) return false;
    const agl::Mat4 m = m_host.instanceWorld(*in);
    out[0] = m.at(0, 3), out[1] = m.at(1, 3), out[2] = m.at(2, 3);
    return true;
}

// FUN_00453370: SpawnRadius (the player within it), NoSpawnRadius (the player outside it; an AI spawner with a limit
// other than 1: AI.DefaultNoSpawnDist when 0)
bool Spawners::radiusOk(const Spawner& s) const {
    float no = s.noSpawnRadius;
    const float within = s.spawnRadius;
    if (no == 0 && s.ai && s.limit != 1) no = m_host.defaultNoSpawnDist;
    if (within <= 0 && no <= 0) return true;
    const float* p = m_host.player ? m_host.player() : nullptr;
    float at[3];
    if (!p || !point(s, at)) return false;
    const float d2 = (p[0] - at[0]) * (p[0] - at[0]) + (p[1] - at[1]) * (p[1] - at[1]) + (p[2] - at[2]) * (p[2] - at[2]);
    if (within > 0 && d2 >= within * within) return false;
    return no <= 0 || no * no < d2;
}

// (FUN_004536e0 / FUN_00453a88: the spawner's point against the camera's planes, 2 m to spare)
bool Spawners::inView(const Spawner& s) const {
    float at[3];
    const hp::Instance* in = instanceOf(s.nameHash);
    if (!in || !m_host.instanceWorld || !m_host.inView) return false;
    const agl::Mat4 m = m_host.instanceWorld(*in);
    at[0] = m.at(0, 3), at[1] = m.at(1, 3), at[2] = m.at(2, 3);
    return m_host.inView(at, 2.0f);
}

bool Spawners::activate(Spawner& s) {
    if (s.active) return false;
    if (s.probability < 100 && s.probability < unit() * 100.0f) return false;
    s.active = true, s.deactivated = false;
    // FUN_00455c98
    s.delay = 0;
    if (s.spawnDelay > 0) s.delay = s.spawnDelay;
    if (s.randomTime > 0) s.delay += s.randomTime * unit();
    return true;
}

void Spawners::deactivate(Spawner& s, bool despawn) {
    s.active = false, s.deactivated = true;
    if (despawn) s.despawn = true;
}

bool Spawners::Deactivate(const std::string& name) {
    const auto it = m_byName.find(ape::HashName(name));
    if (it == m_byName.end()) return false;
    deactivate(m_spawners[size_t(it->second)], false);
    return true;
}

bool Spawners::Enable(const std::string& name, bool on) {
    const uint32_t h = ape::HashName(name);
    if (const auto it = m_byName.find(h); it != m_byName.end()) {
        Spawner& s = m_spawners[size_t(it->second)];
        if (!on) {
            deactivate(s, true);
            frame(s, 0);   // (the despawn at once)
            return true;
        }
        // the director's EnableSpawner: the activation; the spawn comes with the spawner's frame (run now, as the
        // group's enable does: the collectibles want their object at once)
        if (activate(s)) frame(s, 0);
        return true;
    }
    if (const auto it = m_groupByName.find(h); it != m_groupByName.end()) {
        Group& g = m_groups[size_t(it->second)];
        if (!on) {
            for (int m : g.members) deactivate(m_spawners[size_t(m)], true), frame(m_spawners[size_t(m)], 0);
            return true;
        }
        // FUN_00456588: without MaxSpawns every member activated and its frame run, else MaxSpawns picks
        if (g.maxSpawns == 0) {
            for (int m : g.members) {
                Spawner& s = m_spawners[size_t(m)];
                activate(s);
                frame(s, 0);
            }
        } else {
            for (int k = 0; k < g.maxSpawns; ++k)
                if (const int m = pick(g, true); m >= 0) spawn(m);
        }
        return true;
    }
    return false;
}

// FUN_00453a88: from a random member on (and round), the first that may spawn now
int Spawners::pick(Group& g, bool ignoreDist) {
    const int count = int(g.members.size());
    if (count == 0) return -1;
    const int start = std::min(count - 1, int(unit() * float(count)));
    const float* p = m_host.player ? m_host.player() : nullptr;
    if (!p && m_host.camera) p = m_host.camera();
    const float minD2 = g.minDist > 0 ? g.minDist * g.minDist : 0;
    for (int k = 0; k < count; ++k) {
        const int m = g.members[size_t((start + k) % count)];
        Spawner& s = m_spawners[size_t(m)];
        if (!s.active) continue;
        if (s.track && s.tracked() >= s.burst) continue;
        if (s.limit != 0 && s.spawned >= s.limit) continue;
        if (s.offscreen && inView(s)) continue;
        if (minD2 > 0 && !ignoreDist && p) {
            float at[3];
            if (!point(s, at)) continue;
            const float d2 = (p[0] - at[0]) * (p[0] - at[0]) + (p[1] - at[1]) * (p[1] - at[1]) + (p[2] - at[2]) * (p[2] - at[2]);
            if (d2 < minD2) continue;
        }
        if (!s.ai) return m;
        if (g.lights < g.minLights && g.heavies < g.minHeavies) return m;
        if (s.setting.empty() || !m_host.heavy) return m;
        const bool heavy = m_host.heavy(s.setting);
        if (g.minHeavies <= g.heavies || heavy) {
            if (g.minLights <= g.lights) return m;
            if (!heavy) return m;
        }
    }
    return -1;
}

// FUN_004536e0
void Spawners::frame(Spawner& s, float dt) {
    // (an object's end: FUN_00455f74 is the entity's destruction callback in the original)
    for (size_t k = 0; k < s.objs.size();)
        if (m_host.gone && m_host.gone(s.objs[k].id)) ended(s, k);
        else ++k;
    // a deactivation's despawn: the tracked objects removed (their ends then count for the group)
    if (s.despawn) {
        s.despawn = false;
        if (s.track)
            for (size_t k = 0; k < s.objs.size();)
                if (s.objs[k].tracked) {
                    --s.spawned;
                    s.objs[k].tracked = false;
                    if (m_host.remove) m_host.remove(s.objs[k].id);
                    ended(s, k);
                } else {
                    ++k;
                }
    }
    if (!s.active) return;
    if (s.delay > 0) {
        s.delay -= dt;
        return;
    }
    if (s.timer > 0) {
        s.timer -= dt;
        return;
    }
    if (s.group >= 0 && m_groups[size_t(s.group)].maxSpawns > 0) return;
    if (s.track && s.tracked() >= s.burst) return;
    if (s.limit != 0 && s.spawned >= s.limit) return;
    if (s.offscreen && inView(s)) return;
    if (!radiusOk(s)) return;
    if (spawn(int(&s - m_spawners.data()))) s.timer = s.respawn;
}

// FUN_00455f74
void Spawners::ended(Spawner& s, size_t k) {
    const Spawner::Obj o = s.objs[k];
    if (o.tracked && s.track && s.tracked() == s.burst) s.timer = s.respawn;
    if (s.group >= 0) {
        Group& g = m_groups[size_t(s.group)];
        --g.alive;
        if (s.ai) o.heavy ? --g.heavies : --g.lights;
    }
    s.objs[k] = s.objs.back(), s.objs.pop_back();
    if (m_debug) trace("spawner %s: an object ended (%d tracked, %d spawned)", s.instance.c_str(), s.tracked(), s.spawned);
}

// FUN_00452078
bool Spawners::spawn(int index) {
    Spawner& s = m_spawners[size_t(index)];
    const hp::Instance* in = instanceOf(s.nameHash);
    if (!in || !m_host.instanceWorld || !m_host.spawn) return false;
    agl::Mat4 at = m_host.instanceWorld(*in);
    // the spawner's axes without their scale (the frame the entity gets)
    for (int c = 0; c < 3; ++c) {
        const float l = std::sqrt(at.at(0, c) * at.at(0, c) + at.at(1, c) * at.at(1, c) + at.at(2, c) * at.at(2, c));
        if (l > 1e-6f)
            for (int r = 0; r < 3; ++r) at.at(r, c) /= l;
    }
    // FUN_00451ea0: a spawn field's point (a random point in the point definition's box, in the spawner's frame)
    SpawnField field;
    const SpawnField* fromField = nullptr;
    if (s.field) {
        const hp::Instance* box = in;
        if (s.groupField && s.group >= 0)
            if (const hp::Instance* g = instanceOf(m_groups[size_t(s.group)].nameHash)) box = g;
        const auto d = m_host.scene->points.find(box->defHash);
        if (d != m_host.scene->points.end()) {
            field = {m_host.instanceWorld(*box), d->second.v3("bboxMin"), d->second.v3("bboxMax")};
            std::array<float, 3> local;
            for (size_t axis = 0; axis < local.size(); ++axis)
                local[axis] = field.min[axis] + (field.max[axis] - field.min[axis]) * unit();
            if (s.centerPlane) local[1] = 0;
            const auto p = field.frame.point(local);
            at.at(0, 3) = p[0], at.at(1, 3) = p[1], at.at(2, 3) = p[2];
            fromField = &field;
        }
    }
    // LockToWorldY: upright, its facing kept on the ground plane
    if (s.lockY) {
        float z[3]{at.at(0, 2), 0, at.at(2, 2)};
        const float l = std::hypot(z[0], z[2]);
        if (l > 1e-5f) z[0] /= l, z[2] /= l;
        else z[0] = 0, z[2] = 1;
        at.at(0, 2) = z[0], at.at(1, 2) = 0, at.at(2, 2) = z[2];
        at.at(0, 1) = 0, at.at(1, 1) = 1, at.at(2, 1) = 0;
        at.at(0, 0) = z[2], at.at(1, 0) = 0, at.at(2, 0) = -z[0];   // y x z
    }
    // the definition: an AI spawner's setting (FUN_00061c94), else EntityDefName
    std::string setting = s.setting, def = s.def;
    if (s.ai) {
        bool alt2 = false;
        if (!s.alt2.empty()) alt2 = int(unit() * 3.0f) == 0;
        if (alt2) setting = s.alt2;
        else if (!s.alt1.empty() && unit() >= 0.5f) setting = s.alt1;
        def = m_host.settingDef ? m_host.settingDef(setting) : std::string();
    }
    if (def.empty()) {
        trace("spawner %s: no definition", s.instance.c_str());
        return false;
    }
    const std::string name = s.forceSpawnerName || s.objName.empty() ? s.instance : s.objName;
    const int id = m_host.spawn(def, at, name, s.ai ? setting : std::string(), fromField, s.nameHash);
    if (id < 0) return false;
    s.last = id;
    // a respawning AI without a spawn clip comes back only out of view
    if (s.keep && s.ai && m_host.spawnClip) s.offscreen = !m_host.spawnClip(setting);
    // (the main setting decides the group's heavy / light count, as the original's +0x78)
    const bool heavy = s.ai && m_host.heavy && !s.setting.empty() && m_host.heavy(s.setting);
    Spawner::Obj o{id, heavy, false};
    // (only a tracked spawner's list and count: an untracked one is not limited)
    if (s.track && s.tracked() < s.burst) o.tracked = true, ++s.spawned;
    s.objs.push_back(o);
    if (s.group >= 0) {
        Group& g = m_groups[size_t(s.group)];
        ++g.alive, ++g.spawned;
        if (s.ai) heavy ? ++g.heavies : ++g.lights;
    }
    if (m_debug) trace("spawner %s: spawned %s (%d tracked, %d spawned%s)", s.instance.c_str(), def.c_str(), s.tracked(), s.spawned, fromField ? ", field" : "");
    return true;
}

void Spawners::Update(float dt) {
    // FUN_00453fe4: a group with MaxSpawns gets one pick a frame (below its MaxSpawns and its LimitSpawnCount)
    for (Group& g : m_groups) {
        if (g.alive >= g.maxSpawns) continue;
        if (g.limit != 0 && g.spawned >= g.limit) continue;
        const int m = pick(g, false);
        if (m >= 0 && radiusOk(m_spawners[size_t(m)])) spawn(m);
    }
    for (Spawner& s : m_spawners)
        if (s.active || s.despawn || !s.objs.empty()) frame(s, dt);
}

}  // namespace cane::sly4
