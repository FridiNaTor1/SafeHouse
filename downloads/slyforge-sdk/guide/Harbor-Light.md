[SlyForge SDK](../README.md) / First C++ mod

# Harbor Light

Make a point light follow the player. Give it a **Use blue light** switch in SafeHouse. A player can change the color without recompiling the mod.

| Default · amber | Use blue light · on |
| --- | --- |
| ![Amber highlights on the character's hat, glove and tail](../media/harbor-amber.png) | ![Blue highlights on the same character at the same moment](../media/harbor-blue.png) |

These captures show the same frame in Test World. Look at the hat and tail. The light affects dynamically lit models. The test floor stays the same.

## 1. Create a project

Use the [Windows Guest Kit and matching SafeHouse preview](../README.md#downloads). Start in the folder that contains `GuestKit`. Open PowerShell there. Pick **one** region before running the last line. Use `Europe` for PAL or `USA` for the US disc.

```powershell
$cli = ".\GuestKit\SlyForge.Cli.exe"
$project = ".\HarborLight\harbor-light.slyn"
& $cli doctor
& $cli new $project --region Europe
```

**Check your setup.** The doctor output should show `wasm32-unknown-unknown`. The last command creates a new `HarborLight` folder. Keep the terminal open. Open the folder in your code editor and leave the generated project files in place. You will replace two files.

## 2. Add a switch to the launcher

Replace `HarborLight/manifest.json` with the following JSON.

```json
{
  "id": "harbor-light",
  "version": "1.0.0",
  "runtime": { "abi": "0.1", "entrypoint": "binaries/main.wasm" },
  "permissions": [
    "runtime.basic", "hud.write", "player.read", "entity.read",
    "render.read", "render.write"
  ],
  "settings": {
    "cool": {
      "type": "boolean",
      "label": "Use blue light",
      "description": "Switch from amber to blue on the next launch.",
      "default": false
    }
  }
}
```

The launcher builds the switch from `settings.cool`. Its label is for players. C++ reads the key `cool`. The package supplies the default and each player can save a different choice.

Keep the permissions in this order. The standalone template requires `runtime.basic` and `hud.write` first, even for this example with no HUD. The next pair lets the mod find the player and read their position. The final pair lets it check the renderer and change a light.

## 3. Follow the player

Replace `HarborLight/src/main.cpp` with the complete file below. Save both files. The helper header includes the SDK types and commands. You can leave the starter's `message.cpp` and `message.hpp` in place.

```cpp
#include <sly/lighting.h>

static sly::light::Handle lamp{};
static sly::command::Ticket pending{};
static bool stopped = false;
static bool blue = false;

static void stop() {
    stopped = true;
    sly::log(SLY_LOG_WARNING, "Harbor light unavailable");
}

int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}

void sly_mod_update(float) {
    if (stopped) return;

    // Wait for the previous change before queuing another one.
    if (pending) {
        int status{};
        const int poll = sly::command::getResult(pending, status);
        if (poll == SLY_E_NOT_READY) return;
        if (poll != SLY_OK || status != SLY_OK) return stop();
        if (!lamp) {
            lamp = pending;
            if (blue) sly::log(SLY_LOG_INFO, "Blue light ready");
            else sly::log(SLY_LOG_INFO, "Amber light ready");
        }
        pending = 0;
    }

    sly_handle_t actor{};
    sly_vec3_t p{};
    if (sly::player::entity(actor) != SLY_OK ||
        sly::entity::position(actor, p) != SLY_OK) return;

    if (!lamp) {
        sly::render::Capabilities caps{};
        const int rc = sly::render::getCapabilities(caps);
        if (rc == SLY_E_NOT_READY) return;
        if (rc != SLY_OK || !(caps.features & sly::render::ForwardPointLights))
            return stop();
        double cool{};
        if (sly::settings::get("cool", cool) != SLY_OK) return stop();
        blue = cool != 0;
    }

    p.x -= 100;
    p.z += 160;
    const sly::light::Point point{p, 850.f, blue ? .04f : 1.f,
                                  blue ? .3f : .32f, blue ? 1.f : .04f, 1.8f};
    const int rc = lamp ? sly::light::update(lamp, point, pending)
                        : sly::light::create(point, pending);
    if (rc != SLY_OK && rc != SLY_E_BUSY) stop();
}
```

**Why keep two numbers?** `pending` identifies one requested change. The game applies it after the update. Once creation succeeds, keep that first ticket in `lamp` for the lifetime of the light. Each later update gets a fresh ticket. This lets one light move with the player. The game clears it when the mod unloads.

The position is in centimeters. `p.z += 160` lifts the light above the player. `p.x -= 100` offsets it along the world's X axis. For your first experiment, move it to the other side by changing `-=` to `+=`. See [light limits and how to release a light early](Lighting.md).

## 4. Build and install

Run these commands in the same terminal.

```powershell
& $cli build $project
& $cli sync $project
```

**Build** reads the loose files. Look for `Guest ABI 0.1 structure OK` and the output path ending in `HarborLight\dist\harbor-light.sly3mod`. **Sync** copies your edits into the `.slyn` snapshot for sharing the editable project.

1. Open **SafeHouse.exe** and go to **Sly 3 → Mods → Import mod…**.
2. Select `HarborLight/dist/harbor-light.sly3mod`. Check the region and permissions. Choose **Install**, then **Grant and enable**.
3. Close the reviewer. Check that **harbor-light** is enabled. Start Sly 3 and walk into a dim area in free play. Look for a warm highlight on the character as you move.

## 5. Try the setting

Exit the game. Next to **harbor-light** choose **Edit config**. Turn on **Use blue light**, click **Save** and start the game again. Return to the same spot. Choose **Restore defaults → Save** and relaunch to get the amber light back.

![English Edit config dialog showing the Use blue light switch, Restore defaults and Save](../media/harbor-config.png)

## If the result looks different

| What you see | What to check |
| --- | --- |
| PowerShell cannot find the CLI | Run `Test-Path $cli`. Open PowerShell in the folder above `GuestKit` and repeat the two variable assignments. |
| Unsupported guest permissions | Compare the six permissions and their order with step 2. |
| No switch | Check the mod ID and version. Save `manifest.json`, rebuild and import the new `dist` package. |
| The color stays amber | Save the setting in the same SafeHouse profile you play with. Restart the game. A changed package version starts with its own defaults. |
| Little or no visible light | Try a darker area away from other lights. The game chooses up to four lights per dynamic object. The log shows `Amber light ready`, `Blue light ready` or `Harbor light unavailable`. |

**Before sharing** check the author and region in the package reviewer. The project creator uses your Windows account name as the initial author. Give players the `.sly3mod` and collaborators the synced `.slyn` or project folder.

Next, [add a numeric setting](Mod-settings.md), [put a meter on screen](Hud-documents.md) or [open an editable vehicle or gadget](../samples/README.md).
