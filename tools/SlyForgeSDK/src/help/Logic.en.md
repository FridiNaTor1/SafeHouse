# Make a mod without code

Open **Start → No-code mod** or choose **Logic Studio** from the Project menu. The workspace starts empty. Easy and Advanced edit the same project. Switch at any time.

## Make a beacon respond to the player

1. Click **Try example**. The map shows a beacon and its trigger circle. The player starts at the centre of the grid.
2. Select the beacon and change its radius or message. Move it far enough that the circle misses the centre if you want to walk up to the beacon first.
3. Choose **3D** and drag a shape from the list onto the ground. Drag a model across the floor or use the X and Y handles. Drag Z to change height and R to rotate. **Snap** uses 25 cm and 15° steps. Hold Shift for finer moves. Esc cancels the gesture. Positions are in centimetres from the player’s starting point.
4. Open **Logic**. Follow the orange path from **Enter area** through **Show message** to **Rotate**. The message appears once per visit. Walk out of the circle and back in to trigger it again.
5. Use **Ctrl+S** to save an editable .slyn file. **F5** builds your mod and asks for temporary permissions. Try it in Test World and close the test to resume editing.

## Add your own action

Add a shape to an empty workspace or import a GLB of your own. Select a placement and choose **Show message** or **Rotate object**. Two placements can share a model. Each has its own position and rotation.

To trigger an action on demand, add **On L1 press** in **Logic**. Connect its orange output to the input of **Branch**. Add **In range** and choose its target object. Connect the purple result to **Condition**. Wire **True** and **False** to different actions. A blue connection supplies an object. Clear any direct target first if you want to use an object connection.

Click two matching ports or drag from one to the other. Click a wire to disconnect it. **Esc** cancels a connection or move. Use **Ctrl+Z** and **Ctrl+Y** to undo and redo. **F** shows the entire graph. **Ctrl+mouse wheel** zooms.

## Time a movement

1. Place a box near the starting point. Select its placement in **Easy** and choose **Lift and return**.
2. Set the radius, Z offset and duration. Motion accelerates and decelerates smoothly. A duration of 0 moves the object instantly.
3. Choose **Edit in Logic**. The graph raises the box, waits for one second and returns it. Select **Wait** to change the delay. **Return to start** restores this placement's original position and rotation.
4. Use **Move along X** or **Move along Y** for horizontal motion along the world axes. Enter a negative distance to reverse direction. **Leave area** can trigger a second sequence when you leave the radius.

The example keeps the area at the original position. Clear that checkbox to let the area move with the model. The next step starts when the current turn, motion or wait ends. Each event can queue one new activation. There is no automatic collision surface.

## Validate and share

**Validate** reports missing targets, disconnected nodes and invalid connections. You can save an unfinished project. Resolve any errors before F5 or export. Use up to 16 placements, 64 nodes and 128 connections. Each GLB can be up to 1 MiB and all models together up to 8 MiB. Messages accept up to 48 printable ASCII characters.

**Ctrl+E** creates one .sly3mod for PAL and USA. The receiving SafeHouse build must support WebAssembly mods and the requested features. Import through **Mods**, review permissions and enable it yourself. Keep the .slyn file separately to edit your graph later.

Placed objects are visual models. The circle checks distance. A model does not automatically drive, patrol or block a path. Use the level editor for existing world objects or start a custom C++ project for other gameplay.
