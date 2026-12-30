# Models, characters and vehicles

SlyForge opens self-contained glTF 2.0 files (`.glb`). Inspect geometry, UVs and base color in the asset library, then place models in an editable project scene. The SDK stores the GLB and its placement in your `.slyn` project. To use a model in the game, bind it to a supported feature such as a static world replacement, a Jetpack accessory or a drivable vehicle.

## Start with Harbor Workshop

1. Choose **Start → Mod Examples → Harbor Workshop**. Save the project as `Harbor.slyn`.
2. Open **Worlds → Project scene** and select the harbor door. Move it along X, rotate it around the vertical Y axis or adjust its uniform scale. Use **Apply** in the inspector to confirm the new values. Use **Frame all** to bring the whole scene into view.
3. Choose **Assets → Models** and select **Project assets** as the source. Select a tile to inspect its geometry, dimensions, materials and available UVs. Choose **Add to scene** to place another instance.
4. Save with **Ctrl+S** and reopen the project to check the placements. To practice changing the door itself, open **Harbor Door Model** from the examples picker.

## Import a model from Blender

1. Open your own model in Blender. Adjust its shape in **Edit Mode**. For a textured model, unwrap the mesh and connect a PNG or JPEG through **Image Texture** to **Base Color** on **Principled BSDF**. Keep the image with your Blender project.
2. Select the model and its armature if it has one. Choose **File → Export → glTF 2.0**, **glTF Binary (.glb)** and **Selected Objects**. Keep the glTF output **+Y Up**. Check the scale in meters and embed the PNG or JPEG. Keep the `.blend` file for editing the mesh, rig or materials later. [Blender manual for glTF](https://docs.blender.org/manual/en/latest/addons/scene_gltf2.html)
3. In the SDK, choose **Tools → Import GLB…**. A successful import copies the original GLB to `assets/models/` in the project and places it at the origin. Open **Material and UV** in the asset library to inspect the base color. Use **Unlit** to view it without preview lighting and **Wireframe** to check the triangulation.
4. Give each approved revision a clear file name. If you change the shape or UVs in Blender, export again and import that version as a new asset. Copy the values from the previous scene instance to keep its placement.

The GLB preview reads the active glTF scene and applies local node transforms. Embed buffers and images in the GLB for project import. The GLB file limit is 128 MiB. [glTF 2.0 specification](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html)

## Edit a project model

Select the object in **Project Scene** and choose **Edit model…** above the 3D view. In Model Builder, choose **Vertex** to drag a corner, **Move** to drag a part, or **Rotate** to turn it around its pivot. Use **Pivot** to drag the yellow pivot itself. In **Scale**, choose one local axis or **XYZ** and drag horizontally on the part. Set an exact size with **Dimensions (m)** in the Inspector. Use **Escape** to cancel a drag and **Ctrl+Z** to undo.

## Build a drivable car

1. Choose **New project → Custom drivable vehicle**. Open **Edit model** from the project overview. The Canal Coupe has an open interior, independently editable body parts and a single playable driver seat. [Canal Coupe sample](../samples/canal-coupe/README.md)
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

## Paint or reposition a texture on a model

Choose **Assets → Models** and select a model. Expand **Material and UV**, then choose the material you want to edit. Turn on **UV overlay** to see how its triangles sit on the image.

Right-click the UV preview and choose **Edit UVs…**. Drag the mapping or adjust its position, scale and rotation numerically. **Apply UVs** saves the adjusted mapping for that material in your project model. Select **Replace PNG…** to use an edited texture. If an extracted OBJ shows a solid color, check the atlas in **Textures** then right-click the model and choose **Make editable model copy**. Use **Replace PNG…** on the copy. The OBJ preview can show the UVs even when its source contains no material assignment.

## Skeletons and characters

Keep the armature, skin weights and animation clips with your mesh in Blender. Give clips and joints stable names. When editing an already rigged model, retain its existing joint hierarchy and rest pose. Check the revised mesh in Blender while playing a clip to confirm that it still deforms as intended.

1. Choose **Assets → Characters** with PAL or USA connected. The list reads original character records from your game data. Select a character to load its available 3D preview. A compatible runtime can prepare an original pose on first use for a supported source record. The source entry identifies its world, group, class and OID. Use **Project assets** for your own rigged GLB with clips.
2. Right-click the model and choose **Open animation editor**. On the local PAL Sly model, **Run · low input** (`ASEG307`) and **Run · high input** (`ASEG308`) are the original run cycles. Play, pause or loop the clip. Drag the time slider to inspect a pose. Turn on **Skeleton** to see the moving joints. Select a joint in the inspector to see its keyframe times on the timeline.
3. Choose a joint with **Position keys**, then select an existing key. The preview jumps to its exact time. Edit the local X, Y or Z position and click **Apply key**. Play the edited clip to check the deformation. **Restore original** resets that key to the values from the original clip.
4. Switch to **Bind pose** to edit a joint's rest position. Use **Apply joint position** to save the edit. In supported GLB animation channels, you can edit translation, rotation and scale keys. Save the project as `.slyn` or use **Export model as GLB…** to open the model and its edited clip in another editor.

Use **Test Sly in game** to open the original training level with the controls from the connected SafeHouse installation. Sly 3 mixes the two run cycles according to movement input. The animation editor shows one clip at a time.

The preview supports glTF translation, rotation and scale channels with `LINEAR` or `STEP` interpolation. Available poses, costumes and clips depend on the character and edition. The vehicle tool packages rigid door clips. Arbitrary custom character clips require additional game integration.

If you maintain a compatible PAL catalog in `%LOCALAPPDATA%/SlyModTools/PAL Catalog`, the character list can also use its prepared rigged models and clips. The models and clips shown depend on the exports in that catalog.

## Ships, cannons and props

Build a custom boat as a project asset. In Blender, make the hull, deck, mast and two cannons separate mesh parts. Put the hull origin at your intended placement height. To move a cannon independently, put its origin at the pivot and also export it as a separate GLB. Import the hull and cannons separately to adjust their placements independently in the SDK. Use the door from Harbor Workshop or another scene object to check their proportions.

**Start → Mod Examples → The Swift Galleon** is a working starting point for editing an original PAL ship. The example uses its existing controls and cannons. To explore other original ships, open a pirate world under **Project Explorer → Worlds → Levels**, such as `p_ext` or `p_at_sea`. In **Objects**, filter by name, group or class. The index identifies a ship by world code, group and object ID. Use the level editor for supported placement and ship settings.

In the SafeHouse source, `Sly3-Release/game/ship3.h` identifies sailing ships as class `0x58`. `Sly3-Release/game/ship3.cpp` also handles deck cannons, their muzzles, steering and battles. Rowboats use a separate class `0x53` in `Sly3-Release/game/rowboat3.h`. For a GLB from your project to sail, the runtime needs to connect its model to the relevant game class, object references, collision and behavior. Name visual parts clearly so you can verify those bindings later.

## Check what you export

**Build → Validate project** checks Lua and JSON syntax and verifies that the scene's GLBs are in the archive. Use **Share project** when sharing editable scene assets and placements. **Export mod** packages the model when it is bound to a supported game feature. Use **Textures → Export texture pack…** for replacement textures that a compatible SafeHouse Sly 3 build can load. [Project files and exports](SDK.md#project-files-and-exports), [Materials and texture packs](Shaders.md)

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
| The GLB reports an external buffer or image | Export as **glTF Binary (.glb)**. Embed PNG or JPEG images and keep the file under 128 MiB. |
| **No UV coordinates** or a flat color | Check the UV layout, selected UV set and **Base Color** connection in Blender. Separate library images affect a GLB after you bind them to its material. |
| The character stands still | Select an available clip or check that the source GLB includes a compatible animation channel. |
| The demo asset cannot behave like an original ship | Compare the model and object class in the world index. The runtime must connect the visual model to sailing, collision and cannon behavior. |

## Place a local PAL mesh

If you have local PAL mesh exports, choose the source in **Assets → Models**. Search by model name or world code, such as `v_door_apt` from `v_ext`. **Add to scene** writes a GLB copy into the project with the scene’s orientation and scale. The source OBJ stays in the exports directory. This source supplies static geometry and any available UVs. Original textures, animated rigs and replacement in the game world need separate assets or SafeHouse support.
