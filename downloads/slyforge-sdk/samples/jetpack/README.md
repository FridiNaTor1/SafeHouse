# Outback Survey Jetpack

The shipped package uses `behavior.2` and runs inside SafeHouse with WAMR. The project is editable in SlyForge or any text editor. Keep the whole folder together, including the marker `slyforge.project.json`. Make a copy before experimenting.

| Edition | Editable project | C++ source | Local header | Play |
| --- | --- | --- | --- |
| PAL | [Survey Jetpack.slyn](PAL/Survey%20Jetpack.slyn) | [main.cpp](PAL/src/main.cpp) | [behavior.h](PAL/include/behavior.h) | [Download](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Survey-Jetpack-PAL.sly3mod) |
| USA | [Survey Jetpack.slyn](USA/Survey%20Jetpack.slyn) | [main.cpp](USA/src/main.cpp) | [behavior.h](USA/include/behavior.h) | [Download](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Survey-Jetpack-USA.sly3mod) |

[Build, sync and restore a project](../README.md) · [SDK headers](../sdk/include/sly) · [API catalog](../sdk/Runtime-API.md)

```powershell
.\GuestKit\SlyForge.Cli.exe build ".\Samples\jetpack\PAL\Survey Jetpack.slyn"
```

For the USA disc substitute `USA` for `PAL`. Open the resulting `.sly3mod` through the SafeHouse launcher. The optional PNG cover is part of the project snapshot. The in-game icon is drawn by the mod.


Open the Jetpack project in SlyForge. Build it once and use **Test World**. The sample equips L1 there. In a normal save, open the gadget menu as Sly and assign a slot yourself. Hold the assigned button to fly and release it to cool down. Touch down to refill. Use the same menu to unassign the gadget.

## What to edit

| File | Change |
| --- | --- |
| `src/main.cpp` | Start at `namespace flight` to change the restart temperature, airborne refueling, camera, trail and nozzle positions. |
| `files/Gadgets/Definitions/<mod-id>/ability.json` | Change the capacity, burn and cooling rates, maximum rise speed, translations and attachment transform. |
| `Models/attachment.glb` beside the definition | Edit the wearable model in Model Builder. Check the joint and offset on the player before exporting. |
| `Audio/` beside the definition | Replace the start, stop and limit sounds using the existing file names and format. |

Try setting `refuelInAir` to `true`. Build again, use a short burst and release the button in the air. Watch the meter refill before landing. The change only needs a new mod package.

## How the code runs

1. `Register` adds the ability to the menu. `Appearance` supplies the icon and particle style. `MotionProfile` supplies camera settings.
2. `Eligibility` checks the current state. `Activate` requests a jump, camera tracking and start sound. The engine can veto a request while a script owns the player.
3. `Reservoir` updates the two meters. `Propulsion` computes vertical velocity and requests the trail. The game applies collision and gravity.
4. `Presentation` describes the HUD each frame while equipped. Without `hud.panel` the ability displays no meter. An ability without a style gets a neutral menu marker and emits no particles.
5. `Deactivate` chooses the sound on release or overheating. A failed guest callback cannot start native flight.

The generated archive contains `binaries/main.wasm` and the model, settings and audio. Keep the editable folder for development. Export a fresh `.sly3mod` after editing and review the new permissions in SafeHouse.

## Upgrade the original Alpha sample

Import the WASM package for the same region. If the launcher recognizes the original unmodified package, review the new permissions and select **Back up and replace**. SafeHouse keeps the original folder under `Mods/.slyforge/legacy-backups`. The new package starts disabled. Select **Grant and enable** to use it.

If you edited the Alpha package, the automatic upgrade stops. Keep your changes by moving the old package folder outside `Mods` before importing the new one. The same upgrade steps apply to Canal Coupe.

For the CLI, run `SlyForge.Cli library inspect <archive> <mods-root>` and check the package, backup path and permissions. When `ReplacesLegacy` is present, run `SlyForge.Cli library install <mods-root> <archive> <Digest> --replace-legacy <ReplacesLegacy.ReviewCode>` using the values from the review. Enabling still requires a separate `library enable <mods-root> <id> <Digest>` command.
