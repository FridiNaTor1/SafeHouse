# Sky, weather, water and visual effects

Include `<sly/environment.h>` from a format 3 guest. Add `render.write` to change the scene, `effects.write` to manage particle emitters, or both. All calls return a status. Submit one command at a time and poll `sly::command::getResult` on a later update. A successful result applies the change at a simulation boundary. The weather result starts the transition.

## Ownership and cleanup

Effect, weather, environment, time, fog and panorama each have one independent owner. A second guest trying to change an occupied layer receives `SLY_E_CONFLICT`. A successful replacement by the same guest invalidates its previous lease. Keep the **latest successful ticket** for each layer and each water patch. Pass that ticket to `sly::render::releaseLayer(lease, pending)` to return the layer to the game. A foreign or expired lease returns `SLY_E_STALE_HANDLE`.

Emitters keep the **original spawn ticket** across updates. Use `sly::vfx::stop` to release one. World changes, module replacement and unload remove all outstanding overrides and emitters. No guest receives a graphics handle or access to a framebuffer.

This example starts a short rain shower and releases its weather layer. Call `shower(seconds)` once per simulation update.

```cpp
#include <sly/environment.h>

static void shower(float seconds) {
    namespace draw = sly::render;
    static sly::command::Ticket pending, lease;
    static float elapsed;
    static bool done;
    if (done) return;
    if (pending) {
        int status = SLY_E_NOT_READY;
        int rc = sly::command::getResult(pending, status);
        if (rc == SLY_E_NOT_READY) return;
        if (rc != SLY_OK || status != SLY_OK || lease) done = true;
        else lease = pending;
        pending = 0;
        return;
    }
    int rc;
    if (!lease) rc = draw::setWeather(draw::Rain, 2.f, pending);
    else {
        elapsed += seconds;
        if (elapsed < 8.f) return;
        rc = draw::releaseLayer(lease, pending);
    }
    if (rc != SLY_OK && rc != SLY_E_BUSY) done = true;
}
```

## Scene controls

Use finite numbers. Colors use RGB channels from 0 to 1. Positions and distances use centimetres with Z up. Invalid input returns `SLY_E_INVALID_ARGUMENT` and leaves the previous layer intact.

| Function in `sly::render` | Controls and limits |
|---|---|
| `setEffect` | `Tint` applies a color across the main scene. `Vignette` fades the color towards the center. Strength 0–0.8. Both run before the HUD. |
| `setWeather` | `Clear`, `Rain`, `Mist` or `Storm`. A transition of 0–60 seconds starts from the current blend. Storm increases precipitation, fog and wind without lightning flashes. Clear removes the weather contribution while retaining its lease. |
| `setEnvironment` | Zenith, horizon and sun colors. Ambient, sunlight, water reflection and sky opacity 0–1. Panorama rotation ±360 degrees about Z and exposure 0–2. One unshadowed directional light competes for the native forward light slots. Static baked lighting stays intact. |
| `setTime` | Fixed hour from 0 inclusive to 24 exclusive. It affects sun direction, daylight tint and sky reflections. Advance the cycle by supplying another hour. Mission timers keep running independently. |
| `setFog` | Near and far distances satisfy 1 ≤ near < far ≤ 1,000,000. Density 0–1. Zero turns off fog. Explicit fog overrides weather fog. Native surfaces retain their own fog factors. |
| `setSky` | A loaded equirectangular RGB or RGBA PNG with width twice its height, up to 1024 × 512. The center points along +X and the top towards +Z. The sky uses RGB, with opacity controlled by the environment layer. |

For a custom sky, [declare and load an image](Mod-assets.md) using `assets.read` and `assets.write`. Keep the image handle until the result of `setSky` succeeds. The game then owns a copy for this lease, so you can release the source handle. The renderer samples the panorama on a 96 × 54 grid with horizontal wrapping. The sky replaces the procedural gradient while retaining time, exposure and weather adjustments. Releasing it restores the gradient if an environment or time layer remains. The native multiview VR pass skips the sky and screen overlays.

## Water attached to a scene entity

Include `<sly/scene.h>`. A standalone guest can add `player.read`, `entity.read` and `entity.write` to spawn an anchor with `sly::entity::spawn(0, pose, ticket)`. After the result succeeds, call `sly::water::setParameters(ticket, settings, pending)` with a separate output ticket. Use the same entity handle for subsequent changes. A horizontal surface follows the entity origin, including its vertical movement. Despawning the anchor removes the patch.

Each guest may have two patches, with four active across all guests. The native translucent particle pass draws a 24 × 24 grid for each patch. Two traveling waves drive the crest foam. The reflection samples the sky. The surface is visual only. It leaves native water depth, collision, buoyancy and swimming unchanged.

| Field in `sly::water::Parameters` | Range |
|---|---|
| `width`, `length` | 10–5,000 cm |
| `height` | Vertical offset from the anchor, ±500 cm |
| `wavelength` | 10–5,000 cm and at least one tenth of the larger extent |
| `amplitude` | 0–100 cm and at most one quarter of the wavelength |
| `speed` | ±500 cm/s |
| `color`, `reflection`, `foam`, `opacity` | 0–1 per channel |

## Particle emitters

Use `sly::vfx::spawn` with `Sparks`, `Smoke` or `Fireflies`. Each preset runs a deterministic loop. Use `update` with the full parameter block to move or recolor an emitter, and `stop` to remove its particles. Four emitters per guest and 16 globally are available. Each uses 1–48 particles. A full pool returns `SLY_E_LIMIT`. Emitters farther than 12,000 cm from the eye skip drawing while their clock continues. Weather has a separate maximum of 384 rain streaks.

| Field in `sly::vfx::Parameters` | Range |
|---|---|
| `position` | World coordinates, ±1,000,000 cm per axis |
| `radius`, `size` | Spawn radius 0–500 cm, billboard size 0.5–80 cm |
| `speed`, `lifetime` | 0–600 cm/s, 0.1–8 seconds per cycle |
| `color`, `opacity` | 0–1 per channel |
| `count`, `seed` | 1–48 particles, any unsigned 32-bit seed |
