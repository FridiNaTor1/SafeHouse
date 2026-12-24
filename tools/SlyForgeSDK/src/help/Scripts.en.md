# Scripts, mission data and Splice

## Choose the file for the work

| File | What reads it | What the SDK checks |
|---|---|---|
| `scripts/Mission.lua` | SDK project source | Lua syntax |
| `scripts/Preload.lua` | SDK project source | Lua syntax |
| `data/Mission.json` | SDK project data | JSON syntax |
| `scripts/Runtime.lua` | SafeHouse runtime with Sly 3 Lua API 1 | Lua syntax in the SDK and the world hook in Playtest |
| `World/<group>/Scripts.splice` | The matching SafeHouse runtime when it loads the original world parts | Open an editable project copy from the world group. |
| `World/<group>/Objects.bin` | The matching game runtime | Inspect original record IDs and classes in **Worlds → Objects**. |

The SDK checks Lua source with MoonSharp and stores it in the project archive. The SafeHouse Lua runtime reads `Runtime.lua` through the exported game package. The SDK's `Mission.json` stores project data. Native missions use binary job and task records, marker references and task links, and may reference Splice modules. Test changes to those records in a native SafeHouse project for the chosen edition.

## Edit and validate SDK project source

1. Open a `.slyn` project and choose **Scripts**. Use the file tabs or choose **Import source…** to copy a Lua or JSON file into the project.
2. Use **Ctrl+F** to search file names and contents. Click a Lua function in the **Symbol Browser** to jump to its definition. Under **Details**, you can jump to occurrences of the function name. **Ctrl+Space** shows code suggestions.
3. Use **Build → Validate project**. It checks Lua and JSON syntax and reports missing mesh entries referenced in the project scene. Use native SafeHouse tools and playtests to check in-game mission behavior.
4. Save the editable project with **Ctrl+S**. To copy an example from documentation, select its text or place the caret in the code block and choose **Copy example**.
5. Use **Call Graph** below the editor to see named calls in the function at the caret. Click a node to jump to its source line. Choose an original SafeHouse level in **Live preview** and start the preview. The pause button freezes the image. **Playtest (F5)** opens the same level so you can play it.

## Build a Lua mod that runs in SafeHouse

1. On **Welcome**, connect your PAL or USA installation and a runtime with **Sly 3 Lua API 1**.
2. Choose **Tools → Add Lua world hook**. The SDK creates a working example in `scripts/Runtime.lua`. The built-in `Mission.lua` and `Preload.lua` examples are SDK project sources.
3. Select `v_ext` in **Live preview** and start the preview or press **F5**. After the original level is ready, the runtime calls your function and displays its returned text in the HUD.
4. In **Project details**, set a name, author, version, description and cover. Choose **Export SafeHouse mod…**. In SafeHouse, import the package through **Map Editor → Installed mod packages**. Click the card to see its details. The switch controls whether the package loads the next time you start the game.

```lua
local Mod = {}

function Mod.on_world_ready(context)
    if context.world == "v_ext" then
        return "Venice Watch: inspect the boats by the canal"
    end
end

return Mod
```

| Value | Meaning |
|---|---|
| `context.world` | World code such as `v_ext` from the linked installation |
| `context.record` | Numeric level record in that installation |
| `context.region` | Game edition such as `Europe` or `USA` |
| Return value | A HUD message of up to 80 printable ASCII characters. Return `nil` to leave the slot empty in this world. |

The runtime supplies a fresh context after loading a playable world. Each package runs in its own bounded Lua environment. This example reads world data and displays a HUD message. The console reports Lua errors as they happen. Double-click an error with a source line to open it in the editor.

The playable package uses manifest format 2 and contains `mod.json`, `scripts/main.lua` and your optional `cover.png`. Supported world and texture replacements use the existing paths under `files/`.

### Debug the running world hook

1. Open `Runtime.lua` and select the level your script expects in **Live preview**.
2. Put the caret on an executable statement and press **F9**. The editor marks that line. With no breakpoint selected, the debugger pauses on the first executed line of the hook.
3. Choose **Debug (F6)**. SafeHouse starts in a separate test profile with your project mod. Inspect the source line, local values and call stack when Lua pauses. Click a stack frame to jump to its source.
4. Press **F10** to step to the next executed Lua line or **F8** to continue the game. Choose **Stop** to end the test. A pause in the first world hook holds the game before its first live frame. Continue to see the rendered scene.

