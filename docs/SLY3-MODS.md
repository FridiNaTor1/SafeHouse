# Install Sly 3 mods on Windows

Download [the Windows x64 preview](https://github.com/Mr-Shakos/SafeHouse/releases/tag/sly3-windows-mods-20261213). Run the setup file or extract the entire portable ZIP and open `SafeHouse.exe`. The two builds keep separate profiles. Use the same one each time to see your existing saves and mods. Install Sly 3 from your own disc image.

## Try the Canal Coupe and the Survey Jetpack

1. Download [Canal Coupe Garage for PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261213/Canal-Coupe-Garage-PAL.sly3mod). Leave the file packed. This sample includes one car.
2. Select **Sly 3 → Mods → Import mod…**, then choose the file.
3. In the SlyForge window check the name, region and requested permissions. Select **Install**. The car stays disabled until you choose **Grant and enable**. Only grant access to mods you trust. Close the window to refresh the list.
4. To use the jetpack alongside the car, import [Survey Jetpack for PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261213/Survey-Jetpack-PAL.sly3mod). The [USA Jetpack](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261213/Survey-Jetpack-USA.sly3mod) is for the USA disc instead. Install only one Jetpack edition.
5. Check both boxes in the mod list. Start a level and wait until you can walk freely. Restart the game after changing enabled mods.

**Car.** Stand on flat ground facing open space. Press both stick buttons together (L3 + R3) and release them. With default PC controls, hold Tab and click the right mouse button. Choose **Spawn in front** with Cross or Space. Walk to the driver's door and use the on-screen prompt. The dashboard shows speed and health. This preview uses the compact garage menu.

**Jetpack.** As Sly, press Select, choose Survey Jetpack and assign L1, L2 or R2. Close the gadget menu with Triangle. Hold the assigned button to fly.

## Manage permissions and upgrades

- Uncheck a mod in **Mods** to disable it. For a WebAssembly mod this revokes its permission in all regions. Check it again to review access. **SlyForge** on the row opens the same controls.
- A replacement with changed runtime content requires fresh permission. Updating just the cover keeps the previous permission. The optional PNG is stored separately from executable content.
- If the package region differs from your disc, choose a matching package. A mod with the same ID from an older format must be removed or moved outside the Mods folder before installing the new format. Keep a backup.
- If you see `unsupported SafeHouse manifest format 3`, check that you opened the new launcher. Keep the whole installation together, including `bin/SlyForge`. A separate SlyForge editor installation is optional.

## For developers

The Windows release bundles the SlyForge package reviewer, CLI, validator and the same mod-enabled Sly 3 runtime as the previous Windows preview. The launcher source in this repository routes Sly 3 format 3 to the reviewer. The standalone SDK and the preview's runtime extension have their own build. Compiling just the launcher does not add WebAssembly support to an older game executable.

For a local launcher build, keep the matching Windows preview's `bin/SlyForge` folder next to `bin/safehouse.exe`. The launcher passes the archive, the selected profile's Mods directory and the disc region to the reviewer. It never unpacks a format 3 archive itself. Only approved content can run. Test changes with a new portable copy before using your everyday profile.
