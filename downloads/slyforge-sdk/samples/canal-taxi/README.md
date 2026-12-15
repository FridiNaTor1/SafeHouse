# Canal Taxi

The shipped package uses `behavior.2` and runs inside SafeHouse with WAMR. The project is editable in SlyForge or any text editor. Keep the whole folder together, including the marker `slyforge.project.json`. Make a copy before experimenting.

| Edition | Editable project | C++ source | Local header | Play |
| --- | --- | --- | --- |
| PAL | [Canal Taxi.slyn](PAL/Canal%20Taxi.slyn) | [main.cpp](PAL/src/main.cpp) | [behavior.h](PAL/include/behavior.h) | [Download](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261215/Canal-Taxi-PAL.sly3mod) |
| USA | [Canal Taxi.slyn](USA/Canal%20Taxi.slyn) | [main.cpp](USA/src/main.cpp) | [behavior.h](USA/include/behavior.h) | [Download](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-windows-mods-20261215/Canal-Taxi-USA.sly3mod) |

[Build, sync and restore a project](../README.md) · [SDK headers](../sdk/include/sly) · [API catalog](../sdk/Runtime-API.md)

```powershell
.\GuestKit\SlyForge.Cli.exe build ".\Samples\canal-taxi\PAL\Canal Taxi.slyn"
```

For the USA disc substitute `USA` for `PAL`. Open the resulting `.sly3mod` through the SafeHouse launcher. The optional PNG cover is part of the project snapshot. The in-game icon is drawn by the mod.

## Vehicle files

In [vehicles.json](PAL/files/vehicles.json), edit the drive values, health, door, seat, grip and wheel mounts. The [body model](PAL/files/assets/models/vehicles/body.glb) contains the mesh and door animation. Keep mount names aligned with the model. In [main.cpp](PAL/src/main.cpp), edit `GarageProfile` to change the picker, `MotionProfile` for door timing and camera framing, and `handling` for steering and rolling resistance.

This is a gold variant of the Coupe. The icon uses gold paint. The body materials are changed in the GLB and the top speed is 32 km/h. Install both projects and switch cards with Left and Right. The garage can show many cards and supports one deployed vehicle at a time.
