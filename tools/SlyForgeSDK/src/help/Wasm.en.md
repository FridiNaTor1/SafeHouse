# Build a C or C++ mod

SlyForge compiles the C and C++ files in your mod folder to WebAssembly. A compatible SafeHouse runtime loads `binaries/main.wasm` from your `.sly3mod`. The runtime exposes specific functions and checks the permissions in `manifest.json`.

## From a code change to a release

- **Code**. Open a C++ source file. Place the caret on an unknown SDK name and press **Ctrl+.** to review a spelling correction or a missing include. Check the preview and undo with **Ctrl+Z**. **F12** follows a definition. SDK headers are read-only.
- **Events**. In **Project Overview**, choose **Bind events** for a supported entry point. Pick a handler and inspect the C++ and permissions. Add your own logic inside the handler and build. The available events depend on the kind of mod.
- **Live development**. Start a standalone Test World. Keep the game unpaused. Save the change and review the build, permissions and digest before sending it. A watched file never grants permission to run code. Check the frame number after the update.
- **Release Manager**. Check your mod ID, version and dependencies. Enter release notes and choose a new output folder. Inspect the exported package and SHA-256 checksum. Share the verified package separately. Existing releases stay intact.

### Replace a private file during a test

Declare the file and request `assets.read` before starting. On a compatible Windows runtime you can approve changing the bytes of a declared PNG, GLB or WAV under `files/assets/mod/`. Keep the same name and type. Resolve and load the asset again in the new module. The same applies after a code-only update. Use a fresh test if the asset list changes or you edit registered vehicle or gadget models. For dependencies, services or level changes use a separate playtest.

## Start from a C or C++ template

- **Project → New C++ mod** and **Ctrl+N → C++ mod** open the same choices. **Blank C++ mod** gives you the SDK and empty callbacks in `src/main.cpp`. Choose **First message** for the exercise with `src/message.cpp` and `include/message.hpp`.
- **Ctrl+N → All templates → Code and HUD** also offers **C · WebAssembly**. This sample displays **C guest online** from `src/main.c`. **C++ · WebAssembly** includes the message, two source files and a header. A mixed project opens `src/main.cpp` first.
- **Project → Mod examples** offers editable projects with your own name, author and mod ID. Set the source filter to **Standalone · PAL + USA** to start without an existing package.

You can edit and build without game data. For a playtest, choose your installed edition under **Start → Game data**. Check the build log after **Ctrl+Shift+B** and test with **F5**.

New C and C++ projects export **one .sly3mod for PAL and USA** by default. F5 runs one installed edition. Test the same package on both editions before sharing. Existing projects and imported samples keep their original supported editions. Edits to original level files restrict the package to that level’s edition.

Check game IDs per edition. Lua exposes `context.region` as `Europe` or `USA`. C++ mods with a mounted atlas can query `sly::atlas::edition(map, edition)`. Use a matching ID only after `SLY_OK` and a known result (`Edition::Europe` or `Edition::Usa`). Skip the operation for unknown editions. This function needs a valid map. Standalone stock gadget examples take their ID from the selected edition’s catalog.

In PowerShell, from the SDK folder, use a fresh destination.

```powershell
$project = Join-Path $HOME 'MyFirstCMod\Example.slyn'
.\SlyForge.Cli.exe new c $project
.\SlyForge.Cli.exe build $project
```

C code uses functions from `sly/sdk.h`. The model header generator uses C++ syntax. For that workflow choose the C++ template. Rust currently requires a separate compiler and target. The regular project builder accepts C and C++ sources.

## Check the compiler and inspect a build

**Settings → Check C++ tools…** builds a temporary starter using C and C++. It verifies the bundled tools, links WebAssembly and checks the package. From the SDK folder you can also run `.\SlyForge.Cli.exe doctor`. This test needs no game data.

