# SafeHouse and SlyForge for Windows x64

Extract this entire folder. Keep the subfolders together.

## Play

1. Open **SafeHouse-Launcher-Windows-x86_64-Portable** and start **SafeHouse.exe**. Use your own Sly 3 disc image to install the game. The portable launcher keeps its own profile.
2. Open **Sly 3 → Mods → Import mod…**. In the **Packages** folder choose **PAL** for Europe or **USA** for the US edition. Import the .sly3mod files you want, one at a time. Review each package before granting permissions. Use one edition per mod.
3. In free play, press **L3 + R3** for the garage. Use **Left / Right** to choose an installed vehicle. To use Survey Jetpack, open **Select** as Sly, assign a gadget button and hold it after jumping.

The launcher folder contains **SLY3-MODS.md** with controls, configuration and troubleshooting. An installed copy of SafeHouse uses a separate profile.

## Make a mod

Open **Samples/README.md** to choose a project. **Samples/sdk/Headers.md** maps common tasks to C++ headers. Build with **GuestKit/SlyForge.Cli.exe** from this download. The Guest Kit contains the compiler, validator and SDK. For a visual editor, download **SlyForge Studio v1.0.0 Setup** from the same GitHub release. Studio includes its own Playtest runtime. Copy the full example folder to a writable location, open its .slyn file and press **F5**. See **Samples/sdk/NPCs.md** for NPC Arena and scripts attached to level objects.

The two files named **Survey Jetpack - PAL.sly3mod** and **Survey Jetpack - USA.sly3mod** in **Samples/jetpack** are inputs for the CLI's `new ability` command. To play, choose the current WASM builds under **Packages**.

**SlyForge-124-API.csv** tracks the original set of requested operations. The full reference is in **Samples/sdk/Runtime-API.md**. Look at the permissions and limits for each entry. The debugger and shader preview use a separate development session.
