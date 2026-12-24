# Install Sly 3 mods

Get SafeHouse from [this repository's releases](https://github.com/FridiNaTor1/SafeHouse/releases/latest). Open **SafeHouse** and install Sly 3 from your own disc image. On Windows the installed app and the portable build keep separate profiles. Use the same one each time to see your existing saves and mods.

| Kind of mod | Runs on |
| --- | --- |
| Mods with program code (C++, the samples below) | Windows x86_64. The launcher's Mods page says so on other computers and leaves them switched off. |
| Script mods (Lua) and replacement files (textures, text, music, dialog, levels) | Every platform, see [MODDING.md](MODDING.md) |

A mod with program code runs inside a sandbox: it can only do what you allowed in the review, and it cannot reach your files, other programs or the internet. Its own progress is kept apart from your saved games, which still load without the mod.

**The sample mods and the SlyForge tools below are made and published by [Mr Shakos](https://github.com/Mr-Shakos/SafeHouse/releases/tag/sly3-slyforge-v1.0.0-windows-r2)**, not by this repository's releases.

## Choose a package

| Mod | PAL disc | USA disc |
| --- | --- | --- |
| Canal Coupe | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Coupe-Garage-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Coupe-Garage-USA.sly3mod) |
| Outback Survey Jetpack | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Survey-Jetpack-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Survey-Jetpack-USA.sly3mod) |
| Canal Taxi | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Taxi-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Taxi-USA.sly3mod) |
| NPC Arena (Test World) | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/NPC-Arena-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/NPC-Arena-USA.sly3mod) |

