# Full Studio preview for Windows x64

The manual **SlyForge Studio full preview** workflow combines existing outputs from the Windows Workbench and host workflows. It runs one additional Windows job. It never publishes a GitHub Release, signs the preview, pushes a commit or installs software on a contributor's PC.

## Preparing a revision

1. Merge the workflow definition into the default branch so that GitHub lists it under **Actions**. Choose `main` or `feature/slyforge-studio-update` in the workflow selector.
2. On that exact branch and commit, obtain successful runs of `slyforge-workbench.yml` and `slyforge-host.yml`. If a path filter skipped a job, dispatch only the missing workflow for that same revision. The Workbench ZIP must include the motion reader, bridge, nlohmann-json notice and four standalone project snapshots. The same run must also supply the checked Windows GLSL project ZIP.
3. Run **SlyForge Studio full preview**. Leave the two IDs blank to select the latest matching successful run of each workflow. For an explicit pair, enter the numeric run IDs from the Actions URLs. An expired artifact, mismatched SHA, older attempt, fork, pull-request workflow or missing digest stops assembly.
4. Download `SlyForge-Studio-Full-win-x64.zip` from the successful run. Check its SHA-256 against the job summary. The artifact has a seven-day retention period and the repository's visibility. It contains an unsigned Windows preview. See `READ-ME.txt` inside the ZIP for setup and removal.

## Provenance and boundaries

The only authenticated process is the isolated artifact reader, with the temporary Actions read token. It checks the workflow filename, repository, branch, revision, run result, timestamp, artifact identity, length and GitHub SHA-256 before any input is used. It never passes credentials to a download redirect. The other steps have neither a configured custom secret nor a stored checkout credential.

The host provides its own file checksums and commit, run and attempt identifiers. Assembly checks its dependency manifest, AMD64 executables and notices. Studio consumes `Sly3-Release.exe` and its runtime dependencies at two different paths. The package stores one copy and expands it into separate regular files under `WorldEditor` and `GuestRuntime`. The native editor module is exclusive to `WorldEditor`. The separate launcher is excluded.

The existing Workbench helper republishes only the WPF assembly using those two real host paths. The dependency and runtime configuration must still match the original ZIP. The compiled editor is checked for its embedded guest SDK hashes and both runtime hashes. No native game, shader, launcher, validator or guest toolchain is rebuilt.

The four source checkouts in `downloads/slyforge-sdk/universal/Samples`, Astra Jetpack Pro and all five packages are bound to `universal/SHA256SUMS.txt`. The sixth example, Studio Look, comes from the same Workbench commit. Assembly matches its source to the project in Git and to the shader section in the built module. The three additional project and package pairs come directly from the SDK sample directory. The assembly checks their v1 or v2 sections and stages nine packages for the PAL and USA CLI checks. See the [Shader Studio guide](../../downloads/slyforge-sdk/guide/Shader-Studio.md) for runtime requirements. Open `Samples/astra-jetpack-pro/Astra Jetpack Pro.slyn` to edit the model, materials, animation, sound and C++ source. A separate GLB matches the editable model inside the project. Users choose which mods to import and approve in SafeHouse.

The final ZIP is extracted on the runner. The isolated staging check verifies every package file. A separate console target runs the maintenance checks in temporary directories, using a memory-backed substitute for HKCU and real .lnk files inside the fixture. The job leaves Windows Apps, the Start menu and desktop alone. It never invokes the Microsoft installer. The staged CLI doctor and WPF model, atmosphere and workbench checks exercise the installed file set. They do not prove interactive setup on a user's PC, physical GPU behavior or a campaign playthrough.

## Runtime and source notices

