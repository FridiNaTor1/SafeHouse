# Game samples and controls

## Start with a working project

Choose **Project → Game samples → C++ mods**. Select an available sample such as Canal Coupe, Canal Taxi or Survey Jetpack. The editable copy retains the package ID and listed editions. A package with the same ID can be treated as an update. For a separate mod ID, use **Project → Mod examples** and the **Standalone · PAL + USA** source filter.


Open **Project → Game samples**. Choose **C++ objects** for an editable model and its own controller. Select **Create project** to make a new folder. Every sample has its own .slyn. If someone shares just that file, open it and choose a parent folder for a new copy. Keep all your changes together by saving in the SDK before sharing.

## Start with a model from the game

In **Project → Game samples**, choose **Pirate ships** (p_at_sea), **Dogfight planes** (h_dogfight), **RC** (c_ext) or the Outback truck under **Vehicles** (o_quarry). Choose **Edit game model** and save in a new folder. Model Builder opens the actual parts from your selected edition.

1. Click a part in the 3D view. Press **F** to focus it. Use **Material → Assign PNG** to replace its texture. **Reset part** restores the original shape and material, keeping your part name. Press **Ctrl+Z** to undo.
2. Use **Box** or **Wedge** to add your own part. Position it, give it a name and press **Ctrl+S**. To continue later, open the .slyn and click **Model Builder**.
3. Edit **src/main.cpp** for the controls. **include/source_vehicle.h** shows the source level, actor and possible starting positions. For boats and aircraft, edit **src/pilot.cpp** to change the route. Press **F5** and review the test permissions.
4. To play an exported .sly3mod on another PC, open **Mod library** in this preview, choose a Mods folder, select **Review package**, install and choose **Grant and enable**. Choose the matching PAL or USA edition, select the enabled vehicle and run its drive, water or flight test. The test runs that vehicle alone.

The package stores your edits and a reference to the original. The receiving PC needs the matching game installation. An older loader that ignores the link can display the SDK starter model. The editable .slyn and source folder stay with the author.

The test uses the mod's C++ controller and a rigid model at test scale. Built-in AI, animation and mission scripts stay in the original levels. A road test fits the visible model to the sample chassis and hides its driver during control. Use **Sea trial** for original sailing. The optional **With AI** trial adds game-controlled opponents.

The linked preview accepts 256 parts, 32,768 triangles and up to 128 textures (1,024 pixels per side, 2,097,152 total pixels). The packaged model including changes must fit in 1 MiB. A smaller PNG often helps. The standalone SDK model supports separate part animation through **src/object_control.cpp** and **include/model_parts.hpp**.

## Find a texture and change one part

Open **Assets → Textures**. The project explorer also has three entries under **Textures**.

- **Model** shows the images used by the selected model. Choose a model, search by part name and pick an image. If several parts share it, select a part next to **Edit part**. Imported GLBs without an editable draft open the material inspector.
- **Mod** shows the PNGs you imported into this project and your linked model replacements. Use **Import PNG** to add your artwork.
- **Game** searches the PNG library of your connected game edition. A linked model reads its own textures directly from local game data.

In Model Builder, choose **Material**, pick your PNG and click **Assign to part**. **Reset texture** restores only that part's original image. Save the model, then save the project. **F5** shows the assigned texture. An unused PNG stays in the project. The linked vehicle package includes the assigned changes and a reference to the original. The receiving PC needs the same game edition.

## Leave the wheel in a water test

Start a new ship project in this preview or open the updated sample. For the pirate ship, choose **Pirate ships → p_boat_hero (44092) → Edit game model**. **Tide Runner** is a separate starter boat.

1. Press **F5**. Hold **Cross** for forward motion or **Square** for reverse. Steer with the left stick. The rudder eases into a turn once you have speed. Release to coast.
2. Tap **L1** to leave the wheel. The route switches off. Walk with the left stick or direction buttons. Move left or right to a gold ring and tap **Cross** for a splash. The bar shows when you can use it again.
3. Tap **L1** anywhere on the deck to walk back and resume steering. Use your mapped controls as shown on screen. **Circle** pauses the test.

The sample's `src/main.cpp` uses `supportsDeck` and `DeckResult` in `<sly/object.h>`. Older controllers keep their original steering controls. A host without deck support receives the original `ObjectResult`. The two side stations demonstrate an effect. They do not simulate combat or damage.

## First flight

1. Choose **Harbor Rotor**. Open **Source code → main.cpp**. Change the sideways speed from *9.f* to *5.f*.
2. Select your game edition on Start. Press **F5** and review the test permissions. Hold Cross to accelerate. Square reverses. R2 climbs, L2 descends and L1 or R1 moves sideways. Circle pauses and resumes.
3. Tap **Triangle** to follow a route. Turn or touch the throttle to take over. Edit the points in **src/pilot.cpp** and test again. X is right and Z is forward in metres. Only aircraft use altitude.
4. **Cloud Courier** uses the same flight controls without sideways movement. **Tide Runner** uses the same route on flat water.

## From code to a moving part

Open **Model Builder** and select **actuator**. Edit the shape or the pivot and save. SlyForge refreshes **include/model_parts.hpp** with your model's node numbers. Leave that generated file intact. Use **src/object_control.cpp** for your own motion.

In **Quarry Hauler**, try reducing the bed tilt from 42 to 25 degrees. The controller reads the reverse action in **src/main.cpp**. It passes a value to the model through the function declared in **include/object_control.h**. Build with **Ctrl+Shift+B** and look in **dist** for the playable package.

## Roads and Lift Fan

For **Quarry Hauler** or **Switchback RC**, choose **Build → Test world**. Hold L3 and tap R3 on foot. The default keyboard mapping is Tab and right mouse. Select your vehicle with Cross, approach the door and press Triangle. Steer with the left stick, accelerate with Cross and reverse with Square. In **Lift Fan**, hold L1 to rise. Your SafeHouse bindings take priority.

## Other vehicle references

Choose your edition first. Other vehicle cards show a starter model. **View original** reads a static reference from the installed game where available. **Create variant** gives you the editable starter and **include/source_vehicle.h** with local record IDs and possible start positions in centimetres. The original game's models and AI stay in the installation.

For the original sailing trial, search for **44092** under Pirate ships and choose **Sea trial** or **With AI**. Steer with L2 and R2. Cross opens the map. This trial uses the original ship. Use **Tide Runner** to test your own boat code.

## Gadgets

Choose a gadget for the selected edition. **Create project** changes available price and power settings. **Create C++ observer** reads the original item through **gadget.read**. Check **include/item.hpp** for its ID and **src/main.cpp** for your reaction. Passive items report availability. An accepted action does not guarantee its effect completed.
