[SlyForge SDK](README.md) / Desktop editor

# SlyForge Studio 1.1.0 for Windows x64

[Download Studio 1.1.0](https://github.com/Mr-Shakos/SafeHouse/releases/download/slyforge-studio-1.1.0/SlyForge-Studio-1.1.0-Windows-x64.zip) · [Check the file and signature](Windows-signatures.md) · [Get just the mods](universal/README.md)

Open a sample, adjust a model or draw a patrol, then test in Sly 3 with **F5**. Keep the editable work in a `.slyn` project. Give players the exported `.sly3mod`. Studio includes the C++ tools, a test runtime and Blender 4.5.18. You supply the extracted Sly 3 data from your own disc.

## Install or update

![Studio setup showing the destination, shortcut choices and .NET status for a sample Windows account](media/studio-setup-11.png)

1. Close Studio, Blender and playtest windows. Compare the ZIP with the [release checksums](https://github.com/Mr-Shakos/SafeHouse/releases/download/slyforge-studio-1.1.0/SHA256SUMS.txt). Extract the **whole ZIP** to a short local path. Keep `SlyForge/Setup.exe`, `Payload` and `Source` together.
2. Open **Setup.exe**. The self-signed **Mr-Shakos** certificate can trigger an **Unknown publisher** warning. [Check the download](Windows-signatures.md) before proceeding. No certificate installation is required.
3. Choose **Install** or **Update**. The updater keeps a recognized installation in its original folder and moves the previous files to a recovery folder alongside it. Keep a note of that path. Your projects belong in a separate writable folder.
4. If .NET 9 Desktop x64 is missing, Setup offers the included Microsoft installer. It may ask for administrator approval. Choose **Open Studio**, then **Settings → Language → English** or **Nederlands**.
5. Link the extracted folder containing `extraction_manifest.json`. Choose **PAL** for SCES-53409 or **USA** for SCUS-97464. Playtests use a separate profile. You can change editing language without changing the disc.

## Open your first project

![The New project window offers different starting points, including an advanced template picker](media/sly3-new-project.png)

Open an existing `.slyn` to change a sample. For a fresh project choose **New project** and select a goal. **Advanced…** opens the full template list. If you are writing C++, the [searchable SDK](https://mr-shakos.github.io/SafeHouse/slyforge/sdk/) lists the header, permissions and examples for each documented API.

## Try Astra Jetpack Pro

![Astra Pro in Model Studio with selectable parts, the mounting controls and the boost timeline](media/studio-model-11.png)

1. Copy `Samples/astra-jetpack-pro` to your projects folder. Open **Astra Jetpack Pro.slyn**. Keep the adjacent C++ headers, source and model files with your copy.
2. In **Model Studio**, select a part. Use **Edit parts** for geometry, **UV** to inspect the texture layout and **On rig** to check the mount. Play **Boost** and drag the timeline to see the nozzles move. Open **Effects** for the exhaust.
3. **Save GLB** keeps the model, materials and animation. **Save .blend** creates a Blender file through the included Blender program. **Save jetpack** also keeps flight and exhaust settings. **Add to project** adds the model as an asset.
4. Choose **Test world** or press **F5**. In the test world, hold **F** on the default keyboard mapping or **L1** on a controller. Release to cool down and land to refill. In a regular game, equip the gadget first.

[Astra controls, model and source](samples/astra-jetpack-pro/README.md) · [Five gameplay examples for PAL and USA](universal/README.md)

On supported new SafeHouse installations, **Astra Jetpack Pro** is already in **Sly 3 → Mods**. Review its permissions to enable it. An earlier installation or removal is respected. [Remove or restore the jetpack](../../docs/SLY3-MODS.md#try-the-included-astra-jetpack-pro).

## Write a shader

[Shader guide](guide/Shader-Studio.md) · [Nederlandse handleiding](guide/Shader-Studio.nl.md) · [Capture gallery](https://mr-shakos.github.io/SafeHouse/shader-studio/)

Studio 1.1.0 uses v1. The [Luna Notte project](samples/shader-studio/Luna%20Notte.slyn) keeps the same three GLSL files. Its v2 edition and Cinematic require the matching development editor, builder and game.

![Editing post.frag with Check GLSL, Examples and Functions in the toolbar](media/sly3-shader-studio.png)

1. Select **New project → Advanced… → Code and HUD → Shader Studio · GLSL** or open `Samples/shader-studio/Studio Look.slyn`.
2. Change `radius` in `src/post.frag`. Choose **Check GLSL**. Follow a diagnostic to its file and line.
3. Press **F5** to select the effect in the temporary playtest profile. In a regular game, enable the exported mod and select **Shaders → Studio Look**.

[Try it in your browser](https://mr-shakos.github.io/SafeHouse/slyforge/lab/) · [Functions and limits](samples/shader-studio/README.md) · [Compare material relief and lighting in Venice](https://mr-shakos.github.io/SafeHouse/slyforge/#materials)

## Start a level or change the light

| Goal | In Studio |
| --- | --- |
| Make a small world | Choose **New world** and **Empty map** or **Water level**. Draw land, place a start point, then add a guard under **NPCs and routes**. Select the guard's dot and click on land to add patrol points. |
| Work on an existing level | Choose **New project → Existing level from above** or open **Levels**. Select a level and choose **Open top view**. Select a placement to see its properties. Press **F5** to playtest, then stop to return to editing. |
| See the effect of water, sky, light and fog | Open **Water and lighting**. Change one setting, save the project and test the same area again. To compare two finished examples, extract [Venice Canal](https://github.com/Mr-Shakos/SafeHouse/releases/download/slyforge-studio-1.1.0/Venice-Canal-1.0.0.zip) and open **Projects/Blue Hour.slyn** or **Projects/Afterglow.slyn**. Both target **04 · v_canal**, a separate level from the main Venice hub. |

| Venice hub · `v_ext` | Venice Canal · `v_canal` |
| :---: | :---: |
| ![A guard selected on the original Venice geometry in top view](media/sly3-level-top.png) | ![Water and lighting with a game capture of the chosen level and its custom colours](media/sly3-lighting.png) |

**Compare a change.** With your game connected, **Water and lighting** takes a picture of the selected level in SafeHouse. Choose **Original** and **My edits** to compare the same view. Use **Enlarge** to inspect details. For slower computers, clear **Auto** and choose **Refresh** when you finish adjusting settings. Select **Apply** and save the project to keep the change.

Use one Venice look at a time. Both supplied packages serve Europe and USA. Matching sky, light, fog and free-standing water settings can share one package on supported levels. Water tied to specific objects, groups or basins can depend on the disc edition. Check the export target after adding those edits or changing just one edition.

## Attach behavior to one guard

![The English level editor with the second guard selected, its inspector and the context menu](media/guard-studio-en.png)

1. Open a level, select **Guards**, and place a guard available in that level. Look for its placement number in the hierarchy. A placed guard uses its original AI when the level activates it. Dropping a mesh as scenery creates a visual object.
2. Right-click that instance and choose **Create C++ script…**, or use **Behavior → Game AI + C++** in the inspector. Accept a C++ project copy if prompted. Studio keeps the source project intact.
3. Open **Go to C++ script** to edit the generated header. **Go to project code** opens the main loop. Keep your edits in your own function. Studio maintains the dispatcher.
4. Press **F5**. Check the activation message for your placement number. Duplicating the guard gives it a new identity. Switch back to **Game AI** to disconnect the callback and keep its source.

[Actor API, companion behavior and boss phases](guide/NPCs.md) · [C++ header map](guide/Headers.md) · [Function index](guide/Function-Index.md)

## Playtest and publish

- **Test World** lets you try temporary placements. Press **N** for inventory, **Tab** for categories, **Ctrl+F** to search and **Enter** to choose. Click to place, press **R** to rotate or **F** to return to play. Open NPC Arena for a programmable example.
- **Level projects** save edits in your `.slyn` project. Select the NPC whose patrol you want to change. Editing an unrelated path changes that curve only. A compatible runtime reads exported atmosphere settings from the mod when the level loads.
- **Export** builds a `.sly3mod` with its supported level changes and compiled WebAssembly. A placement patch supports up to 64 new instances per level. Keep edits to pre-existing records separate from patches that add new placement records. Check [the level format](guide/Levels.md) before sharing.
- **Install** in the matching SafeHouse build via **Sly 3 → Mods → Import mod…**. Select the unopened package for the correct disc region. Review the permissions, then choose **Install → Grant and enable** if you trust it. Start the level again and check the same instance.

## Troubleshooting

| Symptom | What to check |
| --- | --- |
| The script actions are disabled | Open the level from Studio with a project connected and select an editable placement. |
| SafeHouse rejects a format 3 package | Use the launcher and reviewer from this release. Check the disc edition and conflicting level patches. |
| Lights or character surfaces flicker with OpenGL | Try Vulkan in the graphics settings and restart the game. Compare the same scene at 1280 × 720 with MSAA off. On Windows with 4 GiB of RAM or less, OpenGL avoids extra texture-array copies by default. |
| The demo is missing | Open a copy of the complete sample folder under `Samples`. The portable command-line downloads have no visual editor. |
| A Venice look has no effect | Check that only one look is enabled, restart the level and confirm **04 · v_canal** is loaded. An older game can install the package without applying the atmosphere. Compare with the included Studio playtest runtime. |

## Previous releases

The [Studio 1.0.0 R2 installer](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-Studio-1.0.0-Setup.exe) and [Alpha 6 instructions](Desktop-Alpha-6.md) are for older setups. For all current Studio files, see the [1.1.0 release](https://github.com/Mr-Shakos/SafeHouse/releases/tag/slyforge-studio-1.1.0). SafeHouse game releases have their own version numbers.
