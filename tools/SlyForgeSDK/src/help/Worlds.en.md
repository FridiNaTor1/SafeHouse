# Worlds and native map patches

## From inventory to scene

1. Press **N** to open or close the inventory. Drag the divider above it to resize the dock. Double-click to restore its default height.
2. Choose a category on the left. **Original** shows assets in the loaded level. **Custom** shows your copies and prefabs. Search by name or number. Hover over a tile for a larger preview. Choose **Small**, **Medium** or **Large** beside the grid button. On narrower screens use the magnifier or **?**.
3. Click an object to inspect its source. Drag it onto a surface to place a copy. Click a texture or material to find a model that uses it. A template can appear in the inventory before it is placed in the world.
4. Use **Q** to select, **W** to move, **E** to rotate, **R** to scale and **F** to frame your selection. Hold the right mouse button and use **WASD** to fly. Press **F11** to expand the editor.
5. Choose a path in the tree or inventory. Follow the arrows from the green start point. Choose **Edit points** in the inspector and drag a point. Press **Ctrl+Z** to undo.

### Find one instance

Search the scene tree by name or number. In Venice, try **9143** and expand the matching shape. Use the parent name and ordinal to identify the instance you want. Hover over the row for details. Browse large groups in sets of eight.

Shapes mark volumes. Paths have editable points. Both can have a category icon without a 3D model. The inventory depends on the loaded level.

## Preview water, sky and fog

Open **Water**, pick a surface, then choose **Use this surface**. Choose **New patch** for a standalone effect. One rectangular patch per level supports colour, waves, reflection and foam. Use the separate physical current controls for existing water. A new visual surface adds no collision or buoyancy.

Use **Sky** for clouds, the moon and moonlight. **Sky from another level** lists previously applied skies in this project and edition. The target level keeps its own water and fog. Use **Fog** to set density, opacity and height.

Choose **Apply** and save with **Ctrl+S**. These visual settings work in the 3D editor and in the matching Studio runtime through **F5**. The regular .sly3mod world patch does not include them.

## Try the flat Test World

Press **N** and use **Tab** for categories. Search with **Ctrl+F**, select with the arrow keys and press **Enter**. Use the mouse and **WASD** to fly, **Q/E** to descend or ascend, and **R** to turn the item. Click to place it. **Ctrl+Z** removes the last placement. Press **F** to switch between building and playing. Placements last for this test session.

Choose **Project → Game samples → C++ mods → NPC Arena** to edit a companion and a boss. The project includes the models, source code and both npc.h and boss.h.

## Guards, collision and interactions

Choose **Tools → Edit level objects**. Open a level in 3D and filter by category, name or object ID. Double-click to frame the selection. Changes go to your working copy. Review the selected object's type and whether the record is shared before editing.

- For a supported guard, change health or hostility and move it by an offset in centimetres. Undo and redo work in the 3D editor.
- Collision can be toggled on independent props with a single supported shape. A visible mesh alone does not establish that it has editable collision.
- For a shared interaction, duplicate it first. Link the independent copy to an existing task and pick the new state. Changing task state can affect mission progression.

Save and reopen the project. Check the Problems panel, including any warnings already present before your edit. A group added to a level can require `Groups.bin`. The C++ level packager accepts supported `Objects.bin` patches only. Keep other edits in a world project.

## Edit a level in the 3D editor

1. On **Start → Game data**, choose the folder containing `extraction_manifest.json`. You can copy a complete PAL or USA extraction from another PC. SlyForge loads its bundled editor library and reads the game folder directly.
2. In **Project Explorer → Worlds → Levels**, select a level to open the 3D editor. Click to select an object. Hold the right mouse button and use WASD to fly. Press W, E or R to move, rotate or scale the selection. Press F to frame it. **Levels** focuses the level list. Toggle **Expand editor** or press **F11** for more viewport space.
3. Press **Ctrl+S** to save the world changes to your `.slyn` project. Reopen the project and the same level to continue editing. The game installation provides the original parts and stays read-only.
4. Select **Export mod** to package the saved world changes in a `.sly3mod`. With a linked Sly 3 game runtime, **F5** starts Playtest in an isolated profile. Compatible SDK object edits are applied on top of the saved 3D editor changes. If both editors changed the same Splice file, combine the changes in one source file before exporting.