**Build → Build and inspect WASM…** shows imports, exports and memory limits for your project. Open `build/build-report.json` to compare input hashes across builds. The stack size is the linker setting. The report does not measure live memory use. Include files must come from the project or the supplied SDK headers. Only build sources you trust.

## Make a visible change

1. Choose **Ctrl+N → C++ mod → First message**. Name the project and choose a parent folder. Studio opens `src/message.cpp`. Missing that file? The default **Blank C++ mod** has only `src/main.cpp` as its source. Use **First message** in a new folder for this exercise.
2. Replace the whole file with this example. The string can contain up to 48 printable ASCII characters.

```cpp
#include <sly/sdk.h>
#include "message.hpp"

int show_message() {
    return sly::hud::message("Harbor test");
}
```

3. Leave `src/main.cpp` and `include/message.hpp` in place. The header declares `show_message()`. The runtime calls `sly_mod_init()` in `main.cpp`, which checks the API version and calls your function.
4. Use **Ctrl+Shift+B** to save, compile and validate. Check **Build log**. Once the build succeeds, press **F5**. Look for **Harbor test** on the street in Venice. Use **Test World** for the practice floor. To keep the level intro, turn off **Build → Free roam in Venice (F5)**.
5. For a live view of the world, close the test and choose **Debug → Start test with inspection**. Read the player position on the **Test World** tab. Move the character, refresh and compare the coordinates. Ordinary F5 keeps inspection off.

## Navigate C++ and fix errors

Expand **SDK Headers → Core and debug** for the public headers, including `sdk.h`. These are read-only references. Put your own headers in `include/` and your code in `src/`. Right-click an include or a symbol and choose **Open header** or **Go to definition**. **F12** or **Ctrl+click** also jumps there. **Alt+Left** returns to the previous cursor location.

**Ctrl+Space** lists completions. Use **Ctrl+]** to jump between matching brackets. Look at **Errors** for diagnostics on the current document. **F8** and **Shift+F8** move between problems. When a correction is available, review it with **Ctrl+.** or use **Fix**. Undo with **Ctrl+Z**. The language server checks the current buffer. Build the whole project with **Ctrl+Shift+B** to check every file and link the mod.

## Use model parts in C++

1. Open a C++ mod and choose **Project → Generate C++ model header…**. Pick a project model or browse to a GLB on disk. Check the counts and the example name.
2. Enter `body` as the header name. Leave **Add the #include to src/main.cpp** selected and save. SlyForge writes `include/model_body.hpp` and opens it.
3. In `src/main.cpp` type `model_body::` and press **Ctrl+Space**. Look for `node_`, `attachment_`, `joint_`, `mesh_`, `skin_` and `clip_`. Only names present in the model appear.

For the Canal Coupe body, you can calculate the offset between the seat and hinge.

```cpp
constexpr auto seat = model_body::attachment_driver_seat.node.model_pivot;
constexpr auto hinge = model_body::attachment_left_door_hinge.node.model_pivot;
constexpr float offset_x = hinge.x - seat.x;
```

`pivot` is relative to the parent. `model_pivot` includes parent transforms. Both describe the default pose in glTF coordinates. A joint's `slot` belongs to a skin. Node indices are local to the GLB. Loading objects, playing clips and changing poses in the game require runtime support for that operation. Selecting an external model only reads its metadata. Keep it with your project if needed and regenerate the header after model changes. Keep your logic in a separate file. SlyForge stops if the previous header was hand-edited.

## Move a part in the game

Use a vehicle or equipment project with `Register` and the new runtime. **Game API → Libraries → pose.h** lists the calls. This example tilts the rear deck of the Canal Coupe. Make a copy of the project first.

Make an independent copy with `SlyForge.Cli.exe copy coupe.slyn ../MyTest/MyTest.slyn`. Choose a new folder. The copy has its own recovery history and uses the same mod ID. Enable just one variant at a time.

