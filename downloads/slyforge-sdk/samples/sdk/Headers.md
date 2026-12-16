# Find the right SDK header

Start with `#include <sly/sdk.h>` in a C++ mod. Include a task-specific header as you need it. Follow the links below or use **Go to Definition** on a declaration in an editor configured for the Guest Kit. Keep your own helpers in your project's `include` directory. The CLI checks the shipped SDK files before compiling.

| I want to… | Include | First place to look |
| --- | --- | --- |
| Read the player, position or camera and call another mod | `sly/sdk.h` | `sly::player::entity`, `sly::entity::state`, `sly::call` |
| Check a queued request, read settings, listen for an event | `sly/commands.h` | `sly::command::getResult`, `sly::settings::get`, `sly::guest::onEvent` |
| Move a character or apply an impulse | `sly/movement.h` | [Run a short hop](Movement.md) |
| Check a path, contact, zone or depth | `sly/spatial.h` | `sly::physics::raycast`, `sly::navigation::findPath` |
| Work with my mod's model or image | `sly/assets.h` | [Approved package assets](Mod-assets.md) |
| Add a temporary light | `sly/lighting.h` | [Read the renderer limits and change a light](Lighting.md) |
| Draw a HUD or handle menu input | `sly/ui.h` and `sly/document.h` | [Labels, meters, translation and focus](Hud-documents.md) |
| Handle an ability or vehicle update | `sly/behavior.h` and `sly/frames.h` | `slyforge::behavior::readFrame`, then `submitFrame` |
| Register a gadget in a character's menu | `sly/equipment.h` | [Register an ability](Gadget-registration.md) |
| Place a vehicle and use the driver's seat | `sly/garage_control.h` | [Place a vehicle and use the door](Garage-control.md) |
| Change garage art or driving behaviour | `sly/garage.h`, `sly/vehicle.h`, `sly/motion.h` | Garage cards and the vehicle frame responses |
| Pose model parts or a free object | `sly/pose.h`, `sly/object.h` | `PartLayout`, `PoseResult`, `ObjectResult` |
| Design a behaviour panel, menu or icon | `sly/panel.h`, `sly/menu.h`, `sly/style.h` | `PanelResult`, `MenuResult`, `StyleResult` |

## What a header does

The header provides types, signatures, comments and small functions that compile into your WASM module. For an operation such as applying an impulse, the helper sends a typed request to SafeHouse. The installed runtime checks the permissions that the player approved, the current game state and the request arguments. A command ticket lets the mod check the actual outcome. The engine can decline a request even when the code compiled.

The [API reference](Runtime-API.md) identifies which operations are tested and which remain planned. Check the permission and ABI beside each signature. For a reusable example, open the matching sample's `src/main.cpp` and `manifest.json` together. The same mod source works with your chosen region when built against the matching project data.

Treat `detail/garage_icons.h` as an implementation file. Include `sly/garage.h` so its drawing macros are defined. See [settings](Mod-settings.md) to expose values to players without changing the source.
