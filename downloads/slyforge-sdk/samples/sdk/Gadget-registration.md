# Registering an ability in the native gadget menu

An approved `behavior.2` ability can add its own selectable entry to the current character's Select menu. The game manages navigation, assignment to L1, L2 or R2, and saved bindings. One package owns one native entry. Registering again changes that entry's presentation.

## Declare the choices

Create a separate **Sky Lift** project from the Survey Jetpack example for your region. Use absolute paths in the CLI.

```text
SlyForge.Cli new ability "C:\Samples\jetpack\Survey Jetpack - PAL.sly3mod" "C:\Projects\Sky Lift\Sky Lift.slyn"
```

Keep its ability callbacks, attachment and sounds. Append `equipment.write` and `events.subscribe` to the permissions in `manifest.json`. The second permission enables the Tick callback below. In `src/main.cpp`, replace `in.testWorld ? EquipL1 : AddToMenu` with `AddToMenu`. Keep the appearance flags for the trail.

Merge these two properties into `files/Gadgets/Definitions/sky-lift/ability.json`. Keep the existing top-level name, description and gameplay settings. If adapting an existing jetpack project instead, use its own definition folder and manifest key.

```json
{
  "character": "sly",
  "menu": {
    "icons": {
      "bolt": [
        {"rgba":"FFBB36FF","points":[[0,-32],[29,-16],[29,14],[0,32],[-29,14],[-29,-16]]},
        {"rgba":"12243AFF","points":[[0,-28],[25,-14],[25,12],[0,28],[-25,12],[-25,-14]]},
        {"rgba":"39E6D1FF","points":[[-3,-20],[12,-20],[1,-4],[-16,4]]},
        {"rgba":"39E6D1FF","points":[[-16,4],[1,-4],[17,-4],[0,4]]},
        {"rgba":"39E6D1FF","points":[[17,-4],[-9,23],[0,4]]}
      ],
      "marker": [
        {"rgba":"EC569BFF","points":[[0,-28],[24,0],[0,28],[-24,0]]}
      ]
    },
    "texts": {
      "lift": {
        "name": "Sky Lift",
        "description": "Rise up. Release to cool down.",
        "localized": {
          "nl": {"name": "Luchtlift", "description": "Stijg op en laat los om af te koelen."}
        }
      },
      "survey": {"name": "Survey", "description": "Climb to a higher viewpoint."}
    }
  }
}
```

Adding `menu` opts into explicit registration. The entry stays hidden until the first successful registration. An ability without `menu` keeps its previous automatic behavior and `registerItem` workflow. Choose exactly one character from `sly`, `bentley`, `murray` or `custom:<variant-id>`. A custom variant must be active on the controlled character.

## Register and check the result

Replace the sample's `sly_mod_init` with this code. Set `id` to the package's complete `runtime.key`. A renamed project has its own key. Use the existing `sly_mod_update` to handle the gameplay callbacks.

```cpp
#include <sly/equipment.h>
namespace gear = sly::gadget;
static gear::Handle item{};
static bool waiting, finished;
int sly_mod_init() { return sly::guest::onEvent(sly::guest::Tick); }
SLY_EVENT(unsigned topic, unsigned, unsigned) {
    if (topic != sly::guest::Tick || finished) return;
    if (!waiting) {
        const char* id = "sky-lift:ability";
        const int rc = gear::registerGadget(id, "bolt", "lift", item);
        if (rc == SLY_E_CONFLICT || rc == SLY_E_NOT_READY || rc == SLY_E_BUSY) return;
        waiting = rc == SLY_OK;
        finished = !waiting;
        return;
    }
    int status{};
    const int rc = gear::result(item, status);
    if (rc == SLY_E_NOT_READY) return;
    waiting = false;
    if (rc == SLY_OK && (status == SLY_E_CONFLICT || status == SLY_E_NOT_READY)) return;
    finished = true;
    gear::Inventory entry{};
    if (rc == SLY_OK && status == SLY_OK && gear::inventory(item, entry) == SLY_OK && entry.available)
        sly::log(SLY_LOG_INFO, "Gadget ready in Select menu");
}
```

Open Select as the matching character. The menu shows the selected icon, localized name and description. Assign the entry with L1, L2 or R2. Press the assigned button again in the menu to remove that binding.

### More gadgets than fit on one page

The game keeps the original entries and up to three additional gadgets on the first page. Extra pages fit 15 entries for Sly, 12 for Bentley or 9 for Murray. Select a character to see only the entries available to that character. Move left or right at a page edge or click the arrows beside the page counter. Reopening the menu restores the last selected page for the character while the session is active.

Register one entry per ability package. The game places it on the right page automatically. You do not need to draw a custom menu or reserve a page number. A page change leaves your existing button assignments intact.

## Limits and failure handling

- The combined definition must fit 8192 bytes. Declare 1–8 icons and 1–8 text entries. Keys use 1–31 lowercase ASCII letters, digits, underscores or hyphens. The game reads these choices from the approved definition when it loads. The guest cannot supply a path or a stock item number.
- An icon uses 1–20 triangle fans with 3–7 integer points each. Use a center origin, x from −36 to 36 and y from −34 to 34. Write each color as eight hexadecimal RGBA digits with nonzero alpha. Each layer must cover an area.
- Each caption needs a name up to 48 UTF-8 bytes and a description up to 180 bytes. Use plain text without markup. The native menu chooses the current language from up to 20 optional localized pairs and falls back to the entry's default pair.
- The host validates ownership, keys and the active character on request and at the simulation boundary. A foreign ID or missing permission returns `SLY_E_DENIED`. An unknown key returns `SLY_E_INVALID_ARGUMENT`. Wait for the correct player on `SLY_E_CONFLICT` or `SLY_E_NOT_READY`. Only one command can be queued per package at once.
- A successful request returns a private handle. Poll `result` promptly. The host retains the latest eight command results. The handle can still query `inventory` after that result expires. The query returns `SLY_E_STALE_HANDLE` before commitment, after replacement, unregistration, successful code reload or world teardown. Temporary disablement preserves the handle.
- `registerItem` cannot restore a retired explicit selection. Call `registerGadget` again. Code reload clears the current selection and subscriptions. For this Tick-based sample, restart the mod to run its normal startup subscription.
