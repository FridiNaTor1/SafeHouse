# SlyForge Portable

Build C or C++ Sly 3 mods on Windows, Ubuntu or SteamOS without opening the desktop editor. The CLI uses Studio's project reader, WebAssembly compiler settings, guest validator, permission rules, package writer and package reader. It only creates project files and packages. It never grants permissions, installs mods or runs the game.

## Start with a published build

Keep the executable and its `GuestSDK` folder together. Open a terminal in the extracted folder. Store your projects outside the editor, game installation, build tree and source checkout.

| Host | What you need |
| --- | --- |
| Windows x64 | SlyForge Studio's Windows WASI SDK 35 toolchain. The CLI looks under its own `Toolchain/wasm32/bin` first, then in the standard per-user Studio installation. |
| Ubuntu or SteamOS x64 | A trusted LLVM installation with `clang` and `wasm-ld` in the same directory. Use LLVM 20 or newer with redirect-only VFS support. The native package includes `GuestSDK/sly-validate`. A package shipped with only validator source requires `/usr/bin/c++` at runtime. |

If your tools are elsewhere, set `SLYFORGE_LLVM_BIN` to the absolute directory holding both executables. The Windows build verifies the pinned SDK binaries. Linux looks in versioned `/usr/lib/llvm-*/bin` directories and then `/usr/bin`. Choose a toolchain you trust. The Linux build uses the host's compiler and linker, so output bytes can vary between LLVM versions.

The x64 native validator built against Ubuntu 24.04 uses `GLIBC_2.34` and `GLIBCXX_3.4.32`. If your distribution lacks these symbols, build the CLI from source on the target system or use the package with the embedded validator sources.

On Linux use `./SlyForge.Portable`. In PowerShell use `.\SlyForge.Portable.exe`. The examples below use Linux paths.

```sh
./SlyForge.Portable new "$HOME/Mods/Harbor/Harbor.slyn" --author "Your name"
./SlyForge.Portable check "$HOME/Mods/Harbor/Harbor.slyn" --region both --family standalone
./SlyForge.Portable build "$HOME/Mods/Harbor/Harbor.slyn" --region both --target steamdeck
./SlyForge.Portable check "$HOME/Mods/Harbor/dist/harbor.sly3mod"
```

The default project uses C++20. Select `--template c` for C17, `--template camera` for the camera example or `--template ui` for the interface workshop. The package uses the existing `safehouse-mod` version 3 format with `mod.json`, `binaries/main.wasm` and only the assets declared by the project. Build messages go to stderr. Structured results go to stdout. Exit code 0 means the requested checks passed.

## Source and workspace files

- `extract Project.slyn /work/New/Project.slyn` opens the saved snapshot in a new, unused folder. It creates a new workspace identity and keeps the original mod ID. `unpack` is an alias.
- Edit `src/`, `include/`, `manifest.json` or the supported assets in the checkout. `sync /work/New/Project.slyn` writes those edits back to the snapshot. Only use it when you want to update the archive.
- `check` and `build` use the checkout when a matching `slyforge.project.json` marker is present. Use `--snapshot` for the saved archive alone. A standalone archive works directly. Input project files stay unchanged during builds.
- `check` compiles a project in a private folder or validates a v3 package directly. `build` and `pack` publish to `dist/<id>.sly3mod` beside the input or the explicit `-o <file.sly3mod>` path. Use `--replace` for intentional replacements. A failed build leaves an existing package intact.
- `--family standalone|ability|vehicle` checks the actual guest mod type. Legacy file overlays, shader packs and other project formats are outside the guest build workflow.

## What does a package need?

Run `./SlyForge.Portable inspect MyMod.sly3mod` or `./SlyForge.Portable --inspect MyMod.sly3mod`. The file extension alone cannot tell you whether a device can play the mod. Look at `capabilities` in the JSON report.

| Report | What to check in your game build |
| --- | --- |
| v1, `overlay` | File replacement support and the matching extraction format and source worlds. |
| v1, `level-design` | A game build that loads the standalone SlyForge level. Its optional environment needs custom level atmosphere support. |
| v2, `lua` | Lua API 1 support in addition to the requirements of any bundled file overlays. |
| v3, `wasm` | A WebAssembly runtime on your device, the requested ABI and host features, approved permissions and any required mods. |
| `launch: "sea"` | Support for the sea start and the loading movie if listed. |
| `levelParts: "single"` or `"dual"` | Matching native world data. Dual sets also need a launcher and runtime that select the correct regional files. |
| `audioFiles` or `shaderFiles` | Check the audio decoder or graphics backend. A file name cannot confirm playback or rendering. |

### Levels, lighting and water

The `capabilities.atmosphereScope` field identifies which part of the game the environment affects.

