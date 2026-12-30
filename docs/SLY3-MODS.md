# Install Sly 3 mods

Get [SafeHouse for Windows x64 with SlyForge support](../downloads/slyforge-sdk/README.md#downloads) or check the [upstream builds for other platforms](https://github.com/FridiNaTor1/SafeHouse/releases/latest). Open **SafeHouse** and install Sly 3 from your own disc image. On Windows the installed app and the portable build keep separate profiles. Use the same one each time to see your existing saves and mods.

| Kind of mod | Runs on |
| --- | --- |
| Mods with program code (WebAssembly, including the C++ samples) | A game and launcher built with the Sly 3 behavior runtime for your platform. Check **Mods** for availability. |
| Script mods (Lua) and replacement files (textures, text, music, dialog, levels) | Every platform, see [MODDING.md](MODDING.md) |

A mod with program code runs inside a sandbox: it can only do what you allowed in the review, and it cannot reach your files, other programs or the internet. Its own progress is kept apart from your saved games, which still load without the mod.

Use [SlyForge Studio 1.2.0](https://mr-shakos.github.io/SafeHouse/slyforge/#download) to edit `.slyn` projects and export `.sly3mod` packages. To play an existing mod, [pick a package](https://mr-shakos.github.io/SafeHouse/slyforge/#mods) and use a compatible SafeHouse game release. Installing Studio leaves your regular game installation separate.

## Try the included Astra Jetpack Pro

On a fresh European or USA installation, a launcher with the sample enabled adds **Astra Jetpack Pro** to **Sly 3 → Mods** once. The sample starts **off**. Select it, review the permissions and choose whether to enable it. The PAL and USA campaigns use the same [Astra package and project](../downloads/slyforge-sdk/samples/astra-jetpack-pro/README.md).

| Review the requested permissions | Configure or remove the enabled mod |
| :---: | :---: |
| ![Permissions requested by Astra Jetpack Pro](../downloads/slyforge-sdk/media/sly3-permissions.png) | ![Astra Jetpack Pro in the SafeHouse launcher](../downloads/slyforge-sdk/media/sly3-mods.png) |

On Android and iOS, choose **Review mod** for a mod with code. Check its permissions and choose **Allow and turn on**. On Switch, tap the status or press **A**, read the permission pages, then press **+** on the last page to confirm. Cancelling leaves the mod off. Use **Turn off** or **Disable** to stop using it. Changes take effect the next time you launch Sly 3.

1. Start Sly 3 as Sly and wait until you can move freely. Open the gadget menu with **Select**. Equip the Jetpack on a gadget button and close the menu.
2. Jump, then hold the assigned button for thrust. With the full package, release to cool down and land to refill. If the engines overheat, let them cool before taking off again.
3. To stop using the mod, disable it in **Mods**. To delete it, choose **Uninstall** or **Remove** and confirm. Removing it affects both regions. A restart will keep it removed.

A previous Survey Jetpack installation or offer also counts as a choice. SafeHouse leaves it alone. To add Astra later, use **Restore Jetpack** or **Reinstall Jetpack** in the mod list. The restored sample starts off. If your build has no bundled sample, import the package on a compatible host.

![Astra Jetpack Pro in flight over Venice in the PAL game](../downloads/slyforge-sdk/media/sly3-astra-flight.png)

A launcher built with only native gadget support can include a simpler version of Astra. This version uses native flight and does not run the WebAssembly program. That option is specific to the bundled sample. A third-party mod that requires program code still needs the behavior runtime.

## Choose a package

[Get the six dual-region samples](../downloads/slyforge-sdk/universal/README.md) for Astra Jetpack Pro, Survey Jetpack, Canal Coupe, Canal Taxi, NPC Arena and Pip vs Cinder. Each mod uses one file for Europe and USA. Enable just one jetpack at a time. Check that the game supports the features your mod uses, especially WebAssembly on mobile devices and consoles.

**Studio projects** · The [Studio 1.2.0 guide](../downloads/slyforge-sdk/Studio.md) covers testing a project with **F5** before export. A level-specific atmosphere only takes effect when the game loads the matching level. For the older Blue Hour and Afterglow examples, enable one and enter **04 · v_canal**. The Venice hub is **03 · v_ext**.

**Shader packages** · Close the game. In a compatible Windows launcher, choose **Sly 3 → Mods → Import mod…**. Select one `.sly3mod`, review its permissions and enable it if you trust it. With **Shader Engine** enabled, open **Shaders**, choose the installed look and save. Use **Import shader…** there to replace it. Studio Look, Luna Notte, Cinematic and the Venice shader projects all use `shader-engine`. Keep a copy of the previous package and its settings before approving a replacement.

**Shader versions** · Studio 1.2.0 can build v1 and v2 projects. Use a game with v2 support for multiple passes and local lights. For older v1-only game builds such as `94e3b92`, choose [Luna Notte v1](../downloads/slyforge-sdk/samples/shader-studio/Luna-Notte.sly3mod). [Shader guide](../downloads/slyforge-sdk/guide/Shader-Studio.md) · [Nederlandse handleiding](../downloads/slyforge-sdk/guide/Shader-Studio.nl.md).

### Install HD textures and an optional shader

Use the desktop launcher with resource pack import support. Close Sly 3 first. In **Sly 3 → Mods**, drop your `.sly3mod` files onto the window or choose **Import mod…**. Leave the packages compressed.

1. For the lighting preset on Windows, review and enable **Shader Engine** first. If you drop both files together, the launcher offers the loader first. This occupies the same slot as a custom Shader Studio loader.
2. Select **Use these textures** and check the disk space shown. To use the preset as well, select **Use the included shader**. Confirm and wait for the installation to finish.
3. Start Sly 3. **Resource packs** controls textures for both disc editions. **Shaders** controls the preset. Save your selection and restart the game after changing either one.

Textures also work without Shader Engine. On builds with material support the game applies the pack's surface maps directly. The Metal and Switch renderers keep the diffuse textures and skip these maps. A custom lighting preset needs the Windows game with shader support and an enabled loader. On Vulkan, the game also needs the bundled shader compiler. Only enable shaders from a source you trust.

Import a higher version of the same pack to update it. An unchanged, active shader stays selected in the review. Changed shader code requires a new opt-in. Under **Resource packs**, select the installed pack to restore the previous version or remove the pack and its backup. Removing the pack leaves the separate loader installed. If SafeHouse reports a changed file or a folder conflict, keep a copy of your edits before resolving it. The launcher leaves unrecognised files in place.

Creators can [build a resource package](SLY3-RESOURCE-PACKS.md) from their own checked source archive.

### Set graphics quality

Open **Settings → Graphics → Sly 3 → Show details** in SafeHouse or choose **Graphics** on the pause wheel. In the game choose a category, enter its rows and use left and right to set values. Back returns to the category list. The launcher and the game share your settings. Editing a preset-controlled value switches to **Custom** with the other settings from that preset. The launcher can restore the previous custom values.

Set **Outline thickness** to **Off (0%)** to skip character outlines. One step up sets them to 25%. The original width is 100%. The setting is independent of graphics quality.

For a lighter HD setup, start with Medium. Use the resolution scale when FSR is off. When FSR is on, its own preset controls scene size. Supersampling is capped to avoid excessively large targets at high MSAA. Texture filtering, mip selection, mip bias and the highest usable mip level apply to compatible replacement textures on the next launch. A maximum level of zero forces the full-resolution image and can increase shimmer and memory traffic.

| Preset | Internal size per axis | MSAA | Draw distance | Character shadows | Texture filtering¹ | Parallax / PBR limits¹ |
| --- | --- | --- | --- | --- | --- | --- |
| Low | FSR 1, 59% | Off | 0.75× | Fast, short | 1× | 0% / 0% |
| Medium | FSR 1, 77% | Off | 1× | Long | 4× | 25% / 75% |
| High | Native | 2× | 1.5× | Long | 8× | 50% / 100% |
| Ultra | Native | 4× | 2× | Long | 16× | 200% / 200% |

¹ Parallax fades out by 8 m on Medium and 16 m on High. The fade starts 35% before the cutoff. Automatic range retains the material’s own distance behaviour. Filtering applies to compatible replacement textures with mipmaps. Material percentages are ceilings. For example, a 30% parallax setting stays at 30% on High and Ultra. The renderer limits sampling to device support. Without FSR, Low and Medium use at most 720 and 1080 lines respectively. Switch keeps MSAA off.

Lower presets also limit reflection, fog, cloud and foam strength in authored atmospheres where supported. **Screen-space lighting** needs a compatible shader. The preset never installs a pack or changes its artistic style. Restart the game after changing quality in the pause menu to refresh texture filtering and mesh selection.

**Cinematic** is optional. It requests extra geometry beyond Ultra only when an enabled mesh pack supplies that variant for the current region. A missing pack or insufficient known graphics memory selects Ultra while preserving the saved preference. HD textures alone do not unlock Cinematic.

### Earlier packages by disc edition

| Mod | PAL disc | USA disc |
| --- | --- | --- |
| Canal Coupe | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Coupe-Garage-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Coupe-Garage-USA.sly3mod) |
| Outback Survey Jetpack | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Survey-Jetpack-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Survey-Jetpack-USA.sly3mod) |
| Canal Taxi | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Taxi-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Taxi-USA.sly3mod) |
| NPC Arena (Test World) | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/NPC-Arena-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/NPC-Arena-USA.sly3mod) |

