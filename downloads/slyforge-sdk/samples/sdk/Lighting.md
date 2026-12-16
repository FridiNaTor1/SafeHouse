# Add a point light to the scene

Use `<sly/lighting.h>` from a format 3 guest. Add `render.read` and `render.write` to the existing permissions in `manifest.json`, before any service or level permissions. A mod that only inspects the renderer needs just `render.read`.

The game uses the same forward lighting pass as the built-in vehicle lamps. A point light can illuminate nearby characters and dynamically lit objects. The engine selects up to four of the strongest lights for each object, including existing game lights. A small or distant light can fall outside this selection. Static baked surfaces, the HUD and shadow maps receive no new lighting pass.

## Read the active renderer

Call `sly::render::getCapabilities(caps)` with a `sly::render::Capabilities` object once the scene is active. Check for `SLY_OK`. The call returns `SLY_E_NOT_READY` while the graphics target is unavailable.

| Field | Meaning |
|---|---|
| `backend` | `sly::render::OpenGL` or `sly::render::Vulkan` |
| `width`, `height` | Current scene resolution in pixels, which can differ from the window size |
| `samples` | Samples per pixel, 1 when multisampling is off |
| `features` | Bit flags `sly::render::SceneRGBA8` and `sly::render::ForwardPointLights` |
| `lightsPerMod`, `lightsPerWorld` | Up to 2 lights per guest and 8 across all guests |
| `lightsPerObject`, `shadowLightsPerMod` | 4 selected lights per object and 0 guest shadow lights |

These are supported limits. The game can reject a creation with `SLY_E_LIMIT` when the shared budget or the native light list is full.

## Create, update and release

`sly::light::Point` holds a world position, radius, red, green, blue and intensity, in that order. Positions use centimetres with Z up. Each coordinate must be within ±1,000,000 cm. Use a radius from 10 to 1,200 cm, RGB channels from 0 to 1 with at least one above zero, and an intensity greater than zero and at most 2. Values must be finite.

Each change requires `render.write`. A successful submission returns a ticket. Poll `sly::command::getResult` on a later update. Only after a successful creation result does **the creation ticket become the light handle**. Keep it separately from the tickets for later edits.

Call this example once per update with the position of a nearby object. It places a warm light above the object, changes it to blue after 90 updates and releases it after another 90.

```cpp
#include <sly/lighting.h>

static void showLamp(sly_vec3_t position) {
    namespace lamp = sly::light;
    static lamp::Handle handle;
    static sly::command::Ticket pending;
    static unsigned action, delay;
    if (action >= 3) return;
    if (pending) {
        int status = SLY_E_NOT_READY;
        int rc = sly::command::getResult(pending, status);
        if (rc == SLY_E_NOT_READY) return;
        if (rc != SLY_OK || status != SLY_OK) {
            action = handle && action == 1 ? 2 : 3;
        } else {
            if (action == 0) handle = pending;
            ++action;
            delay = 90;
        }
        pending = 0;
        return;
    }
    if (delay) { --delay; return; }
    position.z += 160;
    lamp::Point point{position, 650, 1.f, .5f, .2f, 1.f};
    int rc;
    if (action == 0) rc = lamp::create(point, pending);
    else if (action == 1) {
        point.red = .1f;
        point.blue = 1.f;
        rc = lamp::update(handle, point, pending);
    } else rc = lamp::release(handle, pending);
    if (rc != SLY_OK && rc != SLY_E_BUSY) action = handle && action == 1 ? 2 : 3;
}
```

Only one queued command per guest can be pending at a time. Retry `SLY_E_BUSY` on a later update. Invalid parameters return `SLY_E_INVALID_ARGUMENT`. After a successful release the previous handle returns `SLY_E_STALE_HANDLE` and the next lighting pass removes its effect. Handles only work in the instance that created them. Code replacement and unloading clear the guest's remaining lights.
