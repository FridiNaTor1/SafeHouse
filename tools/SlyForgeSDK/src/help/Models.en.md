# Models, characters and vehicles

The native Windows Sly SDK opens self-contained glTF 2.0 files (`.glb`). Inspect geometry, UVs and base color in the asset library, then place models in an editable project scene. The SDK stores the GLB and its placement in your `.slyn` project. A new playable character, vehicle or object in Sly 3 requires a separate integration with the SafeHouse runtime.

## Start with the Harbor demo

1. Choose **File → New project…** and select **Practice scene**. Save the project as `Harbor.slyn`.
2. Under **Worlds → Project scene**, select **Wooden crate**. Move the crate along X, rotate it around the vertical Y axis or adjust its uniform scale. Use **Apply** in the inspector to confirm the new values. Use **Frame all** to bring the whole scene back into view.
3. Choose **Assets → GLB models** and select **Project assets** as the source. Select a tile to inspect the model, dimensions, materials and UVs when available. Choose **Add to scene** to place a second **wooden-barrel**, for example.
4. Save with **Ctrl+S** and reopen the project to check the placements. The demo has seven placements from six original sample models in the design kit. The kit includes separate PNG files. Its bundled GLBs use simple material colors and contain no UVs or armatures.

## Import a model from Blender

1. Open your own model in Blender or start with `docs/SlyForge-Design-Kit/assets/models/hanging-banner.glb` from the SDK source tree. Adjust its shape in **Edit Mode**. For a textured model, unwrap the mesh and connect a PNG or JPEG through **Image Texture** to **Base Color** on **Principled BSDF**. The design kit includes `purple-fabric-albedo.png` for this exercise. Keep the image with your Blender project.
2. Select the model and its armature if it has one. Choose **File → Export → glTF 2.0**, **glTF Binary (.glb)** and **Selected Objects**. Keep the glTF output **+Y Up**. Check the scale in meters and embed the PNG or JPEG. Keep the `.blend` file for editing the mesh, rig or materials later. [Blender manual for glTF](https://docs.blender.org/manual/en/latest/addons/scene_gltf2.html)
3. In the SDK, choose **Tools → Import GLB…**. A successful import copies the original GLB to `assets/models/` in the project and places it at the origin. Open **Material and UV** in the asset library to inspect the base color. Use **Unlit** to view it without preview lighting and **Wireframe** to check the triangulation.
4. Give each approved revision a clear file name. If you change the shape or UVs in Blender, export again and import that version as a new asset. Copy the values from the previous scene instance to keep its placement.

The GLB preview reads the active glTF scene and applies local node transforms. Buffers and images must be embedded in the GLB for project import. The GLB file limit is 128 MB. [Native GLB reader](../../native/SlySdk.Native/GltfModels.cs) · [glTF 2.0 specification](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html)

## Replace a static game model

1. On **Welcome**, connect a SafeHouse installation with a runtime that supports Sly 3 model import. Open a level in **Worlds → Game worlds** and choose **Objects**.
2. Select a compatible **ALO** object. In PAL, search `v_ext` for OID `137905` and choose the `v_door_apt` source. A shared source replacement applies to every instance in that world.
3. Choose **Import GLB…** under **Replace static model**, or select a project model and choose **Assign project model**. Use a self-contained GLB with up to 32 MiB and 32,768 triangles, without skins, animation clips or morph targets. The replacement uses a compatible existing material and keeps the original collision.
4. Save as `.slyn`. Use **Playtest (F5)** or **Export world mod…**. SafeHouse writes the new geometry into a separate world part inside the `.sly3mod`. Choose **Remove replacement** to remove the assignment from the project. Its imported GLB remains available.

## Skeletons and characters

Keep the armature, skin weights and animation clips with your mesh in Blender. Give clips and joints stable names. When editing an already rigged model, retain its existing joint hierarchy and rest pose. Check the revised mesh in Blender while playing a clip to confirm that it still deforms as intended.

1. Choose **Assets → Characters** with PAL or USA connected. The list reads original character records from the installed worlds. A local 3D export gets a model preview. A source record shows its world, group, class and OID. For example, open **Sly Cooper** on PAL when his local export is available. Use **Project assets** for your own rigged GLB with clips.
2. Select a clip below the viewport, such as `PAL_Sly_ASEG307` or `PAL_Sly_ASEG308`. Play, pause or loop the clip. Drag the time slider to inspect a pose. Turn on **Skeleton** to see the moving joints. Select a joint in the inspector to see its keyframe times on the timeline.
3. Choose a joint with **Position keys**, then select an existing key. The preview jumps to its exact time. Edit the local X, Y or Z position and click **Apply key**. Play the edited clip to check the deformation. **Restore original** resets that key to the values from the original clip.
4. Switch to **Bind pose** to edit a joint's rest position. Use **Apply joint position** to save the edit. Save the project as `.slyn` or use **Export model as GLB…** to open the model with its edited clip in Blender. Edit rotation, scale and timing keys in Blender.

The preview supports glTF translation, rotation and scale channels with `LINEAR` or `STEP` interpolation. Custom animations in-game require integration with the Sly 3 runtime.

The SDK reads the local PAL catalog in `%LOCALAPPDATA%/SlyModTools/PAL Catalog`. `Build-LocalPalCatalog.ps1` uses your local SafeHouse and Sly3Recomp sources, PAL data, MSVC and the local Python texture decoders. The character models and clips shown depend on the exports in your catalog. [Build the local PAL catalog](../../tools/Build-LocalPalCatalog.ps1)

## Ships, cannons and props

Build your first custom boat as a project asset. In Blender, make the hull, deck, mast and two cannons separate mesh parts. Put the hull origin at your intended placement height. To move a cannon independently, put its origin at the pivot and also export it as a separate GLB. Import the hull and cannons separately to adjust their placements independently in the SDK. Place them beside the Harbor demo crate to check their proportions.

For comparison, connect a SafeHouse Sly 3 installation and open **Worlds → Game worlds**. Look for the pirate worlds `p_ext`, `p_at_sea`, `p_dive` and `p_island_map` if your installation includes them. Open **Objects** and filter by the name, group or class the installation displays. Record the world code, group and object ID for an existing ship. The world index in the SDK is read-only.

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
| The character stands still | Check the clip in Blender. The native SDK previews the existing static geometry. |
| The demo asset cannot behave like an original ship | Compare the model and object class in the world index. The runtime must connect the visual model to sailing, collision and cannon behavior. |

## Place a local PAL mesh

Choose **Assets → Meshes → Local PAL mesh exports**. Search by model name or world code, such as `v_door_apt` from `v_ext`. **Add to scene** writes a GLB copy into the project with the scene’s orientation and scale. The source OBJ stays in the exports directory. This source supplies static geometry and any available UVs. Original textures, animated rigs and replacement in the game world require separate assets or SafeHouse support.
