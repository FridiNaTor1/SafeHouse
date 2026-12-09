#pragma once
// The level's spawners as the original's spawn manager runs them (notes/PROGRESS.md).
//
// Every Sly_EntitySpawner / Sly_AISpawner tag association is one spawner object (vtable 0xb21aa8; the AI spawner
// 0xb0ee88 overrides the definition's choice and the object name), every Sly_SpawnerGroup association one group. The
// manager (DAT_00f65be8; FUN_00453fe4 each frame) gives each group with MaxSpawns one pick (FUN_00453a88) and then runs
// every active spawner's frame (FUN_004536e0). The tag schema is FUN_0043eb68 (defaults: TrackSpawnedObjects 1,
// NumOfSpawnBurst 1, LimitSpawnCount 1, RespawnDelayTime 0.5, SpawnProbability 100, the rest 0 / off).
//  - set-up FUN_004551e8: the limit (LimitSpawnCount; 0 without IsKeepRespawn: 1; IsKeepRespawn: none; a limit below
//    the burst: the burst), SpawnMode (SpawnAtBegining / SpawnBaseOnTrigger / SpawnBaseOnScript)
//  - activation FUN_00455d88 (once until deactivated): the SpawnProbability draw, the first delay FUN_00455c98
//    (SpawnDelayTime + RandomSpawnTime x a draw)
//  - the frame FUN_004536e0: the first delay; then, the respawn timer run out, a spawn while fewer than NumOfSpawnBurst
//    of its objects live (when it tracks them) and the limit allows, unless its group has MaxSpawns (the group picks),
//    its point is in the camera's view (only a respawning AI without a SpawnAnimClip; FUN_00452078 sets that), or
//    FUN_00453370 refuses (SpawnRadius: the player within it; NoSpawnRadius, for an AI spawner with a limit other than
//    1 by default AI.DefaultNoSpawnDist 20: the player outside it); after a spawn the timer is RespawnDelayTime
//  - the spawn FUN_00452078: the spawner's frame, LockToWorldY upright, a spawn field's point FUN_00451ea0 (a random
//    point in the point definition's box, UseSpawnFieldCenterPlane: on its middle plane, UseSpawnerGroupSpawnField: the
//    group's box); the AI spawner's setting FUN_00061c94 (AISettingNameAlt2 a third of the time, else Alt1 half the
//    time, else SpawnAISettingName) and its EntityDefName
//  - an object's end FUN_00455f74: the spawner's list (a full spawner's respawn timer starts), the group's counts
//  - groups FUN_00455614 / FUN_00455748 (the group instance's child points) / FUN_00451b90 (a spawner's SpawnerGroup,
//    else its parent point's group); the start FUN_00454340 (members activated, MaxSpawns picks at once, the distance
//    ignored), a script's enable FUN_00456588; the pick FUN_00453a88 (from a random member on: active, room, not in
//    view, at least MinDistFromPlayer from the player, MinHeavies / MinLights by the setting's Heavy)
#include "agl/agl.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace ape { class XmblDocument; }
namespace hp { struct Level; struct Instance; }

