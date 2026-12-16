# Interactive objects and mod missions

Include `<sly/gameplay.h>` from a standalone guest. This header also includes scene, navigation and mapped HUD types. Positions use centimetres with Z up. These operations address scene objects spawned by the current module in this world. Player handles, campaign object numbers and another module's tickets are invalid targets.

## Set up the package

A standalone project can use the following permissions in order. Remove the optional grants for features your mod does not use. The scene uses `entity.write`, which also requires player and entity read access. Add `navigation.read` if you call `navigation::findPath`. Save access requires separate approval.

```json
[
  "runtime.basic", "hud.write", "player.read", "entity.read", "entity.write",
  "navigation.read", "interaction.write", "gameplay.write", "ai.write", "mission.write"
]
```

Submit one mutation per update. A return value of `SLY_OK` means the request is queued. On a later update call `sly::command::getResult(ticket, status)`. Wait on `SLY_E_NOT_READY` and check both the return code and the resulting status. A successful spawn, prompt registration or mission start uses the ticket itself as its handle. Queries copy data immediately on success. World unload, code replacement and removal invalidate all handles.

## Inspect a lock

The following example assumes a successful scene spawn stored in `actor`. An invisible root can act as a marker. Bind a model for a visible object. Keep handles between callbacks and run each request below on a separate update after the previous commit succeeds.

```cpp
#include <sly/gameplay.h>
namespace job = sly::mission;
static sly::command::Ticket actor, prompt, mission, ticket;

int addPrompt() {
    sly::interaction::Anchor anchor{{0,0,45}, 180, "Inspect"};
    return sly::interaction::registerPrompt(actor, anchor, slyforge::ui::Next, prompt);
}
int startInspection() {
    job::Definition d{73, 2, 3, 0, "Harbour inspection", {
        {prompt, job::Interact, 0, "Inspect the lock"},
        {actor,  job::Defeat,   1, "Break the lock"}
    }};
    return job::start(d, mission);
}
int activate(unsigned task) {
    return job::setTask(mission, task, job::Active, ticket);
}
int damageLock() {
    return sly::damage::apply(actor, 50, sly::damage::Impact, ticket);
}
```

1. Call `addPrompt()`, then `startInspection()`, then `activate(0)`. The first task listens for the mapped Next button while the lock is in focus.
2. Read `job::State s{}` with `job::getState(mission, s)`. When `s.completed & 1u` is set, remove the prompt with `sly::interaction::remove(prompt, ticket)`.
3. Activate task 1. Call `damageLock()` on each of two subsequent gameplay events. A lethal hit despawns the lock and satisfies its active Defeat task.
4. When `s.completed == 3`, send `job::complete(mission, job::Success, ticket)`. Read the outcome until the next mission starts. Use `job::abort(mission, ticket)` to cancel a running mission.

### Interaction and damage

Each module can register eight prompts. The anchor offset is local to the model and at most 500 cm long. The radius is greater than zero and at most 600 cm. Labels and mission titles use 1–31 printable ASCII characters without `&`, followed by a zero byte. Supply your own localized strings.

The nearest in-range prompt across modules receives focus. `sly::interaction::getState(prompt, state)` reports `focused` and a cumulative `activations` counter. Compare the counter across updates to catch edges. The supported mapped actions are `slyforge::ui::Confirm`, `Back`, `Previous` and `Next`. They remain available to ordinary gameplay. The host suppresses focus while menus or cutscenes own input. Removing an entity invalidates all its prompts.

Owned targets begin with 100 health. Send 1–100 points of `Impact` or `Hazard`. `sly::damage::getHealth(actor, hp)` reports remaining health and the latest category. A required Defeat target is protected against lethal hits until its task is active. Each required Defeat task needs a distinct target. A lethal hit removes the entity with its collider, clears its AI order and makes future health queries return `SLY_E_STALE_HANDLE`.

### Route movement

Use an unattached actor spawned by your module. Call `sly::ai::setGoal(actor, destination, speed, ticket)` for a destination or pass a `sly::spatial::Path` with 2–64 points to `sly::ai::followPath(actor, path, speed, ticket)`. Choose 1–900 cm/s. The first waypoint must be within 1 cm horizontally of the actor. Check the command result on the next update. A rejected order leaves the previous route intact.

In a level, both commands need a loaded navigation mesh. The host checks segments against its walkable surface and blocking polygons. It preserves the actor’s vertical offset of up to 300 cm above or below the path.

On the flat Test World floor, `setGoal` travels in a straight line and `followPath` connects the supplied points in order. Keep the actor and every point within ±24000 cm on both X and Y. Spawn the actor at Z=0–300 cm. Use Z=0 for the route or use the actor’s height throughout (1 cm tolerance). The actor retains its height. Choose waypoints around obstacles yourself. Water and sea tests do not provide this floor. `sly::navigation::findPath` still requires a native mesh and `navigation.read`.

The follower translates a point agent with its scene model and any attached children. It does not simulate character animation, crowd avoidance or full-body collision. Read `sly::ai::Progress p{}` with `sly::ai::getProgress(actor, p)`. States are `Idle`, `Moving`, `Arrived` and `Blocked`. A blocked route stops at the last accepted pose and reports the reason in `p.status`. Send a new goal or route to recover.

### Objective rules and checkpoints

A module can run one mission with 1–8 indexed tasks. `Definition` specifies a nonzero local ID, task count, required mask, restored completion mask, title and tasks. A set bit at position i represents task i. Dependencies in `Task::after` can only reference earlier tasks. A restored mask must include the prerequisites of each completed task. One active task is shown at a time.

| Objective | Subject | Event that completes it |
| --- | --- | --- |
| Custom | Zero | The guest requests Succeeded after its own predicate passes |
| Interact | Prompt lease | A focused mapped press |
| Defeat | Scene entity | Lethal damage through this API |
| Arrive | Scene entity | Arrival after following an AI route |

Activate the task before its event. A missing subject fails an active task. A guest may also mark it Failed. Retry by activating the failed task again if its subject is available. Success requires all required tasks complete and no current task. Failure requires a failed task and no current task. Abort immediately dismisses the objective. Ending a mission leaves independently spawned objects and prompts under guest control. Missions never capture input or write campaign progress.

For optional checkpoints store a schema version, mission ID and `State::completed` with `sly::save::write` on a separate update. On reload use `sly::save::read`, validate your schema and ID, recreate live subjects and copy the mask into `Definition::restored`. Never save actor, prompt or mission handles.

## Windows replay

Run `python Sly3-Release/runtime/tests/Test-Gameplay.py GAME CLI DATA SCRATCH` with the matching game, SDK CLI, extracted data directory and an existing scratch directory. The script creates disposable profiles. It covers denied calls, prompt focus, mapped input, invalid transitions, damage, success, restore, abort, a native route in Venice and flat Test World movement. Append `floor` to run only the flat floor checks for direct goals, multiple waypoints, rejected replacements and displacement beyond the edge. The HUD comparison uses frames from the Test World before, during and after the mission.