The project records the edition, original world index and its verification hash. Keep the matching game extraction available when you reopen or playtest the project.

## Select and adjust an object

- Click on the model. The outline shows what you selected. Use **F** to center it. A quick right-click opens the scene menu. Right-drag looks around. Hold the right button and use **WASD** to fly.
- Press **W** to move, **E** to rotate or **R** to scale. Drag a handle. Use **Ctrl+D** for another copy, **Delete** to remove a selection and **Ctrl+Z** to undo. To put a copy elsewhere, copy it and right-click on the destination surface to use **Paste here**.
- Open the marker pin to find an invisible helper. Choose **Lights** to look for lamps, or **Follow active tool** for the current tool. **Selected only** restores the quiet view. Hiding markers affects selection in the viewport. It leaves the objects in the level.
- In **Inspector**, drag an axis value or Ctrl-click to type. Positions are in centimetres. Use the padlock to scale the axes together. The curved arrow restores that row to the values at the last level load. For several objects, use the selection tools at the top. Fields below the primary heading edit just the last selection.
- To mirror a group, select independent saved objects and right-click **Mirror**. Choose a world axis. The midpoint of the outermost origins stays fixed. Check one-sided geometry and collision in playtest.
- Select a lamp, filter for **colour** or **power**, and adjust the recorded settings. A point light uses near and far distances. A directional light uses an angle. Clear the filter to see other sections. The related tools button opens the larger lighting, water or sound panel.

Some objects are generated while the game runs. The inspector explains when a transform cannot be saved. Instances can share one placement. Check the proxy number before moving it and use **Make unique** when available.

## Change one prop's break behaviour

Select a breakable object in the level. Try a chair or the minecart in Outback Cave A (o_cave_a). Open **Inspector → Breakage and loot**.

1. For a shared prop, choose **Edit only this prop**. It keeps its placement and materials. The other copies keep their own rules.
2. Enable **Breakable** and drag **Hits to break** from 1 to 20. Turn breaking off to keep the prop intact. Turning it back on restores the threshold and loot.
3. Choose **None** to suppress coins and charms. **Auto** lets the game pick. **Fixed** requests 1 to 50 coins. The game can still award a charm and needs room on nearby walkable ground for the coins.
4. Save the project. Test the edited level and walk up to the prop. Use **Ctrl+Z** to undo each change, including the step that separated this copy.

The inspector reads the object's native behaviour. This section works with simple breakable props. A mission script, a special event chain or a shared binding can make it read-only. Other types show their own controls. A light, for example, has colour and power.

Select a level-owned water surface for **Inspector → Water current**. Drag the dial to aim, hold **Shift** to snap, or try **Gentle** and **Reverse**. **Height** moves the volume. Flow uses local X, Y and Z in cm/s. Open **Water** in the toolbar to switch surfaces.

## Place an object without writing code

Open Venice (`v_ext`) and aim the camera at the place you want to edit. Select **Place objects** and drag an item onto the ground. For presets, open **Presets and advanced tools** and choose **Breakable prop**, **Light**, **Jump pad** or **Warp point** under **Quick place**. The editor uses objects from the active level. Use W, E and R to adjust the copy and F to frame it.

A **Jump pad** keeps the original landing target. Check the target OID in the tooltip and test the jump with **F5**. A **Warp point** marks a destination. To move the player there, use a linked trigger or checkpoint that targets that point. Presets are available when the level contains a compatible source record.

Press **Ctrl+S** after placing the object. Export the world changes as a .sly3mod when you have tested them.

## Reuse a group of level objects

1. Open a level. Click an object, then hold **Ctrl** and click another. Try two nearby lights. Choose **Prefabs** on the toolbar inside the level or open **Inventory → Prefabs** with **Ctrl+F**.
2. Enter a unique name, click **Save group** and press **Ctrl+S**. The template belongs to this level in the `.slyn`. You can close the project and reopen it on a PC with the matching game extraction.
3. Drag the group onto the ground. A green cross shows a valid drop. Hold **Shift** to skip snapping or press **Esc** to cancel. Double-click a row to place the group ahead of the camera. For a precise centre, expand **Position in cm**, enter X, Y and Z and choose **Place at coordinates**.
4. The new objects are selected together. **W**, **E** and **R** move, rotate and scale the selection. **Ctrl+Z** removes one placement. **Ctrl+Y** restores it. Save again, run **F5** for this level and check the result.

