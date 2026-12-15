# Give players a settings panel

In SafeHouse, open **Sly 3 → Installed mods → Edit config** next to the mod. Adjust a slider, type a value or switch a toggle. **Save** records your choices for the next game launch. **Cancel** discards the draft. To undo your changes, choose **Restore defaults** and save.

The launcher reads existing vehicle and ability definitions in approved format 3 packages. In Canal Coupe and Canal Taxi you can adjust top speed, braking, steering angle and impact thresholds. In Outback Survey Jetpack try changing **Fuel capacity** from 80 to 123. A mod can also publish its own settings.

## Add settings to your project

Keep the existing fields in `manifest.json`. Add this object at the top level, alongside `permissions` and `runtime`.

```json
{
  "settings": {
    "grip": {
      "label": "Grip multiplier",
      "description": "Scales the steering response on the road.",
      "type": "number",
      "min": 0.5,
      "max": 2,
      "step": 0.05,
      "default": 1
    },
    "attempts": { "type": "integer", "min": 1, "max": 8, "default": 4 },
    "enabled": { "type": "boolean", "label": "Enable assist", "default": true }
  }
}
```

`min` and `max` are required for numbers and integers. The optional `step` defaults to 0.1 for a number and 1 for an integer. Boolean fields take only a true or false default. Use up to 32 settings. Choose unique keys of 1–48 ASCII letters, digits, hyphens or underscores. Labels and descriptions may contain up to 80 and 240 UTF-8 bytes respectively.

## Connect a setting to C++

In your existing mod, call the helper from a normal update. This example applies a steering multiplier while respecting a normalized output range. It uses `runtime.basic`. Install and approve the package through the library so the command can access its own settings.

```cpp
#include <sly/commands.h>

float steeringFor(float input) {
    double enabled = 1.0, grip = 1.0;
    if (sly::settings::get("enabled", enabled) != SLY_OK || !enabled)
        return input;
    if (sly::settings::get("grip", grip) != SLY_OK)
        return input;
    const float adjusted = input * static_cast<float>(grip);
    return adjusted < -1.f ? -1.f : adjusted > 1.f ? 1.f : adjusted;
}
```

Use the returned value in your steering calculation. The game supplies booleans as 0 or 1. Missing keys return `SLY_E_STALE_HANDLE` and leave the destination untouched. The built-in vehicle and ability settings already reach their normal frame inputs. Read only your own declared keys through `sly::settings::get`.

## Test and distribute

Build the project and import its `.sly3mod`. Verify the default once before changing a setting. Save a new value, restart the game and check the behavior. Repeat with **Restore defaults**.

SafeHouse writes changed fields to `Mods/.slyforge/settings/<mod-id>.json` in the active profile. It applies the file only when the package version matches. The packaged values, approval digest and original game files stay intact. The launcher exposes declared scalar values. Paths, scripts, permissions and arbitrary nested JSON remain under the author’s control.
