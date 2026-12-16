# Build and enter a custom level

Use `<sly/level.h>` in a standalone C++ project. This API adds a map with physical terrain to the current world. It keeps the original mission, world file and native save intact. Start in an empty Test World. Keep the return point outside your terrain.

## Choose permissions

```json
"permissions": [
  "runtime.basic", "hud.write", "player.read", "entity.read",
  "level.write", "physics.write", "terrain.write", "player.write",
  "save.read", "save.write"
]
```

`level.write` allows registration and inspection. Streaming requires `physics.write`. Moving the player also requires `player.write`. Add `terrain.write` for patches. Omit the save grants if the map has no persistent checkpoint. The reviewer displays the requested permissions before activation.

## Start with two zones

The following example enters the first zone, travels to the second through a portal, then returns home. Each change submits a ticket. The next update checks the result before continuing. Production mods can use a button or an interaction prompt to trigger each transition.

```cpp
#include <sly/level.h>
namespace map = sly::level;
using sly::command::Ticket;
static Ticket pending;
static map::Handle level;
static int stage;
static float delay;

int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}
void sly_mod_update(float dt) {
    if (stage < 0) return;
    if (pending) {
        int result{};
        int code=sly::command::getResult(pending,result);
        if (code==SLY_E_NOT_READY) return;
        if (code!=SLY_OK || result!=SLY_OK) {
            sly::log(SLY_LOG_WARNING,"Level operation failed");
            stage=-1;
            return;
        }
        if (stage==0) level=pending;
        pending=0;
        ++stage;
        delay=stage==1 ? 1.f : 3.f;
    }
    delay-=dt;
    if (delay>0 || stage>=4) return;
    int code=SLY_OK;
    switch(stage) {
    case 0: {
        map::Descriptor d{1,73001,2,2,1};
        d.zone[0]={2200,-1500,440,500,0x21b187};
        d.zone[1]={6200,-1500,550,500,0x2961ba};
        d.spawn[0]={0,1250,1250,0};
        d.spawn[1]={1,1250,1250,0};
        d.portal[0]={0,1,160};
        code=map::registerLevel(d,pending);
        break;
    }
    case 1: code=map::enter(level,0,pending); break;
    case 2: code=map::usePortal(level,0,pending); break;
    case 3: code=map::exit(level,pending); break;
    }
    if (code!=SLY_OK) {
        sly::log(SLY_LOG_WARNING,"Level request rejected");
        stage=-1;
    }
}
```

A portal checks the distance to its source at commit. Stay close to the first spawn during this example. In a game, handle a rejected transition by giving the player a chance to move back and try again. A blocked exit leaves the map active.

## Authoring rules

| Record | Values |
| --- | --- |
| Descriptor | Version 1, nonzero map ID, one to four zones, one to eight spawns, zero to eight directed portals. Use a new ID when changing spawn order. |
| Zone | Origin in world centimetres, positive Z up. X and Y within ±90,000 cm, Z within ±30,000 cm. A six by six grid with square cells of 150 to 2,000 cm. Keep the XY footprints separate. |
| Spawn | Zone index, local X and Y in centimetres, yaw in radians. Keep 64 cm from the outer edges and leave room for the character. |
| Portal | Source and destination spawn indices plus a radius of 40 to 800 cm. A two-way link uses two records. |
| Checkpoint | A spawn index and an unsigned 32-bit value saved in a private slot for the mod. Save while inside the level with that zone loaded. Writes share a 30-frame interval with the mod's other saves. |

All indices begin at zero. One map per module can be registered in a world. One map can have active terrain at a time. The game checks support, clearance and the player's identity. Travel can fail while driving, in a menu or during another movement command.

## Edit terrain

```cpp
// Put this in a helper called after registration and before entering zone 1.
int raisePlatform(map::Handle level, Ticket& ticket) {
    map::State state{};
    int rc=map::inspect(level,state);
    if (rc!=SLY_OK) return rc;
    sly::terrain::Patch patch{level,1,state.revision[1]};
    for (unsigned i=0;i<map::Cells;++i) {
        patch.heights[i]=180;
        patch.rgb[i]=i%2 ? 0x54a1dc : 0x2961ba;
    }
    return sly::terrain::applyPatch(patch,ticket);
}
```

A patch supplies all 36 cells, indexed by `y * 6 + x`. Each signed height ranges from −200 to 600 cm relative to the zone. Colors use `0xRRGGBB`, with zero inheriting the base color. Keep a copy of the previous layers if you want to change only one tile. A stale revision is rejected. Mesh and collision update together when the zone is loaded. On unloaded terrain the new layers take effect at the next load.

You can preload a destination with `loadZone` and release the old terrain with `unloadZone` after travelling. The active zone and the ground around the player are protected. Manage independently spawned scene objects through [scene handles](Scene-objects.md). Repeated identical terrain can reuse its GPU upload. This build permits 256 distinct terrain uploads per process.

## Resume and verify

Call `setCheckpoint(level, 1, 37, pending)` inside the second zone and poll the ticket. After reopening, register the same map ID, then call `inspect`. A saved index differs from `map::NoSpawn`. Pass the index to `enter` when ready. Terrain patches and runtime objects must be recreated by your mod.

The regression program `Test-Levels.py` builds a real package and a denied control. It verifies both transitions, return, a terrain edit, the player's landing height, stale revisions, protected ground, a disk checkpoint and restoration on the next launch.
