# Load a model, image or sound from your mod

Include `<sly/assets.h>` in a format 3 guest. The game reads the bytes approved for this installed package. The guest uses a short ID and receives an opaque handle. It can inspect the decoded geometry or image dimensions. Loading a model or sound leaves it ready for a separate spawn or playback request.

## Declare the files

Add `assets.read` and `assets.write` to the existing `permissions` array in `manifest.json`, before any service or level permissions. Keep the existing runtime and behavior permissions. Add this top-level field for extra files.

```json
{
  "assets": {
    "buoy": "glb",
    "badge": "png",
    "chime": "wav"
  }
}
```

Place `buoy.glb`, `badge.png` and `chime.wav` in your project's `files/assets/mod/` directory. Rebuild and install the new package. A changed file changes the package digest and requires approval again.

Use up to three extra files, each at most 1 MiB. Choose unique IDs of 1–48 lowercase ASCII letters, digits, underscores or hyphens. Windows device names are reserved. Two further IDs are available automatically with the corresponding `behavior.2` project.

| Guest ID | Project | Role |
|---|---|---|
| `attachment` | Ability model in `Models/attachment.glb` | `sly::assets::Model` |
| `body` | Vehicle model in `files/assets/models/vehicles/body.glb` | `sly::assets::Model` |
| `buoy` | Extra GLB declared above | `sly::assets::Model` |
| `badge` | Extra PNG declared above | `sly::assets::Image` |
| `chime` | Extra WAV declared above | `sly::assets::Audio` |

IDs apply only to the current mod. The package cover, stock game files and files belonging to other mods are outside this API.

## Request an image

Call `inspectBadge()` from your existing update function. The first call queues work. A later update checks both the ticket and the result of decoding. The example releases the image once its dimensions have been read.

```cpp
#include <sly/assets.h>
namespace assets = sly::assets;

static void inspectBadge() {
    static assets::Handle image;
    static sly::command::Ticket ticket;
    static bool finished;
    if (finished) return;
    if (!image && assets::resolve("badge", assets::Image, image) != SLY_OK) {
        finished = true;
        return;
    }
    if (!ticket) {
        int rc = assets::request(image, ticket);
        if (rc == SLY_OK || rc == SLY_E_BUSY) return;
    } else {
        int status = SLY_E_NOT_READY;
        int rc = sly::command::getResult(ticket, status);
        if (rc == SLY_E_NOT_READY) return;
        assets::Info info{};
        if (rc == SLY_OK && status == SLY_OK &&
            assets::getInfo(image, info) == SLY_OK && info.ready) {
            if (info.width == info.height)
                sly::log(SLY_LOG_INFO, "Square badge loaded");
        }
    }
    assets::release(image);
    finished = true;
}
```

## Access and lifetime

| Call | Permission | Result |
|---|---|---|
| `resolve(id, role, handle)` | `assets.read` | Repeated lookups share a handle until release. Pass the ID without a path or extension. |
| `getInfo(handle, info)` | `assets.read` | Returns `role`, encoded `bytes` and `ready`. Other fields remain zero until loading succeeds. |
| `request(handle, ticket)` | `assets.write` | Queues validation and decoding. The guest shares one pending command slot with other queued operations. Retry `SLY_E_BUSY` on a later update. |
| `release(handle)` | `assets.write` | Drops the decoded data and invalidates the handle immediately. A pending request for it finishes with `SLY_E_STALE_HANDLE`. Resolving again gives a fresh handle. |

`assets.write` requires `assets.read`. The write permission controls memory residency only. The package files stay unchanged. With read access alone you can inspect the declared role and byte count. The game discards remaining handles and data when the module is removed or replaced. Keep handles and tickets out of saved progress.

## Supported data

- **GLB** uses a single embedded binary buffer and glTF 2.0 triangle geometry. The host reads positions and indices for the active scene at rest, including node transforms. `parts`, `vertices` and `triangles` count instantiated primitives and geometry. `min[3]` and `max[3]` give measured bounds in metres, Y up. The loader also validates [authored animations and skins](Animation.md). Use uncompressed meshes without morph targets, sparse accessors, GPU instancing, required extensions or external resources.
- **WAV** accepts 16-bit PCM, mono or stereo, at 8,000–48,000 Hz. Check `ready` after the request commits. Use `<sly/story.h>` and the separate `audio.write` grant for playback through `sly::audio::play`.
- **Model limits** are 256 KiB for JSON, 8 MiB for parser allocations, 512 nodes, 256 meshes, 2,048 accessors, 256 active parts, 65,536 vertices and 32,768 triangles.
- **PNG** supports non-interlaced RGB8 and RGBA8 images up to 1,024 pixels on each side and 1,024 chunks. The host verifies chunk checksums and the decompressed byte count before decoding RGBA pixels. `width` and `height` are in pixels.

A missing ID or expired handle returns `SLY_E_STALE_HANDLE`. A malformed ID or wrong role returns `SLY_E_INVALID_ARGUMENT`. After a successful queue operation, inspect the ticket status for invalid content, unsupported formats or size limits. A failed decode leaves `ready` at zero and publishes no partial metadata.
