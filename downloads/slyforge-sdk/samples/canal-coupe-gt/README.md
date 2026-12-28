# Canal Coupé GT 1.1

[Explore in 3D](https://mr-shakos.github.io/SafeHouse/slyforge/garage/) · [Compare headlights in Venice](https://mr-shakos.github.io/SafeHouse/slyforge/garage/#road) · [Driver physics](#driver-physics)

[![Blue Canal Coupé GT with an open cockpit, rendered from the included Blender project](cover.png)](https://mr-shakos.github.io/SafeHouse/slyforge/garage/)

One project and one mod for Sly 3 PAL and USA. The GT has its own ID, garage card and settings. The original [Canal Coupe](../../universal/Samples/canal-coupe/) and [Canal Taxi](../../universal/Samples/canal-taxi/) keep their own handling.

| Start here | Use it for |
| --- | --- |
| [canal-coupe-gt.sly3mod](dist/canal-coupe-gt.sly3mod) | Import into SafeHouse. The model, texture, vehicle settings, cover and portable behaviour module travel together. |
| [Canal Coupe GT.slyn](Canal%20Coupe%20GT.slyn) | Open in SlyForge Studio. Edit the source and build a new package. |
| [Canal Coupe GT.blend](model/Canal%20Coupe%20GT.blend) | Edit the original car, packed texture and demonstration timeline in Blender 4.5. |
| [body.glb](files/assets/models/vehicles/body.glb) | Inspect the actual exported mesh, materials, animated doors and named parts. |

## Drive

Use a SafeHouse build with [physical vehicle exits](../../../../Sly3-Release/mod_vehicle_ragdoll.cpp) and your own extracted game data. The [older 1.0 preview](https://github.com/Mr-Shakos/SafeHouse/releases/tag/slyforge-canal-gt-1.0.0) can load the car, but lacks the new driver physics.

1. Open **Sly 3 → Mods → Import mod** and select the `.sly3mod`.
2. Review **runtime.basic**, **behavior.vehicle**, **hud.panel** and **ui.menu**. Enable the GT.
3. Start in Test World or a free-roam area. Pick open, level ground and leave space on the driver's side.

| Controller action | Result |
| --- | --- |
| L3 + R3, then Left or Right | Open the garage and select **Canal Coupe GT**. |
| Cross in the garage | Place the selected car. Only one car is deployed at a time. |
| Triangle by the driver's door | Walk to the handle and take the seat. Move the car if the door has no room. |
| Cross / Square | Accelerate / brake, then reverse. Hold both pedals to brake to a stop. |
| Left stick | Steer. Full lock decreases at speed. |
| R3 alone in the driver's seat | Toggle all four headlights. |
| Triangle while driving | Leave the seat. The car keeps rolling. At speed the driver can tumble and get back up. |

Keyboard players use the keys assigned to those controller actions in SafeHouse.

## Driver physics

The GT checks the speed **as the driver clears the door**. The car slows while the door opens, so the speed when you press Triangle can be higher. Test on a long, clear street with space beside the car.

| Try this | What you should see |
| --- | --- |
| Stop or coast below 22 km/h before stepping out | The driver steps down and you can walk away. |
| Accelerate to 40 km/h and press Triangle | The driver braces, carries momentum into a fall and blends back into the standing pose. Walking resumes after recovery. |
| Park against a wall or approach an obstruction during exit | The driver stays inside or pulls back into the moving seat. Move to a clear spot and try again. |

Change **`vehicles[0].drive.ragdollExitKmh`** in [files/vehicles.json](files/vehicles.json). The value is a number from 0 to 180 in km/h. Set it to `0` or remove the field to keep ordinary exits at all speeds. Save and rebuild the project, then import the updated package into SafeHouse.

The [motion solver](../../../../Sly3-Release/vehicle_ragdoll.h) simulates 15 linked points under gravity with contact constraints. The engine keeps the player's collision and uses the standing animation for recovery. This sample targets the compatible driver rig. Drivers without the required joints keep their ordinary exit. The setting is per vehicle and has no effect on falls outside the car.

## Make your own version

Open the project in Studio and save a copy. Give it a new mod ID and matching vehicle key if you want to keep both variants enabled. Change one setting, rebuild, and repeat the same manoeuvre in Test World before moving to Venice.

| Edit | Where | What to check |
| --- | --- | --- |
| Handling | [vehicles.json](files/vehicles.json) → `drive` | Defaults are 40 km/h forward, 18 km/h reverse and 20° steering. Acceleration and braking use m/s². |
| Throttle and steering response | [src/main.cpp](src/main.cpp) → `handling` | Time to full lock, drag with the pedal released and resistance after leaving the seat. |
| Doors and hands | [Mounts](files/vehicles.json) and [motion profile](src/main.cpp) | Align the approach, entry, hinge, handle, seat, both grips and both pedals. Check the door on a slope and next to a wall. |
| Headlights | `headlight_left`, `headlight_right` and both `_aux` mounts | Move each origin with its lens. The 12 m range is a maximum. Ground and solid surfaces can shorten the visible beam. |
| Cockpit | [gt_cockpit.h](include/gt_cockpit.h) and [gt_nodes.h](include/gt_nodes.h) | The steering wheel, two needles, shifter and pedals read the driving state. Regenerate the model bindings after changing the node order. |
| Contact rules | `health.hardImpactsOnly` and `guardImpact.pushOnly` | Try a breakable prop, a patrol and a solid wall separately. Only hard impacts above 12 km/h reduce GT health. |

The host supplies collision queries, ground support, steering contacts and light rendering. The mod supplies the vehicle geometry, mount positions, response curves, cockpit behaviour and opt-in damage rules. The two contact options need the updated host and Studio property editor. When using an older editor, keep the original project and check both options in the exported JSON.

## Model workshop

The [Blender project](model/Canal%20Coupe%20GT.blend) opens on frame 1. Scrub to 34 for the doors, 92 and 119 for opposite turns, and 140 for braking. These keyframes demonstrate the rig. The game drives the parts from live input.

The model has 36,476 triangles and 17 mounts. Distances use metres. The exported car is Y-up and faces +Z. Keep the pivots of the wheels and doors intact. [Coachwork.png](model/Coachwork.png) is the editable atlas. The GLB embeds the in-game texture.

To regenerate the model from the procedural source, run this from the sample directory with Blender 4.5 on your path. Choose a new output folder to protect your edits.

```sh
blender -b --factory-startup --python-exit-code 1 --python model/assemble.py -- rebuild 100 28 cover
python -B tests/test_gt_uv.py model/rebuild/body.glb
```

This writes into `model/rebuild/`. [assemble.py](model/assemble.py) generates a fresh car. It does not import manual edits from your saved Blender file. To keep hand edits, export the edited model instead, preserve named parts and verify mounts in Studio.

The last three arguments set the resolution percentage, sample count and camera. Try `100 28 cockpit` to see the interior. The [UV check](tests/test_gt_uv.py) reads the packed GLB and flags collapsed faces, crossed atlas boundaries and missing texture margins. Solid colours use the centre of one swatch. Those surfaces intentionally share a single UV point.

## Reproduce the package

The [GitHub Actions workflow](../../../../.github/workflows/slyforge-canal-gt.yml) builds the portable module from source, runs the shared vehicle motion checks and [GT regression tests](tests/gt_motion.cjs), then compares both archives against the committed downloads. [build_archives.py](build_archives.py) can package an already built `main.wasm` without invoking a compiler.

```sh
python build_archives.py . main.wasm cover.png rebuilt
```

[SDK reference](https://mr-shakos.github.io/SafeHouse/slyforge/sdk/?lang=en#headers) · [Vehicle samples](../../universal/) · [Studio downloads](https://github.com/Mr-Shakos/SafeHouse/releases/tag/slyforge-studio-1.1.0)