- Setup uses the Windows .NET Framework. It checks for an existing x64 .NET 9 Desktop runtime. If one is absent it offers the official Microsoft installer after explicit confirmation. The workflow verifies the [publisher's SHA-512](https://dotnetcli.blob.core.windows.net/dotnet/release-metadata/9.0/releases.json) and Authenticode signature. The preview does not silently install, update or remove a system runtime.
- The [Blender 4.5.18 Windows ZIP](https://download.blender.org/release/Blender4.5/) remains unmodified. Its [matching source archive](https://download.blender.org/source/blender-4.5.18.tar.xz), original license directory and copyright notices accompany the download. Changing Blender versions requires updating both archives, pins, license checks and expected inventory. See [Blender licensing](https://www.blender.org/about/license/).
- The Windows host uses the same [minimal FFmpeg recipe](../ffmpeg-minimal.sh) as the game release. The archive contains the corresponding FFmpeg 7.1.1 source. See `WorldEditor/licenses/ffmpeg` for the license and exact build configuration.
- The source repository contains the assembly scripts and hashes. All vendor archives, generated installers and preview inputs remain outside Git. No dumps, private projects, game extractions, credentials or hardware-specific logs belong in this ZIP.

## One installed copy per user

Setup uses the per-user Programs folder or the existing registered location. It checks the Studio marker and the two HKCU paths before switching directories. R2 version 1.0.0 also requires matching SHA-256 digests of the original SlySdk.exe and Uninstall.exe. This permits later editor DLL revisions. The Studio version for new markers and Windows Apps comes from the WPF project. The installed Uninstall.exe is a verified copy of the distributed Setup.exe. The app can be removed without the ZIP.

Updates use a local sibling directory, reject reparse points, check path lengths and refuse to take over unrecognized installations. Setup keeps existing project associations and shortcuts. It adds Studio to the available .slyn handlers and only sets an empty default. It leaves Windows UserChoice untouched. Setup skips redirected shell folders, including cloud-backed desktops, during installation, updates and removal. This exception is limited to the optional shortcuts. The program and any moved files must still pass every local-path and reparse-point check. An older unregistered SlyForge Studio Preview folder containing SlySdk.exe under Programs needs to be moved aside by its owner first.

During an update, Setup keeps edited samples, custom packages, loose project files and other personal data. It leaves the old R2 compiler tree, private runtime and superseded binaries in the recovery directory. The old program directory is preserved intact under a unique sibling name starting with `.sf-old-`. It has no separate Windows Apps registration. Review it before discarding any previous files. Repeated updates create separate recovery directories.

A failed activation or registration reverses the directory switch and restores the affected registry values and shortcuts. A failed operation may leave a separate `.sf-new-` or `.sf-del-` directory. Preserve all such directories for inspection if Windows prevented recovery. This compensating transaction cannot guarantee recovery after power loss, forced termination or a second filesystem failure. Manual downgrade requires a matching installation backup and shell state. Do not start an old uninstaller from the recovery folder.

Removal verifies the installed inventory against the manifest pinned in the running removal program. The uninstaller removes unmodified files listed in that inventory. It moves modified program components to a separate sibling directory named `.sf-kept-*` so that they cannot interfere with reinstallation. Edited projects, samples, packages and unrelated files stay in their original folder. A small retained-data marker allows later setup to recognize that location. Conflicts with personal files on incoming program paths stop installation for review. The uninstaller runs from a verified per-user temporary copy, which may remain until ordinary temporary-file cleanup.

## Maintenance regression coverage

`assemble.py` builds `StudioMaintenanceChecks.exe` separately from Setup.exe. Its fixture-only failure injection is excluded from the distributed executable. The tests use the actual package inventory, a copy of the final setup binary and synthetic small payloads. They exercise new installations, R2 migration with a newer DLL, upgrades and reinstallations, edited examples, unknown files, associations, shortcut ownership, refusal of stale registrations, locked files, junctions, unsafe paths, forced failures and rollback. Fixture files remain under the runner's temporary workbench folder. The checks do not exercise a real user's registry, Windows Settings UI, elevation or the installation of .NET.

## Updating an existing Windows user installation

Run `Setup.exe --check-current-user` from the extracted kit to check registration, the installation path, open Studio tools and the .NET Desktop prerequisite. This read-only check does not extract the payload. After closing Studio, run `Setup.exe --update-current-user` to apply the verified package through the same transaction used by the setup window. Wait for the process to exit before opening Studio.

The update accepts only the current user's recognized installation. It never accepts a destination argument, creates missing shortcuts, installs .NET or starts the editor. It keeps an intact `.sf-old-*` recovery directory alongside Studio. For a first installation or interactive diagnosis, open Setup.exe without arguments.

| Exit code | Meaning |
| --- | --- |
| 0 | Check or update succeeded |
| 1 | Validation, file access or update failed. Run Setup interactively for details. |
| 2 | Invalid arguments |
| 3 | No registered installation to update |
| 4 | Microsoft .NET 9 Desktop x64 is missing |

When the standalone SafeHouse launcher has no local reviewer, it can find the installed Studio through `HKCU\Software\SlySDK\ModReviewExecutable`. Setup fills a missing value only if both tools are present. It preserves an existing reviewer, respects a later change and grants no mod permissions.
