# Install Sly 3 mods on Windows

Get the [Windows x64 preview](https://github.com/Mr-Shakos/SafeHouse/releases/tag/sly3-windows-mods-20261215). Run Setup or extract the entire portable ZIP. Open **SafeHouse.exe** and install Sly 3 from your own disc image. Setup and the portable build keep separate profiles. Use the same one each time to see your existing saves and mods.

## Choose a package

| Mod | PAL disc | USA disc |
| --- | --- | --- |
| Canal Coupe | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261215/Canal-Coupe-Garage-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261215/Canal-Coupe-Garage-USA.sly3mod) |
| Outback Survey Jetpack | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261215/Survey-Jetpack-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261215/Survey-Jetpack-USA.sly3mod) |
| Canal Taxi | [PAL](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261215/Canal-Taxi-PAL.sly3mod) | [USA](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261215/Canal-Taxi-USA.sly3mod) |

Install one region per mod. The first two packages work independently. The Taxi is an optional gold variant with different handling that adds a second car to the picker.

1. Choose **Sly 3 → Mods → Import mod…** and select the downloaded `.sly3mod`. Leave it packed.
2. Check the name, edition and requested permissions. Select **Install**. When upgrading an unmodified Alpha sample, review the backup location and choose **Back up and replace**. Keep the backup until you have tested the replacement.
3. Choose **Grant and enable** for each mod you trust. Close the reviewer to refresh the launcher. Check the boxes beside the mods you want. The launcher cover and the in-game icon are separate.
4. Restart Sly 3. Wait until you can walk freely. The garage stays closed during dialogue and cutscenes.

## Use the garage

Stand on level ground with space in front of you. Press both stick buttons together (**L3 + R3**) and release them. With default PC controls, hold **Tab** and click the **right mouse button**. If you have remapped the controls, use your bindings for the two stick buttons.

Use **Left / Right** to choose among installed cars. **L1 / R1** changes category when another category is available. Use **Up / Down** to pick an action, **Cross / Space** to confirm and **Circle** to close. With only one car installed there is only one card. Return your parked vehicle to the garage before placing a different one.

Walk up to the driver's door and use the prompt to enter. Accelerate with **Cross**. Use **Triangle** again to step out. While moving, the car keeps rolling. An obstructed exit can require a clearer spot.

A direct collision above 16 km/h knocks back an ordinary patrol guard. A gentle nudge leaves the guard on their feet. The car can take damage either way. Mod authors can adjust the limit in `files/vehicles.json` and change `GuardImpact` in `src/main.cpp`.

## Use the Jetpack

As Sly, press **Select**, choose **Survey Jetpack** and assign **L1**, **L2** or **R2**. Close with **Triangle**. Hold the assigned button for thrust. Release it to cool down and land to refill. Clear the assignment in the gadget menu to unequip it.

## Troubleshooting

- **Unsupported SafeHouse manifest format 3** means the older importer handled the file. Check the installation you actually launched. Keep `bin/SlyForge`, `bin/safehouse.exe` and `bin/Sly3-Release.exe` from the same preview.
- **No checkbox or permission request** can indicate an old launcher. Open the mod details with the new launcher. Review any new runtime permissions before enabling.
- When a package with the same ID has local edits, save the original project and move the conflicting folder outside Mods. Automatic Alpha replacement accepts only unchanged, recognized samples for the same region.
- A content update needs new permission. Cover-only changes preserve permission. A disabled or rejected module cannot provide its behavior.

## Build your own

Download the [Windows Guest Kit](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261215/SlyForge-GuestKit-Windows-x86_64.zip) and [editable projects and SDK headers](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261215/SlyForge-WASM-Samples.zip). Follow the [C++ project guide](https://github.com/Mr-Shakos/SafeHouse/tree/main/downloads/slyforge-sdk/samples). The mod owns its C++ behavior, menu choices and settings. The game hosts WAMR, validates requests and handles rendering, input, collisions and animation. Rebuild the package after editing a sample. You only need another engine build to add a capability the host does not yet expose.

This preview uses format 3 and `behavior.2`. A local host build needs Windows x64, the matching [WAMR 2.4.6 source](https://github.com/bytecodealliance/wasm-micro-runtime/tree/WAMR-2.4.6), the standard MinGW build prerequisites, and the following CMake options.

```text
-DSLY_RUNTIME=ON -DSLY_RUNTIME_WASM=ON -DSLY_RUNTIME_BEHAVIOR=ON
-DSLY_LEGACY_GADGETS=OFF -DSLY_WAMR_ROOT=<clean-WAMR-checkout>
```

Use the matching Windows preview's `bin/SlyForge` folder for the package reviewer. The launcher passes it the package, profile and disc region. The classic data-only Jetpack requires a compatibility build. This preview uses the new WASM version.