| Scope | Where the settings apply |
| --- | --- |
| `custom-level` | A standalone v1 level has a private `atmosphere.json` beside its `LevelDesign.json`. Both files belong to that custom level. The campaign keeps its own environment. |
| `native-world` | A classic overlay contains `files/levels/<record>/atmosphere.json`. Check `nativeAtmosphereRecords` and the package's declared regions. |
| `regional-guest` | A v3 guest ships separate profiles under `files/Regional/<edition>/levels/<record>/atmosphere.json`. Check `atmospheresByRegion` for exactly which records change in each edition. |
| `none` | No packaged environment profile was detected. A script or module can still change runtime settings with the appropriate permissions. |

Inspect standalone levels and classic overlays with `inspect`. Their report covers metadata and file names only. Open the level in Studio to validate the grid, spawn point, routes and environment before testing. The Portable build commands compile guest projects.

For a guest project, save separate world profiles in Studio. The build reads `editor/native-atmosphere/Europe/<record>.json` and `editor/native-atmosphere/USA/<record>.json` from the saved project. The editor adds `world.read` and `level.write` to the requested permissions. An edition can have no profile while the mod still targets both editions. The loader must support regional environments. Confirm the lighting, fog and water on the intended renderer. A successful package check cannot prove the visual result.

The report distinguishes audio files from `audio.write` requests and shader files from `render.material.write` requests. The latter can alter materials without shipping shader programs. The region list describes game editions. Neither the list nor a module's Wasm format proves that a specific CPU, OS, controller or GPU is supported. A target filter cannot certify the installed build.

V3 packages receive the same validator checks as `check`. The `capabilities` section is also included in guest build results. V1 and v2 inspections report `metadata-only`. They read the manifest and archive inventory without running scripts, installing files, changing permissions or validating the payloads. Audio, shader and world-file counts for these packages are filename hints. Legacy inspection accepts ordinary single-disk ZIPs without an archive comment or ZIP64, up to 32 MiB, 4,096 entries, a 2 MiB central directory and a 64 KiB `mod.json`. Legacy `--region` requires explicit declarations. Guest-only `--host` and `--family` checks are unavailable for these older packages.

Check `capabilities.platformFiles` for platform-specific file names such as `.dylib`, `.dll`, `.so`, `.nro`, `.spv` and `.metallib`. Each group shows the format, count and up to three examples. A native library needs an appropriate CPU and operating system. A compiled shader needs a compatible graphics backend. These hints come from names alone. The scanner cannot determine whether a file is necessary, whether it contains native code, or whether the game can load it. An empty list cannot prove portability.

## One package for PAL and USA

New projects target Europe (PAL) and USA together. Use `new ... --region PAL` or `new ... --region USA` only for an edition-specific project. On existing projects, `--region both` requires both editions in the finished package. It never widens the metadata. Saved native level edits can narrow a project to one edition. Local vehicle references require the matching region and world. Check all dependencies separately for the selected edition.

For a project with native level changes, save each edition against its own source world under `editor/native-worlds/Europe/` and `editor/native-worlds/USA/`. Build with `--region both` to catch a missing edition. Check the `levelPartsByRegion` result for the number of files per edition. Keep both sets in the same project even if their logical paths match.

If you have two split projects, this command builds both and compares the compiled module, shared assets, artwork, permissions and other shared metadata. It builds the combined project and checks each edition's original level files and metadata against the result.

```sh
./SlyForge.Portable combine "PAL/Canal Coupe.slyn" "USA/Canal Coupe.slyn" --snapshot -o "Canal Coupe.sly3mod"
```

Both projects must contain native level edits or both must omit them. The edits may use different records, indices, world fingerprints, file names and contents. A different shared module, asset, version or local vehicle link stops the merge. A common binary can still depend on edition-specific IDs or world layouts. Verify both editions in gameplay before distributing it.

Generic packages and older single-edition level packages keep their existing layouts. A v3 package with two native level sets requires a launcher and game runtime that support regional level files. Its `levelParts` object maps `Europe` and `USA` to separate lists. Each entry's logical `Worlds/...` path is stored under `files/Regional/<edition>/` in the archive. One `level.patch` permission covers both sets. Approval checks all files in both sets. Changing either set requires a new approval. The runtime applies only the active edition's files.

An object edit includes its entire `Objects.bin` group. Both editions share a budget of 16 level files and 256 MiB in total. Each `Objects.bin` may use up to 64 MiB, including shared placements. Each paired `Groups.bin` may use up to 256 KiB. Older tools and game builds may reject large groups or combined regional packages. Update the tools and the game together before testing these packages.

## Game requirements

