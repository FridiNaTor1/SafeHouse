# Place an object in the game

Use `<sly/scene.h>` from a standalone format 3 project. You can place a visible model, attach another object to one of its nodes, pose a moving part and give the model a solid box. The game keeps these changes for the current world and mod instance. The source GLB and stock level stay unchanged.

## Prepare a package

Put your opaque glTF 2.0 model at `files/assets/mod/crate.glb`. Add the following fields to your project manifest, retaining its other required fields. The existing permission order matters. The player and entity read grants are prerequisites for this runtime’s entity and physics writes.

```json
{
  "permissions": [
    "runtime.basic", "hud.write", "player.read", "entity.read",
    "assets.read", "assets.write", "entity.write", "physics.write", "mesh.write"
  ],
  "assets": { "crate": "glb" }
}
```

[Load a model or image](Mod-assets.md) covers the package limits and asset handles. Use glTF metres with Y up. Source coordinates (x, y, z) become (100z, 100x, 100y) in game centimetres. Keep all vertices within 10 metres of the model origin. Use opaque materials and optional embedded base-color PNG or JPEG images with TEXCOORD_0. A model can contain eight images of at most 1,024 pixels per side and 2,097,152 pixels combined.

## Spawn a crate and add a solid box

Call `updateCrate()` from your existing `sly_mod_update`. This example places a crate with its origin at the center, 60 cm above the Test World floor. The box is 100 × 80 × 120 cm. Adjust the placement and dimensions to fit your model. The helper sends one request at a time and waits for its result. If the box fails, it removes the uncollidable crate.

```cpp
#include <sly/scene.h>

static void updateCrate() {
    enum Step { Load, Spawn, Collider, Remove, Done };
    static Step step = Load;
    static sly::assets::Handle model;
    static sly::command::Ticket entity, pending;
    if (step == Done) return;
    if (pending) {
        int status = SLY_E_NOT_READY;
        int rc = sly::command::getResult(pending, status);
        if (rc == SLY_E_NOT_READY) return;
        if (rc != SLY_OK || status != SLY_OK) {
            sly::log(SLY_LOG_WARNING, "Crate request failed");
            step = step == Collider ? Remove : Done;
        } else if (step == Load) {
            step = Spawn;
        } else if (step == Spawn) {
            entity = pending;
            step = Collider;
        } else {
            step = Done;
        }
        pending = 0;
    }
    int rc = SLY_OK;
    switch (step) {
    case Load:
        rc = sly::assets::resolve("crate", sly::assets::Model, model);
        if (rc == SLY_OK) rc = sly::assets::request(model, pending);
        break;
    case Spawn:
        rc = sly::entity::spawn(model, {{350,100,60},{}}, pending);
        break;
    case Collider:
        rc = sly::physics::bindCollider(entity, {{},{50,40,60}}, pending);
        break;
    case Remove:
        rc = sly::entity::despawn(entity, pending);
        break;
    case Done:
        return;
    }
    if (rc != SLY_OK && rc != SLY_E_BUSY) {
        sly::log(SLY_LOG_WARNING, "Crate request rejected");
        step = step == Collider ? Remove : Done;
    }
}
```

`SLY_OK` on a write means the request entered the queue. Poll `sly::command::getResult` on a later update. Only a completed success provides a valid object, mesh or attachment handle. A successful mesh bind means the runtime accepted the model. The renderer uploads it when it is first drawn.

## Edit the object

All operations below use the `sly::` namespace. A pose is a position and three XYZ angles in degrees. Rotation order is Rz × Ry × Rx. An all-zero pose is the identity. The scene uses centimetres with Z up. This applies to part offsets and box dimensions too.

| Operation | Grant | Usage |
|---|---|---|
| `entity::spawn(prefab, world, ticket)` | `entity.write` | Zero creates an empty parent. A loaded model also requires `mesh.write`. The ticket becomes the entity handle and, for a visible prefab, its initial mesh lease. |
| `entity::getPose(entity, world)` | `entity.write` | Read the current world pose of your own object immediately. |
| `entity::setPose(entity, world, ticket)` | `entity.write` | Move a root object and its descendants. Detach first to move a child independently. |
| `entity::attach(child, parent, socket, local, ticket)` | `entity.write` | Pass `""` for the root or an exact, unique GLB node name up to 48 bytes. Keep the ticket as the binding. A named node may be an empty attachment point. |
| `entity::detach(binding, ticket)` | `entity.write` | Preserve the current world pose and invalidate the binding. |
| `entity::despawn(entity, ticket)` | `entity.write` | Remove the model and box. Direct children detach in place. |
| `mesh::bind(entity, model, ticket)` | `mesh.write` | Replace the model. This resets part poses and detail settings, retaining the entity and its box. Release named attachments first. Use the completed ticket for future mesh operations. |
| `mesh::setPartPose(mesh, node, delta, ticket)` | `mesh.write` | Supply a drawable GLB node index. Rotate around its authored origin and shift it in native model axes. The delta replaces the previous delta. Use `{}` to reset. |
| `mesh::setLod(mesh, distant, switchCm, hideCm, ticket)` | `mesh.write` | Select a second loaded GLB at the switch distance. Use zero for both distant and switchCm to disable the second model. Zero hideCm keeps the model visible at long range. |
| `physics::bindCollider(entity, box, ticket)` | `physics.write` | Pass `{{centerX,centerY,centerZ},{halfX,halfY,halfZ}}` for one oriented solid box. An all-zero box removes it. Include `physics.read` to verify it by raycast. |

A named attachment follows the node’s rigid animation when available. It falls back to the rest pose for a missing or non-rigid animated transform. An attachment to a posed drawable node follows that part. Editing a visual part leaves the parent’s collision shape unchanged. The distant mesh uses its rest pose and shares the same entity transform. Hiding a mesh leaves its collision active.

## Limits and cleanup

- Each mod can own 16 objects. Across mods the world supports 64 objects, 262,144 vertices, 131,072 triangles, 1,024 drawable primitives and 8,388,608 decoded image pixels. Both detail levels count.
- A model supports up to 256 materials. The renderer reuses retired copies of identical models. Across a game process the upload pool holds up to 256 model copies, 524,288 vertices, 262,144 triangles, 2,048 primitives and 16,777,216 pixels. Loading different models beyond these limits returns `SLY_E_LIMIT`. Restarting the game clears the pool.
- Absolute position limits per axis are 1,000,000 cm in the world, 10,000 cm for attachments and 2,000 cm for part offsets or box centers. Box half extents range from 1 to 2,000 cm. Angle limits are ±360°. Use finite values throughout.
- Set nonzero detail distances between 10 and 100,000 cm. A nonzero hide distance must exceed the switch distance. A box moves with its entity as a rigid surface. Gravity, movable rigid bodies and mesh-shaped collision are outside this helper.
- A cycle, second parent or replacing a model with a named attachment returns `SLY_E_CONFLICT`. A stale handle includes handles from another mod, expired leases and IDs from a previous world or reload.
- Release asset handles once you no longer need to bind them. Existing static geometry remains resident while its entity owns it. Keep a rig asset available while its animation is active. The game clears remaining scene objects on mod teardown, replacement or world unload.

The regression probe in `Sly3-Release/runtime/tests/Test-SceneApi.py` builds two original GLBs, compares game frames with and without grants and checks native ray hits while an animated socket lifts a child object. Pass `--stress` to test 264 consecutive mesh replacements and have the Test World player stand on an elevated box. The test removes the box and checks that the player lands on the original floor.