The exported `.sly3mod` contains the placed level changes. Saving a template alone leaves the game unchanged. Each placement is an independent copy. Use a new name to save a variation. A rejected group leaves the level unchanged. Select objects with saved positions and check that required scripts match this edition.

### Line up objects

Ctrl-click two or more independent objects. In **Inspector → Align to primary**, choose **X**, **Y** or **Z**. The others take the last selected object's position on that axis. Use **Z** for a row of lamps at the same height.

Select at least three objects and choose an axis under **Distribute evenly** to keep both ends fixed and space the origins in between. The tool measures origins, so differently sized models can still overlap. **Ctrl+Z** undoes the entire operation. If two selections share a placement, choose their parent only.

### Scatter a group across the ground

1. Save a group of two lamps. In **Prefabs**, choose **Scatter**. Start with **Copies** 3, **Radius** 600 cm and **Min. gap** 200 cm. This places six lamps. The gap applies to the group centres in this stroke. Check that the objects themselves have enough room.
2. Drag the group onto the level. Change **Seed** to try another pattern. **Follow ground** checks for a surface within 150 cm above or below the centre height. **Z offset** raises or lowers each group.
3. Release on a green preview. Press **Esc** to cancel. If the pattern does not fit, increase the radius or reduce the gap or copy count. One stroke places 1 to 64 complete groups. **Ctrl+Z** undoes the entire stroke. Use **One group** to return to single placement.

## Ship a level and C++ in one mod

1. In a C++ project, open **Levels**, edit the objects and save with **Ctrl+S**. Starting from a level project? Save first and choose **Project → New C++ mod from level edits…**. This creates a separate project with the 3D level changes and saved groups. Other assets and scripts stay in the original project.
2. Edit `src/main.cpp`. Press **Ctrl+Shift+B** to compile. The build requests `level.patch` and includes the changed `Objects.bin` files alongside `binaries/main.wasm` in one regional `.sly3mod`. Keep your `.slyn` + source folder to edit again.
3. Press **F5** to launch the edited level. Restart the level after each edit. Test World has its own floor. Hot reload cannot replace a loaded level.
4. In **Project → Mod library**, review the region, permission and conflicting packages. Enable one version of each changed part. The runtime verifies the base level before applying the changes.

This workflow supports up to 16 changed object files per package, 8 MiB each and 12 MiB combined. Use a separate world project for loose files, Lua and Splice edits.

## Change a real water current

1. Open Outback (`o_ext`) in the level editor. Choose **Water** from the toolbar.
2. Select the level-owned water surface with OID `130133` in PAL or `130127` in USA. Use local X, Y and Z in centimeters per second. Try **75**, **0**, **0** and press **Enter**.
3. Press **Ctrl+S**. Reopen the level to confirm the saved values. **F5** loads the overlay into an isolated game profile.

The sample changes the current used by the existing water surface. The source level remains intact and the .sly3mod includes the changed world part.

## Edit an original object in Sly SDK

1. Choose **Sly 3 PAL** on Welcome, create a mod project, and open `v_ext`.
2. Open **Objects**, search for `30844`, and select the `NEW_PAD_5E` Bouncer in `v_bouncer`.
3. In **Move object**, enter `125` for ΔX and leave ΔY and ΔZ at `0`. Select **Queue move**. These offsets are in original game units, with Z pointing up.
4. Save the `.slyn` to edit the move later. Choose **Preview with mod** or press **F5** to load the edited world through SafeHouse.
5. Choose **Export world mod** to build a playable `.sly3mod`. SafeHouse includes the affected parts and preserves the original level's verification hash. Texture mappings from the same project are included.

The object browser accepts unique OIDs. A reused OID can refer to several instances. Use the 3D editor to select the specific instance.

## Open an original level

