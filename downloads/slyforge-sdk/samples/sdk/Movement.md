# Move a character from a C++ mod

Use a standalone format 3 project with ABI `0.1` and `#include <sly/movement.h>`. The game supplies the active character. A handle belongs to the calling mod and expires after switching character, entering a vehicle or changing world. Reacquire it in the update that requests a move.

## Try a short hop in Test World

Set the `permissions` array in `manifest.json` to the following values. Choose only the write operation your project uses.

```json
["runtime.basic", "hud.write", "player.read", "entity.read", "physics.write"]
```

Replace `src/main.cpp` with this example. After a second it applies one upward impulse and checks the result on a later update. Start on foot in Test World.

```cpp
#include <sly/movement.h>

static float delay = 1.f;
static sly::command::Ticket pending{};
static bool finished;

int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}

void sly_mod_update(float dt) {
    if (finished) return;
    if (pending) {
        int result{};
        const int poll = sly::command::getResult(pending, result);
        if (poll == SLY_E_NOT_READY) return;
        if (poll == SLY_OK && result == SLY_OK)
            sly::log(SLY_LOG_INFO, "Impulse applied");
        else
            sly::log(SLY_LOG_WARNING, "Impulse declined");
        finished = true;
        return;
    }
    delay -= dt;
    if (delay > 0) return;
    sly_handle_t actor{};
    const int read = sly::player::entity(actor);
    if (read == SLY_E_NOT_READY) return;
    if (read != SLY_OK ||
        sly::physics::applyImpulse(actor, {0, 0, 650}, pending) != SLY_OK) {
        sly::log(SLY_LOG_WARNING, "Check the character and permissions");
        finished = true;
    }
}
```

## Choose the operation

| Call | Extra permission | What the game checks |
| --- | --- | --- |
| `sly::entity::setPosition(actor, center, ticket)` | `entity.write` | Follow a straight path up to 2,000 cm. Keep the current rotation and velocity. |
| `sly::entity::setTransform(actor, {center, yaw}, ticket)` | `entity.write` | Apply the same clearance checks and rotate around the vertical axis. The character stays upright. |
| `sly::player::teleport({ground, yaw}, ticket)` | `player.write` | Find a floor within 60 cm vertically of the requested point. Check the slope, landing space and water depth. Clear velocity on arrival. |
| `sly::physics::applyImpulse(actor, change, ticket)` | `physics.write` | Add a velocity change up to 900 cm/s to the current motion. The resulting speed cannot exceed 3,000 cm/s. Gravity and the controller continue to act. |

Positions use centimetres with Z up. Yaw uses radians within one revolution either way. `center` uses the same reference point as `sly::entity::position`. Use the ground under the character for teleport. Movement checks three 30 cm spheres along the body. The checks are a conservative clearance test for a standard upright actor. Player movement does not support a mounted actor, a vehicle or a custom collision shape.

## Handle the result

- A queued request has a nonzero ticket. Poll `sly::command::getResult` on a later update. The first return value describes the poll. The second reports what happened in the game.
- Each module can have one queued command. Multiple modules can request movement in one step. The first successful move wins. The others receive `SLY_E_CONFLICT`.
- A menu, scripted scene, change of control or blocked path can prevent a move after submission. On `SLY_E_STALE_HANDLE`, obtain a fresh handle before deciding whether to retry.
- A missing permission returns `SLY_E_DENIED`. Invalid coordinates, non-finite numbers and requests outside the permitted range are rejected. All movement permissions require `player.read` and `entity.read`.
