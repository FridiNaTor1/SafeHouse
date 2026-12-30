# Astra Jetpack Pro

![Blue twin-turbine jetpack in flight](cover.png)

[Download the mod](https://raw.githubusercontent.com/Mr-Shakos/SafeHouse/main/downloads/slyforge-sdk/samples/astra-jetpack-pro/dist/astra-jetpack-pro.sly3mod) · [Open the SlyForge project](Astra%20Jetpack%20Pro.slyn) · [Get the editable model](art/Astra%20Jetpack%20Pro.glb)

One package supports Sly 3 PAL (Europe) and USA. Use your own game data and a SafeHouse build with the SlyForge `behavior.2` runtime. The game assets stay on your machine.

## Take a test flight

1. In SafeHouse, choose Sly 3 and import `astra-jetpack-pro.sly3mod`. Review the basic runtime, ability and HUD permissions before enabling it. For the first flight, use a test profile with only Astra enabled so another gadget cannot take its slot.
2. In SlyForge Test World, hold **F** on the default keyboard mapping or **L1** on a controller. In a regular game, equip the gadget and use the button assigned to it.
3. Watch the fuel and heat bars. Release the control to cool the turbines and land to refuel. Sustained thrust trips the thermal cutout. Wait for the heat to drop below the restart threshold before igniting again.

## Make your own version

Open the [project](Astra%20Jetpack%20Pro.slyn) in a new folder. It includes the source model, recipe, C++ and audio. Keep a separate mod ID for a variant you want to install alongside Astra.

| I want to change | Start here |
| --- | --- |
| Lift, fuel capacity, heat or mounting position | [Ability settings](files/Gadgets/Definitions/astra-jetpack-pro/ability.json) |
| Ignition, landing and the on-screen readout | [C++ behavior](src/main.cpp) |
| Moving parts and timing | [Motion data](include/jetpack_design.hpp) and [the Boost animation](art/Astra%20Jetpack%20Pro.glb) |
| Ignition, rundown or the thermal warning | [Three original mono WAV cues](files/Gadgets/Definitions/astra-jetpack-pro/Audio) |
| Shape, UVs and finishes | [Blender source](art/make_jetpack.py) and [surface generator](art/finish.py) |

The [studio render](art/Astra-Pro.png) shows the original 33-part model. It has 11,576 triangles, eight materials and a 512 × 512 texture. The in-game attachment has 41 parts and 14,168 triangles including the two animated exhaust plumes. The game renderer and Blender use different lighting.

To recreate the editable Blender file, use Blender 4.5 in the `art` directory. Choose an empty output folder.

```sh
blender -b --factory-startup --offline-mode --disable-autoexec -t 1 --python-exit-code 1 -P make_jetpack.py -- output
```

Open `output/Astra Jetpack Pro.blend` in Blender. The script also writes a standalone GLB with the Boost clip. Keep the node names when replacing the model in Studio. Regenerate the attachment and the motion data together after changing the part hierarchy.

## Verification

The [GitHub workflow](../../../../.github/workflows/slyforge-astra.yml) builds the C++ guest, exercises both exhausts over 360 frames and compares the rebuilt package to the committed download. It also checks the project snapshot against the loose sources. When editing the sample, save the project in Studio to synchronize the two before refreshing the reference package.

The Windows Test World checks covered PAL with OpenGL and USA with Vulkan, including takeoff, overheat, cooldown, landing, a second ignition and all three sound triggers. They do not establish support on every physical device.

**Version 1.0.0 SHA-256** `b634f3da7d1c6bf03996a3d2e35ba42dc2dbeba5d15d08f99926de0b6513fd49`
