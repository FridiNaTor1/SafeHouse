# Worlds and native map patches

Connect your Sly 3 PAL or USA extraction before opening a level. See the [installation and project setup](../README.md).

## Edit a level in the 3D editor

1. On **Start → Sly 3 game data**, select your edition or use **Choose extracted game folder…** to locate the folder containing `extraction_manifest.json`. SlyForge uses its bundled editor library to read the extracted game data.
2. In **Project Explorer → Worlds → Levels**, select a level to open the 3D editor. Click to select an object. Hold the right mouse button and use **WASD** to fly. Press **W**, **E** or **R** to move, rotate or scale the selection. Press **F** to frame it. **Levels** focuses the level list. Toggle **Expand editor** or press **F11** for more viewport space.
3. Press **Ctrl+S** to save the world changes to your `.slyn` project. Reopen the project and the same level to continue editing. The game installation provides the original parts and stays read-only.
4. Select **Export mod** to package the saved world changes in a `.sly3mod`. **F5** starts Playtest with the compatible Sly 3 runtime in a separate profile. Compatible SDK object edits are applied on top of the saved 3D editor changes. If both editors changed the same Splice file, combine the changes in one source file before exporting.

The project records the edition, original world index and its verification hash. Keep the matching game extraction available when you reopen or playtest the project.

## Place an object from a preset

Open Venice (`v_ext`) and aim the camera at the place you want to edit. Click **Place**, then choose **Breakable prop**, **Light**, **Jump pad** or **Warp point** under **Quick place**. The editor uses objects from the active level. Use **W**, **E** and **R** to adjust the copy and **F** to frame it.

A **Jump pad** keeps the original landing target. Check the target object ID (OID) in the tooltip and test the jump with **F5**. A **Warp point** marks a destination. To move the player there, use a linked trigger or checkpoint that targets that point. Presets are available when the level contains a compatible source record.

Press **Ctrl+S** after placing the object. Export the world changes as a `.sly3mod` when you have tested them.

## Change a water current

1. Open Outback (`o_ext`) in the level editor. Choose **Water** from the toolbar.
2. Select the level-owned water surface with OID `130133` in PAL or `130127` in USA. Use local X, Y and Z in centimeters per second. Try **75**, **0**, **0** and press **Enter**.
3. Press **Ctrl+S**. Reopen the level to confirm the saved values. **F5** loads the overlay into an isolated game profile.

The sample changes the current used by the existing water surface. The exported `.sly3mod` includes the changed world part.

## Edit an original object in SlyForge

1. Choose **Sly 3 PAL** on **Start**, create a mod project, and open `v_ext`.
2. Open **Objects**, search for `30844`, and select the `NEW_PAD_5E` Bouncer in `v_bouncer`.
3. In **Move object**, enter `125` for ΔX and leave ΔY and ΔZ at `0`. Select **Queue move**. These offsets are in original game units, with Z pointing up.
4. Save the `.slyn` to edit the move later. Choose **Preview with mod** or press **F5** to load the edited world through SafeHouse.
5. Choose **Export world mod…** to build a playable `.sly3mod`. SafeHouse includes the affected parts and preserves the original level's verification hash. Texture mappings from the same project are included.

The object browser accepts unique OIDs. A reused OID can refer to several instances. Use the 3D editor to select the specific instance.

## Inspect an original level

Open a level such as `v_ext` (Venice exterior, record 3 in the verified PAL and USA installations). **Map preview** shows a still frame from a temporary game profile. Queue a move in **Objects** and choose **Preview with mod** to see a render of your overlay.

In **Objects**, choose a group and select an object record. Search across the groups in the current level by class, group name or OID. For groups with a script, choose **Open Splice source**. Follow the [Splice walkthrough](Scripts.md#edit-original-splice-in-slyforge) to validate and export the edited copy.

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

This PowerShell example runs the SafeHouse native editor with a temporary profile and project. Set the first two paths to a compatible `Sly3-Release.exe` and your extracted PAL installation. The script confirms the edition and Bouncer OID `30844` in `v_ext` (record 3), moves it 125 units on X, exports a native ZIP and reopens the saved project to verify the result.

```powershell
$ErrorActionPreference = 'Stop'
$runtime = 'C:\SafeHouse\bin\Sly3-Release.exe'
$data = 'C:\SafeHouse\installations\sly3-pal'
$scratch = Join-Path ([IO.Path]::GetTempPath()) "sly-map-$([guid]::NewGuid().ToString('N'))"
$profile = Join-Path $scratch 'profile'
$mods = Join-Path $scratch 'empty-mods'
$project = Join-Path $scratch 'scratch-world'
if ($scratch.Contains(';')) { throw 'Choose a temporary folder without semicolons.' }
$zip = Join-Path $scratch 'venice-probe.zip'
New-Item -ItemType Directory -Force -Path $profile, $mods | Out-Null

$argsBase = @(
  '--data-dir', $data, '--user-dir', $profile, '--mods', $mods,
  '--no-mod-packages', '--editor', '3', '--editor-project', $project,
  '--editor-hidden', '--editor-size', '800x600'
)

Push-Location (Split-Path -Parent $runtime)
try {
  $original = & $runtime @argsBase '--editor-do' 'selectnear:0,0,0;selprint;quit' | Out-String
  if ($LASTEXITCODE -ne 0 -or
      $original -notmatch 'disc: Europe' -or
      $original -notmatch 'editor: sel Bouncer .* 30844 \| 0\.00 0\.00 0\.00') {
    throw 'The installation does not match the PAL Venice example.'
  }

  $edit = "selectnear:0,0,0;move:125,0,0;save;zip:$zip;quit"
  & $runtime @argsBase '--editor-do' $edit | Out-Host
  if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $zip -PathType Leaf)) {
    throw 'SafeHouse did not export the map patch.'
  }

  $reopened = & $runtime @argsBase '--editor-do' 'selectnear:125,0,0;selprint;quit' | Out-String
  if ($LASTEXITCODE -ne 0 -or
      $reopened -notmatch 'editor: sel Bouncer .* 30844 \| 125\.00 0\.00 0\.00') {
    throw 'SafeHouse could not verify the saved Bouncer position.'
  }
  Write-Output $zip
} finally {
  Pop-Location
}
```

A successful run prints the ZIP path. The archive contains `mod.json` and `files/Worlds/v_ext/World/002 v_bouncer/Objects.bin`.

Use the native archive with your SafeHouse mod workflow or the Sly Mod Manager. Two native mods replacing the same relative world part can overlap, even when they target different objects within it. Check conflicts against the same edition before playtesting. Keep the SDK's editable `.slyn` project separately when your mod also has SDK source files.

After expanding the editor, press **F11** or **Esc** to restore the side panels and console.