namespace cane::sly4 {

struct SpawnField {
    agl::Mat4 frame;
    std::array<float, 3> min, max;
};

class Spawners {
public:
    struct Host {
        const hp::Level* scene = nullptr;
        std::function<agl::Mat4(const hp::Instance&)> instanceWorld;
        std::function<float()> unit;                       // the game's generator, [0, 1)
        std::function<const float*()> player;              // the player's position (null: none)
        std::function<const float*()> camera;              // the camera's position (the pick without a player)
        std::function<bool(const float p[3], float margin)> inView;   // the camera's frustum, grown by margin
        // A spawn field supplies the critter's initial heading and wander volume (FUN_0001d670).
        std::function<int(const std::string& def, const agl::Mat4& at, const std::string& name,
                          const std::string& setting, const SpawnField* field, uint32_t spawner)> spawn;
        std::function<bool(int entity)> gone;              // the object ended (destroyed / knocked out)
        std::function<void(int entity)> remove;            // a deactivation's despawn
        std::function<std::string(const std::string& setting)> settingDef;   // EnemySetting -> EntityDefName (inherit)
        std::function<bool(const std::string& setting)> heavy;             // EnemySetting Heavy (inherit)
        std::function<bool(const std::string& setting)> spawnClip;         // EnemySetting has a SpawnAnimClip
        std::function<void(const std::string&)> trace;
        float defaultNoSpawnDist = 20;   // AI.DefaultNoSpawnDist
    };
    void SetHost(Host h) { m_host = std::move(h); }
    void Clear();
    // the tags of the level's gameplay documents (GAMEPLAY nodes); returns the spawner count
    size_t Load(const std::vector<std::unique_ptr<ape::XmblDocument>>& docs);
    // the level's beginning: SpawnAtBegining groups and spawners (FUN_00455bc8, FUN_00454340)
    size_t Start();
    // a goal's / director's Enable of a spawner or a spawner group (by instance name); false: neither
    bool Enable(const std::string& name, bool on);
    // the spawner's vf 0x1c (FUN_00455f54) without the despawn: no more spawns, its objects stay (FUN_002e66f4:
    // a delivered treasure's spawner); false: no such spawner
    bool Deactivate(const std::string& name);
    void Update(float dt);
    bool Has(uint32_t nameHash) const { return m_byName.count(nameHash) != 0; }
    int Entity(uint32_t nameHash) const;   // the last object a spawner spawned (-1)
    size_t Alive() const;                  // the tracked objects alive (all spawners)

private:
    struct Spawner {
        std::string instance;          // the spawner point's name
        uint32_t nameHash = 0;
        bool ai = false;
        std::string def, objName, setting, alt1, alt2;
        bool forceSpawnerName = false, track = true, keep = false, field = false, centerPlane = false,
             groupField = false, lockY = false;
        int burst = 1, limit = 1, mode = 0;   // [7], [9], [0xd] (0 at the beginning, 1 trigger, 2 script)
        float probability = 100, spawnDelay = 0, randomTime = 0, respawn = 0.5f, spawnRadius = 0, noSpawnRadius = 0;
        std::string groupName;         // SpawnerGroup
        int group = -1;                // [2]
        // runtime
        bool active = false, deactivated = false, despawn = false, offscreen = false;   // [0x58] 0x80 / 0x4 / 0x40 / 0x10
        float delay = 0, timer = 0;    // [0xc], [0x10]
        int spawned = 0;               // [8]
        struct Obj {
            int id = -1;
            bool heavy = false, tracked = false;   // (the group's heavy / light count; in the list [5] / [6])
        };
        std::vector<Obj> objs;         // every object it spawned that still exists (their ends: FUN_00455f74)
        int tracked() const {
            int n = 0;
            for (const Obj& o : objs) n += o.tracked;
            return n;
        }
        int last = -1;
    };
    struct Group {
        std::string instance;
        uint32_t nameHash = 0;
        int maxSpawns = 0, limit = 0, minHeavies = 0, minLights = 0, mode = 0;
        float minDist = 0;
        std::vector<int> members;      // [8] / [9] (the original prepends: the newest first)
        int spawned = 0, alive = 0, heavies = 0, lights = 0;   // +8, +0x10, +0x14, +0x18
    };
    const hp::Instance* instanceOf(uint32_t nameHash) const;
    bool point(const Spawner& s, float out[3]) const;           // the spawner's (or its group field's) position
    bool radiusOk(const Spawner& s) const;                      // FUN_00453370
    bool inView(const Spawner& s) const;
    bool activate(Spawner& s);                                  // FUN_00455d88
    void deactivate(Spawner& s, bool despawn);                  // FUN_00455f54
    void frame(Spawner& s, float dt);                           // FUN_004536e0
    bool spawn(int index);                                      // FUN_00452078
    void ended(Spawner& s, size_t k);                           // FUN_00455f74
    int pick(Group& g, bool ignoreDist);                        // FUN_00453a88
    float unit() const { return m_host.unit ? m_host.unit() : 0.0f; }
    void trace(const char* fmt, ...) const;

    Host m_host;
    std::vector<Spawner> m_spawners;
    std::vector<Group> m_groups;
    std::map<uint32_t, int> m_byName, m_groupByName;
    bool m_debug = false;
};

}  // namespace cane::sly4
