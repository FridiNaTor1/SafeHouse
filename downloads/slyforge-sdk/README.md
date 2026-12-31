# SlyForge SDK for Sly 3

> Studio 1.2.0 is on [main](https://github.com/Mr-Shakos/SafeHouse/tree/main/tools/SlyForgeSDK). Check the [Windows build](https://github.com/Mr-Shakos/SafeHouse/actions/workflows/slyforge-workbench.yml) and [available downloads](https://mr-shakos.github.io/SafeHouse/slyforge/#download) before installing. The previous ZIP contains 1.1.0.

[Download Studio](https://mr-shakos.github.io/SafeHouse/slyforge/#download) · [Install a mod](#install-a-mod) · [Drive or fly](#drive-or-fly) · [Write your first C++ mod](guide/Harbor-Light.md) · [Search all headers and functions](https://mr-shakos.github.io/SafeHouse/slyforge/sdk/) · [What's new in 1.2.0](https://mr-shakos.github.io/SafeHouse/slyforge/#studio-120)

SlyForge builds playable `.sly3mod` packages for SafeHouse. Start with a [no-code score display](Studio.md#build-a-scoring-beacon-without-code), [edit a shader](guide/Shader-Studio.md) or write a [C++ mod](guide/Harbor-Light.md).

[Get one package per mod for both PAL and USA](universal/README.md) · [Astra Jetpack Pro model, animation, audio and C++](samples/astra-jetpack-pro/README.md)

[Write a shader in your browser](https://mr-shakos.github.io/SafeHouse/slyforge/lab/) · [Open the GLSL sample](samples/shader-studio/README.md) · [Compare four shader profiles in Shader Studio](https://mr-shakos.github.io/SafeHouse/shader-studio/) · [Download the editable examples and check compatibility](shader-studio/README.md)

**Bundled starter** · On supported new SafeHouse installations, open **Sly 3 → Mods → Astra Jetpack Pro**. Review its permissions to enable it. [Controls, removal and restore](../../docs/SLY3-MODS.md#try-the-included-astra-jetpack-pro).

## Downloads

**Canal Coupé GT** · [Try the interactive garage](https://mr-shakos.github.io/SafeHouse/slyforge/garage/) or [get the mod, editable Studio project and Blender source](samples/canal-coupe-gt/). This extra vehicle ships separately from the six gameplay examples in Studio.

**[SafeHouse for Windows x64](https://github.com/Mr-Shakos/SafeHouse/releases/latest)** · Choose **Setup.exe** for an installation or **Portable.zip** for a separate folder. Import your own Sly 3 disc. You only need Studio if you want to edit a mod.

| I want to… | Choose a download |
| --- | --- |
| Edit levels, models, logic and shaders on Windows x64 | [Studio 1.2.0 offline ZIP](https://mr-shakos.github.io/SafeHouse/slyforge/#downloads) includes Blender, C++ tools, a playtest runtime, six gameplay projects and seven shader projects. [Install or update](Studio.md) · [SHA-256 checksums](https://mr-shakos.github.io/SafeHouse/slyforge/#downloads) · [Windows signature](Windows-signatures.md) |
| Play with the sample mods | [Six gameplay examples for PAL and USA](universal/README.md) and [shader projects and packages](samples/shader-studio/README.md). Check that your game supports the features used by the package. |
| Use the portable command line | [Windows x64](https://mr-shakos.github.io/SafeHouse/slyforge/#downloads) · [Linux x64](https://mr-shakos.github.io/SafeHouse/slyforge/#downloads) · [Toolchain and Linux requirements](../../tools/SlyForgeSDK/portable/README.md) |

Match **PAL** to Europe v1.00 (`SCES-53409`) or **USA** to the US disc (`SCUS-97464`). Studio and SafeHouse use separate version numbers. The [Studio 1.2.0 distribution](https://mr-shakos.github.io/SafeHouse/slyforge/#downloads) includes a test runtime. [Upstream builds for other platforms](https://github.com/FridiNaTor1/SafeHouse/releases/latest) may support a different set of mod features.

### Older Windows R2 downloads

These packages belong to the [1.0.0 R2 preview](https://github.com/Mr-Shakos/SafeHouse/releases/tag/sly3-slyforge-v1.0.0-windows-r2). Keep them together when working with that revision. For a new project, use the Studio download above.

| Older task | Windows x64 archive |
| --- | --- |
| Reinstall the previous editor | [Studio 1.0.0 R2 Setup](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-Studio-1.0.0-Setup.exe) |
| Play with mods | [SafeHouse Setup](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SafeHouse-Launcher-Windows-x86_64-Setup.exe) or [portable ZIP](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SafeHouse-Launcher-Windows-x86_64-Portable.zip), then [choose a mod for my disc](../../docs/SLY3-MODS.md#choose-a-package) |
| Play and build from the command line | [Combined ZIP](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SafeHouse-SlyForge-Windows-x86_64.zip) with portable SafeHouse, the compiler, SDK headers, editable examples and playable packages |
| Download just the command-line tools | [Guest Kit](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-GuestKit-Windows-x86_64.zip) and [C++ samples](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-WASM-Samples.zip). Extract both into the same folder. |

## Install a mod

1. Run Setup or extract the entire portable ZIP. Open **SafeHouse.exe** and install Sly 3. Use the same installation each time. Portable and installed copies have separate profiles.
2. Choose **Sly 3 → Mods → Import mod…**. Pick a [dual-region package](universal/README.md) or one for your disc edition. In the older combined ZIP, look under `Packages/PAL` or `Packages/USA`. Leave the `.sly3mod` packed.
3. Review the name, edition and permissions. If you trust the mod, approve the requested permissions. Select **Allow and turn on** in the launcher or **Grant and enable** in the desktop reviewer. Check **Enabled** in the mod list.
4. Restart Sly 3. Wait until you can walk freely. Each example works on its own. Enable both cars for the two choices shown below.

![Astra Jetpack Pro enabled in SafeHouse with Edit config and Remove controls](media/sly3-mods.png)

## Drive or fly

| Canal Coupe and Canal Taxi | Outback Survey Jetpack |
| --- | --- |
| [![Garage with the Coupe selected, the gold Taxi beside it and Spawn in front highlighted](media/garage.png)](media/garage.png) | [![Survey Jetpack selected in the native Gadget Grid with L1 assigned](media/gadget-grid.png)](media/gadget-grid.png) |
| On foot, stand on level ground with space ahead. Press **L3 + R3** together. On a keyboard use the keys mapped to both stick buttons in Settings. | As Sly, press **Select**. Highlight **Survey Jetpack** in the Gadget Grid. Assign **L1**, **L2** or **R2** and close with **Triangle**. |
| Pick a car with **Left / Right**. Use **L1 / R1** to change categories when more are available. Confirm **Spawn in front** with **Cross / Space**. | Jump, then hold your assigned button. Release it to cool down. Land to refill the fuel tank. |
| Approach the driver's door and press **Triangle**. Accelerate with **Cross**. Press **Triangle** to exit. Return the car before placing another. | To unequip, open the grid, select the Jetpack and press its assigned button again. The package stays installed. |

### Tune a mod in the launcher

Open **Edit config** beside the Jetpack. Try changing **Fuel capacity** from `80` to `120`. Click **Save** and relaunch the game. Choose **Restore defaults → Save** to undo the change. The same panel shows steering and braking for the cars. Your profile stores these choices separately from the package.

<details>
<summary>See the Jetpack settings in English</summary>

![Edit config with Fuel capacity set to 80, consumption, recovery, heat and Save](media/jetpack-settings.png)

</details>

## Build a mod

**[Start with Harbor Light](guide/Harbor-Light.md)** to write a complete C++ mod from a blank project. Make a light follow the player and let people change its color in the launcher. The tutorial includes the complete source, manifest, build commands and comparison screenshots.

**[Try NPC Arena](guide/NPCs.md)** to change a companion's behaviour and a boss fight in Test World. Open `Samples/npc-arena/NPC Arena.slyn` in Studio 1.2.0. The [dual-region project](universal/Samples/npc-arena/) includes C++ source, headers and original models. Use the bundled playtest runtime or a compatible SafeHouse build with WebAssembly behaviour support.

The Guest Kit compiles `src/main.cpp` and your other C++ files into `binaries/main.wasm`. SafeHouse loads the module through WAMR and checks the requested permissions. You can change the mod and rebuild its package while keeping the same game executable.

| Start from an example | What to edit |
| --- | --- |
| [Canal Coupe](samples/canal-coupe/PAL/src/main.cpp) | Change steering response in the vehicle code. Inspect the [vehicle definition](samples/canal-coupe/PAL/files/vehicles.json) for model and handling settings. |
| [Canal Taxi](samples/canal-taxi/PAL/src/main.cpp) | Compare a second garage entry with its [own manifest](samples/canal-taxi/PAL/manifest.json) and handling. |
| [Survey Jetpack](samples/jetpack/PAL/src/main.cpp) | Follow the ability callbacks for thrust, heat and the fuel display. |

These source links open the PAL examples. [Browse all six PAL and USA projects](samples/README.md) for build instructions. Share `dist/*.sly3mod` with players. Keep the project folder or a synced `.slyn` snapshot for editing.

## Find a feature

| Task | Start here |
| --- | --- |
| Follow an include or look up a type | [Header map](guide/Headers.md) · [C++ header files](samples/sdk/include/sly) |
| Register a gadget or use a vehicle | [Native gadget menu](guide/Gadget-registration.md) · [Garage and driver controls](guide/Garage-control.md) |
| Build a HUD or expose options to players | [HUD controls and input](guide/Hud-documents.md) · [Settings in JSON](guide/Mod-settings.md) |
| Read an asset, move a character or light a scene | [GLB and PNG assets](guide/Mod-assets.md) · [Movement](guide/Movement.md) · [Point lights](guide/Lighting.md) |
| Check a signature, permission or example | [Function index](guide/Function-Index.md) · [Runtime reference](guide/Runtime-API.md) · [Machine-readable catalog](guide/API-CATALOG.json) |

### What the runtime supports

The [234 tested catalog entries](guide/Runtime-API.md#tested-234) cover 19 game imports, 5 mod callbacks, 176 C++ helpers, 28 developer operations and 6 desktop commands. Several helpers share the same engine call. Read each entry’s permissions, phase and limits. Use the Guest Kit and game from the same Windows release.

| What would you like to build? | Start here |
| --- | --- |
| An area with terrain, portals and checkpoints | [Custom levels](guide/Levels.md) |
| An interactive model with a collision box and moving parts | [Scene objects](guide/Scene-objects.md) · [Animation](guide/Animation.md) · [Materials](guide/Materials.md) |
| Fog, sky, rain or water | [Environment and effects](guide/Environment.md) |
| A mission with conversations and a camera sequence | [Interactions, paths and tasks](guide/Gameplay.md) · [Audio and sequences](guide/Story.md) |
| A local test session | [Breakpoints, watches and timing](guide/Debugging.md) · [Test World colour graph](guide/Shaders.md) · [GLSL editor](guide/Shader-Studio.md) · [Nederlands](guide/Shader-Studio.nl.md) |

Use these tools on objects and resources your module owns. For example, `entity.spawn` creates a mod object and `physics.bindCollider` adds a box. A mission can direct the object along a path. Built-in campaign actors remain under game control. Shader preview and source debugging require an explicit development session.

### Reproduce the runtime tests

From a source checkout, use [the extension test runner](../../Sly3-Release/runtime/tests/run_extensions.py) with matching Windows game and CLI builds, your extracted PAL or USA data folder and an existing scratch folder. It needs Python 3.10 or later, NumPy and Pillow. It creates private profiles and writes one report with the executable hashes, test results and corresponding catalog names.

```powershell
python -B Sly3-Release/runtime/tests/run_extensions.py --catalog-only
python -B Sly3-Release/runtime/tests/run_extensions.py $game $cli $data $scratch --renderer vulkan
```

Choose `opengl` or `vulkan` for the comparisons that support a renderer option. The debugger and other tests with a fixed renderer use their own settings. These automated runs check the Test World and selected gameplay paths. They do not measure campaign completion, third-party mods or hardware audio output.

## Troubleshooting

| Symptom | First check |
| --- | --- |
| `Unsupported SafeHouse manifest format 3` | Open the matching Windows preview from a complete installation. Keep `bin/SlyForge`, `bin/safehouse.exe` and `bin/Sly3-Release.exe` together. |
| My mod is missing or disabled | Check the profile, disc region and permissions. Use the release's `.sly3mod` or your build in `dist`. A `.slyn` opens a project for editing. |
| Only one garage card appears | Confirm that both vehicles are enabled for the same region and restart the game. A missing launcher cover does not affect the in-game icon. |
| The Jetpack does nothing | Check the binding in the Gadget Grid. Jump first, then hold the assigned button. |

[More installation and control help](../../docs/SLY3-MODS.md) · [Studio and level editing](Studio.md)
