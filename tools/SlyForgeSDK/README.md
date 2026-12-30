# SlyForge SDK

**[Download SlyForge Studio 1.2.0 for Windows x64](https://mr-shakos.github.io/SafeHouse/slyforge/#download)** · [Release highlights](https://mr-shakos.github.io/SafeHouse/slyforge/#studio-120) · [Install or update](../../downloads/slyforge-sdk/Studio.md) · [Verify the ZIP](../../downloads/slyforge-sdk/Windows-signatures.md)

The offline ZIP supports a clean installation and includes Blender, the C++ toolchain, editable examples and a separate F5 runtime. Use [Logic Studio](../../downloads/slyforge-sdk/Studio.md#build-a-scoring-beacon-without-code) to build a mod without writing code, or start with the [Guest SDK and headers](guest/). The [portable CLI](portable/README.md) runs on Windows x64 and Linux x64. Players install the exported package in a compatible SafeHouse game release.

SlyForge SDK is a native Windows editor for Sly 3 mods. Open an extracted PAL or USA game folder, edit original levels, and save working changes in a `.slyn` project. Export a `.sly3mod` for the SafeHouse mod loader. The SDK includes the interactive C++ world editor and an isolated game Playtest runtime. You can extract the game on one PC and copy the complete folder to the SDK PC. [SafeHouse package format](../../docs/MODDING.md)

## Source builds on Windows x64

The [Studio packaging workflow](../../.github/workflows/slyforge-studio-full.yml) and [assembly script](../../scripts/slyforge-full/assemble.py) describe the full offline distribution. The commands below build the native editor for development.

Install the .NET 9 SDK, Visual Studio Build Tools with **Desktop development with C++**, CMake, Ninja, and the LLVM/MinGW toolchain used by SafeHouse. Set `CANE_MINGW_ROOT` to the toolchain directory and run these commands from the root of the SafeHouse checkout.

```powershell
$editorBuild = Join-Path (Get-Location) 'build\slyforge-editor'
cmake -S . -B $editorBuild -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-toolchain.cmake `
  -DCANE_BUILD_LAUNCHER=OFF -DCANE_BUILD_GAME=OFF -DCANE_BUILD_SLY2=OFF `
  -DCANE_BUILD_SLY3=ON -DSLY3_EDITOR=ON -DSLY3_SDK_EDITOR_MODULE=ON
cmake --build $editorBuild --target SlyForgeWorldEditor --config Release
$worldEditor = Join-Path $editorBuild 'WorldEditor'
Set-Location .\tools\SlyForgeSDK
& .\native\Build-SafeHouseBridge.ps1
dotnet build .\native\SlySdk.sln -c Release "-p:WorldEditorDirectory=$worldEditor" -p:IncludeSlyForgePlaytest=true
& .\native\SlySdk.Native\bin\Release\net9.0-windows\SlySdk.exe
```

The bridge builds against `editor/core/world.cpp` and supplies the original world index. The `SlyForgeWorldEditor` target links the native editor as a DLL and stages the game executable, dependencies and notices in `WorldEditor`. SlyForge loads the DLL directly for editing. Playtest starts the bundled game in a separate profile with the project's mod active. To open original levels, choose a complete Sly 3 extraction containing `extraction_manifest.json`.

Open [native/SlySdk.sln](native/SlySdk.sln) in Visual Studio if you prefer to develop in the IDE. Build the bridge first to include world indexing in the application output.

## Build the legacy standalone installer

Install NSIS, build the native editor above, and run this command from `tools/SlyForgeSDK`. The output is a Windows setup executable in `release/native` within this folder. The installer registers `.slyn` and includes .NET, the native editor, and the game Playtest runtime with its required DLLs.

```powershell
& .\native\Build-Installer.ps1 -WorldEditorDirectory $worldEditor -MakeNsis 'C:\Program Files (x86)\NSIS\makensis.exe'
```

## Work on a mod

- On **Start**, choose the extracted PAL or USA game folder. In **Worlds**, select a level to open the 3D editor.
- Follow [Outback Lanterns](samples/world/Outback-Lanterns.md) to duplicate and recolour a real cave light. Try the [Venice Watch Lua hook](samples/runtime/VeniceWatch.lua) to see a mod respond to the world's load event.
- Save a `.slyn` for later editing. Use **Playtest (F5)** to try the current mod and **Export mod** to share the result.

The SDK lists character records from your extraction. Local 3D previews need prepared model exports for that edition. The Models guide covers the PAL catalog, and the USA Bunny recipe documents the decoder inputs for a local preview. [English handbook](src/help/SDK.en.md) · [Nederlandstalige handleiding](src/help/SDK.nl.md) · [USA Bunny preview recipe](tools/Build-LocalUsaBunnyPreview.py)
