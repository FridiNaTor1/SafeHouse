# Animate a scene object

Use `<sly/animation.h>` with a GLB your mod has [loaded](Mod-assets.md) and [spawned](Scene-objects.md). An animated object can use rigid mesh nodes, a weighted skin, or both. The game evaluates the hierarchy once per simulation step. Its primary mesh uses those matrices for drawing, and attached objects follow compatible joint sockets. The distant level of detail uses its static model. This API leaves built-in actors, mission animations and player controllers alone.

## Prepare a model

Put the GLB in `files/assets/mod/lift.glb`. Keep the rest of the standalone format 3 manifest and use these fields.

```json
{
  "permissions": [
    "runtime.basic", "hud.write", "player.read", "entity.read",
    "assets.read", "assets.write", "entity.write", "mesh.write",
    "animation.read", "animation.write"
  ],
  "assets": { "lift": "glb" }
}
```

Author in metres with Y up. Use unique, case-sensitive names of 1–47 printable ASCII bytes for clips and for nodes you want to query. Give animation samplers float times in seconds, strictly increasing in the range 0–600, with a positive clip duration. Supported channels are translation, rotation and scale using `LINEAR` or `STEP`. Use unit quaternions in glTF XYZW order. Bake cubic curves before exporting. Matrix nodes may stay fixed. Animated nodes use translation, rotation and scale.

For skins, use one `JOINTS_0` and one `WEIGHTS_0` set of four values for every vertex. Encode joint indices as unsigned bytes or shorts. Use floats or normalized unsigned bytes or shorts for weights, with a sum of one. Inverse bind matrices are affine float MAT4 values in skin joint order. Omission uses identity matrices. Invalid weights, joint indices, cycles, singular matrices, duplicate tracks and invalid transitions fail the load.

| Per-model limit | Maximum |
| --- | ---: |
| Nodes | 256 |
| Skins | 8 |
| Joints per skin | 64 |
| Joint matrices across all rendered primitives | 2,048 |
| Clips | 64 |
| Channels per clip | 256 |
| Keys across all channels | 16,384 |

## Define transitions

Each named glTF animation is also a state. Add optional metadata to the animation's own `extras`. For example, a lift can loop in `rise` and allow only `drop` as its next state.

```json
{
  "name": "rise",
  "extras": {
    "slyforge": {
      "category": "lift",
      "loop": true,
      "blendSeconds": 0.25,
      "next": ["drop"]
    }
  }
}
```

The example shows the metadata fields. Keep the animation's existing samplers and channels. The category is optional and fits 23 printable ASCII bytes. By default clips hold their final pose, accept transitions to any other named clip, and use a 0.15 second entry blend. An empty `next` array blocks all outgoing state transitions. Direct `play` selects a compatible clip independently of the state graph. Both paths blend from the current evaluated pose, including when a previous transition is still in progress.

## Bind, play and read a joint

After the model request and entity spawn have both committed successfully, call this helper on each update for a single lift. The example expects a node named `tip` and plays the first clip. Keep separate state for each additional entity.

```cpp
#include <sly/animation.h>

namespace a = sly::animation;
struct Lift {
    sly::command::Ticket binding{}, instance{};
    a::Handle joint{};
    a::Pose pose{};
    unsigned step{};

    int update(a::Handle entity, a::Handle model) {
        if (step == 0) {
            int rc = a::bindRig(entity, model, binding);
            if (rc == SLY_OK) step = 1;
            return rc;
        }
        if (step == 1 || step == 2) {
            int status = SLY_E_NOT_READY;
            int rc = sly::command::getResult(step == 1 ? binding : instance, status);
            if (rc != SLY_OK) return rc;
            if (status != SLY_OK) return status;
            if (step == 1) {
                rc = a::getJoint(binding, "tip", joint);
                if (rc != SLY_OK) return rc;
                a::Page page{};
                rc = a::listClips(binding, 0, page);
                if (rc != SLY_OK) return rc;
                if (!page.count) return SLY_E_UNSUPPORTED;
                rc = a::play(entity, page.clips[0].handle, .25f, instance);
                if (rc == SLY_OK) step = 2;
                return rc;
            }
            step = 3;
        }
        return a::getPose(joint, pose);
    }
};
```

Retry on `SLY_E_NOT_READY` or `SLY_E_BUSY`. Handle any other failure before calling the helper again. The example's `pose.world[12..14]` holds X, Y and Z in game centimetres. The matrix is column-major with Z up and describes the simulation pose before visual part offsets. The remaining fields report instance, clip, playhead seconds and transition progress from 0 to 1.

- `listClips` accepts a loaded model or a committed binding. Start at cursor zero. Read up to 10 entries and use `Page::next` until it is zero.
- `getJoint` requires the binding so that two entities sharing the same model can return independent poses. An ambiguous joint name returns `SLY_E_CONFLICT`.
- `setState(entity, "drop", ticket)` validates the transition against the source clip. After a successful commit, save this ticket as the active instance.
- `stop(instance, .2f, ticket)` retires the instance when the request commits and fades to the rest pose. Both explicit fades and authored blends accept 0–5 seconds.
- A session can bind up to eight entities, once per entity. Replacing the primary mesh, releasing its asset, despawning the entity, unloading the world or replacing the module invalidates the old handles. Discard local state at those boundaries.

## Verify the result

The repository includes `Sly3-Release/runtime/tests/Test-Animation.py` for malformed inputs, joint poses, skin weights, rigid door motion, transitions and handle lifetime. `Test-AnimationWorld.py` builds two isolated guest profiles and compares matching Test World frames before, during and after playback when given the game executable.
