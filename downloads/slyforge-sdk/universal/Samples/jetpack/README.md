# Outback Survey Jetpack

Open [Survey Jetpack.slyn](Survey%20Jetpack.slyn). The same project and package support Europe (PAL) and USA.

**Test World** equips the jetpack on L1. Hold L1 to climb. Release the button to cool down and land to refill. In a normal game, open the gadget menu as Sly and assign an available button. Hold the assigned button during a jump to fly. You can unassign it in that menu.

## Edit the flight

- In [main.cpp](src/main.cpp), the `flight` settings control the restart temperature, refuelling, camera and exhaust. Change `refuelInAir` to `true`, rebuild, and watch the fuel meter as you release L1 before landing.
- In [ability.json](files/Gadgets/Definitions/outback-survey-jetpack/ability.json), adjust fuel capacity, lift and cooling. The same file holds the attachment transform, translated names and sound references.
- The [model](files/Gadgets/Definitions/outback-survey-jetpack/Models/attachment.glb) and [sounds](files/Gadgets/Definitions/outback-survey-jetpack/Audio) live beside the definition. The [local header](include/behavior.h) describes the interface between this code and the game.

The model is adapted from [Pixor’s Jetpack](https://pixor.art/library/scifi/sci-jetpack/), marked CC0 1.0 in the file. The flame mesh and morph animation were removed. The mod controls the trail.

[All examples](../../README.md)