1. Generate `model_body.hpp` from the vehicle GLB. The CLI equivalent is `SlyForge.Cli.exe model-header coupe.slyn files/assets/models/vehicles/body.glb body --include`. Omit the GLB and remaining arguments to list available models.
2. Add `#include <sly/pose.h>` after `#include "behavior.h"`. In the existing `Register` case, put `if (supportsParts(in)) out.action |= DefineParts;` after assigning the normal action. Use `out.actions` for equipment.
3. Put these two branches just after the successful frame read in `sly_mod_update`. Keep the existing driving or equipment code below them.

```cpp
constexpr auto& deck = model_body::node_rear_deck;
if (in.header.phase == ModelLayout) {
    PartLayout layout{in.header};
    if (!layout.add(deck.index)) return;
    if (sly_mod_submit_frame(&layout, sizeof layout) != SLY_OK) return;
    return;
}
if (in.header.phase == ModelPose) {
    PoseResult pose{in.header};
    if (!pose.add(deck.index, {0.f, .8f, -1.02f}, {1.f, 0.f, 0.f}, 30.f)) return;
    if (sly_mod_submit_frame(&pose, sizeof pose) != SLY_OK) return;
    return;
}
```

4. Press **F5**, spawn the vehicle and check the deck. Replace `30.f` with a changing angle or use `pose.move(deck.index, {0.f, .12f, 0.f})` instead of `pose.add` to lift it 12 cm in model space.

Declare up to 32 unique drawable nodes from your own model. The same pivot can turn several pieces. Coordinates are in metres with Y up. Rotation precedes translation. Each tick starts from the regular pose. Omit a part to remove its offset. Restart the test if you change the list. These changes affect drawing only. Collision, interaction points and skin weights stay unchanged.

## Design a HUD and attach C++ code

1. Choose **Ctrl+N → Game menu and HUD** or **Ctrl+N → All templates → Code and HUD → HUD Designer · C++**. Choose a new project folder. Use **HUD Designer** on the Scripts toolbar to return to the canvas.
2. Select **Energy** on the canvas or in the layer list. Move it, drag a resize handle or type values in the inspector. Use **Ctrl+D** to duplicate, **Del** to remove, and **Ctrl+Z** or **Ctrl+Y** to undo or redo.
3. Add a button prompt, select **Next** as its action and right-click the item. Choose **Add C++ handler · Next**. SlyForge saves your project and opens the new function in `src/hud_events.cpp`. If its ID is `button1`, the function is `on_button1`.
4. Press **F5** and approve the mod for your test. During free movement, hold **L3** and tap **L1** or use the two keys shown in the game. New handlers leave the menu open. Replace `(void)event;` with `event.close = true;` in the new function and retest. **Next** (normally R1) now closes the menu. **Back** always closes it. Existing handlers keep their behavior.

The event uses the action you chose. A button prompt displays the mapped key or controller symbol. It is not a mouse hit area in the game. Left stick is a prompt only. If several items share an action, their functions run in drawing order and share the close flag. Changes to `event.item` last for this frame. Keep persistent values in your own C++ code.

**Detach event** keeps your function. Reconnecting the same ID reuses it. To show a passive overlay, detach every action and disable interactive mode. This removes the menu input request. You can keep editing `src/main.cpp` and `src/hud_events.cpp` outside the SDK. The layout lives in the generated `include/hud_design.hpp`. The designer refuses to overwrite a manually changed layout header. Hand-written menus such as Pulse Workshop stay in the code editor.

The canvas is 640 × 448 with up to 32 items. Each label supports 1–47 printable ASCII characters excluding `&`. Button prompts have a fixed 36 × 20 size. Compare the preview with the game for final text width and controller prompts.

## Make a menu with Pulse Workshop

