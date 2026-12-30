# API reference and hooks

Use the shortcuts above to inspect a real entry. To narrow the list in **Game API**, combine a function name with a permission, for example `sly_hud_set_message hud.write`. Use the arrow keys to browse results. **F12** opens a matching source location when one exists.

## Read an SDK entry

- **Signature** gives the real parameter types. The C++ wrapper can have a different name. For example, `sly::hud::message` calculates the byte count for `sly_hud_set_message`.
- **This mod** is a view of the current manifest and supported interface version. A declared permission still needs the player's approval. **All languages** lets you inspect other interfaces.
- **Libraries** shows the headers available to a C++ project or imported Lua modules. In a C++ project, search `sdk.h sly_hud_set_message` to locate the declaration.
- **Example** can be a function body, an import or a complete file. Use **Insert** only where Studio offers a valid target. A code example in the guide never changes your project on its own.

**Check the binding** — A function called `Mission.on_start` in a demonstration has no automatic Lua hook. For a live message use `Mod.on_world_ready(context)` in `scripts/Runtime.lua`. For a mission event inspect the actual level's Splice scripts. A C++ engine function needs an engine build. The WASM guest uses the exported SDK calls.

## Choose where your mod runs

- **Lua** responds to the world-ready event. It receives the world code, level record and edition and can return a HUD message. Own Lua modules supply reusable logic to that event.
- **JSON** configures supported runtime features. Jetpack settings, stock gadget overrides and the Sly player model each have a separate schema and loader.
- **Splice** edits the game's existing script groups and is compiled by SafeHouse when it loads the original world parts. Use the level's Missions, Level Scripts and object links for game events.
- **C++ mods** use WebAssembly. Choose **Project → New C++ mod** to start blank, or **Ctrl+N → C++ mod → First message** for a working HUD example. [Build your first mod and test it with F5](./Wasm.en.md).
- **Project assets** are editable files in `.slyn`. A GLB, Lua file or JSON file affects the game only through a supported package binding. **Save project** keeps editability. **Export mod** builds the installable game package.

## Lua game hook

Open **Tools → Gameplay and HUD → Add Lua world hook** for **Venice Watch** and choose `v_ext`. Press **F5** to launch the attached edition. The game calls `Mod.on_world_ready(context)` when the playable world is ready. This is a callback the game invokes. With **F9** on a line and **F6**, the debugger can inspect a hook whose source is a single `Runtime.lua`.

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

**Sources** [Sly3-Release/modlua.cpp](../../../../Sly3-Release/modlua.cpp) · [samples/runtime/VeniceWatch.lua](../../samples/runtime/VeniceWatch.lua) · [Missions, Lua and Splice](./Scripts.en.md).

## Jetpack and original gadgets

Choose **Ctrl+N → All templates → Gadgets → Custom gadget · Jetpack** and open **Jetpack variants → HUD and settings**. Save the settings, choose `v_canal` and press **F5**. Open the in-game gadget menu with **Select**, assign the jetpack to **L1**, **L2** or **R2**, close with **Triangle** and hold the bound control. The Outback Survey example uses this workflow. The game supplies the assigned button, HUD meters and flight. Adjust the formula inputs in **Values form** or **Jetpack JSON**.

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

**Sources** [Sly3-Release/modgadget.h](../../../../Sly3-Release/modgadget.h) · [Sly3-Release/game/items3.h](../../../../Sly3-Release/game/items3.h) · [samples/gadgets/README.md](../../samples/gadgets/README.md) · [Jetpack HUD and translations](./Gadgets.en.md).

## Worlds, missions, ships, textures and Sly's player model

- **World objects and lights.** Choose PAL or USA, open a real level and change an object in 3D. For the Venice Bouncer, open `v_ext`, search OID `30844` and move it +125 along X. Check its world code, group, class and OID because a reused OID can refer to several live instances. The target world's original index fingerprint goes in the manifest, and changed parts go under `files/Worlds/<world>/`.
- **Missions and Splice.** Open a level's missions and its group script from Level Scripts. Original tasks and their marker and trigger links are native world records. From a `USE` object, **Properties → Links → Start a script** targets an existing script object's OID. Save the edited world with Ctrl+S and test the original trigger with F5. Save the modified Splice source linked to its original group so export writes the changed `Scripts.splice`.
- **Native editor commands.** `jobinfo:OID` lists a job's tasks, markers and links. `playtask:OID` tests a task, or the first task of a job. `scriptcheck:PATH` checks a Splice source file. `scriptreplace` takes the group, source span and replacement, separated by the pipe character. These are native editor commands for workflows such as the documented `--editor-do` examples.
- **Stock ships.** Open PAL `p_at_sea`, world record `32`, and find `SHIP` `44989` in `p_boat_galleon_medium`. The Pirates recipe moves it +125 on X and changes option `1968` from `100 / 100` to `150 / 175` maximum HP for port and starboard. SafeHouse reopens both edits in a fresh editor session. The native steering, cannon references and health initialization follow the existing record. A custom hull, cannon set or ship registration still needs an appropriate engine integration.
- **Texture packs.** Select the original atlas under Textures, map a replacement PNG and export. The game looks for `files/Textures/<width>x<height>_<hash>.png` by the original atlas filename. Test the actual world or costume that uses it. The Turquoise Tile Atlas example demonstrates original-to-replacement mapping.
- **Sly player replacement.** Use the **Playable model · Sly** template and a self-contained skinned GLB with original transform names such as `Sly_XF_73`. The package uses `files/PlayerModels/sly.json` plus the variant GLB. The native adapter applies the existing player rig and controls to the replacement. Validate with **F5** on a runtime with `--sly-player-model-version`. An editable GLB in the model library stays an SDK asset until bound to a supported importer or adapter.

**Sources** [Worlds and game code](./Worlds.en.md) · [Missions, Lua and Splice](./Scripts.en.md) · [samples/pirates/README.md](../../samples/pirates/README.md) · [Sly3-Release/game/ship3.h](../../../../Sly3-Release/game/ship3.h) · [Sly3-Release/modcharacter3.h](../../../../Sly3-Release/modcharacter3.h).

## Code assistance

1. **Lua** offers completion with **Ctrl+Space**, signatures on hover and project definitions with **Ctrl+click**. **JSON** offers properties and values known to supported schemas. Open Jetpack JSON and press **Ctrl+Space** near a property.
2. Legacy SDK projects keep C++ source in `native/` in the .slyn file. Engine development is available separately under **Settings → Platform Developer**.

## Verify and share

Use **Validate** to check authored data and **F5** to test behavior in a temporary game profile. Keep the same PAL or USA edition and matching extraction when reopening a world mod. Export your `.sly3mod` with name, author, version, short description and optional PNG cover. In SafeHouse's mod manager, install the package, enable it for the intended edition and inspect overlapping files. Keep the `.slyn` to share editable scripts, values forms and asset sources. SafeHouse chooses the effective replacement when enabled packages use the same path. Test that combination in-game before sharing it.
