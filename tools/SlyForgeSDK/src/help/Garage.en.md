# Add a vehicle to the garage

## Make your first card

1. Open **Project → Game samples → C++ mods → Canal Coupe** when bundled. Choose a new parent folder for an editable copy. If you already have the project, open its `.slyn`. The separate vehicle importer requires the supported original sample package.
2. Open `src/main.cpp` and find `GarageProfile`. Change only the label passed to `garage::car`, for example to **Harbor Racer**. Keep the existing registration and category. Before sharing a separate mod, assign it a unique mod ID to avoid replacing the original.
3. Press **Ctrl+Shift+B**. Check the build log, then press **F5** for a street test. **Test World** opens the practice floor. Start on foot, outside dialogue or cutscenes.
4. Hold **L3** and tap **R3**. On a PC these are the two stick-click actions in SafeHouse controls. With default bindings, hold **Tab** and click the **right mouse button**. Release both, then use the displayed confirm button to place the vehicle.

The project includes editable C++ in `src/main.cpp`, `include/behavior.h`, a manifest, vehicle settings and the model. Put additional C++ files directly in `src` and your .h or .hpp files in `include`. The build produces a single `binaries/main.wasm` inside the playable .sly3mod. Share the complete project folder with another author.

## Put several vehicles in one menu

Create each vehicle as a separate project. Use a unique ID and the same game edition. A second package with the same ID replaces the first. Matching category text groups the cards together. Categories are case sensitive. You can use names such as **City rides**.

1. In **Project → Mod library**, choose the Mods folder for your compatible runtime. Use **Review package** for each build in `dist`. Check the ID, region and permissions. Click **Install**, then **Grant and enable** for each package you trust.
2. Choose **Test enabled mods** to see them together. F5 tests the current project with its required dependencies. The runtime has eight active WASM slots in total, shared with other mods.
3. Use **L1 / R1** to change categories, **Left / Right** to browse the current category and **Up / Down** to choose an action. The left stick also navigates. **Cross** confirms and **Circle** backs out. Follow the keycaps for custom bindings.
4. One vehicle can be out at a time. The parked vehicle has a **P**. Selecting another takes you back to the parked vehicle. Check the highlighted action and confirm its return. Reopen the garage and place the next vehicle.

## Change the icon, paint or category in C++

Open `src/main.cpp` and find `GarageProfile`. Replace the line starting with `auto card` with this one. Keep the existing submission and return.

```cpp
auto card = garage::car(in.header, "Cars", "Harbor Racer",
                        0xffc954ff, 0x249dbaff);
```

The colours are trim and paint, in `0xRRGGBBAA` order. For another silhouette, replace that same line with the following.

```cpp
auto card = garage::icon(in.header, garage::Shape::Bike,
                         "Bikes", "Canal Sprint");
```

Available shapes are `Car`, `Ship`, `Bike`, `Plane`, `Helicopter` and `Rocket`. They change the menu art. The supplied vehicle controller still expects a four-wheel chassis. Other movement models need their own runtime support.

## Draw your own badge

For custom art replace the card declaration with this code. The centre is (0, 0). X runs from -36 to 36 and Y from -34 to 34, downwards. Paint up to 20 layers in order with 3 to 7 corners per convex polygon.

```cpp
GarageResult card{in.header, "Cars", "Harbor Racer", 0xffc954ff};
using P = IconPoint;
card.polygon(0xffc954ff, P{-30,0}, P{0,-26}, P{30,0}, P{0,26});
card.polygon(0x162546ff, P{-20,0}, P{0,-17}, P{20,0}, P{0,17});
```

The public header is `<sly/garage.h>`. The sample uses the `slyforge::behavior` namespace. Keep `ui.menu` in the behavior.2 vehicle permissions. At registration the sample checks `supportsGarage(in)` before requesting `DefineGarage`. The game asks once for `GarageProfile` and keeps a copy for drawing. Use plain text with no & or control characters. Allow 31 UTF-8 bytes for the category and 47 for the name. Older vehicles can still use a default badge.

## Control the actions

In **Game API**, search for `MenuLayout` or `GarageProfile`. The `Interaction` response allows the menu and door. In `MenuLayout` edit the title, prompt, door button and action labels. Return `Place` to offer placement, and `Remove` only while parked. No rows hides the entry. Your `Placement` handler chooses permitted positions and clearance. `MotionProfile` sets the camera adjustment and door timing. Rebuild, review the new package and restart to test changes to registration or assets.