1. Choose **Project → Mod examples → Pulse Workshop** and enter a name, mod ID and menu title. You can also use **Ctrl+N → All templates → Code and HUD → Interactive menu · C++**. Both routes create an editable project for PAL and USA.
2. In `src/main.cpp`, change `Title`, `Aqua` or the panel position (`Left`, `Top`). Press **F5** or choose **Test World**. Review the permissions and approve this test. A compatible runtime loads your changes without a SafeHouse rebuild.
3. While walking freely, hold **L3** and tap **L1**. On a keyboard, follow the two prompts on the badge. They follow your SafeHouse bindings. Use **Up/Down** to select Color, Tempo or Badge. Use **Left/Right** or **L1/R1** to preview a value. **Confirm** keeps it for this session. **Back** cancels.

To create the same project in PowerShell, run these commands from the SDK folder with an unused `Pulse` folder.

```powershell
$project = "$HOME\Pulse\Pulse.slyn"
.\SlyForge.Cli.exe sample ui-workshop $project
if ($LASTEXITCODE -eq 0) { .\SlyForge.Cli.exe build $project }
```

Reopen the `.slyn` to edit. To play the package, review the `.sly3mod` from `dist` in **Project → Mod library**. Choose **Install → Grant and enable → Test enabled mods**.

## Draw without blocking play

Open **Build → Permissions and mods**. For a passive HUD, use `ui.draw` to draw. Menu controls also need `ui.input`. Pulse Workshop requests `runtime.basic`, `hud.write`, `ui.draw` and `ui.input`. Check the list in `manifest.json`.

Your mod owns the layout, settings and actions. In `sly_mod_update`, read mapped menu actions with `ui::input` and send one canvas with `ui::submit`. The canvas fits **32 items** in **640 × 448**. The runtime draws the items and manages focus. It exposes mapped actions only.

Several mods can draw their own canvases together. Only one mod per region may use the shared text message, even if it only clears it. For independent drawing, use `ui::submit` and remove all calls to `sly::hud::message` and `sly::hud::clear`. Close a menu with **Back**, then repeat **L3 + L1** to open the next eligible menu.

## Change code while playing

1. Open a standalone C++ mod and choose **Live test**. Review the mod, region, permissions and digest. Start the test and leave the Test World running and unpaused.
2. In **Scripts**, change a line of C++. For the camera sample, try changing **ExtraDegrees**. Click **Reload** in the same toolbar. Review the new build and choose **Reload code**.
3. Check **Build log** for confirmation with the process ID and frame. Return to the game and run again to compare the view.

The new module starts with fresh variables. Build errors, cancellation and rejected initialization leave the previous version running. If confirmation is lost, close the test and start a fresh session. Restart after changing the manifest, registration or any assets outside the approved private set. For mods that use other mods or expose services, use **F5**. Live test leaves your installed library untouched.

## See what happened in the game

Start a **Live test** and open **Events** in the bottom panel. Search for the mod ID or `reload.applied` to see which frame used your change. If you see `reload.rejected`, check the build log and correct the code. A mod that stops after a runtime error shows `mod.failed`. Clearing the list keeps your place.

The game remembers 64 events. When you return to this tab, a gap means older events have expired. Reproduce the action with the tab open to see the full sequence. Ordinary F5 runs without this monitor.

## Find functions and permissions

Use **Ctrl+Space** in the C++ editor for suggestions. Use **Game API** for supported calls. The starter needs `runtime.basic` and `hud.write`. Open `manifest.json` and choose **Permissions & mods** to review access and dependencies. A denied call can return `SLY_E_DENIED`. Check the requested and approved permissions before changing the code.

**Settings → Platform Developer** is for building SafeHouse itself. A C++ file in an older project's `native/` folder stays project source. To build a WebAssembly mod, use the C++ template and its SDK headers.

## Choose the right header

**Game API → Libraries** shows the headers for your project. Find the SDK headers in `GuestSDK/include/sly`.

