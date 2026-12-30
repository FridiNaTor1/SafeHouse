# Editable Sly 3 mods

[Five projects for both PAL and USA](../universal/README.md) include their C++ sources, editable Studio projects and ready-to-import packages.

**New on main** · [Astra Jetpack Pro](astra-jetpack-pro) ships as [one package for PAL and USA](astra-jetpack-pro/dist/astra-jetpack-pro.sly3mod). Open its [Studio project](astra-jetpack-pro/Astra%20Jetpack%20Pro.slyn) or edit the C++, Blender model and effects separately. Download it directly here. The older R2 archive below predates this sample.

[Illustrated SlyForge guide](https://github.com/Mr-Shakos/SafeHouse/tree/main/downloads/slyforge-sdk) · [Build Harbor Light from scratch](https://github.com/Mr-Shakos/SafeHouse/blob/main/downloads/slyforge-sdk/guide/Harbor-Light.md)

Download the [editable projects and SDK headers](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-WASM-Samples.zip) and the [Windows Guest Kit](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-GuestKit-Windows-x86_64.zip). Extract both ZIPs into one folder. You should see `GuestKit` and `Samples` side by side. [Install the matching SafeHouse Windows preview](https://github.com/Mr-Shakos/SafeHouse/releases/tag/sly3-slyforge-v1.0.0-windows-r2) and use your own Sly 3 data.

Start with [the SDK header map](sdk/Headers.md). Try [moving a character](sdk/Movement.md) or [lighting an object](sdk/Lighting.md).

Use [player settings](sdk/Mod-settings.md), [HUD documents](sdk/Hud-documents.md) and [private GLB and PNG assets](sdk/Mod-assets.md) in your own projects.

For the visual editor, [install SlyForge Studio v1.0.0](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-Studio-1.0.0-Setup.exe). Copy the desired project folder to a writable location, open its `.slyn` file and press **F5**. NPC Arena runs in Test World. [Placed actor scripts and Test World controls](sdk/NPCs.md) cover the two different ways to test NPCs.

## Pick a project

| Project | First edit | PAL source | USA source |
| --- | --- | --- | --- |
| [Canal Coupe](canal-coupe) | Adjust steering or the garage card | [main.cpp](canal-coupe/PAL/src/main.cpp) | [main.cpp](canal-coupe/USA/src/main.cpp) |
| [Survey Jetpack](jetpack) | Adjust heat, thrust, icon or HUD | [main.cpp](jetpack/PAL/src/main.cpp) | [main.cpp](jetpack/USA/src/main.cpp) |
| [Canal Taxi](canal-taxi) | Add a second car to the picker | [main.cpp](canal-taxi/PAL/src/main.cpp) | [main.cpp](canal-taxi/USA/src/main.cpp) |
| [NPC Arena](sdk/NPCs.md) | Change the companion’s attack or a boss phase in Test World | [main.cpp](npc-arena/PAL/src/main.cpp) | [main.cpp](npc-arena/USA/src/main.cpp) |

Choose one region per project. PAL maps to Europe. The game recognizes each mod by ID. The Jetpack, Taxi and Coupe work independently. Each contains its own WebAssembly module. The two cars share the garage. Return the current vehicle before placing another one. See the [runtime reference](sdk/Runtime-API.md) for a speed change controlled from C++ and the available calls.

## Edit, build and play

1. Open the `Samples` folder in VS Code, choose a project and region or open `src/main.cpp` in Notepad. For the Coupe try changing `turnSeconds` from `.16f` to `.28f`. This makes steering take longer to reach full lock.
2. Open a PowerShell terminal in the folder that contains both extracted folders. Run these commands.

```powershell
$cli = ".\GuestKit\SlyForge.Cli.exe"
$project = ".\Samples\canal-coupe\PAL\Canal Coupe.slyn"
& $cli doctor
& $cli build $project
```

3. In SafeHouse open **Sly 3 → Mods → Import mod…**. Select `Samples/canal-coupe/PAL/dist/canal-coupe.sly3mod`. Review the changes, install and grant the requested permissions. Start Sly 3 again.
4. In free play use **L3 + R3**. On a keyboard, hold the key assigned to **L3** and tap the button assigned to **R3**. Check your mappings if you changed them. Choose a car with **Left / Right**. Use **Cross** to place it. Walk to the driver's door and press **Triangle**.
5. For a second card, repeat the build and import with `Samples/canal-taxi/PAL/Canal Taxi.slyn`. The two mods share the category `Cars`. To try another category, edit the Taxi's category string in the `GarageProfile` case, rebuild and reinstall. Switch categories with **L1 / R1**.

## Start a new mod from a sample package

The CLI built from this source tree accepts the original Jetpack and Canal Coupe sample packages in formats 1 and 3. Use a new folder for each command.

```powershell
& $cli new vehicle ".\Samples\canal-coupe\PAL\dist\canal-coupe.sly3mod" ".\Harbor Car\Harbor Car.slyn"
& $cli new ability ".\Samples\jetpack\PAL\dist\outback-survey-jetpack.sly3mod" ".\Harbor Pack\Harbor Pack.slyn"
```

This combines the sample assets and target region with editable C++ from the matching Guest Kit. It does not recover source from an arbitrary compiled mod. Open an existing project to keep its own custom C++. Older CLI builds can still open the six editable examples with `unpack`.

## Keep your edits together

Build reads the loose files. Use **sync** after editing them to update the embedded snapshot before sharing a single `.slyn`. **copy** creates a fresh project folder from the current files. **unpack** restores the embedded files from a standalone snapshot. Use a new destination folder each time.

```powershell
& $cli sync $project
& $cli copy $project ".\Experiments\Coupe\Experiment.slyn"
& $cli unpack $project ".\Restored\Coupe\Restored.slyn"
```

A copy keeps the mod ID. Installing it updates the same mod. Keep an original backup. To distribute a separate vehicle, start with the Taxi example and use a unique ID consistently in its project metadata, runtime key and vehicle definition. Install only packages you trust.

## Find the right file

| Path | Purpose |
| --- | --- |
| `src/main.cpp` | C++ callbacks compiled into `binaries/main.wasm` |
| `include/behavior.h` | Project behavior types and frame layouts |
| `files/` | Models, settings and other package data |
| `manifest.json` | Runtime type, permissions, ID and version |
| `slyforge.project.json` | Connects the editable folder with its snapshot |
| `*.slyn` | Editor project with an embedded copy of its files |
| `dist/*.sly3mod` | Ready to import in SafeHouse |
| [sdk/include/sly](sdk/include/sly) | Browse the shared C++ headers and follow includes in VS Code |
| [API reference](sdk/Runtime-API.md) | Function signatures, permissions, examples and limitations |

The compiler uses the headers under `GuestKit/GuestSDK/include`. The sample folder contains a matching copy for browsing. Put custom helpers under the project's own `include`. Use `& $cli model-header $project` to list the project's GLB paths.

## Try a package without compiling

| Mod | PAL disc | USA disc |
| --- | --- | --- |
| Canal Coupe | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Coupe-Garage-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Coupe-Garage-USA.sly3mod) |
| Outback Survey Jetpack | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Survey-Jetpack-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Survey-Jetpack-USA.sly3mod) |
| Canal Taxi | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Taxi-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Taxi-USA.sly3mod) |

