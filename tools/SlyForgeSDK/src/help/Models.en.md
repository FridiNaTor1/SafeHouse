# Models, characters and vehicles

SlyForge Studio on Windows opens self-contained glTF 2.0 files (`.glb`). Inspect geometry, UVs and base color in the asset library, then place models in an editable project scene. The SDK stores the GLB and its placement in your `.slyn` project. A new playable character, vehicle or object in Sly 3 requires a separate integration with the SafeHouse runtime.

## Build a box and check its size

1. Open **Model Builder** from this guide. A new model starts empty. Add a box and select it. Set the dimensions in metres in the inspector.
2. Frame the model. Rotate the view to check all sides. Adjust one dimension and use **Ctrl+Z** to check that you can restore it.
3. Save your model to a project, save the project and reopen it. Check the dimensions again. This proves that the project retained your edit.

**For a game test** — Open a supported vehicle or object sample and edit its linked model. An unrelated GLB in the project scene has no gameplay binding. [Choose a sample and test its controls](./GameSamples.en.md).

## Edit a pose, animation or material

Open **Animation Studio** and choose a source. Use a project GLB, or choose a character or object from linked game data. For key editing, pick a model with a skeleton and a clip. Check the filename and clip before editing. A static model can be inspected without an animation track.

1. Copy a clip to keep the original. Pick a joint in the viewport or search the list on the left. Right-drag to orbit and scroll to zoom.
2. Select a time on the timeline. Choose local position, rotation or scale. Adjust the three axes and choose **Update key**. Drag a diamond to retime it. Play and loop to inspect intermediate poses.
3. Use the material controls to change the base color. Use undo if a change affects a shared material. Export a separate GLB or store the model in the project, then save the project.

A standalone GLB needs its own playback logic. To replace a game animation, start with the source in your game data.

## Replace an existing animation

1. Open **Animation Studio → Game characters → All animations…**. Search by character, level or ASEG number. Check the game edition, level and outfit. Use **Other objects** for standalone objects. Some source records are view-only.
2. Open a bound clip and pause at the time you want to change. Drag a joint in the viewport. **Free** moves parallel to the screen. **X**, **Y** and **Z** constrain the move to one axis. Use **Rotate · R** to keep the bone length. For example, drag the elbow to rotate the shoulder. The forearm and hand follow. Only the shoulder receives a rotation key. This requires two directly connected joints. Press **R** again to return to Free. **Auto key** records the change when you release. With Auto key off, preview the pose and press **I** to set the key.
3. **Range** starts at **1 key**. Try **±200 ms** to ease the motion. The change peaks at the yellow line and fades to zero on either side. This works on linear tracks. **Ctrl+Z** undoes the entire gesture. Loop the clip and check the transitions into and out of the edited pose.
4. **Ctrl+S** saves a resumable `.slyn` project. Reopen it with the same game data. **Ctrl+Shift+S** creates a new project copy in this editor.
5. **Ctrl+E** exports the current clip as a `.sly3mod`. **Ctrl+Shift+E** bundles 2 to 64 clips from the same character. Check the supported editions and required Motion Overlay version. Open the file under **Mods** in SafeHouse, review its contents and decide whether to enable it. Play the situation that triggers the original animation.

Keep the duration, joint hierarchy and character binding intact. The editor explains why export is unavailable if any of these checks fail. Each clip allows up to 512 changed tracks and 16,384 keys. Disable the package to restore the original motion.

## Start with the Harbor demo

1. Choose **Project → Mod examples → Harbor Workshop**. Save your copy as `Harbor.slyn`.
2. Open **Project scene**, select the harbor door and change its X position. Choose **Apply** in the Inspector to move this instance.
3. Choose **Edit model…** to change the shape of the door. Save the model into the project. Every instance using this model will reflect your edit.
4. Save with **Ctrl+S** and reopen the project to check the shape and placement. To replace a door in Venice, use the **Harbor Post Door** example instead.

## Import a model from Blender

