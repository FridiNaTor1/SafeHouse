# SlyForge API guides

For C++ mods, use the [runtime reference](Runtime-API.md), [machine-readable catalog](API-CATALOG.json), [SDK headers](../samples/sdk/include/sly) and [complete examples](../samples/README.md).

## Alpha desktop reference

# API reference and hooks

Open **Scripts → Game API…** to search supported Lua hooks, JSON fields and C++ definitions. Press **F1** for the in-app handbook. Try searching for `on_world_ready`, `GadgetDefinitionId`, `FShipHp3`, `player-model` or `scriptcheck`.

## Choose where your mod runs

- **Lua** responds to the world-ready event. It receives the world code, level record and edition and can return a HUD message. Own Lua modules supply reusable logic to that event.
- **JSON** configures supported runtime features. Jetpack settings, stock gadget overrides, vehicles and the Sly player model each have their own format.
- **Splice** edits the game's existing script groups and is compiled by SafeHouse when it loads the original world parts. Use the level's Missions, Level Scripts and object links for game events.
- **Native C++** changes the game engine. A game-engine change is compiled into a SafeHouse runtime build. A `.sly3mod` runs the supported package entries listed below.
- **Project assets** are editable files in `.slyn`. A GLB, Lua file or JSON file affects the game only through a supported package binding. **Save project** keeps editability. **Export mod** builds the installable game package.

## Lua game hook

Open `scripts/Runtime.lua` in a Lua game hook project and try the example below. Select `v_ext` and press **F5**. The game calls `Mod.on_world_ready(context)` when the playable world is ready. Set a breakpoint with **F9** and start the Lua debugger with **F6** to inspect a hook contained in a single `Runtime.lua` file.

```lua
local Mod = {}

function Mod.on_world_ready(context)
    if context.world == "v_ext" then
        return "Venice Watch: inspect the boats by the canal"
    end
    return nil
end

return Mod
```

- `context.world` is the world code such as `"v_ext"`. `context.record` is its numeric record such as `3`. `context.region` is `"Europe"` or `"USA"`.
- Return up to 80 printable ASCII characters for the HUD, or `nil` for no message from this callback.
- Author `scripts/Runtime.lua` in the project. Export bundles it as `scripts/main.lua` and writes `runtime.api: 1` and the entry path into `mod.json`. Check the runtime with `--mod-api-version`, which reports `sly3-lua-api:1`.
- Standard functions include `assert(value, message)`, `ipairs(list)`, `pairs(table)`, `type(value)`, `tonumber(value)`, `tostring(value)`, `table.insert(list, value)`, `math.min(a, b)` and `string.format(format, ...)`. The runtime opens its base, table, string, math and UTF-8 libraries with a restricted environment.
- To use `require("messages")`, first import a project module into `scripts/lib/messages.lua`. Return a table of functions from that module. Export bundles project libraries with the hook, within the combined 64 KiB limit. The bundled loader resolves project modules. The single-file source debugger applies to `Runtime.lua`; use **F5** for bundled libraries.
- `Mission.on_start`, `Mission.on_event` and `Assets.on_preload` are functions used in SDK examples. The native Lua loader registers the world-ready callback. To place actors, set ship HP or link native mission events, use the level tools or work in the C++ engine build.

See [Scripts, mission data and Splice](Scripts.md) for a library and the Lua debugging workflow. A matching SafeHouse checkout contains the loader in `Sly3-Release/modlua.cpp`.

## Jetpack and original gadgets

Create **Custom gadget · Jetpack** and open **Jetpack variants → HUD and settings**. Save the settings, choose `v_canal` and press **F5**. Open the in-game gadget menu with **Select**, assign the jetpack to **L1**, **L2** or **R2**, close with **Triangle** and hold the bound control. The Outback Survey example uses this workflow. The game supplies the assigned button, HUD meters and flight. Adjust the formula inputs in **Values form** or **Jetpack JSON**.

```json
{
  "schema": 1,
  "behavior": "jetpack",
  "name": "Survey Jetpack",
  "description": "Reach ledges in short bursts.",
  "fuelCapacity": 80,
  "fuelPerSecond": 30,
  "heatPerSecond": 58,
  "showFuelPercent": true,
  "showHeatMeter": true,
  "localized": {
    "nl": {
      "name": "Verkennersjetpack",
      "description": "Bereik richels in korte vluchten."
    }
  }
}
```