Check the editions on the review screen before installing. The older downloads in the table are region-specific. A single newer package may list both Europe and USA, including separate level data for each edition. See [Editions and object numbers](#editions-and-object-numbers) for details.

For those archived files, install one region per mod. Each package works independently. Try NPC Arena in [Studio 1.0.0 R2](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-Studio-1.0.0-Setup.exe) by opening the matching sample and pressing **F5** in Test World. The Taxi is a gold variant with different handling. Installing both cars gives you two garage cards. Only one vehicle can be placed at a time.

1. Choose **Sly 3 → Mods → Import mod…** and select the downloaded `.sly3mod`. Leave it packed.
2. The launcher lists who made the mod, its editions and what it can do. If you trust it, choose **Install and turn on**. A Windows package with the SlyForge reviewer opens that instead: select **Install**, then **Grant and enable**, and close it. When upgrading an unmodified Alpha sample there, review the backup location and choose **Back up and replace**. Keep the backup until you have tested the replacement.
3. The box beside a mod turns it off and on. A mod whose files changed since you allowed it stays off until you review it again. The launcher cover and the in-game icon are separate.
4. Restart Sly 3. Wait until you can walk freely. The garage stays closed during dialogue and cutscenes.

## Run several mods together

The launcher and game have no fixed count of active mods. They check permissions, dependencies and shared resources. If two packages need exclusive access to the same resource, disable the conflicting package before enabling the other. The runtime budgets 16 MiB for active manifests and grants and 512 MiB for retained package data. Complex scripts may miss updates if they use up the frame's processing time.

If a classic mod depends on another package, the handheld mod list shows which package and version it needs. Enable or update that package and reopen the list. You can also switch off the dependent mod while it is blocked.

Open **Select** to find your character's gadgets. The first page keeps the original game entries and up to three extra gadgets. At the edge of a page, press left or right to switch pages, or click a page arrow. The page number shows where you are. Assign a gadget on any page with **L1**, **L2** or **R2**.

## Adjust a mod

On a launcher built with the configuration editor, choose **Edit config** next to **Mod details**. Tune the settings for the selected package, save and restart Sly 3. **Restore defaults** resets the draft. Save again to apply the reset. The original package stays intact. See [mod settings](../downloads/slyforge-sdk/guide/Mod-settings.md) for the authoring format.

## Use the garage

Stand on level ground with space in front of you. Press both stick buttons together (**L3 + R3**) and release them. On a keyboard, check your bindings for **L3** and **R3** in Settings. For example, if L3 is Left Ctrl and R3 is Mouse Right, hold Left Ctrl and right-click.

Use **Left / Right** to choose among installed cars. **L1 / R1** changes category when another category is available. Use **Up / Down** to pick an action, **Cross / Space** to confirm and **Circle** to close. With only one car installed there is only one card. Return your parked vehicle to the garage before placing a different one.

Walk up to the driver's door and use the prompt to enter. Accelerate with **Cross**. Use **Triangle** again to step out. While moving, the car keeps rolling. An obstructed exit can require a clearer spot.

A direct collision above 16 km/h knocks back an ordinary patrol guard. A gentle nudge leaves the guard on their feet. The car can take damage either way. On current source builds, a driven vehicle collects coins through the normal pickup system. A parked vehicle earns nothing. A guard with empty pockets has no coins to drop. Mod authors can adjust the limit in `files/vehicles.json` and change `GuardImpact` in `src/main.cpp`.

## Use the Jetpack

For the bundled version, see [Astra Jetpack Pro](#try-the-included-astra-jetpack-pro). The following instructions cover the older Survey download.

As Sly, press **Select**, choose **Survey Jetpack** and assign **L1**, **L2** or **R2**. Close with **Triangle**. Jump, then hold the assigned button for thrust. The game can reject activation while standing still. Release it to cool down and land to refill. Clear the assignment in the gadget menu to unequip it.

## Troubleshooting

- **Unsupported SafeHouse manifest format 3** comes from an older SafeHouse. **Mods with program code do not run on this device** means this build lacks the required runtime. Check the installation you actually launched. On Windows keep `bin/SlyForge`, `bin/safehouse.exe` and `bin/Sly3-Release.exe` from the same SafeHouse release.
- **No checkbox or permission request** can indicate an old launcher. Open the mod details with the new launcher. Review any new runtime permissions before enabling.
- **Does not run: another mod is missing, or does the same** means the mod needs a mod that is not installed or not turned on, or that two mods claim the same single place in the game.
- When a package with the same ID has local edits, save the original project and move the conflicting folder outside Mods. Automatic Alpha replacement accepts only unchanged, recognized samples for the same region.
- A content update needs new permission. Cover-only changes preserve permission. A disabled or rejected module cannot provide its behavior.

## Editions and object numbers

The API reports object numbers (`oid`) from the inserted disc. Above 51503, most European and Korean object numbers are 1 to 9 higher than their USA equivalents. See `Sly3-Release/regionids.cpp` for the steps. Prefer looking up objects by class, position or a field. For level replacements, provide matching parts for each supported edition and keep region-specific numbers in the appropriate entries.

## Build your own

For a new project, use the [Studio 1.2.0 toolchain or portable CLI](../downloads/slyforge-sdk/README.md#downloads). Follow the [C++ project guide](../downloads/slyforge-sdk/samples/README.md). The mod owns its C++ behaviour, menu choices and settings. The game hosts WAMR, validates requests and handles rendering, input, collisions and animation. Rebuild the package after editing a sample.

For the archived R2 projects, use the matching [Windows Guest Kit](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-GuestKit-Windows-x86_64.zip) and [projects and SDK headers](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-WASM-Samples.zip).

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

This source tree selects the metered WAMR interpreter for supported game targets in `cmake/sly3-guest-platform.cmake`. The targets include Windows (MinGW), Linux, macOS and Android on x86_64 or ARM64, physical iOS on ARM64, and Switch on ARM64. Available features depend on the target, build flags and package requirements. A successful build alone does not establish device compatibility. The live editor connection (`--dev-inspect`) requires Windows. Use `-DCANE_BUNDLE_SLY3_JETPACK=OFF` to omit the starter while keeping mod support.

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
