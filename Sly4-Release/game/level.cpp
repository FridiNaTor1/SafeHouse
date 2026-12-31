// A level of the installed copy on the shared runtime. See level.h.
#include "level.h"
#include "perfprobe.h"
#include "pcsettings.h"
#include "progress.h"
#include "data.h"
#include "ftd.h"
#include "debugmenu.h"
#include "photo.h"
#include "localcoop.h"

#include "agl/agl_internal.h"
#include "archive_io.h"
#include "diagnostics.h"
#include "audio/scream.h"
#include "audio/soundmgr.h"
#include "world/actions.h"
#include "gui/gui_widget.h"
#include "world/hud.h"
#include "world/hud3d.h"
#include "world/world.h"
#include "xmb.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

namespace cane::sly4 {

namespace audio = ape::audio;

namespace {
std::string findLevelDirectory(const Assets& archive, std::string_view registryPath) {
    const auto registry = readXmb(archive, "Scripts/Sly4Levels.xmb");
    const auto levels = registry.FindRoot("AssetBuilderConfig").FirstChild("Levels");
    const auto wanted = ape::NormalizeArchivePath(registryPath);
    std::string path;
    for (auto level = levels.FirstChild("Level"); level; level = level.NextSibling("Level")) {
        const char* value = level.GetString("path");
        if (!value || ape::NormalizeArchivePath(value) != wanted) continue;
        if (!path.empty()) throw std::runtime_error("Duplicate level registry entry: " + std::string(registryPath));
        path = value;
    }
    if (path.empty()) throw std::runtime_error("Missing level registry entry: " + std::string(registryPath));
    return "Scripts/Levels/" + path + "/";
}

InstalledLevel findCombinedScene(const ape::XmblDocument& document, const std::string& definitionPath) {
    InstalledLevel result;
    const auto root = document.FindRoot("LevelData");
    for (auto level = root.FirstChild("Level"); level; level = level.NextSibling("Level")) {
        const char* name = level.GetString("Name");
        const auto combined = level.FirstChild("combinedSan");
        if (!combined) continue;
        const char* source = combined.GetString("name");
        if (!name || !*name || !source || !*source)
            throw std::runtime_error("A level or combined scene has no name in " + definitionPath);
        if (!result.member.empty() || combined.NextSibling("combinedSan"))
            throw std::runtime_error("Multiple combined scenes in " + definitionPath);
        result.name = name;
        result.member = std::string(source) + ".cooked";
    }
    if (result.member.empty()) throw std::runtime_error("No combined scene in " + definitionPath);
    return result;
}

// The level's world: an animation event's RPlayDirScript starts that director script with "This" bound to the entity;
// RChangeDirectorState sets the entity's lifetime script's state (El Jefe's flameSwordsOn / lightningOn ...);
// the rest goes to the level's game (El Jefe's RSendEvent / RFireProjectile).
class LevelWorld final : public world::World {
public:
    LevelWorld(ape::Rng& rng, ape::DirectorRuntime& directors, std::function<void(int, const ape::XmbNode&)> other)
        : World(rng), m_directors(directors), m_other(std::move(other)) {}

    bool EnableHudMarker(int entity, uint32_t component, bool enable) override {
        for (Marker& marker : m_markers) {
            if (marker.entity != entity || marker.def->name != component) continue;
            marker.enabled = enable;
            if (!enable) {
                hideMarker(marker.name + "_on");
                hideMarker(marker.name + "_off");
            }
            return true;
        }
        return false;
    }
    // the level's entity documents: their <instances> records (startLifetime)
    void SetEntityDocs(const std::vector<const ape::XmblDocument*>* docs, std::function<int(const std::string&)> adopt) {
        m_docs = docs, m_adopt = std::move(adopt);
    }

private:
    const std::vector<const ape::XmblDocument*>* m_docs = nullptr;
    std::function<int(const std::string&)> m_adopt;
    // the entity's <instances> record carrying the base instance record's script fields (FUN_000cc728 /
    // FUN_000cbf88: ScriptLifetime +0xe0, the h_c3b709c0 parameter block +0xb4), null node: none
    ape::XmbNode scriptRecord(const std::string& entity) const {
        if (!m_docs) return {};
        const uint32_t name = ape::HashName(entity);
        for (const ape::XmblDocument* doc : *m_docs)
            for (auto root = doc->Root(0); root; root = root.NextSibling())
                for (auto ins = root.FirstChild("instances"); ins; ins = ins.NextSibling("instances"))
                    for (auto it = ins.FirstChild(); it; it = it.NextSibling())
                        if (it.GetString(0xf89fdd94u) || it.FirstChild(0xc3b709c0u))
                            if (const char* n = it.GetString("Name"); n && ape::HashName(n) == name) return it;
        return {};
    }
    struct Marker {
        int entity;
        const world::HudMarkerDef* def;
        std::string name;
        bool enabled;
    };
    std::vector<Marker> m_markers;