- `sdk.h` provides callbacks, world and camera queries, and calls between mods. `ui.h` provides the standalone HUD canvas and menu input.
- `behavior.h` defines ability and vehicle updates. `motion.h` configures cameras and hinges. `panel.h` draws a status panel. `style.h` customizes ability icons and trails.
- If Libraries shows `frames.h`, add `#include <sly/frames.h>` after `behavior.h`. Replace the existing read and reply with `readFrame(in)` and `submitFrame(out)` from `slyforge::behavior`. Read once per update, check the phase and send one matching result with the original header. Check both return codes for `SLY_OK`.
- `vehicle.h` controls placement, entry, exit and water rules. `menu.h` defines vehicle actions. `garage.h` groups vehicle cards by category and sets names and icons.

Use **L3 + R3** for the vehicle menu. In the Coupe, edit `garage::car` in `src/main.cpp` to change the card. The runtime collects cards from enabled vehicles with `ui.menu`. A plane icon changes the card alone. Flight needs its own behavior. To exchange data with another mod, declare a dependency and call a service as in Dashboard below.

## Change a Jetpack or Canal Coupe rule

1. Open **Project → Mod examples** and filter by **Import from .sly3mod**. Choose **Survey Jetpack · C++** or **Canal Coupe · C++**. Select the matching original sample package in format v1 or v3. Studio supplies the C++ source and preserves the supported editions. Pick a distinct name and check your mod ID. To edit an existing source project, open its `.slyn` with **Ctrl+O**.
2. In `src/main.cpp`, find `canFly` for the Jetpack or `motion.openSeconds` for the Coupe. Try changing the Coupe door time from `.85f` to `1.2f`.
3. Build and press **F5**. In the Coupe example, use the vehicle menu while freely moving, spawn the car and enter it at the driver’s door. Compare the opening time with the original. The game still handles collision and renders the vehicle.

## Connect the Jetpack and Dashboard

1. Choose **Project → Mod examples → Jetpack and dashboard · C++**. Select the original Survey Jetpack package and choose a parent folder for both projects.
2. Build the **Jetpack** provider. In **Package**, install it in the mod library, review its permissions and enable it.
3. Open `Dashboard/Dashboard.slyn`. Its manifest declares the Jetpack dependency and `services.call.outback-survey-jetpack`. The Jetpack requests `services.provide`.
4. Choose **Test World** in Dashboard. Fly with the Jetpack to check the fuel readout. In `src/main.cpp`, `sly::call` requests method 1 from the provider. The call passes one integer and receives one integer. Check the status before using the result.

## Try a camera effect

1. Choose **Project → Mod examples → Speed camera**. Give the mod a name and ID. Set the extra field of view in degrees and create the project in a new folder. This PAL and USA example requires no input package.
2. Open **src/main.cpp**. Change **ExtraDegrees** to adjust how far the view widens as you run. Press **F5**, run, then stop. The view returns to normal.
3. In **Permissions & mods**, review the four extra permissions. **player.read** and **entity.read** measure movement. **camera.read** reads the starting lens. **camera.write** lets one mod adjust it. A busy camera returns **SLY_E_CONFLICT**. Release it when the effect ends.
4. To try a lens without changing code, close the test and choose **Debug → Start test with camera preview**. Stand still, choose 20–110° in **Test World** and click **Preview 8 s**. Click **Reset** to finish early. A competing mod may already own the camera. The frame details describe the last snapshot.

A fixed view uses **sly::camera::setView** with a world position in centimetres, forward and up directions and a vertical angle in degrees. Release the camera to resume normal tracking. This preview targets the main single-player view.

## Send the right files

Use **Package** for the playable `.sly3mod`. Install it through **Project → Mod library** in a compatible SDK build. For another author, share the whole folder, including `slyforge.project.json`, `manifest.json`, `src`, `include`, any assets and the matching `.slyn`. Reopen through that `.slyn`. If the project marker or sources are missing, restore the complete folder before rebuilding.

[Return to getting started](./SDK.en.md) · [Look up Lua, JSON and Splice](./API.en.md)
