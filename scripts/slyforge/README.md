# SlyForge Workbench on GitHub Actions

Use **Actions → SlyForge Workbench → Run workflow** on the desired branch. Pushes to `feature/slyforge-studio-update` and `main` trigger the workflow when a listed input changes. The workflow can read the repository. It has no publication credentials, signing key, game installation, local project directory or saved game. The two jobs run independently. Each successful job keeps its ZIP downloads for seven days. The job summary lists the source commit and SHA-256 values.

Workflow artifacts inherit repository visibility. Keep private projects, game extractions, recordings and test profiles out of the repository and out of artifact paths.

## Downloads

| File | Requirements | Contents |
| --- | --- | --- |
| `SlyForge-Studio-win-x64.zip` | Windows x64, [.NET 9 Desktop Runtime](https://dotnet.microsoft.com/download/dotnet/9.0) | WPF editor, Studio CLI, required managed dependencies, help, authoring samples embedded by the project, guest headers, templates, tools and validator |
| `SlyForge-Portable-win-x64.zip` | Windows x64 | Portable CLI, .NET runtime, guest tools and validator |
| `SlyForge-Portable-linux-x64.zip` | Linux x86_64, glibc, libstdc++, clang and wasm-ld from LLVM 20 or newer | Portable CLI, .NET runtime and a validator built on Ubuntu 24.04 |

Extract the entire folder before starting `SlySdk.exe` or `SlyForge.Portable`. Linux users should use an extractor that preserves executable bits, such as `unzip`. Set `SLYFORGE_LLVM_BIN` to an absolute directory containing both Linux compiler tools if the default search paths do not apply.

The Studio ZIP includes a read-only world inspector and animation reader. It omits the native 3D world editor, Blender executable, game executable, live playtest runtime, game data and installed profiles. Creating or checking a mod does not establish that it runs on any console, phone or computer.

## Source and build inputs

The Windows job uses `windows-2022`, MSVC x64, .NET SDK 9.0.321 and Python 3.12. The Ubuntu job uses `ubuntu-24.04`, g++, clang-20 and lld-20. The workflow pins GitHub Actions by commit. The official [WASI SDK 35 Windows archive](https://github.com/WebAssembly/wasi-sdk/releases/tag/wasi-sdk-35) and the three selected tools are checked by SHA-256. The tool hashes match the SDK's `GuestToolchain.cs`. Notices accompany the selected tools and managed dependencies.

The checkout is sparse. The Windows job needs the following inputs.

- `tools/SlyForgeSDK/native/SlySdk.Native` contains the project, all C# files, XAML and syntax definitions. The required NuGet packages are AvalonEdit 6.3.1.120, HelixToolkit.Wpf 3.1.2 and MoonSharp 2.0.0.
- The four Studio images in `src/media`, Markdown in `src/help`, `blender/slyforge_bridge.py`, the Astra model and builder JSON, the Survey model and original sound effects, the Canal Coupe model and VeniceWatch.lua supply authoring resources. See the [Survey attribution](../../tools/SlyForgeSDK/samples/gadgets/README.md).
- `docs/sly-runtime/API-CATALOG.json` and the four public C++ files named in the workflow supply editor references. They are embedded as text. No game target is compiled.
- `guest/Guest.targets`, `guest/include`, `guest/starter` and `guest/samples` supply the authoring kit. Both hosts compile `guest/validate.cpp` against `guest/include-host/guest_preflight.h` and embed the validator fingerprint.
- `guest/cli/Program.cs` remains the public command parser. The project includes that source once and compiles the newest shared classes from `native/SlySdk.Native`. The Portable project uses the same package and project readers.
- `guest/tests/regions` and the Python tests in `portable` use disposable test data. The Linux checkout excludes Studio media and the game source references.
- Windows builds the world inspector from `editor/core/world.cpp` and the Studio bridge. The motion reader builds directly from `native/MotionReader`. Synthetic tests run both tools from the extracted download without a game disc or user profile.

## What the checks prove

Both jobs extract their own archives, check the guest SDK and exercise C and C++ projects, PAL and USA selection, metadata inspection, environment profiles, and failed exports. The Windows job also runs the Studio CLI doctor, checks paired regional levels, and opens WPF with `--smoke-water-light` and `--smoke-workbench-v1`. The editor checks bilingual layout, control bounds, a generated map, reopening and exporting packages. Portable inspects those exports. No game profile argument is supplied.

The workflow uploads only the explicit ZIP files after the checks pass. Screenshots, logs, project snapshots, staging libraries, generated mods, debug symbols and the full toolchain download remain on the temporary runner.
