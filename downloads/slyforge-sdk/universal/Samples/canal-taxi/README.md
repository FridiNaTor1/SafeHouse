# Canal Taxi

Open [Canal Taxi.slyn](Canal%20Taxi.slyn) for either Europe (PAL) or USA. Press **L3 + R3**, select **Canal Taxi**, and press **Cross** to place it. Use the action at the driver’s door, normally **Triangle**. Hold Cross to accelerate. Square or Circle brakes, then reverses if held down.

To compare both vehicles in the same garage, enable the Coupe and Taxi in SafeHouse and enter free play. Use Left and Right to change cards. Return the current vehicle before placing another one.

## Edit the taxi

[Vehicle settings](files/vehicles.json) control speed, braking and steering. The [body model](files/assets/models/vehicles/body.glb) contains the gold materials and animated doors. In [main.cpp](src/main.cpp), change the category in `GarageProfile` to make the taxi appear on a separate tab. Use L1 and R1 to switch tabs. [behavior.h](include/behavior.h) contains the local interface declarations.

[All examples](../../README.md)