For the flat Test World, download NPC Arena for [PAL](npc-arena/PAL/dist/npc-arena.sly3mod) or [USA](npc-arena/USA/dist/npc-arena.sly3mod). Choose **View raw** on the package page to save the packed file. See [NPC Arena](sdk/NPCs.md) for the controls and API limits.

Older Alpha files at the top level of the original project directories remain available in Git for earlier SDK versions. Use the regional subfolders above with the current runtime.

## Read the controlled object

For this example, use the [updated SafeHouse host and matching tools](https://github.com/Mr-Shakos/SafeHouse/blob/main/docs/SLY3-MODS.md#compile-a-mod-enabled-safehouse) from this tree. Start a standalone C++ project with the new CLI. Choose Europe or USA at creation time.

~~~powershell
& $cli new .\DriveInfo\DriveInfo.slyn --region Europe
~~~

Keep runtime.basic and hud.write in manifest.json. Add player.read and entity.read. In src/main.cpp, include <sly/sdk.h> and use this update callback. The first call gets a private handle for the current player. The second reads its state. A handle from a previous driver or level expires.

~~~cpp
void sly_mod_update(float) {
    static int lastDriver = -1;
    sly_handle_t actor{};
    sly::entity::State state{};
    if (sly::player::entity(actor) != SLY_OK ||
        sly::entity::state(actor, state) != SLY_OK) return;

    const int driving = (state.flags & SLY_ENTITY_DRIVEN_VEHICLE) != 0;
    if (driving == lastDriver) return;
    if (driving) sly::log(SLY_LOG_INFO, "Driving");
    else sly::log(SLY_LOG_INFO, "On foot");
    lastDriver = driving;
}
~~~

Rebuild, import and approve the new mod. The game log adds the package ID to each line. Look for changes while entering and leaving a mod vehicle. Inspect state.velocity in centimetres per second when SLY_ENTITY_HAS_VELOCITY is set. Host calls are unavailable during shutdown.
