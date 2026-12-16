# Install Sly 3 mods on Windows

Get the [Windows x64 preview](https://github.com/Mr-Shakos/SafeHouse/releases/tag/sly3-runtime-20261216). Run Setup or extract the entire portable ZIP into a new folder. Both include the same mod loader and reviewer. Open **SafeHouse.exe** and install Sly 3 from your own disc image. The installed app and the portable build keep separate profiles. Use the same one each time to see your existing saves and mods.

The [combined Windows ZIP](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-runtime-20261216/SafeHouse-SlyForge-Windows-x86_64.zip) also contains the matching development tools and examples. Open the portable SafeHouse folder to play. Choose packages in **Packages → PAL** or **Packages → USA**. Use **GuestKit** and **Samples** to edit and rebuild mods. Your own game disc image is required in either case.

## Choose a package

| Mod | PAL disc | USA disc |
| --- | --- | --- |
| Canal Coupe | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-runtime-20261216/Canal-Coupe-Garage-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-runtime-20261216/Canal-Coupe-Garage-USA.sly3mod) |
| Outback Survey Jetpack | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-runtime-20261216/Survey-Jetpack-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-runtime-20261216/Survey-Jetpack-USA.sly3mod) |
| Canal Taxi | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-runtime-20261216/Canal-Taxi-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-runtime-20261216/Canal-Taxi-USA.sly3mod) |

Install one region per mod. All three packages work independently. The Taxi is a gold variant with different handling. Installing both cars gives you two garage cards. Only one vehicle can be placed at a time.

1. Choose **Sly 3 → Mods → Import mod…** and select the downloaded `.sly3mod`. Leave it packed.
2. Check the name, edition and requested permissions. Select **Install**. When upgrading an unmodified Alpha sample, review the backup location and choose **Back up and replace**. Keep the backup until you have tested the replacement.
3. Choose **Grant and enable** for each mod you trust. Close the reviewer to refresh the launcher. Check the boxes beside the mods you want. The launcher cover and the in-game icon are separate.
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

- **Unsupported SafeHouse manifest format 3** means the older importer handled the file. Check the installation you actually launched. Keep `bin/SlyForge`, `bin/safehouse.exe` and `bin/Sly3-Release.exe` from the same preview.
- **No checkbox or permission request** can indicate an old launcher. Open the mod details with the new launcher. Review any new runtime permissions before enabling.
- When a package with the same ID has local edits, save the original project and move the conflicting folder outside Mods. Automatic Alpha replacement accepts only unchanged, recognized samples for the same region.
- A content update needs new permission. Cover-only changes preserve permission. A disabled or rejected module cannot provide its behavior.

## Build your own

Download the [Windows Guest Kit](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-runtime-20261216/SlyForge-GuestKit-Windows-x86_64.zip) and [editable projects and SDK headers](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-runtime-20261216/SlyForge-WASM-Samples.zip). Follow the [C++ project guide](https://github.com/Mr-Shakos/SafeHouse/tree/main/downloads/slyforge-sdk/samples). The mod owns its C++ behavior, menu choices and settings. The game hosts WAMR, validates requests and handles rendering, input, collisions and animation. Rebuild the package after editing a sample. You only need another engine build to add a capability the host does not yet expose.

## Compile a mod-enabled SafeHouse

The public release above predates the new diagnostic and controlled-entity calls. For these imports, build the matching host, validator and SDK from the same commit. Existing packages keep their original ABI.

A fresh Windows x64 MinGW **game** configuration enables SLY_RUNTIME, SLY_RUNTIME_WASM and SLY_RUNTIME_BEHAVIOR. The in-process editor module and other targets keep their existing defaults. The game loads approved format 3 packages and uses the metered WAMR interpreter. With behavior enabled, SLY_LEGACY_GADGETS defaults to OFF. The old data-only Jetpack requires explicit compatibility support.

- Configure the repository with its normal Windows toolchain. Git fetches WAMR 2.4.6 at commit 0fa421193212b3fb45c7f59ec53662cc2851fcc7. To build offline, set SLY_WAMR_ROOT to a clean local Git checkout of that revision using a CMake argument or environment variable.
- Install the .NET 9 SDK on the build machine to bundle mod review in the launcher. CMake detects it automatically. Set SLY_BUNDLE_MOD_REVIEW=ON to require bundling for distribution. OFF skips it. AUTO falls back to installed SlyForge if a suitable SDK is missing. Players using the bundle do not need .NET or a compiler.
- Reusing a build folder preserves explicit cached selections. To upgrade an older build folder, pass the switches below during configuration. To omit the runtime, set SLY_RUNTIME=OFF.

~~~text
-DCANE_BUILD_LAUNCHER=ON -DCANE_BUILD_SLY3=ON -DSLY_RUNTIME=ON
-DSLY_RUNTIME_WASM=ON -DSLY_RUNTIME_BEHAVIOR=ON -DSLY_LEGACY_GADGETS=OFF
-DSLY_BUNDLE_MOD_REVIEW=ON
~~~

Build both Sly3-Release and cane-launcher. The launcher target also builds slyforge-review. Install the complete build and keep the bin/SlyForge folder intact. The reviewer embeds the digest of its validator. Replacing or re-signing that executable separately invalidates the digest. A package still needs review and an explicit grant before code runs. Build steps alone never enable a mod.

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