    void entitySpawned(const world::Entity& entity) override {
        for (const world::HudMarkerDef& def : entity.def->hudMarkers) {
            std::string name = "OffscreenMarker_" + std::to_string(entity.id) + "_" + std::to_string(def.name);
            m_markers.push_back({entity.id, &def, std::move(name), def.startEnabled});
        }
    }
    void removeHudMarkers(int id) override {
        std::erase_if(m_markers, [id](const Marker& marker) {
            if (marker.entity != id) return false;
            ape::Hud_RemoveClone(marker.name + "_on");
            ape::Hud_RemoveClone(marker.name + "_off");
            return true;
        });
    }
    static void hideMarker(const std::string& name) {
        if (const ape::Hud* hud = ape::Hud_Find(name); hud && hud->shown) ape::Hud_Hide(name);
    }
    static void showMarker(const std::string& prefab, const std::string& name, const world::Vec3& position,
                           float angle, const std::array<uint8_t, 4>& colour) {
        if (prefab.empty()) return;
        const ape::Hud* hud = ape::Hud_Find(name);
        if (!hud) {
            if (!ape::Hud_ShowClone(prefab, name, {})) return;
            hud = ape::Hud_Find(name);
        } else if (!hud->shown) {
            ape::Hud_Show(name);
        }
        world::Mat4 rotation;
        rotation.at(0, 0) = rotation.at(1, 1) = std::cos(angle);
        rotation.at(1, 0) = std::sin(angle);
        rotation.at(0, 1) = -rotation.at(1, 0);
        const float rgb[]{colour[0] / 255.0f, colour[1] / 255.0f, colour[2] / 255.0f};
        world::Hud3D_SetPartTransform(name, hud->geom, &rotation, false, true);
        world::Hud3D_SetFaceColour(name, hud->geom, rgb, true);
        world::Hud3D_SetPartAlpha(name, hud->geom, colour[3] / 255.0f, true);
        world::Hud3D_SetPosition(name, position);
    }
    void updateHudMarkers() override {
        if (m_markers.empty()) return;
        const float aspect = world::Hud3D_Aspect();
        const auto hud = world::Hud3D_Camera(aspect);
        const world::Mat4 hudEye = hud.view.inverseAffine();
        const world::Mat4 view = Camera().world.inverseAffine();
        constexpr float radians = 0.01745329252f;
        const float tanHalfFov = std::tan(Camera().fov * radians * 0.5f);
        const float hudToScene = std::tan(hud.fovY * radians * 0.5f) / tanHalfFov;
        const world::Entity* player = Get(soundPlayer);
        for (const Marker& marker : m_markers) {
            if (!marker.enabled) continue;
            const world::Entity* entity = Get(marker.entity);
            if (!entity) continue;
            const std::string on = marker.name + "_on", off = marker.name + "_off";
            const auto target = entity->world.point({0, 0, 0});
            const auto point = view.point(target);
            const auto origin = hudEye.point({0, 0, 0});
            const auto ray = hudEye.dir({point[0] * hudToScene, point[1] * hudToScene, point[2]});
            const float depth = -point[2];
            // FUN_000dada8 tolerates another five percent of the viewport on each edge.
            const bool onscreen = depth > 0 && std::abs(point[0]) <= 1.1f * depth * tanHalfFov * aspect &&
                                  std::abs(point[1]) <= 1.1f * depth * tanHalfFov;
            const float scale = std::abs(ray[2]) > 1e-6f ? -origin[2] / ray[2] : 0;
            if (onscreen) {
                hideMarker(off);
                showMarker(marker.def->hud, on, {origin[0] + scale * ray[0], origin[1] + scale * ray[1], 0},
                           0, marker.def->colour);
                continue;
            }
            hideMarker(on);
            if (marker.def->range > 0 && (!player || std::hypot(target[0] - player->world.at(0, 3),
                    target[1] - player->world.at(1, 3), target[2] - player->world.at(2, 3)) > marker.def->range)) {
                hideMarker(off);
                continue;
            }
            // FUN_002bb3f0 / FUN_002bac40: the arrow lies on the edge of a 4-by-2 half-extent HUD box.
            // Its vertical component drops to zero as the target crosses behind the camera.
            const float horizontal = std::hypot(point[0], depth);
            const float verticalWeight = horizontal > 0 ? std::clamp(2 * depth / horizontal, 0.0f, 1.0f) : 0;
            const float x = ray[0], y = ray[1] * verticalWeight;
            const float halfWidth = 4.0f * std::max(1.0f, aspect / (16.0f / 9.0f));
            const float edge = std::max(std::abs(x) / halfWidth, std::abs(y) / 2.0f);
            // The HUD arrow points along its local negative X axis.
            if (edge > 0) showMarker(marker.def->offscreenHud, off, {x / edge, y / edge, 0}, std::atan2(-y, -x),
                                     marker.def->offscreenColour);
            else hideMarker(off);
        }
    }

    void animEvent(int id, const ape::XmbNode& event) override {
        const std::map<uint32_t, int> bindings{{ape::HashName("This"), id}};
        static const uint32_t kPlayDirect = ape::HashName("RPlayAnimDirect"), kState = ape::HashName("RChangeDirectorState");
        for (auto action = event.FirstChild(); action; action = action.NextSibling()) {
            if (AnimEventSound(id, action)) continue;   // (RPlaySndSFX / RStopSndSFX, the footsteps, foley ...)
            if (action.NameHash() == ape::HashName("RPlayDirScript")) {
                const char* script = action.GetString("DirScriptName");
                if (!script || !*script || !Get(id)) continue;
                m_directors.Start(script, {}, nullptr, &bindings, nullptr, ape::Director_OneShotFlag);
            } else if (action.NameHash() == kPlayDirect) {
                // a clip of the entity's AnimSet (or of Entity's: the hideout laptop INST_LaptopA1), played after
                // this frame's advance: the hideout's Hideout_Select -> Hideout_Select_A loop at its end
                const char* clip = action.GetString("AnimName");
                const char* other = action.GetString("Entity");
                if (clip && *clip) m_direct.push_back({id, other ? other : "", clip});
            } else if (action.NameHash() == kState) {
                const char* state = action.GetString("state");
                if (world::Entity* e = Get(id); e && e->lifetime && state && *state) e->lifetime->ChangeState(state);
            }
        }
        if (m_other && Get(id)) m_other(id, event);
    }
    void afterAdvance(const world::Vec3*) override {
        UpdateEntitySounds();
        for (const Direct& d : std::exchange(m_direct, {})) {
            world::Entity* e = d.entity.empty() ? Get(d.id) : Find(d.entity);
            if (!e && !d.entity.empty()) e = adoptProp(d.entity);
            if (!e) continue;
            const bool ok = PlayAnim(*e, d.clip, 1, 0, world::EndState::Authored, false);
            if (std::getenv("SLY4_ANIM_TRACE")) ape::Log("anim direct %s %s: %s", e->name.c_str(), d.clip.c_str(), ok ? "ok" : "no clip");
        }
    }
public:
    using World::Definitions;
    // a placed iProp named by an event (INST_LaptopA1: a placed STATIC_LaptopA prefab) taken over by the definition whose
    // objInstName is its prefab (LaptopA), as the original's iProps are entities; once, under the instance's name
    world::Entity* adoptProp(const std::string& instance) {
        if (world::Entity* e = Find(instance)) return e;
        const auto it = Scene().instanceByName.find(ape::HashName(instance));
        if (it == Scene().instanceByName.end()) return nullptr;
        const uint32_t prefab = Scene().instances[size_t(it->second)].defHash;
        for (const auto& [h, def] : Definitions())
            if (!def.objInstName.empty() && ape::HashName(def.objInstName) == prefab)
                if (world::Entity* e = Adopt(instance, def.name)) {
                    e->name = instance;
                    if (!def.animSet.empty()) e->animSet = FindAnimSet(def.animSet);   // (Adopt leaves it to the caller)
                    return e;
                }
        return nullptr;
    }
private:
    // an entity's ScriptLifetime runs from its spawn with This = the entity, as the original's entity
    // manager starts it for every entity of a definition that names one (Eljefe_Lifetime: his sword fire / lightning
    // objects; FireBallA_Lifetime: the fireball's rock, glow, smoke and flames; Eljefe_RingA_Lifetime: the fire ring's
    // pieces ...). Its SpawnObject effects belong to it and go when the entity goes. Sly 4 never started them before.
    ape::Director* startLifetime(world::Entity& e) override {
        // the entity's instance record names its own ScriptLifetime and hands it parameters (FUN_000cbf88: the
        // h_c3b709c0 block, FUN_0049efc0: <Entity Name Value> objects, <Hash Name Value> ints = the value's hash; Japan
        // Village's INST_CrankA2005 / 2004: CrankA_Dragon_Lifetime with its button, statue, chain and their clips)
        std::string lifetime = e.def ? e.def->lifetime : std::string{};
        std::map<uint32_t, int> bindings{{ape::HashName("This"), e.id}}, ints;
        std::map<uint32_t, std::string> strings;
        if (const ape::XmbNode rec = e.def ? scriptRecord(e.name) : ape::XmbNode{}) {
            if (const char* own = rec.GetString(0xf89fdd94u); own && *own && m_directors.Def(own)) lifetime = own;
            for (auto block = rec.FirstChild(0xc3b709c0u); block; block = block.NextSibling(0xc3b709c0u))
                for (auto p = block.FirstChild(); p; p = p.NextSibling()) {
                    const char* name = p.GetString("Name");
                    const char* value = p.GetString("Value");
                    if (!name || !*name) continue;
                    const uint32_t key = ape::HashName(name);
                    if (p.NameHash() == ape::HashName("Entity")) {
                        // (a level iProp not taken over yet is taken over now, as the job takes over the ones scripts name)
                        int id = -1;
                        if (const world::Entity* x = value && *value ? Find(value) : nullptr) id = x->id;
                        else if (value && *value && m_adopt) id = m_adopt(value);
                        if (id >= 0) bindings[key] = id;
                    } else if (p.NameHash() == ape::HashName("Hash")) {
                        ints[key] = value && *value ? int(ape::HashName(value)) : 0;
                        strings[key] = value ? value : "";
                    }
                }
        }
        if (lifetime.empty() || !m_directors.Def(lifetime)) return nullptr;
        // (the entity sends its lifetime "spawn" (FUN_000de8d8 / FUN_000ddca8: FUN_004cfa08(lifetime, "spawn")); a lifetime
        // without that state waits for its events: PlankAA_Lifetime's damage / damage1, not its first state)
        return m_directors.Start(lifetime, "spawn", nullptr, &bindings, nullptr, ape::Director_OwnEffectsFlag, &ints, &strings);
    }
    void applyPendingLifetimeState(world::Entity& e) override {
        if (!alive(e.lifetime) || e.lifetime->ended) return;
        e.lifetime->ChangeState(std::exchange(e.pendingLifetimeState, {}));
    }
    // (the entity's removal, FUN_000e02f8 / FUN_000de6dc: its lifetime gets "despawn" unless it is in "destroy"
    // (0x879f2bda), then runs on as a one-shot (+0x88 |= 0x200) until that state is over; its effects go when it ends.
    // Bentley_Bomb_Explo_Lifetime's despawn stops the red dome, FireBallA_Lifetime's fades the rock; ours ended the
    // lifetime at once and its effects kept on until the release delay)
    void stopLifetime(world::Entity& e) override {
        if (alive(e.lifetime) && !e.lifetime->ended) {
            if (e.lifetime->state != "destroy") e.lifetime->ChangeState("despawn");
            e.lifetime->oneShot = true;
        }
        e.lifetime = nullptr;
    }
    bool alive(const ape::Director* d) const {
        if (!d) return false;
        for (const ape::Director* x : m_directors.All())
            if (x == d) return true;
        return false;
    }
    struct Direct {
        int id;
        std::string entity, clip;
    };
    std::vector<Direct> m_direct;

