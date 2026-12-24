# API reference and hooks

Press **F1** to open this page. Search for a name such as `table.insert`,
`files/Textures`, `scriptcheck` or `playtask`. In a Lua tab, **Ctrl+Space**
offers standard functions and local identifiers. Select a code block and
choose **Copy example**.

## Hooks SafeHouse executes today

A `.sly3mod` with `format: safehouse-mod` maps your files onto existing
game paths. Connect the intended edition on Welcome. The chosen installation
determines which original files the mod targets.

| Hook | Package path or action | What the SDK does |
| --- | --- | --- |
| Albedo replacement | `files/Textures/<width>x<height>_<hash>.png` | Map a PNG to its original file name and export a texture pack. |
| World object | `files/Worlds/<world>/<part>` | The native editor builds the changed object part. `worlds` keeps the original world index verification hash. |
| Lua world hook | `Mod.on_world_ready(context)` in `scripts/Runtime.lua` | Read the world code, level record and edition after a successful load. Return a short HUD message. Requires SafeHouse Lua API 1. |
| Test launch | **Playtest (F5)** | Starts the selected PAL or USA level in a temporary profile with your supported changes. |
| Lua debugger | **Debug (F6)** | Pauses the real world hook at an executable line. Inspect local values and the Lua call stack, then step or continue. |
| Mod management | SafeHouse **Map Editor → Installed mod packages** | Read the cover and package metadata, enable or disable the package and inspect overlapping files. |
| Mission source and GLB rigs | SDK project source | Author Lua and JSON mission drafts and edit rig transforms. Native game registration depends on the corresponding engine adapter. |

The manifest can declare a game, regions and dependencies. Native SafeHouse
controls load order and determines the winner when packages share a file path.
Once you add a Lua world hook, texture mapping or world edit, **Export SafeHouse mod** builds a playable
package. **File → Export SDK project package** shares the editable content.

### World hook values

| Value | Meaning | Example |
| --- | --- | --- |
| `context.world` | Original world code | `"v_ext"` |
| `context.record` | World record number in the linked edition | `3` for `v_ext` |
| `context.region` | Running edition | `"Europe"` or `"USA"` |
| `return text` | Display up to 80 printable ASCII characters | `"Inspect the dock"` |
| `return nil` | Leave the HUD clear for this callback | A level the mod does not target |

Use **Tools → Add Lua world hook** to insert the playable Venice Watch sample. The **Missions, Lua and Splice** chapter takes you through Playtest, debugging and packaging.

## Standard Lua in the SDK

The syntax check uses MoonSharp. This function assembles a local objective
list. It uses `ipairs`, `type`, `table.insert` and `assert` without any
assumed game functions.

```lua
local function goals(ids)
  local result = {}
  for _, id in ipairs(ids) do
    assert(type(id) == "string", "expected an objective ID")
    table.insert(result, { id = id, complete = false })
  end
  return result
end

return goals({ "arrival", "dock", "escape" })
```

| Function | Purpose |
| --- | --- |
| `assert(value, message)` | Stop local execution on invalid input. |
| `ipairs(list)`, `pairs(table)` | Iterate a list or table. |
| `tonumber(value)`, `tostring(value)`, `type(value)` | Convert a value or read its Lua type. |
| `table.insert(list, value)`, `table.remove(list, index)` | Add or remove a list item. |
| `math.min(a, b)`, `math.max(a, b)` | Choose the smallest or largest value. |
| `string.format(format, ...)` | Format data into text. |

`Mission.on_start`, `Mission.on_event` and `Assets.on_preload` are
functions in the SDK samples. A sample host can call them. SafeHouse does
not invoke these Lua callbacks as a native mission.

## Original missions and scripts

Original Sly 3 scripts use **Splice**. The SafeHouse editor provides native
commands for that format.

| Command | Purpose |
| --- | --- |
| `scriptcheck:PATH` | Validate a Splice source file with SafeHouse. See **Missions, Lua and Splice** for a tested example. |
| `scriptreplace:GROUP|FROM|TO` | The native editor can replace a matched span and validate the script group. |
| `jobinfo:OID` and `playtask:OID` | Inspect a job or start an existing task through the native editor. |

The **Objects** tab shows the original class and OID for your selection.
A reused OID can refer to several live instances. Choose a uniquely placed
object for the SDK move action.