1. Select **Sly 3 PAL** or **Sly 3 USA** under **Sly 3 game data** on the welcome screen. Use **Choose extracted game folder…** to connect an extraction SlyForge has not detected.
2. In **Project Explorer → Worlds → Levels**, select a level, for example `v_ext` (Venice exterior, record 3 in the verified PAL and USA installations).
3. Use the level in the project tree to return to the same **3D editor**. With a linked game runtime, **Map preview** shows a still frame from a temporary profile.
4. Open **Objects**, choose a group, then select an object record. A search covers all groups in the current level and matches the class, group name or object ID. You can open a group's Splice script from this view.

The original map view and object index read the installation. Queue a move in the object browser, then choose **Preview with mod** to see a render of your overlay. The project scene edits imported GLB placements.

## Understand the original records

The installation manifest identifies each world by record, code, name and a relative path to its `*.world.json` index. The index lists the groups and the parts they refer to. The inspector shows the class ID, object ID (OID), byte offset and record size. An offset is relative to that group's object part. Keep the world, group and class with an OID when investigating an object. Shared templates can have repeated live instances.

| Part | Contents |
|---|---|
| `<level>.world.json` | Group and part index, with offsets for top-level object records |
| `World/<group>/Objects.bin` | Original binary object records, including mission and task objects |
| `World/<group>/Scripts.splice` | Group script in SafeHouse's converted Splice source format |
| `World/Text.json` | Text IDs, language columns and additional text data such as glyph lists |
| `World/<group>/Graphics.bin` | Group graphics data, including textures and shaders |

PAL and USA have separate source installations. Keep a map patch with the edition and world revision it was built against. The native package identifies its target in `mod.json` using `game`, `regions`, `files_format` and the affected world records. Editing an original group's file directly bypasses that package boundary.

## Reproduce a verified PAL map patch

This PowerShell example uses the existing **SafeHouse** native editor in a hidden process. Set the first two paths to your runtime and extracted PAL installation. It creates a new scratch profile and project, moves the Bouncer selected near the origin by 125 units on the X axis, saves the changed world part and exports a native ZIP. The verification used `v_ext`, record 3, with Bouncer OID `30844`.

```powershell
$runtime = 'C:\SafeHouse\bin\Sly3-Release.exe'
$data = 'C:\SafeHouse\installations\sly3-pal'
$scratch = Join-Path ([IO.Path]::GetTempPath()) "sly-map-$([guid]::NewGuid().ToString('N'))"
$profile = Join-Path $scratch 'profile'
$mods = Join-Path $scratch 'empty-mods'
$project = Join-Path $scratch 'scratch-world'
$zip = Join-Path $scratch 'venice-probe.zip'
New-Item -ItemType Directory -Force -Path $profile, $mods | Out-Null

$argsBase = @(
  '--data-dir', $data, '--user-dir', $profile, '--mods', $mods,
  '--no-mod-packages', '--editor', '3', '--editor-project', $project,
  '--editor-hidden', '--editor-size', '800x600'
)

Push-Location (Split-Path -Parent $runtime)
try {
  $edit = "selectnear:0,0,0;selprint;move:125,0,0;selprint;save;zip:$zip;quit"
  & $runtime @argsBase '--editor-do' $edit
  if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $zip)) {
    throw 'SafeHouse did not export the map patch.'
  }

  & $runtime @argsBase '--editor-do' 'selectnear:125,0,0;selprint;quit'
  if ($LASTEXITCODE -ne 0) { throw 'SafeHouse could not reopen the map project.' }
} finally {
  Pop-Location
}
```

In the verified run the selection moved from `0.00 0.00 0.00` to `125.00 0.00 0.00`, and the reopened editor reported the same new coordinates. Compare the selected class and OID with your own output if your installation differs. The archive contained `mod.json` and `files/Worlds/v_ext/World/002 v_bouncer/Objects.bin`. The source installation remains outside the scratch project.

Use the native archive with your SafeHouse mod workflow or the Sly Mod Manager. Two native mods replacing the same relative world part can overlap, even when they target different objects within it. Check conflicts against the same edition before playtesting. Keep the SDK's editable `.slyn` project separately when your mod also has SDK source files.

Use **Expand editor (F11)** to give the map or object browser the full workspace. Press F11 or Esc to restore the side panels and console.