The PAL and the USA package of a sample hold the same program and files. A package that lists both `Europe` and `USA` and changes no levels runs on every edition, also the Korean one. A package for a single edition runs only there. Mod authors need separate packages only for changed levels, and for object numbers written into the code (see [below](#editions-and-object-numbers)).

Install one region per mod. Each package works independently. Try NPC Arena in [Studio](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-Studio-1.0.0-Setup.exe) by opening the matching sample and pressing **F5** in Test World. The Taxi is a gold variant with different handling. Installing both cars gives you two garage cards. Only one vehicle can be placed at a time.

1. Choose **Sly 3 → Mods → Import mod…** and select the downloaded `.sly3mod`. Leave it packed.
2. The launcher lists who made the mod, its editions and what it can do. If you trust it, choose **Install and turn on**. A Windows package with the SlyForge reviewer opens that instead: select **Install**, then **Grant and enable**, and close it. When upgrading an unmodified Alpha sample there, review the backup location and choose **Back up and replace**. Keep the backup until you have tested the replacement.
3. The box beside a mod turns it off and on. A mod whose files changed since you allowed it stays off until you review it again. The launcher cover and the in-game icon are separate.
4. Restart Sly 3. Wait until you can walk freely. The garage stays closed during dialogue and cutscenes.

## Run several mods together

The launcher and game have no fixed count of active mods. They check permissions, dependencies and shared resources. If two packages need exclusive access to the same resource, disable the conflicting package before enabling the other. The runtime budgets 16 MiB for active manifests and grants and 512 MiB for retained package data. Complex scripts may miss updates if they use up the frame's processing time.

Open **Select** to find your character's gadgets. The first page keeps the original game entries and up to three extra gadgets. At the edge of a page, press left or right to switch pages, or click a page arrow. The page number shows where you are. Assign a gadget on any page with **L1**, **L2** or **R2**.

## Adjust a mod

On a launcher built with the configuration editor, choose **Edit config** next to **Mod details**. Tune the settings for the selected package, save and restart Sly 3. **Restore defaults** resets the draft. Save again to apply the reset. The original package stays intact. See [mod settings](../downloads/slyforge-sdk/guide/Mod-settings.md) for the authoring format.

## Use the garage

Stand on level ground with space in front of you. Press both stick buttons together (**L3 + R3**) and release them. On a keyboard, check your bindings for **L3** and **R3** in Settings. For example, if L3 is Left Ctrl and R3 is Mouse Right, hold Left Ctrl and right-click.

Use **Left / Right** to choose among installed cars. **L1 / R1** changes category when another category is available. Use **Up / Down** to pick an action, **Cross / Space** to confirm and **Circle** to close. With only one car installed there is only one card. Return your parked vehicle to the garage before placing a different one.

Walk up to the driver's door and use the prompt to enter. Accelerate with **Cross**. Use **Triangle** again to step out. While moving, the car keeps rolling. An obstructed exit can require a clearer spot.

A direct collision above 16 km/h knocks back an ordinary patrol guard. A gentle nudge leaves the guard on their feet. The car can take damage either way. On current source builds, a driven vehicle collects coins through the normal pickup system. A parked vehicle earns nothing. A guard with empty pockets has no coins to drop. Mod authors can adjust the limit in `files/vehicles.json` and change `GuardImpact` in `src/main.cpp`.

## Use the Jetpack

As Sly, press **Select**, choose **Survey Jetpack** and assign **L1**, **L2** or **R2**. Close with **Triangle**. Jump, then hold the assigned button for thrust. The game can reject activation while standing still. Release it to cool down and land to refill. Clear the assignment in the gadget menu to unequip it.

## Troubleshooting

- **Unsupported SafeHouse manifest format 3** comes from an older SafeHouse. **Mods with program code do not run on this device** means the computer is not one of those in the table above. Check the installation you actually launched. On Windows keep `bin/SlyForge`, `bin/safehouse.exe` and `bin/Sly3-Release.exe` from the same SafeHouse release.
- **No checkbox or permission request** can indicate an old launcher. Open the mod details with the new launcher. Review any new runtime permissions before enabling.
- **Does not run: another mod is missing, or does the same** means the mod needs a mod that is not installed or not turned on, or that two mods claim the same single place in the game.
- When a package with the same ID has local edits, save the original project and move the conflicting folder outside Mods. Automatic Alpha replacement accepts only unchanged, recognized samples for the same region.
- A content update needs new permission. Cover-only changes preserve permission. A disabled or rejected module cannot provide its behavior.

## Editions and object numbers

The API reports objects by the numbers (`oid`) of the inserted disc. Above 51503 the European and Korean discs number most objects 1 to 9 higher than the USA disc (`Sly3-Release/regionids.cpp` has the steps). Find objects by class, position or a field where you can: then one package with both `Europe` and `USA` works everywhere. The API gives no option numbers. Level parts hold the disc's own data, so a package that replaces some lists exactly one edition.

## Build your own

Download the [Windows Guest Kit](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-GuestKit-Windows-x86_64.zip) and [editable projects and SDK headers](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-WASM-Samples.zip). Follow the [C++ project guide](../downloads/slyforge-sdk/samples/README.md). The mod owns its C++ behavior, menu choices and settings. The game hosts WAMR, validates requests and handles rendering, input, collisions and animation. Rebuild the package after editing a sample. You only need another engine build to add a capability the host does not yet expose.

### Show the player's button

A build from this source tree can display input prompts inside the existing HUD message and canvas label APIs. Older builds can display the token literally. Check the game build when sharing a package.

```cpp
// Display a control without reading the player's input.
sly::hud::message("Press %{input:Cross} to continue");
// Or add a label to a slyforge::ui::Canvas before submitting it.
frame.label(80, 146, 340, 16, "Hold %{input:L1} and press %{input:Cross}");
```

For an editable example, [open the 16-button reference panel](../tools/SlyForgeSDK/samples/runtime/InputPrompts.cpp). Create a standalone C++ HUD project, replace `src/main.cpp` with the example and request `runtime.basic`, `hud.write` and `ui.draw` in the manifest. Build it and open the Test World. Try a different prompt style or change a binding. Each label pairs the current input symbol with the name used in the code.

The renderer chooses the icon or key name on every draw using SafeHouse's prompt settings, current device and bindings. The original PlayStation style respects the player's preference. The mod only needs `hud.write` for a message or `ui.draw` for a label. Request `input.read` separately to read a press. Keep log messages in plain text.

Use `Cross`, `Circle`, `Square`, `Triangle`, `L1`, `L2`, `L3`, `R1`, `R2`, `R3`, `Up`, `Down`, `Left`, `Right`, `Start` or `Select`. Names are case sensitive. The entire token counts toward the 48-byte message or 47-byte label limit. Unknown names remain text. Write `%%{input:Cross}` to display the token itself.

### Update a running Test World

Windows hosts with `Sly3-Release.exe --sly-runtime-asset-reload-version` returning `sly3-runtime-asset-reload:1` support reviewed private asset updates. An isolated Test World with inspection and `--dev-reload` still defaults to code only. Studio may add `--dev-reload-assets` for one independent WASM mod with `assets.read`, declared private files and no services, dependencies or level patches. A mod that requests asset loading also needs `assets.write`.

1. Save a replacement PNG, GLB or WAV under the existing `files/assets/mod/` name and rebuild. Review the new digest and the changed files.
2. Submit the approved revision via `package.reload`. Keep the manifest, registration, filenames, types and other resources identical. Changes to a registered vehicle body, gadget attachment or level require a fresh session.
3. Check for `applied` and a frame number. The new instance has fresh variables and must resolve its assets again. Validation or initialization failure keeps the last accepted version. Restart if confirmation is lost.

The loader verifies the package digest and stages private resources before the simulation changes the active module. Normal gameplay, replay and the player's installed library keep their existing validation rules.

## Compile a mod-enabled SafeHouse

The Guest Kit linked above predates the new diagnostic and controlled-entity calls. For these imports, build the matching host, validator and SDK from the same commit. Existing packages keep their original ABI.

A fresh Windows x64 MinGW **game** configuration enables SLY_RUNTIME, SLY_RUNTIME_WASM and SLY_RUNTIME_BEHAVIOR. Linux (x86_64, arm64) can build them too, for testing: `-DSLY_RUNTIME=ON -DSLY_RUNTIME_WASM=ON -DSLY_RUNTIME_BEHAVIOR=ON` (`cmake/sly3-guest-platform.cmake`). The live editor connection (`--dev-inspect`) is Windows only. The in-process editor module and other targets keep their existing defaults. The game loads approved format 3 packages and uses the metered WAMR interpreter. With behavior enabled, SLY_LEGACY_GADGETS defaults to OFF. The old data-only Jetpack requires explicit compatibility support.

- Configure the repository with its normal Windows toolchain. Git fetches WAMR 2.4.6 at commit 0fa421193212b3fb45c7f59ec53662cc2851fcc7. To build offline, set SLY_WAMR_ROOT to a clean local Git checkout of that revision using a CMake argument or environment variable.
- The launcher reviews mods itself. On Windows it uses the SlyForge reviewer where that is bundled or installed. Install the .NET 9 SDK on the build machine to bundle it. CMake detects it automatically. Set SLY_BUNDLE_MOD_REVIEW=ON to require bundling for distribution. OFF skips it. AUTO falls back to installed SlyForge if a suitable SDK is missing. Players using the bundle do not need .NET or a compiler.
- Reusing a build folder preserves explicit cached selections. To upgrade an older build folder, pass the switches below during configuration. To omit the runtime, set SLY_RUNTIME=OFF.

~~~text
-DCANE_BUILD_LAUNCHER=ON -DCANE_BUILD_SLY3=ON -DSLY_RUNTIME=ON
-DSLY_RUNTIME_WASM=ON -DSLY_RUNTIME_BEHAVIOR=ON -DSLY_LEGACY_GADGETS=OFF
-DSLY_BUNDLE_MOD_REVIEW=ON
~~~

Build both Sly3-Release and cane-launcher. On Windows the launcher target also builds slyforge-review. Install the complete build and keep the bin/SlyForge folder intact. The reviewer embeds the digest of its validator. Replacing or re-signing that executable separately invalidates the digest. A package still needs review and an explicit grant before code runs. Build steps alone never enable a mod.

## Check the runtime

Run these commands from the repository root. Supply your own extracted game installations. Use a fresh output directory outside the game and build trees. Use the full guest CLI with its compiler for the last two tests.

~~~powershell
python tools/SlyForgeSDK/guest/tests/verify_bindings.py
python tools/SlyForgeSDK/guest/tests/verify_headers.py $compilerBin
python Sly3-Release/runtime/tests/addon_independence.py $game $cli $installations downloads/slyforge-sdk/samples $newOutput --render
python Sly3-Release/runtime/Test-PlayerApi.py $game $cli "$installations/sly3-pal" $scratch
python Sly3-Release/runtime/Test-PlayerApi.py $game $cli "$installations/sly3-usa" $scratch --usa
~~~

See the [runtime reference](../downloads/slyforge-sdk/guide/Runtime-API.md) for permissions, examples and the difference between engine calls, SDK helpers and development tools. See [the header map](../downloads/slyforge-sdk/guide/Headers.md) for custom levels, scene objects, materials, animation, sound and missions.
