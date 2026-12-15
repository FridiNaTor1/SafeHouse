# SlyForge SDK

Start with the [C++ WASM projects](samples) for the current [SafeHouse Windows preview](https://github.com/Mr-Shakos/SafeHouse/releases/tag/sly3-windows-mods-20261215). Download the [Windows Guest Kit](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261215/SlyForge-GuestKit-Windows-x86_64.zip) and [editable projects and SDK headers](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261215/SlyForge-WASM-Samples.zip). Each project includes its C++ source, model, settings, `.slyn` snapshot and playable `.sly3mod`. See the [API catalog](guide/Runtime-API.md) and [launcher instructions](../../docs/SLY3-MODS.md).

## Earlier desktop editor

SlyForge is a Windows x64 editor for Sly 3 mods. This guide covers the **0.2.5 Alpha 6 preview**. Use it to edit levels, create models, write Lua, and test changes with the included SafeHouse runtime.

## Install

1. Download and run the Windows x64 Setup from the [Alpha 6 preview release](https://github.com/Mr-Shakos/SafeHouse/releases/tag/slyforge-sdk-v0.2.5-alpha.6).
2. Open **Sly SDK** from the Start menu.
3. On **Start**, choose **Choose extracted game folder…** and select your Sly 3 PAL or USA folder. Pick the folder containing `extraction_manifest.json`. You can extract your own game with SafeHouse on another computer and copy the complete folder here.

Setup includes .NET, the level editor, the game runtime used by Playtest, and the C++ tools. Provide your own game data. For a regular installation, use **Settings → Apps** in Windows to uninstall SlyForge.

### Update an existing installation

1. Save your work and close SlyForge, any running playtest, and any active C++ build.
2. Download the newer Setup from [SafeHouse releases](https://github.com/Mr-Shakos/SafeHouse/releases) and run it. Setup uses your registered SlyForge installation folder and replaces the SDK, Playtest runtime, C++ tools, and uninstaller in place. You can install the new version directly over the previous one.
3. Open **Sly SDK** again and continue with your existing `.slyn` projects and preferences.

For a portable copy, run the newer Setup with `/PORTABLE` and the same `/D=` folder you used before. Keep `/D=` last. SlyForge updates when you run a new Setup.

### Install a separate copy

To keep a separate copy for testing, open PowerShell in the folder containing Setup.

```powershell
$folder = Join-Path $env:LOCALAPPDATA 'SlyForge SDK Test'
Start-Process '.\Sly-SDK-0.2.5-alpha.6-Setup.exe' -ArgumentList "/PORTABLE /D=$folder" -Wait
```

Keep `/D=` last. Launch `SlySdk.exe` from that folder. Remove this copy with its own `Uninstall.exe`. The uninstaller preserves your project files.

## Create, test, and share a mod

1. Choose **New project** and pick a template for the mod you want to make. Choose **Open project** to continue an existing `.slyn` project.
2. Edit the project and save it as `.slyn`. The project overview gives you access to the settings and tools for that template. Open **Scripts → Game API…** for Lua hooks, JSON examples, and links to C++ definitions.
3. Choose **Build → Validate project**. Review the project result and fix any reported errors before testing.
4. Press **F5** to test the current project in the selected original level. Check the target edition and level shown in the project overview. Choose **Build → Test world** to try supported gadgets, vehicles, and Lua on a flat floor. Use an original level to test mission, geometry, and Splice changes.
5. Choose **Export mod**, enter the author, version, and description, and add a PNG preview if you want one. The resulting `.sly3mod` runs in a compatible SafeHouse runtime. Keep your `.slyn` to make future edits.

Playtest uses a separate game profile. Close the game window to start another test.

## Lua, JSON, and C++

Use **Scripts** to edit Lua and JSON. New projects include an editable `scripts/Runtime.lua` with a **Hello world** message by default. Change the message and test the project to see the hook run. Template settings such as gadget fuel and vehicle handling can also be edited in the project’s forms.

For engine changes, get a compatible SafeHouse source checkout separately. In SlyForge, choose **Build → Configure SafeHouse source…** and select that checkout. Edit the C++ file, choose **Build runtime**, and then choose **Test compiled runtime**. Setup includes CMake, Ninja, LLVM-MinGW, and clangd. The source checkout supplies the engine code. Distribute ordinary project changes as a `.sly3mod`. Engine C++ changes require the matching compiled runtime.

## Sample mods

- [Survey Jetpack](samples/jetpack/README.md) shows how to equip a gadget and change its fuel, heat, HUD, and sounds.
- [Canal Coupe](samples/canal-coupe/README.md) shows how to spawn and drive a car, and how to edit its model, attachment points, and driving settings.

Each sample folder contains a `.slyn` project and a playable `.sly3mod` for PAL and USA. Download the `.slyn` for your edition and open it in SlyForge to edit the sample. The guides explain the files, controls, test steps, and export workflow.

## English guides

- [Run an exported modpack with the included runtime](guide/Run-modpack.md)
- [SDK handbook](guide/SDK.md)
- [Worlds and native map patches](guide/Worlds.md)
- [Models, characters and vehicles](guide/Models.md)
- [Materials, shaders and texture packs](guide/Shaders.md)
- [Scripts, mission data and Splice](guide/Scripts.md)
- [API reference and hooks](guide/API.md)
- [Custom value forms](guide/ValueForms.md)
- [Jetpack HUD and translations](guide/Gadgets.md)
- [Build an original campaign on the Sly 3 runtime](guide/Campaign.md)
