# NPC Arena

Open **NPC Arena.slyn** from the `npc-arena/PAL` or `npc-arena/USA` folder in the editable samples. Build the project and run it in the flat Test World. Keep the project folder together. The two small robots are original GLB models in `files/assets/mod`.

Pip, the teal companion, defends you against Cinder. Press **L1** or the mapped key to recall Pip. Press it again to send Pip back into combat. The HUD shows each robot’s health, Cinder’s phase and the next attack. Cinder starts phase II at 70 HP and phase III at 30 HP. The first robot to lose all 100 HP disappears. Restart the test to replay the encounter.

## Change the encounter

Edit `companion` and `phases` near the top of `src/main.cpp`. Try raising Pip’s damage from 15 to 20 or extending the pause before phase III. The project includes local copies of both headers for earlier Guest Kits with `gameplay.h`. A kit that ships `<sly/boss.h>` uses the SDK headers.

```cpp
#include <sly/boss.h>

static sly::npc::Agent helper{};
static sly::boss::Fight rival{};
constexpr sly::npc::Behavior escort{240, 600, 900, 140, {125, .3f, .6f, 15}};
constexpr sly::boss::Phase stages[] = {
    {100, {160, 650, 950, 120, {145, .55f, .90f, 12}}, 0},
    { 40, {240, 750, 950, 120, {180, .35f, .50f, 20}}, .5f}
};

int helperTurn(const sly::scene::Vector& player, bool assist, float seconds) {
    return sly::npc::update(helper, escort, {assist ? rival.agent.actor : 0, &player}, seconds);
}
int bossTurn(float seconds) {
    return sly::boss::update(rival, stages, {helper.actor}, seconds);
}
```

Set `helper.actor` and `rival.agent.actor` to **completed spawn tickets** from this guest. Pass seconds since that actor’s previous turn. Alternate turns because the guest can submit only one mutation per update. Keep the agent and fight objects between updates. Clear them on world changes and recreate the actors.

| Field | Meaning |
| --- | --- |
| `Behavior` | Speed in cm/s, detection radius, pursuit limit from the leader or home, following distance, attack |
| `Attack` | Reach in cm, windup and recovery in seconds, damage from 1 to 100, optional `damage::Impact` or `damage::Hazard` |
| `Orders` | One optional enemy handle, a leader position, a patrol array and its count. The pointers need to live only for this call. |
| `Phase` | Inclusive HP threshold, behavior and transition pause in seconds. Use descending thresholds from 100 to at least 1. |

Use `{0, &player}` for escort, `{enemy}` for guarding a home position, or `{enemy, nullptr, points, count}` for an interruptible loop through 1–64 waypoints. The first measured pose sets home. Detection starts pursuit. Losing the enemy beyond the pursuit limit resumes the previous task. An attack requires the same target to stay within reach throughout the windup. A phase change cancels an unsubmitted attack. A large hit can skip a phase.

## Host results and limits

- A queued hit becomes `agent.hit` on its first successful result. `agent.pending` identifies outstanding work. Retry `SLY_E_NOT_READY` or `SLY_E_BUSY` on another update. Handle other errors explicitly. `State::Gone` means the actor handle expired. In NPC Arena only lethal damage removes a live actor.
- `fight.phase` is zero-based. `fight.changed` signals entry into another row. Use `agent.state` to drive poses, effects or sounds. The sample leans the models during windup and recovery.
- Movement uses direct `entity::setPose` steps on an open XY plane, in centimetres with Z up and the model facing +X. Steps cap elapsed movement at 0.1 seconds. Obstacles and slopes require an authored route. See [route movement](Gameplay.md#route-movement). Avoid issuing a route and direct poses to the same actor together.
- The controllers require `entity.write` and `gameplay.write` with their [scene prerequisites](Scene-objects.md). The example also loads models, reads a mapped action and draws a HUD. Its player position is read-only. Only objects spawned by this module can move or take damage through these helpers. Campaign actors and other mods’ entities are outside their scope.

## Place items in Test World

The matching Windows runtime supports a local placement exercise on the flat test floor. Choose **N** to open the inventory and **Tab** to change category. Press **Ctrl+F** to search. Select with the arrow keys and press **Enter**. Use the mouse and **WASD** to fly, **Q/E** for height and **R** to rotate. Click to place a copy, **Esc** to put it away, **Ctrl+Z** to undo or **F** to resume play.

Seven exercise items work independently of the local scenery catalogue. Up to fourteen additional decorations use models already present in the loaded world. The editor does not bundle these models with your mod. The bridge, scaffold and metal crate provide walking surfaces. Test placements are temporary with a budget of 128 active slots. Use the NPC Arena project for persistent, programmable behaviour.

To repeat the scripted checks, run `Sly3-Release/runtime/tests/Test-WorldInventory.py` with the game executable, the extracted PAL or USA data directory and an optional scratch directory. The script uses Python 3.10+ and Pillow. Use `tools/SlyForgeSDK/guest/tests/npc_arena.py` for the separate WebAssembly sample.
