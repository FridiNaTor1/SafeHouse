# Canal Taxi

The shipped package uses `behavior.2` and runs inside SafeHouse with WAMR. The project is editable in SlyForge or any text editor. Keep the whole folder together, including the marker `slyforge.project.json`. Make a copy before experimenting.

| Edition | Editable project | C++ source | Local header | Play |
| --- | --- | --- | --- |
| PAL | [Canal Taxi.slyn](PAL/Canal%20Taxi.slyn) | [main.cpp](PAL/src/main.cpp) | [behavior.h](PAL/include/behavior.h) | [Download](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Taxi-PAL.sly3mod) |
| USA | [Canal Taxi.slyn](USA/Canal%20Taxi.slyn) | [main.cpp](USA/src/main.cpp) | [behavior.h](USA/include/behavior.h) | [Download](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/Canal-Taxi-USA.sly3mod) |

[Build, sync and restore a project](../README.md) · [SDK headers](../sdk/include/sly) · [API catalog](../sdk/Runtime-API.md)

```powershell
.\GuestKit\SlyForge.Cli.exe build ".\Samples\canal-taxi\PAL\Canal Taxi.slyn"
```

For the USA disc substitute `USA` for `PAL`. Open the resulting `.sly3mod` through the SafeHouse launcher. The optional PNG cover is part of the project snapshot. The in-game icon is drawn by the mod.

## Vehicle files

In [vehicles.json](PAL/files/vehicles.json), edit the drive values, health, door, seat, grip and wheel mounts. The [body model](PAL/files/assets/models/vehicles/body.glb) contains the mesh and door animation. Keep mount names aligned with the model. In [main.cpp](PAL/src/main.cpp), edit `GarageProfile` to change the picker, `MotionProfile` for door timing and camera framing, and `handling` for steering and rolling resistance.

This is a gold variant of the Coupe. The icon uses gold paint. The body materials are changed in the GLB and the top speed is 32 km/h. Install both projects and switch cards with Left and Right. The garage can show many cards and supports one deployed vehicle at a time.

## Player settings

For version 1.0.2, open **Sly 3 → Mods → Edit config**. Adjust the steering angle or braking rate, save and restart Sly 3. Use **L3 + R3** in free play and select your car with Left or Right. The garage lists both vehicles if both packages are enabled. See [settings and defaults](../sdk/Mod-settings.md).

## Drive and brake

Cross accelerates. Square or Circle brakes first, then reverses up to 14 km/h if held. Hold Cross and either brake button together to stop without changing gear. Release both to coast.

Set `drive.brakeMps2` in `files/vehicles.json` to change the requested braking rate (25 m/s² by default). The road surface and tyre contact determine the actual stopping distance. In `src/main.cpp`, the Taxi takes 0.18 s to reach full steering lock and uses 2.0 m/s² of engine braking plus drag as you lift off.

## Collisions

In the updated game build, a direct hit above `guardImpact.impactThresholdKmh` (16 km/h) knocks out an ordinary patrol guard. A ram above `health.impactThresholdKmh` (12 km/h) can break a prop. The engine checks actual closing speed and the object's scripted hit rules. A parked car does neither. These are the same rules as the [Canal Coupe](../canal-coupe/README.md).