The debugger inspects Lua during the world hook. A local value can be a number, text or a Lua type such as `table`. SafeHouse resumes if a breakpoint remains paused for 50 seconds. Edit your source between tests so the highlighted lines match the built mod.

### Example for Mission.lua

Paste this into `Mission.lua`. The two functions are ordinary Lua functions you can reuse in project source. They describe a simple objective and accept the next event as data.

```lua
local Mission = {}

function Mission.new_state()
    return { current = "arrival", complete = false, completed = 0 }
end

function Mission.finish_objective(state, id)
    if state.complete or id ~= state.current then
        return false
    end

    state.completed = state.completed + 1
    if id == "arrival" then
        state.current = "inspect_dock"
    else
        state.complete = true
    end
    return true
end

return Mission
```

### Example for Preload.lua

This function returns a list of SDK project paths. Replace the entries with assets in your own `.slyn` project before using the list in an adapter.

```lua
local Assets = {}

function Assets.list()
    return {
        "data/Mission.json",
        "scripts/Mission.lua"
    }
end

return Assets
```

### Example for Mission.json

The objective IDs match the Lua example. This is data for the SDK project.

```json
{
  "id": "dock-workshop",
  "objectives": ["arrival", "inspect_dock"]
}
```

## Edit original Splice in SlyForge

Splice is the game's own script format. SafeHouse exports it as S-expressions in `Scripts.splice`, then compiles those parts back into the world's data when it loads a supported installation. A group can have multiple modules. Their order, native symbol IDs and object references matter. Use the world and edition that owns the script.

1. Select the matching edition on **Welcome**. In **Worlds → Objects**, select a group with a Splice part and click **Open Splice source**.
2. Edit the project copy. **Check Splice** uses the linked SafeHouse editor's parser. Double-click an error with a line number in the Build Log to jump to the source.
3. Preserve existing module numbers. World objects refer to those numbers. Press **Ctrl+S** to save the edited source and its original world link in the `.slyn` project.
4. Choose **Export SafeHouse mod**. Changed scripts go under `files/Worlds/…/Scripts.splice` in the same playable `.sly3mod` as any world edits, textures and Lua runtime source. Playtest and Live Preview can load those components together.

Export checks the edition and the original world and script hashes. SafeHouse compiles the replacement when it loads the world. Check the behavior in the relevant level.

The **Symbol Browser** lists the current file's numbered modules and `define symN` forms. Try `sym1290` in the Venice Doberman Guard's Splice file. Select the definition, then select a source occurrence to jump to that exact token. Occurrences match the same symbol ID inside its module and can include bindings and quoted data. Use **Check Splice** for the native parser's feedback.

### Standalone SafeHouse check

Copy this standalone parser fixture into `valid.splice`. The native SafeHouse editor accepted it against PAL `v_ext`. Use it in the scratch syntax check below.

```text
(debug-info 0)
(module 0
  ((define sym10 42)))
```

Set the runtime and installation paths below. Set `$source` to the full path of the copied fixture. The command checks the source in a hidden native process using a scratch project.

```powershell
$runtime = 'C:\SafeHouse\bin\Sly3-Release.exe'
$data = 'C:\SafeHouse\installations\sly3-pal'
$source = 'C:\ModWork\valid.splice'
$scratch = Join-Path ([IO.Path]::GetTempPath()) "sly-splice-$([guid]::NewGuid().ToString('N'))"
$profile = Join-Path $scratch 'profile'
$mods = Join-Path $scratch 'empty-mods'
$project = Join-Path $scratch 'syntax-project'
New-Item -ItemType Directory -Force -Path $profile, $mods | Out-Null

$argsBase = @(
  '--data-dir', $data, '--user-dir', $profile, '--mods', $mods,
  '--no-mod-packages', '--editor', '3', '--editor-project', $project,
  '--editor-hidden'
)

Push-Location (Split-Path -Parent $runtime)
try {
  & $runtime @argsBase '--editor-do' "scriptcheck:$source;quit"
} finally {
  Pop-Location
}
```

Read the log for `editor: script check ok (0 oid problems)`. If you change `module 0` to `module 1` in the fixture, the checked runtime reports `expected module 0`. Use the printed diagnostic, since the editor can still exit normally after reporting a script error. A syntax pass is followed by a playtest in the original world when you are checking real mission behavior.