- **Definition** lives at `gadget-definitions/<id>.json` in `.slyn`. The package carries it under `files/Gadgets/Definitions/<mod-id>/<id>.json`. Keep IDs stable once shared. Each definition has its own settings and the native runtime resolves the joined key `<mod-id>:<id>`.
- **Physics** accepts `fuelCapacity` (1–1000), `fuelPerSecond` (0.1–1000), `fuelRecoveryPerSecond` (0–1000), `heatPerSecond` and `heatRecoveryPerSecond` (both 0.1–1000), `liftAcceleration` (100–10000) and `maxRiseSpeed` (50–3000). A higher `heatPerSecond` brings forward the overheat cutoff.
- **HUD and audio** use the booleans and language table above. SafeHouse resolves the game language and falls back to the base name and description. Pick or drop WAV files for start, stop and overheat to embed them with the package. Alternatively use the original sound IDs for those events. Use the UI to name and move imported files.
- **Model attachment** uses a static self-contained GLB on a Sly joint. In the attachment tool choose the model and edit joint, offset in metres, rotation in degrees and uniform scale. The bundled Survey Jetpack is an example of a rigid attachment which follows the character. The engine provides the exhaust effect.
- **Original gadgets** have a different contract. Choose the **Tune an original gadget** template, select the stock item and edit the fields offered for it. Export writes `files/Gadgets/<id>.json`. Schema 1 accepts `powerCost` and `powerDrainPerSecond` from 0 to 100 and `price` from 1 to 9999 where supported by that item. The original behavior and item identity still drive the game.
- **Runtime checks** are `--gadget-definition-version`, `--gadget-hud-version`, `--gadget-audio-version`, `--gadget-attachment-version` and `--gadget-config-version`. The last is for stock items. Check the same runtime you select for Playtest.

See [Jetpack HUD and translations](Gadgets.md) and the [Survey Jetpack sample](../samples/jetpack/README.md). In a matching SafeHouse checkout, the gadget definitions and stock items are in `Sly3-Release/modgadget.h` and `Sly3-Release/game/items3.h`.

## Vehicles

The **Custom drivable vehicle** template uses an authored GLB and the existing RC vehicle controller. Export writes the model and its vehicle definition to the package. The definition in `files/vehicles.json` identifies the stock base and carries the authored mount points and driving settings. A definition with `spawn.enabled` set to `true` enables the vehicle as a separate spawnable car in a compatible runtime.

Use **Vehicle settings** to edit the supported handling, camera, lights, damage and water settings. The GLB uses named wheel nodes and typed mounts for the seat, driver entry, steering grip points and lights. See [Models, characters and vehicles](Models.md) for the node names and the [Canal Coupe sample](../samples/canal-coupe/README.md) for a driveable example and its controls.

## Worlds, missions, ships, textures and Sly's player model

- **World objects and lights.** Choose PAL or USA, open a real level and change an object in 3D. For the Venice Bouncer, open `v_ext`, search OID `30844` and move it +125 along X. Check its world code, group, class and OID because a reused OID can refer to several live instances. The target world's original index fingerprint goes in the manifest, and changed parts go under `files/Worlds/<world>/`.
- **Missions and Splice.** Open a level's missions and its group script from Level Scripts. Original tasks and their marker and trigger links are native world records. From a `USE` object, **Properties → Links → Start a script** targets an existing script object's OID. Save the edited world with Ctrl+S and test the original trigger with F5. Save the modified Splice source linked to its original group so export writes the changed `Scripts.splice`.
- **Native editor commands.** `jobinfo:OID` lists a job's tasks, markers and links. `playtask:OID` tests a task, or the first task of a job. `scriptcheck:PATH` checks a Splice source file. `scriptreplace` takes the group, source span and replacement, separated by the pipe character. These are native editor commands for workflows such as the documented `--editor-do` examples.
- **Stock ships.** Open the built-in **The Swift Galleon** example or open PAL `p_at_sea`, world record `32`, and find `SHIP` `44989` in `p_boat_galleon_medium`. The example moves the galleon +125 on X and changes option `1968` from `100 / 100` to `150 / 175` maximum HP for port and starboard. Native steering and cannons still follow the existing record. A custom ship needs an engine integration for its hull, controls, cannon references and behavior.
- **Texture packs.** Select the original atlas under Textures, map a replacement PNG and export. The game looks for `files/Textures/<width>x<height>_<hash>.png` by the original atlas filename. Test the actual world or costume that uses it. The Turquoise Tile Atlas example demonstrates original-to-replacement mapping.
- **Sly player replacement.** Use the **Playable model · Sly** template and a self-contained skinned GLB with original transform names such as `Sly_XF_73`. The package uses `files/PlayerModels/sly.json` plus the variant GLB. The native adapter applies the existing player rig and controls to the replacement. Validate with **F5** on a runtime with `--sly-player-model-version`. An editable GLB in the model library stays an SDK asset until bound to a supported importer or adapter.

See [Worlds and native map patches](Worlds.md) and [Scripts, mission data and Splice](Scripts.md). In a matching SafeHouse checkout, the ship and player-model declarations are in `Sly3-Release/game/ship3.h` and `Sly3-Release/modcharacter3.h`.

