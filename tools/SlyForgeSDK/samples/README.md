# SlyForge SDK source samples

Use your own Sly 3 extraction to build the game examples. Save the editable project as `.slyn`, test it from the SDK, and export a `.sly3mod` for SafeHouse.

| Sample | Where to try it | Result |
|---|---|---|
| [Outback Lanterns](world/Outback-Lanterns.md) | **Worlds → o_cave_a** and the Lighting tab | Duplicate an original light, give the copy a violet tint, and save a playable cave patch |
| [Venice Watch](runtime/VeniceWatch.lua) | **Tools → Add Lua world hook** and **Playtest** | The actual PAL or USA game calls the Lua hook and shows a HUD message in Venice |
| [Pirates ship workshop](pirates/) | Sly 3 PAL world data | A source recipe that applies JSON placement and maximum-health settings to a stock galleon |
| [Mission](mission/scripts/Mission.lua), [preload](mission/scripts/Preload.lua), [JSON](mission/data/Mission.json) | **Scripts** in the native SDK and the local [MoonSharp runner](mission/Check-Mission.ps1) | Valid source and an objective sequence driven by sample events |
| [Harbor Workshop and Canal Canopies](showcase/build_art.py) | **Open project** in the native SDK | A dock, a skiff, a rigged robot with a look-around clip, a UV-mapped crate, and the original fabric art |
| [Object, boat and character](models/build_samples.py) | **Assets → Import GLB** in the native SDK | Three editable project assets and a PNG for material or texture-pack experiments |
| [Environment Lab](environment/) | Standalone WebGL | Water, sky, fog, lighting, lightning and editable GLSL |
| [Fragment shader](shaders/CanalPulse.frag) | [Standalone WebGL preview](shaders/preview.html) | Animated cyan lines with a visible compile result |
| [Texture pack manifest](texture-pack/mod.json) | **Textures** in the native SDK and **Playtest** | Runtime texture replacement for an atlas in your connected installation |
| [Venice Bouncer](world/Build-VenicePatch.ps1) and [Splice fixture](world/valid.splice) | Native SDK and SafeHouse PAL native editor | A locally built map patch and a native script syntax check |

See the [Sly 3 runtime API specification](../docs/Runtime-Mod-API.md) for the engine entry points, planned project starters and the checks each new in-game capability needs before shipping.

## Venice Watch

1. Connect your PAL or USA installation and a SafeHouse runtime with Lua API 1. Create a project and choose **Tools → Add Lua world hook**. The SDK opens this sample as `scripts/Runtime.lua`.
2. Select `v_ext` in the script workspace and press **F5**. After Venice loads, the game displays the lookout reminder across the top of the screen.
3. To inspect the running script, set a breakpoint on the `if` line with **F9** and start **Debug (F6)**. Use **Step (F10)** or **Continue (F8)**. The live debugger requires a runtime that reports `sly3-lua-debug:1`.
4. Choose **Project details** to give your mod a name, description and PNG cover. Save your editable project as `.slyn`. Choose **Export SafeHouse mod…** and import the new `.sly3mod` in SafeHouse. Toggle the package and restart to check the HUD effect.

This source sample uses the installed level and contains no retail scripts or assets. Change the text returned by the hook to make your own result. Follow the [Lua and Splice guide](../src/help/Scripts.en.md).

## Mission, preload and JSON

1. Make a new SDK project and open **Scripts**. Paste each sample into the SDK file of the same name.
2. Choose **Build → Validate project**. It parses Lua and JSON. Save the editable project as a `.slyn`.
3. From this `samples` folder, run the companion check with PowerShell 7. It uses the SDK's MoonSharp dependency, available after restoring the native SDK solution.

```powershell
pwsh -NoProfile -File .\mission\Check-Mission.ps1
```

The runner reads the actual JSON, resolves the preload file list and rejects out-of-order objectives before advancing through both events. The sample runner supplies the callbacks and event data. Sly 3's native missions use game records and Splice. See the [scripting guide](../src/help/Scripts.en.md).

## Object, boat and character

Run Python 3 from this folder. Use a new output directory for generated files.

```powershell
python .\models\build_samples.py .\generated
```

