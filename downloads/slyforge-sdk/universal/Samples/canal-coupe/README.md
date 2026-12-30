# Canal Coupe

Open [Canal Coupe.slyn](Canal%20Coupe.slyn) for either Europe (PAL) or USA. In Test World, press **L3 + R3**, select **Canal Coupe** and press **Cross** to place it. Walk to the driver’s door and use the displayed action, normally **Triangle**. When the Taxi is also enabled, use Left and Right to switch cards. Only one car can be deployed at a time.

## Edit the car

Open [main.cpp](src/main.cpp) and look for `handling`. Change `turnSeconds` to adjust how quickly the wheels reach full lock. Build and repeat the same turn to compare. The `GarageProfile` section controls the card and `MotionProfile` controls door timing and camera framing.

[Vehicle settings](files/vehicles.json) define the drive limits, grip, seat and wheel mounts. The [body model](files/assets/models/vehicles/body.glb) includes the animated doors. Keep its mount names aligned with the settings. See [behavior.h](include/behavior.h) for input and output structures.

[All examples](../../README.md)