## What the C++ functions do

The **C++ runtime (reference)** page reads the native engine implementation. The entries below help you navigate that code when working in the SafeHouse source checkout. Their types and arguments come from the headers. They are internal C++ functions compiled with SafeHouse. The Lua API and JSON schemas above expose their own smaller interfaces.

- `sly3::GadgetDefinitionId(const std::string& key)` resolves the package ID and gadget ID joined by a colon. It returns an engine integer ID or `-1` for a missing gadget. `sly3::FindGadgetDefinition(int id)` retrieves the definition or `nullptr`.
- `sly3::GadgetText(const MODGADGET& gadget)` gives the name and description for the current text language, with a fallback. `sly3::FJetpackHud(ACTOR* actor, JETPACKHUD& hud)` fills the active jetpack HUD state if available. `sly3::ApplyJetpackMotion(SLY* sly)` runs from the player's native movement update.
- `sly3::Item3(int id3)` returns the stock item row with the effective supported overrides. `sly3::LoadGadgetOverrides(...)` applies package data when the engine loads mod configuration.
- `sly3::ReadGadgetSound(path, error)` reads and validates a WAV into a shared clip. `sly3::FPlayGadgetSound(clip, position)` plays it from an in-world position. `sly3::CheckGadgetAttachment(path, error)` validates a static accessory model.
- `FShip3(const LO* plo)` identifies a ship. `FShipHp3(const LO* plo, int* port, int* starboard, int* maxPort, int* maxStarboard)` queries each side's current and maximum HP and reports whether it found a ship. `PloShipOwner3(LO* ship)` reads the owner controlling a ship. Use these with valid live objects in the native game.
- `sly3::SlyPlayerVariant::Check(filename, idleAnimation, error)` validates a referenced player model and its requested idle clip when present. Its `Load`, `Update` and `Animate` methods are called by the native game to attach the variant and follow its current state.
- `sly3mod::WorldReady(int record, const std::string& code, const char* region)` is the native entry that dispatches the Lua callback described above.

```cpp
#include "modgadget.h"

bool ReadJetpackFuelCapacity(const std::string& key, float& capacity)
{
    const int id = sly3::GadgetDefinitionId(key);
    const auto* definition = sly3::FindGadgetDefinition(id);
    if (!definition)
        return false;

    capacity = definition->fuelCapacity;
    return true;
}
```

This example reads the effective definition after package loading. Pass your exported mod ID, a colon and the variant ID. Inspect the returned boolean before using `capacity`. The game owns those definitions and may reload them, so use the pointer during the call.

## Code assistance and native builds

1. **Lua** offers completion with **Ctrl+Space**, signatures on hover and project definitions with **Ctrl+click**. **JSON** offers properties and values known to supported schemas. Open Jetpack JSON and press **Ctrl+Space** near a property.
2. Choose **Build → Configure SafeHouse source…** and select a matching SafeHouse checkout containing `Sly3-Release`. **Build runtime** configures a build folder when needed using the bundled CMake, Ninja and LLVM-MinGW. CMake may download checkout dependencies on the first configuration. **Connect SafeHouse build folder…** reuses a folder with `CMakeCache.txt`.
3. In a Jetpack project, open **Flight behavior · C++** to edit `gadget.cpp`. Use **Ctrl+Space** for completion and **F12** for definitions. The editor uses `compile_commands.json` from the linked CMake build for checkout-wide completion.
4. **Save C++** writes to the checkout. **Build runtime** saves open engine edits and compiles `Sly3-Release`. Double-click a compiler diagnostic in the Build Log to jump to its source line. **Test build** mounts the current mod with the resulting executable and the selected game edition.
5. **New C++ source** and **New C++ header** in Scripts keep draft source under `native/` in `.slyn`. For native behavior in the game, add that source to the matching SafeHouse build. The `.sly3mod` contains the supported data and script entries. Share a matching game runtime build if the mod depends on custom engine C++.

In a matching SafeHouse checkout, the declarations for these examples are in `Sly3-Release/modgadget.h`, `Sly3-Release/gadget_audio.h`, `Sly3-Release/gadget_attachment.h` and `Sly3-Release/modlua.h`.

## Verify and share

Use **Validate** to check authored data and **F5** to test behavior in a temporary game profile. Keep the same PAL or USA edition and matching extraction when reopening a world mod. Export your `.sly3mod` with name, author, version, short description and optional PNG cover. In SafeHouse's mod manager, install the package, enable it for the intended edition and inspect overlapping files. Keep the `.slyn` to share editable scripts, values forms and asset sources. SafeHouse chooses the effective replacement when enabled packages use the same path. Test that combination in-game before sharing it.
