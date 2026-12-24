# Worlds and native map patches

## Edit a level in the 3D editor

1. On **Start → Sly 3 game data**, choose the folder containing `extraction_manifest.json`. You can copy a complete PAL or USA extraction from another PC. SlyForge loads its bundled editor library and reads the game folder directly.
2. Open **Worlds** and select a level to open the 3D editor. Click to select an object. Hold the right mouse button and use WASD to fly. Press W, E or R to move, rotate or scale the selection. Press F to frame it. **Levels** opens the map chooser again.
3. Use **Save to project** to capture the saved world parts, then press **Ctrl+S** to write the `.slyn`. Reopen the project and the same level to continue editing. The game installation provides the original parts and stays read-only.
4. Select **Export mod** to package the saved world changes in a `.sly3mod`. With a linked Sly 3 game runtime, **F5** starts Playtest in an isolated profile. Compatible SDK object edits are applied on top of the saved 3D editor changes. If both editors changed the same Splice file, combine the changes in one source file before exporting.

The project records the edition, original world index and its verification hash. Keep the matching game extraction available when you reopen or playtest the project.

## Edit an original object in Sly SDK

1. Choose **Sly 3 PAL** on Welcome, create a mod project, and open `v_ext`.
2. Open **Objects**, search for `30844`, and select the `NEW_PAD_5E` Bouncer in `v_bouncer`.
3. In **Move object**, enter `125` for ΔX and leave ΔY and ΔZ at `0`. Select **Queue move**. These offsets are in original game units, with Z pointing up.
4. Save the `.slyn` to edit the move later. Choose **Preview with mod** or press **F5** to load the edited world through SafeHouse.
5. Choose **Export world mod** to build a playable `.sly3mod`. SafeHouse includes the affected parts and preserves the original level's verification hash. Texture mappings from the same project are included.

The object browser accepts unique OIDs. A reused OID can refer to several instances. Use the 3D editor to select the specific instance.

## Open an original level

1. Select **Sly 3 PAL** or **Sly 3 USA** under **Sly 3 game data** on the welcome screen. Use **Choose extracted game folder…** to connect an extraction SlyForge has not detected.
2. Open **Worlds** and select a level, for example `v_ext` (Venice exterior, record 3 in the verified PAL and USA installations).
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