    ape::DirectorRuntime& m_directors;
    std::function<void(int, const ape::XmbNode&)> m_other;
};
}  // namespace

// SetObject h_6334ae6f="1" object=<instance> target=<object> (the hideouts' StartLevel: a finished job's keepsake,
// STATIC_JH_ReconPhotos after Photo Op, then SetVisible on the target): the level instance as an entity bound to target;
// a parked template (0x400, at its authored place) as its own entity there, a placed iProp adopted
static bool setObjectByName(world::World& w, ape::Director& d, const ape::XmbNode& a) {
    static const uint32_t kSetObject = ape::HashName("SetObject");
    if (a.NameHash() != kSetObject) return false;
    bool byName = false;
    a.GetBool(0x6334ae6fu, &byName, false);
    const char* object = a.GetString("object");
    const char* target = a.GetString("target");
    if (!byName || !object || !*object || !target || !*target) return false;
    world::Entity* e = w.Find(object);
    if (!e) {
        const auto it = w.Scene().instanceByName.find(ape::HashName(object));
        if (it != w.Scene().instanceByName.end()) {
            const hp::Instance& in = w.Scene().instances[size_t(it->second)];
            e = (in.flags & 0x400) ? w.SpawnGeom(object, w.InstanceWorld(in), object) : w.Adopt(object, std::string());
        }
    }
    if (e) d.objects[ape::HashName(target)] = e->id;
    ape::TraceCall("Act_SetObject", "%s -> %s %s", object, target, e ? "ok" : "none");
    return true;
}

// SetVisible's name-lookup flag resolves a level object without a director binding
// (FUN_004c3e94 / FUN_004c401c / FUN_004bb860).
static bool setVisibleByName(world::World& w, const ape::XmbNode& a) {
    if (a.NameHash() != ape::HashName("SetVisible")) return false;
    bool byName = false;
    a.GetBool(0x6334ae6fu, &byName, false);
    if (!byName) return false;
    const char* name = a.GetString("object");
    if (!name || !*name) return false;
    world::Entity* e = w.Find(name);
    if (!e) {
        e = w.Adopt(name, {});
        if (!e) return false;
        w.SetPrefabPartVisible(name, {}, false);
    }
    bool visible = false, propagate = false;
    a.GetBool(ape::HashName("visible"), &visible, false);
    a.GetBool(ape::HashName("PropagateChildren"), &propagate, false);
    const char* part = a.GetString("Part");
    if (part && *part) w.SetPartVisible(*e, part, visible);
    else w.SetVisible(*e, visible, propagate);
    return true;
}

// RegisterListener / UnregisterListener (FUN_00084cc0's action: Entity, default THIS): the entity in the
// group's listeners (world.h, the original's GameApp listener map)
static bool listenerAction(world::World& w, ape::Director& d, const ape::XmbNode& a) {
    static const uint32_t kRegister = ape::HashName("RegisterListener"), kUnregister = ape::HashName("UnregisterListener");
    const uint32_t k = a.NameHash();
    if (k != kRegister && k != kUnregister) return false;
    const char* group = a.GetString("group");
    const char* entity = a.GetString("Entity");
    const int id = d.Object(entity && *entity ? entity : "This");
    if (group && *group && id >= 0) {
        if (k == kRegister) w.RegisterListener(ape::HashName(group), id);
        else w.UnregisterListener(ape::HashName(group), id);
    }
    static const bool trace = std::getenv("SLY4_EVENT_TRACE") != nullptr;
    if (trace) ape::Log("%s %s %d", k == kRegister ? "RegisterListener" : "UnregisterListener", group ? group : "", id);
    return true;
}

// BroadcastEvent (FUN_0006eb50): Sender (default THIS), the event to the group's listeners, within range
// when it is > 0; the data by dataType (an entity object, a float, a hash, an int)
static void broadcastAction(world::World& w, ape::Director& d, const ape::XmbNode& a) {
    const char* sender = a.GetString("Sender");
    const int from = d.Object(sender && *sender ? sender : "This");
    const char* group = a.GetString("group");
    const char* event = a.GetString("Event");
    float range = 0;
    a.GetFloat(ape::HashName("range"), &range, 0.0f);
    const char* type = a.GetString("dataType");
    const uint32_t dataType = type && *type ? ape::HashName(type) : 0;
    uint32_t data = 0;
    if (dataType == ape::HashName("entity")) {
        const char* o = a.GetString("data");
        data = uint32_t(d.Object(o ? o : ""));
    } else if (dataType == ape::HashName("float")) {
        float f = 0;
        a.GetFloat(ape::HashName("data"), &f, 0.0f);
        std::memcpy(&data, &f, sizeof data);
    } else if (dataType == ape::HashName("hash")) {
        const char* h = a.GetString("data");
        data = h ? ape::HashName(h) : 0;
    } else if (dataType == ape::HashName("int")) {
        int32_t i = 0;
        a.GetInt(ape::HashName("data"), &i, 0);
        data = uint32_t(i);
    }
    const size_t n = group && *group && event && *event ? w.BroadcastEvent(ape::HashName(group), ape::HashName(event), from, range, dataType, data) : 0;
    static const bool trace = std::getenv("SLY4_EVENT_TRACE") != nullptr;
    if (trace) ape::Log("BroadcastEvent %s %s from %d range %.1f: %zu listeners", group ? group : "", event ? event : "", from, range, n);
}

InstalledLevel readLevel(const Assets& archive, std::string_view registryPath, HavokStats* havok) {
    const auto directory = findLevelDirectory(archive, registryPath);
    const auto definitionPath = directory + "Levels.xmb";
    const auto definition = readXmb(archive, definitionPath);
    auto level = findCombinedScene(definition, definitionPath);
    level.cooked = readCookedLevel(archive, level.member, havok);
    const auto paramsPath = ape::NormalizeArchivePath(directory + "LevelParams.xmb");
    const auto& resources = level.cooked.resources;
    const auto resource = std::ranges::find_if(resources, [&](const hp::CookedResource& entry) {
        return entry.group == "LVLF" && ape::NormalizeArchivePath(entry.path) == paramsPath;
    });
    const auto params = resource == resources.end() ? ape::XmblDocument{} : readXmb(resource->data, resource->path);
    level.settings = world::ReadLevelSettings(definition, params, level.name, false);
    level.settings.halfResolutionAdditiveMask = ape::NormalizeArchivePath(registryPath) == "ui/frontend";
    return level;
}

std::string LevelMechanic(const Assets& archive, const std::string& registryPath) {
    static std::map<std::string, std::string> cache;
    if (const auto it = cache.find(registryPath); it != cache.end()) return it->second;
    std::string type;
    try {
        const auto directory = findLevelDirectory(archive, registryPath);
        const auto definitionPath = directory + "Levels.xmb";
        const auto definition = readXmb(archive, definitionPath);
        const auto level = findCombinedScene(definition, definitionPath);
        const auto cooked = readCookedLevel(archive, level.member);
        const auto paramsPath = ape::NormalizeArchivePath(directory + "LevelParams.xmb");
        for (const hp::CookedResource& r : cooked.resources)
            if (r.group == "LVLF" && ape::NormalizeArchivePath(r.path) == paramsPath) {
                const auto params = readXmb(r.data, r.path);
                if (const char* t = params.Root(0).FirstChild("Mechanic").GetString("Type")) type = t;
            }
    } catch (const std::exception&) {}
    cache[registryPath] = type;
    return type;
}

LevelSession::LevelSession(Host host) : m_host(std::move(host)) {}
LevelSession::~LevelSession() { Unload(); }

std::string LevelSession::SpawnerDef(const std::string& spawner) const {
    const uint32_t want = ape::HashName(spawner);
    for (const ape::XmblDocument* doc : m_gameplayDocs) {
        const ape::XmbNode root = doc->FindRoot("GAMEPLAY");
        for (auto n = root ? root.FirstChild("node") : ape::XmbNode(); n; n = n.NextSibling("node")) {
            const char* type = n.GetString("Type");
            if (!type || ape::HashName(type) != ape::HashName("Sly_EntitySpawner")) continue;
            for (auto a = n.FirstChild("association"); a; a = a.NextSibling("association"))
                if (const char* v = a.GetString("Value"); v && ape::HashName(v) == want)
                    if (const char* d = n.GetString("EntityDefName")) return d;
        }
    }
    return {};
}

// the answer kept per definition while the level's entity documents stay the same: the radar asks for the
// player's colour every frame (Job::Impl::updateCompass), and each answer walked every definition of every entity
// document (~0.1-0.2 ms a frame in the villages)
bool LevelSession::CharacterColour(const std::string& def, uint8_t rgba[4]) const {
    if (m_colourDocs != m_entityDocs.size() || m_colourDocsData != m_entityDocs.data()) {
        m_colourCache.clear();
        m_colourDocs = m_entityDocs.size(), m_colourDocsData = m_entityDocs.data();
    }
    auto it = m_colourCache.find(def);
    if (it == m_colourCache.end()) {
        ColourAnswer a;
        a.found = characterColourLookup(def, a.rgba);
        it = m_colourCache.emplace(def, a).first;
    }
    if (!it->second.found) return false;
    std::copy_n(it->second.rgba, 4, rgba);
    return rgba[3] != 0;
}

// (the walk: true with the Projector's NormColor in rgba when the definition's marker has one)
bool LevelSession::characterColourLookup(const std::string& def, uint8_t rgba[4]) const {
    static const uint32_t kType = 0xc9796122u, kMarker = ape::HashName("Marker"), kDefs = ape::HashName("Defs"),
                          kComps = ape::HashName("components"), kComp = ape::HashName("component"),
                          kProjector = ape::HashName("Projector"), kName = ape::HashName("Name");
    const auto nameIs = [](const ape::XmbNode& n, uint32_t h) {
        const char* v = n.GetString(kName);
        return v && ape::HashName(v) == h;
    };
    // the definition's marker type
    std::string type;
    for (const ape::XmblDocument* doc : m_entityDocs) {
        const ape::XmbNode ents = doc->FindRoot("ENTITIES");
        for (auto ds = ents ? ents.FirstChild(kDefs) : ape::XmbNode(); ds && type.empty(); ds = ds.NextSibling(kDefs))
            for (auto d = ds.FirstChild(); d && type.empty(); d = d.NextSibling())
                if (nameIs(d, ape::HashName(def)))
                    if (const char* t = d.GetString(kType)) type = t;
    }
    if (type.empty()) return false;
    // the Marker of that type and its components' names
    std::vector<uint32_t> comps;
    for (const ape::XmblDocument* doc : m_entityDocs) {
        const ape::XmbNode ents = doc->FindRoot("ENTITIES");
        for (auto ds = ents ? ents.FirstChild(kDefs) : ape::XmbNode(); ds && comps.empty(); ds = ds.NextSibling(kDefs))
            for (auto d = ds.FirstChild(kMarker); d && comps.empty(); d = d.NextSibling(kMarker))
                if (const char* t = d.GetString(kType); t && ape::HashName(t) == ape::HashName(type))
                    if (const ape::XmbNode cs = d.FirstChild(kComps))
                        for (auto c = cs.FirstChild(kComp); c; c = c.NextSibling(kComp))
                            if (const char* n = c.GetString(kName)) comps.push_back(ape::HashName(n));
    }
    // the Projector among them: its NormColor
    for (const ape::XmblDocument* doc : m_entityDocs) {
        const ape::XmbNode ents = doc->FindRoot("ENTITIES");
        for (auto cs = ents ? ents.FirstChild(kComps) : ape::XmbNode(); cs; cs = cs.NextSibling(kComps))
            for (auto p = cs.FirstChild(kProjector); p; p = p.NextSibling(kProjector))
                for (uint32_t c : comps)
                    if (nameIs(p, c)) {
                        const uint8_t none[4]{0, 0, 0, 0};
                        p.GetColour(ape::HashName("NormColor"), rgba, none);
                        return true;
                    }
    }
    return false;
}

world::Entity* LevelSession::AdoptProp(const std::string& instance) {
    return m_world ? static_cast<LevelWorld&>(*m_world).adoptProp(instance) : nullptr;
}

void LevelSession::Load(const Assets& archive, std::string_view registryPath) {
    Unload();
    auto trace = [this](const std::string& line) {
        if (m_host.trace) m_host.trace(line);
    };
    const auto start = std::chrono::steady_clock::now();
    HavokStats havok;
    auto level = readLevel(archive, registryPath, &havok);
    m_path = registryPath;
    auto& cooked = level.cooked;
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    char line[384];
    std::snprintf(line, sizeof line, "havok: %zu animations / skeletons converted to the native form (%zu already native, "
                  "%zu failed); level read in %.0f ms", havok.converted, havok.native, havok.failed, ms);
    trace(line);
    if (m_host.prepare) m_host.prepare(cooked);
    // The cooked level supplies entity definitions, directors, animation clip tables and its sound banks.
    for (const hp::CookedResource& r : cooked.resources) {
        if (r.group == "SBKF") {
            audio::LoadBankFromMemory(r.data, r.path);
            continue;
        }
        const bool entities = r.group == "ENTF", directors = r.group == "DIRF", anims = r.group == "ACLF";
        const bool params = r.group == "LVLF" && !m_params, gameplay = r.group == "GMTF";
        if (!entities && !directors && !anims && !params && !gameplay) continue;
        m_docs.push_back(std::make_unique<ape::XmblDocument>(readXmb(r.data, r.path)));
        const ape::XmblDocument* doc = m_docs.back().get();
        if (params) m_params = doc;
        if (entities) m_entityDocs.push_back(doc);
        if (directors) m_directorDocs.push_back(doc);
        if (gameplay) m_gameplayDocs.push_back(doc);
        if (anims) m_animDocs.push_back(doc);
    }
    // The directors use the shared HUD and world actions.
    ape::DirectorHooks hooks;
    hooks.action = [this](ape::Director& d, const ape::XmbNode& a) {
        return (m_host.action && m_host.action(d, a)) || radialWarpAction(d, a) || setObjectByName(*m_world, d, a) || setVisibleByName(*m_world, a) ||
               listenerAction(*m_world, d, a) || ape::Hud_RunAction(a) || world::Actions_Run(d, a);
    };
    hooks.broadcastAction = [this](ape::Director& d, const ape::XmbNode& a) { broadcastAction(*m_world, d, a); };
    hooks.release = [this](int id) { m_world->Remove(id); };
    hooks.sequencesOutliveStates = true;   // (the IGC scopes, FUN_0042bae0)
    // (an IGC scope's h_639a3fe5 actor at the end of its sequence)
    hooks.scopeKill = [this](int id) {
        if (const world::Entity* e = m_world->Get(id); e && m_host.trace) m_host.trace("igc scope end: " + e->name + " leaves");
        m_world->Remove(id);
    };
    // a SeqPlaySound with h_8488565b="1" holds its sequence until the line ends (the IGCs' and Binocucom
    // talks' dialogue; the world action keeps the handle in the director's variables)
    hooks.sequenceSound = [](const ape::Director& d, const ape::XmbNode& a) -> uint32_t {
        bool wait = false;
        a.GetBool(0x8488565bu, &wait, false);
        const char* name = a.GetString("SoundName");
        if (!wait || !name) return 0;
        const auto it = d.vars.ints.find(ape::HashName(std::string("__sound_") + name));
        return it == d.vars.ints.end() ? 0u : uint32_t(it->second);
    };
    hooks.soundPlaying = [](uint32_t h) { return audio::IsPlaying(h); };
    hooks.messageBox = m_host.messageBox;
    hooks.notify = [](const std::string& flag, int set) { return progress::NotifyFlag(flag, set); };   // (the save's flags)
    m_directors = std::make_unique<ape::DirectorRuntime>(m_rng, std::move(hooks));
    // (a script's effect let go when the script ends: FUN_004c8f00 calls each object variable's vf 0x30 and then
    // releases it. The object variable (vtable 0xb21ee8, type 5 = vf 0x20 FUN_00793fdc) has vf 0x30 = FUN_00794078:
    // when it owns its object (+0x20, set for SpawnObject's clones) it calls the object's scene parent (ApeObj +0x104)
    // vf 0x18, the child's removal (FUN_0057fa40). So a spawned mesh or emitter leaves the scene the moment its script
    // lets it go, its particles with it (the footstep dust scripts pad their state past the rate-0 key so the particles
    // can live). Ours kept every released spawn for a 3 s delay: Daze_Heavy's STATIC_HeavyStarTrail for 3 s after
    // GetUp (RPCS3: gone by GetUp + 0.4 s), Bentley_Bomb_Init's green glow, the bomb's GlowMeshRed)
    m_directors->SetReleaseDelay(0);
    m_world = std::make_unique<LevelWorld>(m_rng, *m_directors, m_host.animEvent);
    static_cast<LevelWorld*>(m_world.get())->SetEntityDocs(&m_entityDocs, [this](const std::string& instance) {
        if (m_host.adoptNamedEntity) return m_host.adoptNamedEntity(instance);
        const world::Entity* prop = AdoptProp(instance);
        return prop ? prop->id : -1;
    });
    m_world->Anims().clipSkeletons = true;   // (the binocucom frames: their clips carry their rig)
    m_world->animSetInheritance = true;    // (the ancestors play Sly's clips through their skeleton maps)
    m_world->skinBoxFollowsPose = false;   // (FUN_00579cd0 only grows the box by the pose offset)
    m_world->geomOnlyBones = true;         // (the ApeSkeleton from the model's bones, FUN_00581520)
    m_world->defOutlineColour = true;      // (the characters' OutlineColor, FUN_0011bd90 def +0xb8)
    m_world->cameraClipMotion = true;      // (the camera clips' reference frame, as the entities')
    m_world->animSetClipSpeed = true;      // (the AnimSet clips' speed attribute, as the original plays them)
    m_world->gamePlayAnimExtractMotion = true; // FUN_000820e0 defaults the GamePlayAnim ExtractMotion flag on
    const world::World::LevelInput input{
        .name = level.name,
        .load = [&](const agl::LoadOptions& options, std::string* error) {
            auto retail = options;
            retail.extendedWaterMaterials = true;
            retail.transposeEnvMapBasis = true;
            retail.sortHudBackToFront = true;
            retail.instanceYawFacing = true;
            // the Binocucom components' frames (h_1914c72b: STATIC_SlyBicom, ...) keep their vertices: on a picture
            // wider than 16:9 their edges are continued from them (photo.cpp extendFrame)
            std::function<void(ape::XmbNode)> frames = [&](ape::XmbNode n) {
                for (auto c = n.FirstChild(); c; c = c.NextSibling()) {
                    if (c.NameHash() == ape::HashName("Binocucom")) {
                        const char* g = c.GetString(0x1914c72bu);
                        retail.keepVerticesUnder.push_back(ape::HashName(g && *g ? g : Binocucom::kDefaultFrame));
                    }
                    frames(c);
                }
            };
            for (const ape::XmblDocument* doc : m_entityDocs)
                for (auto root = doc->Root(0); root; root = root.NextSibling()) frames(root);
            return agl::LoadCooked(std::move(cooked), retail, error);
        },
        .entityDocs = m_entityDocs,
        .animDocs = m_animDocs,
        .settings = [&] { return level.settings; },
    };
    std::string error;
    if (!m_world->Load(input, &error)) {
        m_world.reset();
        m_directors.reset();
        m_params = nullptr;
        m_docs.clear();
        throw std::runtime_error("Could not load the level " + std::string(registryPath) + ": " + error);
    }
    {
        const auto& stats = agl::LastLoadStats();
        const double total = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        std::snprintf(line, sizeof line, "level load: %.0f ms (level read %.0f ms; agl %.0f ms: scene %.0f, textures %.0f, "
                      "geometry %.0f; %d textures, %d prims, %d instances)", total, ms, stats.totalMs,
                      stats.parseMs + stats.sceneMs, stats.texturesMs, stats.geometryMs, stats.textures, stats.prims,
                      stats.instances);
        trace(line);
        if (std::getenv("SLY4_MEM_TRACE")) {   // (developers: the memory after the load)
            double rss = 0, peak = 0;
            coop::MemoryMB(&rss, &peak);
            std::snprintf(line, sizeof line, "memory: resident %.0f MB, peak %.0f MB after the level load", rss, peak);
            trace(line);
        }
    }
    m_world->ExpandPrefabs(true);
    m_name = level.name;
    // the radial warp's level switch (FUN_00428f34 at the level start: LevelParams +0x15bc bit 0 = h_e5a96f17,
    // +0x15c0 = h_fa12e627 against "WorldSpace"; FUN_00481aa8 parses both) and its slots cleared
    m_warps = {};
    m_warpLevel = m_warpWorldSpace = false;
    agl::SetRadialWarps({});
    if (const ape::XmbNode p = m_params ? m_params->FindRoot("LevelParams") : ape::XmbNode()) {
        p.GetBool(0xe5a96f17u, &m_warpLevel, false);
        const char* space = p.GetString(0xfa12e627u);
        m_warpWorldSpace = space && ape::HashName(space) == ape::HashName("WorldSpace");
    }
    loadCharacterSoundBanks(archive);
    // the ambient triggers (<h_e65ddb0f Bank sound objPrefix>) and sound zone triggers (<h_184a4683 SoundZone
    // MixState h_48ad591b objPrefix>, FUN_00212dc8: h_48ad591b the mix state's crossfade)
    m_volumes.Clear();
    for (const auto& [h, d] : static_cast<LevelWorld&>(*m_world).Definitions()) {
        (void)h;
        if (d.cls != "h_e65ddb0f" && d.cls != "h_184a4683") continue;
        world::SoundVolumes::Def v;
        auto s = [&](const char* k) { const char* x = d.node.GetString(k); return std::string(x ? x : ""); };
        v.prefix = s("objPrefix");
        if (d.cls == "h_e65ddb0f") v.sound = s("sound");
        else v.zone = s("SoundZone"), v.mixState = s("MixState"), d.node.GetFloat(0x48ad591bu, &v.mixFade, 0.5f);
        if (!v.prefix.empty() && (!v.sound.empty() || !v.zone.empty() || !v.mixState.empty())) m_volumes.AddDef(v);
    }
    std::snprintf(line, sizeof line, "level %s: %zu entity definitions, %zu director documents", m_name.c_str(),
                  m_world->DefCount(), m_directorDocs.size());
    trace(line);

    world::ActionHost actions;
    actions.world = [this]() -> world::World& { return *m_world; };
    actions.directors = [this] { return m_directors->All(); };
    actions.releaseLater = [this](int entity, float delay) { m_directors->ReleaseLater(entity, delay); };
    actions.frame = [this] { return m_host.frame ? m_host.frame() : 0; };
    actions.adoptNamedEntity = [this](const std::string& instance) {
        if (m_host.adoptNamedEntity) return m_host.adoptNamedEntity(instance);
        const world::Entity* prop = AdoptProp(instance);
        return prop ? prop->id : -1;
    };
    actions.playSound = [this](const char* name, float volume, uint32_t group, int priority) {
        return m_host.playSound ? m_host.playSound(name, volume, group, priority) : 0u;
    };
    actions.stopSound = audio::Stop;
    // SetMusic (FUN_0008c4e4 / run FUN_0008c62c -> FUN_00449e68): KeyOff (default 1) releases the cue playing when the
    // request starts, 0 kills it
    actions.requestMusic = [this](const char* name, bool force, bool keyOff) {
        audio::RequestMusic(name, force, keyOff);
        if (m_host.trace) m_host.trace(std::string("audio music request ") + name + (keyOff ? "" : " (kill)"));
    };
    actions.stopMusic = [] { audio::StopMusic(); };
    // SetSoundRegister Global="1" (parse FUN_00091178: RegisterNum 1..64; run FUN_0009170c -> FUN_0044ced0 ->
    // SCREAM's FUN_006d50b8: the global register byte reg - 1, read by the sound programs' grains as register -reg):
    // the IGCs set register 1 to 1 at their start
    actions.globalRegister = [this](int reg, int value) {
        if (reg < 1 || reg > scream::kGlobalRegs) return;
        scream::SetGlobalReg(reg, int8_t(std::clamp(value, -128, 127)));
        if (m_host.trace) m_host.trace("audio global register " + std::to_string(reg) + " = " + std::to_string(value));
    };
    world::Actions_SetHost(std::move(actions));
    for (const ape::XmblDocument* doc : m_directorDocs) m_directors->Load(doc->FindRoot("Scripts"));

    // the level's HUD entities (Entities.xmb <hud>) and their 3D layer
    ape::HudHost hud;
    hud.directorDef = [this](const std::string& name) { return m_directors->Def(name); };
    hud.playSound = [this](const char* name) { return m_host.playSound ? m_host.playSound(name, 1, 0, 0) : 0u; };
    hud.stopSound = audio::Stop;
    ape::Hud_SetHost(std::move(hud));
    ape::Hud_Load(m_entityDocs);
    gui::Gui_SetAnchor3D(ape::Hud_Anchor);
    world::Hud3DHost layer;
    layer.world = [this]() -> world::World& { return *m_world; };
    layer.frame = [this] { return m_host.frame ? m_host.frame() : 0; };
    layer.language = [this] { return m_host.language; };   // (MainMenuScreen_Lifetime's "language" 0: STATIC_MainMenuTag_EN)
    layer.tuneFloat = [this](const char* key) { return m_host.tuneFloat ? m_host.tuneFloat(key) : 0.0f; };
    layer.tuneVec3 = [this](const char* key) {
        return m_host.tuneVec3 ? m_host.tuneVec3(key) : std::array<float, 3>{0, 0, 0};
    };
    layer.tuneHas = [this](const char* key) { return m_host.tuneHas && m_host.tuneHas(key); };
    layer.hudAspect = [](float aspect) { return pc::HudAspect(aspect); };   // ([Display] HUD Placement, game/pcsettings.h)
    layer.prefabLights = true;     // (Sly 4's HUD prefabs carry their own point lights)
    layer.narrowKeeps43 = true;    // (a split view narrower than 4:3: the 4:3 HUD kept whole, game/localcoop.h)
    layer.prefabEmitters = true;   // (and particle emitters: the title logo's sparkles)
    layer.freezeKindEnds = true;   // (the freeze-screen HUDs end themselves: FUN_003704e8, the ending's TitleMenu outro)
    world::Hud3D_Install(std::move(layer));
    if (m_host.trace) m_host.trace("hud: " + std::to_string(ape::Hud_All().size()) + " HUD entities");
    m_reported = false;
}

void LevelSession::Start() {
    // the level's control script: its "Camera" is the app's camera (entity 0, as the Hackpack's FrontEnd mechanic binds
    // it; MapEntityToVar Camera_Default), started in its first state ("start" in the front end: the music, the time
    // machine, Sly and Murray spawned with their looping clips, the camera's loop)
    if (ape::Director* d = m_directors ? m_directors->Find("StartLevel") : nullptr) {
        d->objects[ape::HashName("Camera")] = 0;
        d->ChangeState("start");
        // (GameApp FUN_00491730, the only place that starts StartLevel -- FUN_004a6048(0xbfd63062): right after the start
        // it gives the director's objects Sly, Murray, Bentley and TimeMachine a bounding radius of 500 (their ApeObj's
        // vf40 = FUN_0058051c, DAT_004916fc): the front end's actors travel up to 300 m from their entities on
        // Root_Localizer and stay drawn. RPCS3 at the title: their GeomDefs centre +- 500, sphere radius 500)
        for (const char* name : {"Sly", "Murray", "Bentley", "TimeMachine"}) {
            const auto it = d->objects.find(ape::HashName(name));
            if (it == d->objects.end() || it->second < 0) continue;
            if (world::Entity* e = m_world->Get(it->second)) e->boundRadius = 500.0f;
        }
    } else if (m_host.trace) {
        m_host.trace("level " + m_name + ": no StartLevel director");
    }
}

// the characters' sound banks: a Character definition's h_f17775ac lists its async file groups (Sly:
// Sly_Animation, Sly_SFX, Sly_Sound); the sound groups' /Streaming/<group>.ftd hold its banks (Sly_Sound.ftd:
// SFX_Global_Sly, SFX_Global_SlyUnique, VO_Global_Sly: the footsteps, jumps, landings, his voice). The original loads
// them after the level (RPCS3: Audio/Global/SFX_Global_Bentley.sbnk ... SFX_Global_Sly.sbnk at the level's start,
// through snd_BankLoadFromMemEx); the level's cooked SBKF banks do not have them.
void LevelSession::loadCharacterSoundBanks(const Assets& archive) {
    std::set<std::string> groups;
    for (const auto& [h, d] : static_cast<LevelWorld&>(*m_world).Definitions()) {
        (void)h;
        for (ape::XmbNode list = d.node.FirstChild(0xf17775acu); list; list = list.NextSibling(0xf17775acu))
            for (ape::XmbNode g = list.FirstChild("AsyncFileGroup"); g; g = g.NextSibling("AsyncFileGroup"))
                if (const char* n = g.GetString("Name"); n && *n && !std::string_view(n).ends_with("_Animation")) groups.insert(n);
    }
    int banks = 0;
    for (const std::string& g : groups) {
        auto ftd = archive.tryRead("Streaming/" + g + ".ftd", 64ull << 20);
        if (!ftd) continue;
        try {
            for (const FtdEntry& e : readFtdDirectory(*ftd)) {
                if (e.size < 8 || std::memcmp(ftd->data() + e.offset, "SBXF", 4) != 0) continue;
                std::string id = e.name;
                if (const size_t s = id.find_last_of("/\\"); s != std::string::npos) id = id.substr(s + 1);
                if (const size_t dot = id.find('.'); dot != std::string::npos) id.resize(dot);
                if (id.empty()) id = g + "#" + std::to_string(banks);
                audio::LoadBankFromMemory(hp::Bytes(ftd->begin() + long(e.offset), ftd->begin() + long(e.offset + e.size)), id);
                ++banks;
                if (m_host.trace) m_host.trace("sound bank " + id + " from " + g + ".ftd (" + e.name + ")");
            }
        } catch (const std::exception& ex) {
            if (m_host.trace) m_host.trace("sound banks " + g + ".ftd: " + ex.what());
        }
    }
}

void LevelSession::SetListenerTarget(const float* pos) {
    m_hasListenerTarget = pos != nullptr;
    if (pos) std::copy(pos, pos + 3, m_listenerTarget);
}

// The radial warp action h_efe548e4 (TurnOnWarpEffect1 / 2 in IGC_End, System Cracker's warps): the ctor FUN_000720c0 /
// parse FUN_00072138 (Object, Duration, EaseIn 0x79792193, Easeout 0xb5ab2880, Amplitude 0xf1e9ac63 (-1), radius (2),
// Freq, WaveOffset 0x5cd304cc (pi / 2)); run FUN_000722fc: the Object resolved by the director (FUN_004bb534) or by name
// (FUN_000d6a28), then FUN_0042a248 takes the first free of 16 slots (none free: dropped), the ease times clamped to >= 0
bool LevelSession::radialWarpAction(ape::Director& d, const ape::XmbNode& a) {
    if (a.NameHash() != 0xefe548e4u) return false;
    RadialWarpSlot w;
    a.GetFloat(ape::HashName("Duration"), &w.duration, 0);
    a.GetFloat(0x79792193u, &w.easeIn, 0);
    a.GetFloat(0xb5ab2880u, &w.easeOut, 0);
    a.GetFloat(0xf1e9ac63u, &w.amplitude, -1.0f);
    a.GetFloat(ape::HashName("radius"), &w.radius, 2.0f);
    a.GetFloat(ape::HashName("Freq"), &w.freq, 0);
    a.GetFloat(0x5cd304ccu, &w.waveOffset, 1.5707964f);
    if (const char* obj = a.GetString(ape::HashName("Object")); obj && *obj) {
        w.entity = d.Object(obj);
        if (w.entity < 0)
            if (const world::Entity* e = m_world->Find(obj)) w.entity = e->id;
    }
    w.easeIn = std::max(w.easeIn, 0.0f), w.duration = std::max(w.duration, 0.0f), w.easeOut = std::max(w.easeOut, 0.0f);
    w.active = true;
    for (RadialWarpSlot& slot : m_warps)
        if (!slot.active) {
            slot = w;
            if (m_host.trace) {
                char line[160];
                std::snprintf(line, sizeof line, "radial warp: in %.2f duration %.2f out %.2f amplitude %.2f radius %.2f freq %.2f offset %.2f%s",
                              w.easeIn, w.duration, w.easeOut, w.amplitude, w.radius, w.freq, w.waveOffset,
                              m_warpLevel ? (m_warpWorldSpace ? " (world space: not drawn)" : "") : " (the level's warp off)");
                m_host.trace(line);
            }
            break;
        }
    return true;
}

// FUN_00429950 (each frame the level's warp is on, with a slot active) -> FUN_004288c8 per active slot: the envelope
// FUN_004a6c70 (rises over EaseIn, 1 through Duration, falls over Easeout; Duration 0: 0 between them), the wave
// sin(2 pi Freq t + WaveOffset) by the original's parabola (wrapped to -pi..pi; y = 1.2732395 x - 0.4052847 x |x|;
// y += 0.225 (y |y| - y)), disp = wave x Amplitude x envelope; the centre on the grid's plane (the screen's centre, or
// the Object's view position along its ray: FUN_004286d8); then the slot's time += the frame's game time and it ends
// past EaseIn + Duration + Easeout
void LevelSession::updateRadialWarps(float dt) {
    std::vector<agl::RadialWarp> out;
    if (m_warpLevel && !m_warpWorldSpace) {
        const world::Mat4& cam = m_world->Camera().world;
        for (RadialWarpSlot& w : m_warps) {
            if (!w.active) continue;
            const float t = w.time;
            float env;
            if (t < w.easeIn) env = t / w.easeIn;
            else if (w.easeIn + w.duration < t) {
                float f = (t - (w.easeIn + w.duration)) / w.easeOut;
                if (!(1.0f - f >= 0.0f)) f = 1.0f;
                env = 1.0f - f;
            } else env = w.duration > 0 ? 1.0f : 0.0f;
            constexpr float kPi = 3.1415927f, kTwoPi = 6.2831855f;
            float ph = w.freq * kTwoPi * t + w.waveOffset;
            const float side = ph < 0 ? -kPi : kPi;
            ph += side;
            const float x = ph - float(int64_t(ph / kTwoPi)) * kTwoPi - side;
            float y = x * 1.2732395f + x * -0.4052847f * std::fabs(x);
            y = (y * std::fabs(y) - y) * 0.225f + y;
            agl::RadialWarp r;
            r.radius = w.radius, r.disp = y * w.amplitude * env;
            if (const world::Entity* e = w.entity >= 0 ? m_world->Get(w.entity) : nullptr) {
                const float rel[3]{e->world.at(0, 3) - cam.at(0, 3), e->world.at(1, 3) - cam.at(1, 3), e->world.at(2, 3) - cam.at(2, 3)};
                float v[3];
                for (int k = 0; k < 3; ++k) v[k] = rel[0] * cam.at(0, k) + rel[1] * cam.at(1, k) + rel[2] * cam.at(2, k);
                if (v[2] != 0) {
                    const float s = -agl::kRadialWarpDepth / v[2];
                    r.centre[0] = v[0] * s, r.centre[1] = v[1] * s, r.centre[2] = -agl::kRadialWarpDepth;
                }
            }
            out.push_back(r);
            w.time = t + dt;
            if (w.easeIn + w.duration + w.easeOut < w.time) w.active = false;
        }
    }
    agl::SetRadialWarps(out);
}

void LevelSession::Update(float dt) {
    if (!m_world) return;
    {
        SLY4_PERF_SCOPE("l.directors");   // (developers, SLY4_PERF, game/perfprobe.h)
        m_directors->Update(dt);
    }
    {
        SLY4_PERF_SCOPE("l.world");
        m_world->Update(dt);
    }
    {
        SLY4_PERF_SCOPE("l.hud");
        ape::Hud_Update(dt);
    }
    updateRadialWarps(dt);
    {
        // the audio listener (GameApp::vf10): the view's orientation, its position blended from the player toward the
        // camera by Audio.DefaultListenerPosCameraWeight (0.25); the sound volumes follow it
        const world::Mat4& c = m_world->Camera().world;
        auto n3 = [](float x, float y, float z) {
            const float l = std::sqrt(x * x + y * y + z * z);
            return l > 0 ? audio::Vec3{x / l, y / l, z / l} : audio::Vec3{0, 0, -1};
        };
        audio::Listener l;
        l.pos = {c.at(0, 3), c.at(1, 3), c.at(2, 3)};
        if (m_hasListenerTarget) {
            const float wgt = m_host.tuneFloat ? m_host.tuneFloat("Audio.DefaultListenerPosCameraWeight") : 0.25f;
            l.pos = {std::lerp(m_listenerTarget[0], l.pos.x, wgt), std::lerp(m_listenerTarget[1], l.pos.y, wgt),
                     std::lerp(m_listenerTarget[2], l.pos.z, wgt)};
        }
        l.forward = n3(-c.at(0, 2), -c.at(1, 2), -c.at(2, 2));
        l.up = n3(c.at(0, 1), c.at(1, 1), c.at(2, 1));
        audio::SetListener(l);
        m_volumes.Update({l.pos.x, l.pos.y, l.pos.z});
    }
    if (!m_reported && m_host.trace) {
        // (the first frame: what the level's scripts spawned and the director actions the port does not run yet)
        m_reported = true;
        std::string ents, unhandled;
        for (const auto& e : m_world->Entities()) ents += (ents.empty() ? "" : ",") + (e->def ? e->def->name : std::string("?"));
        for (const auto& [name, n] : m_directors->Unhandled())
            unhandled += (unhandled.empty() ? "" : ",") + name + "x" + std::to_string(n);
        m_host.trace("world: entities [" + ents + "], unhandled director actions [" + unhandled + "]");
    }
}

void LevelSession::Draw(int width, int height, bool hud) {
    if (!m_world) return;
    m_world->Draw(width, height);
    if (hud && !DebugMenu_HudHidden()) world::Hud3D_Draw(width, height);   // (F11, Debug mode)
}

void LevelSession::Unload() {
    if (m_directors && m_host.trace && !m_directors->Unhandled().empty()) {
        // (the director actions the port did not run while the level was loaded)
        std::string unhandled;
        for (const auto& [name, n] : m_directors->Unhandled())
            unhandled += (unhandled.empty() ? "" : ",") + name + "x" + std::to_string(n);
        m_host.trace("level " + m_name + " unloaded: unhandled director actions [" + unhandled + "]");
    }
    if (m_world) {
        gui::Gui_SetAnchor3D({});
        ape::Hud_Clear();
        ape::Hud_SetHost({});
    }
    m_volumes.Clear();
    m_hasListenerTarget = false;
    m_warps = {};
    agl::SetRadialWarps({});
    if (m_directors) m_directors->Clear();
    if (m_world) {
        world::Actions_SetHost({});
        m_world->Unload();
    }
    m_world.reset();
    m_directors.reset();
    m_entityDocs.clear();
    m_colourCache.clear();   // (CharacterColour's answers: the next level's documents)
    m_animDocs.clear();
    m_directorDocs.clear();
    m_gameplayDocs.clear();
    m_params = nullptr;
    m_docs.clear();
    m_name.clear();
}

}  // namespace cane::sly4