Build one v3 package and move it between compatible game builds. The target selects advice and never changes the compiler or payload. A successful export only confirms package creation. The Windows and Linux x64 CLI distributions are authoring tools. Their platform does not determine where a mod is playable.

```sh
./SlyForge.Portable targets
./SlyForge.Portable build Harbor.slyn --region both --target all -o Harbor.sly3mod
./SlyForge.Portable inspect Harbor.sly3mod --target windows-arm64
./SlyForge.Portable inspect Harbor.sly3mod --target macos-x86_64
./SlyForge.Portable inspect Harbor.sly3mod --target macos-arm64
./SlyForge.Portable check Harbor.sly3mod --target linux-arm64 --host 504bc81
```

The table refers to the native v3 WebAssembly host in SafeHouse source revision `504bc81`. Some targets also have game build configurations without that host. An updated host must support all the features requested by the mod. On-device operation is unverified by the CLI.

| Target | Architecture | Host in 504bc81 | What to verify |
| --- | --- | --- | --- |
| `windows-x64`, `windows` | x86_64 | Default for MinGW | Guest options and approvals |
| `windows-arm64` | ARM64 | Requires update | Native ARM64 host |
| `macos-x64`, `macos-x86_64` | Intel x86_64 | Requires update | Intel macOS host |
| `macos-arm64` | Apple Silicon ARM64 | Requires update | Apple Silicon host |
| `linux-x64`, `ubuntu`, `linux` | x86_64 | Default | Guest options and approvals |
| `linux-arm64`, `ubuntu-arm64` | aarch64 | Opt-in | All three guest options |
| `steamdeck`, `steamos` | x86_64 | Native Linux default | Controls and performance |
| `android-arm64`, `android`, `quest` | arm64-v8a | Requires update | Android host and package access |
| `android-x64` | x86_64 | Requires update | Separate x86_64 app and host |
| `ios-arm64`, `ipados` | ARM64 | Requires update | iOS or iPadOS host and package access |
| `switch`, `switch2` | ARM64 | Requires update | Host for the selected console |

Use `--host 504bc81` with `check` or `inspect` and one named target for an explicit historical check. It fails where that version has no v3 guest host. The baseline results come from `cmake/sly3-guest-platform.cmake` and the Sly 3 runtime options. They are separate from support in newer builds. No CLI option launches a game, verifies a device or detects an installed host.

Check `cmake/sly3-guest-platform.cmake`, `Sly3-Release/CMakeLists.txt` and `Sly3-Release/runtime/CMakeLists.txt` in SafeHouse. The game build needs `SLY_RUNTIME`, `SLY_RUNTIME_WASM` and `SLY_RUNTIME_BEHAVIOR` enabled. Legacy behavior may also need `SLY_LEGACY_GADGETS`. Review the permissions and content digest in the matching game launcher. Only a game test verifies loading, input, level references, dependencies and behavior. The result field `runtimeTested` stays false.

## Build the CLI from source

Use the .NET 9 SDK. From `tools/SlyForgeSDK/portable` run the following command and choose an output directory outside the source checkout.

```sh
dotnet publish -c Release -o /path/to/portable
```

Linux source builds also require a C++20 compiler called `c++`. The build compiles and fingerprints the shared native validator from `../guest/validate.cpp`. Windows defaults to the standard Studio installation. For a custom location pass `-p:StudioRoot="C:\path\to\SlyForge Studio"` or `-p:GuestValidatorPath="C:\path\to\sly-validate.exe"`. The default framework-dependent publication needs .NET 9 on the destination. For a self-contained publication append `-r linux-x64 --self-contained true` or `-r win-x64 --self-contained true` as appropriate.

For Windows-to-Linux publishing, pass `-p:LinuxValidatorPath=/path/to/sly-validate` to bundle and fingerprint an existing Linux binary built from `../guest/validate.cpp`. Preserve the executable bits of both `SlyForge.Portable` and `GuestSDK/sly-validate` in the archive. Without this option, cross-publishing embeds the validator sources and compiles them in a private folder at run time.

Run `python3 test_portable.py /path/to/portable/SlyForge.Portable` to test C and C++ projects, checkout recovery, region filters, merging and failure handling in isolated temporary directories. The test accepts an executable or DLL.

Run `python3 test_dual_levels.py /path/to/SlyForge.Cli /path/to/SlyForge.Portable` on a host with both CLIs to test synthetic level files, cross-edition merging, digests, staging, conflicts and shared limits. The fixtures need no game data.

Run `python3 test_compatibility.py /path/to/SlyForge.Portable` to test inspection of all three manifest versions, legacy metadata bounds and rejection of invalid guest code.

Run `python3 test_environments.py /path/to/SlyForge.Portable` to compare standalone v1 levels, native environments and v3 profiles. The test also checks split-project merging and malformed input.