1. Open your own model in Blender or start with `docs/SlyForge-Design-Kit/assets/models/hanging-banner.glb` from the SDK source tree. Adjust its shape in **Edit Mode**. For a textured model, unwrap the mesh and connect a PNG or JPEG through **Image Texture** to **Base Color** on **Principled BSDF**. The design kit includes `purple-fabric-albedo.png` for this exercise. Keep the image with your Blender project.
2. Select the model and its armature if it has one. Choose **File → Export → glTF 2.0**, **glTF Binary (.glb)** and **Selected Objects**. Keep the glTF output **+Y Up**. Check the scale in meters and embed the PNG or JPEG. Keep the `.blend` file for editing the mesh, rig or materials later. [Blender manual for glTF](https://docs.blender.org/manual/en/latest/addons/scene_gltf2.html)
3. In the SDK, choose **Tools → Models and materials → Import GLB…**. A successful import copies the original GLB to `assets/models/` in the project and places it at the origin. Open **Material and UV** in the asset library to inspect the base color. Use **Unlit** to view it without preview lighting and **Wireframe** to check the triangulation.
4. Give each approved revision a clear file name. If you change the shape or UVs in Blender, export again and import that version as a new asset. Copy the values from the previous scene instance to keep its placement.

The GLB preview reads the active glTF scene and applies local node transforms. Buffers and images must be embedded in the GLB for project import. The GLB file limit is 128 MB. [Native GLB reader](../../native/SlySdk.Native/GltfModels.cs) · [glTF 2.0 specification](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html)

## Edit a project model

Select a Model Builder object in **Project scene** and choose **Edit model…**. For the Canal Coupe, type `steering_column` in **Find part** and click **Focus**. **Isolate** hides other parts while editing. **Frame all** brings them back. Hold the right mouse button and drag to orbit. Use the wheel to zoom.

- **Move (W)** drags the part. Grab a colored arrow for a single axis. **Rotate (E)** uses the colored rings. **Scale (R)** uses square handles along the part's local axes. Drag the center for proportional scaling. For exact measurements use **Dimensions (m)** in the Inspector.
- **Pivot (P)** moves the gold center independently. Right-click a surface and choose **Place pivot here**, or select a vertex first and use **Place at vertex**. Try rotating the part to check the pivot.
- **Vertex (V)** moves one corner. Right-click a surface to add a point or split the nearest triangle edge. **Face (B)** highlights the entire face. Drag a flat face along its normal to extrude it. For a face pointing straight at you, drag up to pull it outward. Use the Inspector for an exact distance or an inset percentage. Mirroring and flipping normals affect the whole part.
- **Mount points** lets you drag the selected mount with the arrows. **Select (Q)** returns to picking parts. **F** frames the current part and **I** toggles isolation.
- Hold **Shift** for fine movements. **Ctrl** temporarily toggles snapping. Choose the grid distance next to **Snap**. Rotation snaps in 15° steps and scale in 10% steps. Use **Esc** during a drag to cancel, **Ctrl+Z** to undo and **Ctrl+Y** to redo. **Ctrl+D** duplicates a part and **Delete** removes it.

Use **Save to project** to keep the editable part data and GLB together. Save the project after returning to the main window. An imported GLB without its Model Builder source can still be placed in the scene. Keep the original creation file for mesh editing.

## Build a drivable car

1. Choose **Ctrl+N → All templates → Vehicles → Custom drivable vehicle**. Open **Edit model** from the project overview. The Canal Coupe has an open interior with two seats and independent body parts. To start a C++ project without a vehicle, choose **Project → New C++ mod** or **Ctrl+N → C++ mod**.
2. For your own model, use `chassis`, `wheel_front_left`, `wheel_front_right`, `wheel_rear_left`, and `wheel_rear_right`. Place each wheel around its axle and choose **Keep parts and pivots**. Right-click the GLB in **Assets** and choose **Use as drivable vehicle**. SafeHouse uses the GLB dimensions in metres for the body collider, wheelbase and model scale.
3. Under **Mount points**, create a seat named `driver_seat` and an interaction point `driver_entry` beside the driver's door. Link the driver's door to `left_door_hinge` in **Door animation**. Place the optional `driver_handle` on the door handle. Add `driver_left_grip` and `driver_right_grip` as interaction points where Sly’s left and right hands meet the steering wheel. Name the lamp mounts `headlight_left` and `headlight_right` with local +Z forward. Open **Vehicle settings** to adjust handling, the follow camera, headlights, sinking and damage.
4. Open **Test World**. While freely controlling a character, the default **L3 + R3** opens the vehicle menu. Confirm with **Cross**. The prompt beside the driver's door or while seated shows the mapped input and the action in the game language. **F5** can also launch your project in a playable stock level.
5. Use **Ctrl+S** for the editable project and **Export mod** for the package SafeHouse runs. The package includes the GLB, mount points, door clips and runtime settings. The driver uses compatible game clips to sit and exit.

## Replace a static game model

1. On **Welcome**, connect a SafeHouse installation with a runtime that supports Sly 3 model import. Open a level in **Project Explorer → Worlds → Levels** and choose **Objects**.
2. Select a compatible **ALO** object. In PAL, search `v_ext` for OID `137905` and choose the `v_door_apt` source. A shared source replacement applies to every instance in that world.
3. Choose **Import GLB…** under **Replace static model**, or select a project model and choose **Assign project model**. Use a self-contained GLB with up to 32 MiB and 32,768 triangles, without skins, animation clips or morph targets. The replacement uses a compatible existing material and keeps the original collision.
4. Save as `.slyn`. Use **Playtest (F5)** or **Export world mod…**. SafeHouse writes the new geometry into a separate world part inside the `.sly3mod`. Choose **Remove replacement** to remove the assignment from the project. Its imported GLB remains available.

### Edit a model from the 3D editor

Right-click an original static object in the level hierarchy and choose **Edit static model in SlyForge**. The SDK opens a project GLB with the object's original geometry and texture. Edit its UVs or work on the copy, then choose **Apply geometry to level** from the model's context menu. The 3D view reloads the same object with the adjusted geometry.

This route is available for supported static objects that use one game shader. The game keeps the original collision and material when it imports the edited geometry. Press **Ctrl+S** and use **Export mod** to include the level changes in the package.

## Find and adjust textures

Open **Assets → Textures**. Choose **Model** to see images used by each part, **Mod** for your own PNGs or **Game** to browse the installed texture library. Search **Model** by part name. If several parts use the same image, choose one beside the preview.

1. Open **Mod**. Select your own texture or use **Import PNG**.
2. Choose **Colors and alpha**. Adjust red, green, blue, opacity, brightness or contrast. Inspect each channel or compare with the original.
3. Save under a new name. The editor creates a separate 8-bit RGBA PNG in your project and keeps the original and its mappings. Undo and redo are available until you close the dialog.
4. Choose **Use on model**, select the part and click **Assign to part** under **Material**. Save the model and project. A new copy in the library only affects the model after you assign it.

## Paint or reposition a texture on a model

Choose **Assets → Models** and select a model. Expand **Material and UV**, then choose the material you want to edit. Turn on **UV overlay** to see how its triangles sit on the image.

Right-click the UV preview and choose **Edit UVs…**. Drag the mapping or adjust its position, scale and rotation numerically. **Apply UVs** saves the adjusted mapping for that material in your project model. Select **Replace PNG…** to use an edited texture. If an extracted OBJ shows a solid color, check the atlas in **Textures** then right-click the model and choose **Make editable model copy**. Use **Replace PNG…** on the copy. The OBJ preview can show the UVs even when its source contains no material assignment.

## Skeletons and characters

Keep the armature, skin weights and animation clips with your mesh in Blender. Give clips and joints stable names. When editing an already rigged model, retain its existing joint hierarchy and rest pose. Check the revised mesh in Blender while playing a clip to confirm that it still deforms as intended.

1. Choose **Assets → Characters** with PAL or USA connected. The list reads original character records from the installed worlds. A local 3D export gets a model preview. A source record shows its world, group, class and OID. For example, open **Sly Cooper** on PAL when his local export is available. Use **Project assets** for your own rigged GLB with clips.
2. Right-click the model and choose **Open animation editor**. On the local PAL Sly model, **Run · low input** (`ASEG307`) and **Run · high input** (`ASEG308`) are the original run cycles. Play, pause or loop the clip. Drag the time slider to inspect a pose. Turn on **Skeleton** to see the moving joints. Select a joint in the inspector to see its keyframe times on the timeline.
3. Choose a joint with **Position keys**, then select an existing key. The preview jumps to its exact time. Edit the local X, Y or Z position and click **Apply key**. Play the edited clip to check the deformation. **Restore original** resets that key to the values from the original clip.
4. Switch to **Bind pose** to edit a joint's rest position. Use **Apply joint position** to save the edit. In supported GLB animation channels, you can edit translation, rotation and scale keys. Save the project as `.slyn` or use **Export model as GLB…** to open the model and its edited clip in another editor.

### Test your edited skeleton in game

1. In a classic project, select your project GLB, turn on **Skeleton** and choose **Bind pose**. Select a weighted joint, change its position and press **Apply joint position**. Editing a game asset makes a project copy.
2. Keep the model selected. **Pose in Test World** puts it on the test floor. **Test pose (F5)** starts on the street in Venice by default. Turn off **Build → Free roam in Venice (F5)** for a normal level start. Both use a temporary copy. Turn off **Skeleton** to test the regular project again.
3. Choose **Link pose to mod…**, leave **Fixed GLB pose** checked, then **Apply to project**. Save the project. Its next export includes the linked model. To unlink it, open **Playable model** and choose **Use original**.

For a GLB with animation clips, scrub to the frame you want. The test pauses the clip and captures that frame. **Link frame as pose…** creates a separate project model. Your animated source keeps its keys.

This replaces the player's appearance in a compatible runtime. You keep the original controls, collision and HUD. The fixed pose uses the GLB joint hierarchy. It stays still when you move. An unweighted control with no weighted descendants may produce no visible change. To use the player's original animations instead, choose a matching Sly rig and clear **Fixed GLB pose**. Keep this classic project workflow separate from C++ WASM projects.

Use **Test Sly in game** to open the original training level with the controls from the connected SafeHouse installation. Sly 3 mixes the two run cycles according to movement input. The animation editor shows one clip at a time.

The preview supports glTF translation, rotation and scale channels with `LINEAR` or `STEP` interpolation. Custom animations in-game require integration with the Sly 3 runtime.

The SDK reads the local PAL catalog in `%LOCALAPPDATA%/SlyModTools/PAL Catalog`. `Build-LocalPalCatalog.ps1` uses your local SafeHouse and Sly3Recomp sources, PAL data, MSVC and the local Python texture decoders. The character models and clips shown depend on the exports in your catalog. [Build the local PAL catalog](../../tools/Build-LocalPalCatalog.ps1)

## Ships, cannons and props

Build your first custom boat as a project asset. In Blender, make the hull, deck, mast and two cannons separate mesh parts. Put the hull origin at your intended placement height. To move a cannon independently, put its origin at the pivot and also export it as a separate GLB. Import the hull and cannons separately to adjust their placements independently in the SDK. Place them beside the Harbor demo crate to check their proportions.

For comparison, connect a SafeHouse Sly 3 installation and open **Project Explorer → Worlds → Levels**. Look for the pirate worlds `p_ext`, `p_at_sea`, `p_dive` and `p_island_map` if your installation includes them. Open **Objects** and filter by the name, group or class the installation displays. Record the world code, group and object ID for an existing ship. The world index in the SDK is read-only.

In the SafeHouse source, `Sly3-Release/game/ship3.h` identifies sailing ships as class `0x58`. `Sly3-Release/game/ship3.cpp` also handles deck cannons, their muzzles, steering and battles. Rowboats use a separate class `0x53` in `Sly3-Release/game/rowboat3.h`. For a GLB from your project to sail, the runtime needs to connect its model to the relevant game class, object references, collision and behavior. Name visual parts clearly so you can verify those bindings later.

## Check what you export

**Build → Validate project** checks Lua and JSON syntax and verifies that the scene's GLBs are in the archive. **Export SDK project package** shares the result as a ZIP with SDK sources and placements. Use **Textures → Export texture pack…** for replacement textures that a compatible SafeHouse Sly 3 build can load. [Mod package format](../../docs/package-format.md) · [Materials and texture packs](./Shaders.en.md)

This PowerShell example reads the placements in `Harbor.slyn`. Change the path to the folder where you saved the project.

```powershell
Add-Type -AssemblyName System.IO.Compression.FileSystem
$project = (Resolve-Path -LiteralPath '.\Harbor.slyn').Path
$archive = [IO.Compression.ZipFile]::OpenRead($project)
try {
    $reader = [IO.StreamReader]::new($archive.GetEntry('data/NativeScene.json').Open())
    try { $scene = $reader.ReadToEnd() | ConvertFrom-Json }
    finally { $reader.Dispose() }
    $scene | Select-Object Name, Asset, @{Name='Scale'; Expression={$_.Place.Scale}}
}
finally { $archive.Dispose() }
```

### Troubleshooting

| Symptom | Check |
|---|---|
| The scene is empty after import | Choose **Frame all**. Check that the Blender export includes the intended meshes in the active scene and exports triangle geometry. |
| The GLB reports an external buffer or image | Export as **glTF Binary (.glb)**. Embed PNG or JPEG images and keep the file under 128 MB. |
| **No UV coordinates** or a flat color | Check the UV layout, selected UV set and **Base Color** connection in Blender. Separate library images affect a GLB after you bind them to its material. |
| The character stands still | Select an available clip or check that the source GLB includes a compatible animation channel. |
| The demo asset cannot behave like an original ship | Compare the model and object class in the world index. The runtime must connect the visual model to sailing, collision and cannon behavior. |

## Place a local PAL mesh

Choose **Assets → Meshes → Local PAL mesh exports**. Search by model name or world code, such as `v_door_apt` from `v_ext`. **Add to scene** writes a GLB copy into the project with the scene’s orientation and scale. The source OBJ stays in the exports directory. This source supplies static geometry and any available UVs. Original textures, animated rigs and replacement in the game world require separate assets or SafeHouse support.
