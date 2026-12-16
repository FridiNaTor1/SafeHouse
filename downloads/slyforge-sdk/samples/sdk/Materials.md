# Change a material on a scene object

Use `<sly/material.h>` from a format 3 guest. The example uses a [scene object](Scene-objects.md) and a [loaded PNG](Mod-assets.md) from the same package. It changes the primary model of that instance. Other instances, stock game assets and the distant LOD keep their original appearance.

## Permissions and assets

Keep the other required fields in your manifest. This example can spawn the model and load two images. Declare the names of files stored in `files/assets/mod/`.

```json
{
  "permissions": [
    "runtime.basic", "hud.write", "player.read", "entity.read",
    "assets.read", "assets.write", "entity.write", "mesh.write",
    "render.material.read", "render.material.write"
  ],
  "assets": { "panel": "glb", "paint": "png", "alternate": "png" }
}
```

Only `material::get` requires `render.material.read`. All eight queued operations require `render.material.write`. A successful request returns a ticket. Poll `command::getResult` in a later update before using the result or submitting the next mutation.

## Apply paint to part zero

Call this function once per update after the entity and image are ready. Keep the returned creation handle to update the material and the binding lease to restore just this part. The function also cleans up if the image or binding request fails.

```cpp
#include <sly/material.h>
namespace mat = sly::material;
using sly::command::Ticket;

static Ticket surface, binding;
static void applyPaint(Ticket entity, Ticket image) {
    enum Step { Create, SetImage, Bind, Cleanup, Done };
    static Step step = Create;
    static Ticket pending;
    if (binding || step == Done) return;
    if (pending) {
        int result = SLY_E_NOT_READY;
        int rc = sly::command::getResult(pending, result);
        if (rc == SLY_E_NOT_READY) return;
        if (rc != SLY_OK || result != SLY_OK) {
            step = surface && step != Cleanup ? Cleanup : Done;
        } else if (step == Create) {
            surface = pending;
            step = SetImage;
        } else if (step == SetImage) {
            step = Bind;
        } else {
            if (step == Bind) binding = pending;
            else surface = 0;
            step = Done;
        }
        pending = 0;
    }
    mat::Factors f{};
    f.metallic = 0.25f;
    f.roughness = 0.4f;
    int rc = SLY_OK;
    switch (step) {
    case Create: rc = mat::create(f, pending); break;
    case SetImage: rc = mat::setTexture(surface, mat::BaseColor, image, pending); break;
    case Bind: rc = mat::bindToMesh(surface, entity, 0, pending); break;
    case Cleanup: rc = mat::release(surface, pending); break;
    case Done: return;
    }
    if (rc == SLY_E_BUSY) return;
    if (rc != SLY_OK) step = surface && step != Cleanup ? Cleanup : Done;
}
```

The mesh argument accepts the spawn ticket or the current mesh binding ticket. A part is a zero-based nonempty GLB mesh in the loaded model. Replacing the primary mesh or despawning the entity ends its binding. Binding a second material to an occupied part returns `SLY_E_CONFLICT`.

## Factors and maps

All eight factors are finite values from 0 to 1. Linear RGB tints the native vertex lighting. The regular and additive passes share an alpha cutout at 0.5. The renderer adds a GGX highlight from a fixed sky direction to the regular pass. Final roughness has a minimum of 0.07. Models with missing UVs sample a constant coordinate. Degenerate UVs keep the mesh normal.

| Role in `sly::material` | Encoding | Effect |
|---|---|---|
| `BaseColor` | sRGB, linear alpha | Tinted base color |
| `Normal` | Linear RGB | Tangent-space normal, XY scaled by `normalScale` |
| `ORM` | Linear RGB | Red gives occlusion, green multiplies roughness and blue multiplies metallic |
| `Emissive` | sRGB | Additive light scaled by `emission` |

Without maps the renderer uses the original GLB texture. Adding a map creates a private RGBA8 atlas. Unassigned tiles use white base color, a flat normal, white ORM and black emission. The four tiles have one level and share dimensions up to 1,024 × 1,024 pixels. Storage is 16 bytes per source pixel. An atlas at the maximum size uses 16 MiB.

Use `mat::setFactors(surface, factors, ticket)` to change every factor, or `mat::setRoughness(surface, 0.3f, ticket)` to change one. Read a confirmed edit with `mat::Parameters p{};` and `mat::get(surface, p)`. The result includes `p.factors`, effective `p.images[role]`, `p.bindings` and `p.overriddenMask`, with one bit per role.

## Temporary changes and cleanup

- Start an override with `sly::texture::override(surface, alternate, mat::BaseColor, lease)`. Keep both asset handles loaded. A role accepts one temporary override at a time.
- Restore the previous image with `sly::texture::release(lease, ticket)`. Releasing a source asset also drops its reference at the next update. Passing zero to `mat::setTexture` removes a permanent map after any override has ended.
- Restore one mesh part with `mat::release(binding, ticket)`. Release the entire material and all its leases with `mat::release(surface, ticket)`. Each operation uses its own result ticket.

Each mod can own eight materials, 16 bindings and 32 MiB of current atlas storage. World limits are 64 materials, 128 bindings and 128 MiB. The renderer retires old textures through the same deferred cleanup path as streamed textures. World changes and module unload release the guest's materials.