- **Checker crate** has a real embedded albedo PNG and UVs. Import `checker-crate.glb`, select **Crate sides** in **Materials and UV**, then use the overlay or replace the albedo. Base and lid have separate material slots.
- **Harbor skiff** shows how to build a hull, deck, mast and flag from separate named parts. Import `harbor-skiff.glb` and place it in the project scene. To make a cannon you can place independently, export its mesh as its own GLB. Sailing and gameplay cannon logic need a runtime adapter.
- **Dock robot** is a static character blockout, with named meshes for body, faceplate and limbs. Import `dock-robot.glb` and inspect the scale and parts. To practice rigging, open the GLB in Blender, build an armature, skin the limbs and export the rigged result. The SDK keeps the file and previews the static mesh. Playable behavior and animation in Sly 3 need native integration.

The Harbor project template brings six more sample meshes from the [design kit](../docs/SlyForge-Design-Kit/README.md). See the [model guide](../src/help/Models.en.md) for export settings and limits.

## Harbor Workshop and Canal Canopies

Open `Havenatelier.slyn` from the alpha showcase. Select the boat, robot or crates in **Scene** to inspect their placement. Under **Assets**, select `dock-robot` and enable **Skeleton**. The asset includes six named joints and the `Lookout` animation. The rig editor can export a modified GLB. The **Scripts** workspace opens the same editable Lua, preload and JSON files used by the mission sample runner.

To regenerate the meshes and fabric from source, use Python 3 with Pillow installed. Run the second command after the first to include the crate and its albedo in the same folder.

```powershell
python .\models\build_samples.py .\generated
python .\showcase\build_art.py .\generated
```

`Canal-Canopies.slyn` maps the generated `canal-canopy.png` to `64x64_6c8f881b0469d6e7.png`. In a matching PAL or USA installation, the replacement changes the foreground red awnings in Venice (`v_ext`) to turquoise and gold. Use **Assets → Textures** to inspect or edit the mapped PNG. Export the texture pack and use SafeHouse's mod manager to enable it.

The workshop scene, rig and standard Lua callbacks run in the SDK or the companion runner. Bringing the robot to life as a Sly 3 actor would require a native model and gameplay adapter.

## Shader

Open [preview.html](shaders/preview.html) in a browser with WebGL enabled and choose `CanalPulse.frag`. The host supplies normalized `vUV` and the elapsed seconds in `uTime`. Change one color or frequency, then choose the file again to recompile. This standalone preview works offline. The native SDK previews GLB materials, and SafeHouse uses its own shader pipeline. See the [shader guide](../src/help/Shaders.en.md).

## Texture pack that SafeHouse can load

1. Select the intended Sly 3 installation on the SDK start screen. Start a project for that region.
2. Import `generated/harbor-checker.png` under **Assets → Textures**. Choose **Map to a game texture…** and select an existing source PNG from your installation's `Textures` folder. `128x128_000daebd420aebeb.png` is an example target on the tested PAL and USA installations. The name comes from your installation. Choose an atlas used by the world you plan to test.
3. Export with **Export texture pack…**. The resulting `.sly3mod` is a ZIP containing `mod.json` and `files/Textures/<exact-target>.png`. The [sample manifest](texture-pack/mod.json) documents the format for PAL. The SDK writes the actual region and project metadata.
4. Choose the world that uses the atlas and start **Playtest** with the corresponding project open. The checker pattern makes replaced surfaces visible. The installed base game is read-only for this workflow.

See the [SafeHouse overlay format](../../../docs/MODDING.md) and [material guide](../src/help/Shaders.en.md).

## Native world patch

1. Select the PAL installation on **Welcome**, open a project, then open `v_ext` under **Worlds**.
2. Open **Objects**, search for `30844` and select the `NEW_PAD_5E` Bouncer in `v_bouncer`.
3. Enter `125` for Δ X, leave Δ Y and Δ Z at `0`, then choose **Queue move**. Use **Preview with mod** or **F5**, then **Export world mod…**.

The [world guide](../src/help/Worlds.en.md) explains the object record and mod export. For a terminal version that also checks the Splice example and verifies the saved position, use the SafeHouse runtime and your extracted copy of PAL Sly 3. Replace the two paths below with your own.

```powershell
pwsh -NoProfile -File .\world\Build-VenicePatch.ps1 `
  -Runtime 'C:\SafeHouse\bin\Sly3-Release.exe' `
  -PalData 'C:\SafeHouse\installations\sly3-pal'
```

The script checks the Splice fixture and verifies that `v_ext` contains Bouncer OID `30844` at the known origin. It moves the object in a temporary world project, exports a native ZIP, reopens the project and checks X = 125. The temporary directory printed on success contains the ZIP and logs. Use the resulting ZIP as a SafeHouse native package for that same PAL revision. The script builds the patch from your extracted game, so no retail world data is distributed here.
