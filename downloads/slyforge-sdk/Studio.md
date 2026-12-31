[SlyForge SDK](README.md) / Desktop editor

# SlyForge Studio 1.2.0 for Windows x64

> Studio 1.2.0 is on [main](https://github.com/Mr-Shakos/SafeHouse/tree/main/tools/SlyForgeSDK). Check the [Windows build](https://github.com/Mr-Shakos/SafeHouse/actions/workflows/slyforge-workbench.yml) and [available downloads](https://mr-shakos.github.io/SafeHouse/slyforge/#download) before installing. The previous ZIP contains 1.1.0.

[Windows x64 builds and downloads](https://mr-shakos.github.io/SafeHouse/slyforge/#downloads) · [Check the file and signature](Windows-signatures.md) · [What's new in 1.2.0](https://mr-shakos.github.io/SafeHouse/slyforge/#studio-120) · [All release files](https://mr-shakos.github.io/SafeHouse/slyforge/#downloads)

Build a small level, connect a trigger to a score display or edit a multi-pass shader. Test with **F5** using your own extracted Sly 3 data. Save the editable project as `.slyn` and share the exported `.sly3mod`. The offline installer includes Blender 4.5.18, C++ tools and a separate playtest runtime.

**Choose your starting point** · [No-code Logic Studio](#build-a-scoring-beacon-without-code) · [Models and animation](#try-astra-jetpack-pro) · [Animation clips](#edit-a-character-animation) · [Shader Studio](#write-a-shader) · [Level editing](#start-a-level-or-change-the-light) · [Export](#playtest-and-publish)

## Install or update

You can install 1.2.0 directly on Windows x64. Keep a separate copy of your projects before an update. To play a mod in the campaign, use a [compatible SafeHouse game release](README.md#downloads).

![Studio setup showing the destination, shortcut choices and .NET status for a sample Windows account](media/studio-setup-11.png)

1. Close Studio, Blender and playtest windows. Compare the ZIP with the [release checksums](https://mr-shakos.github.io/SafeHouse/slyforge/#downloads). Extract the **whole ZIP** to a short local path. Keep `SlyForge/Setup.exe`, `Payload` and `Source` together.
2. Open **Setup.exe**. The self-signed **Mr-Shakos** certificate can trigger an **Unknown publisher** warning. [Check the download](Windows-signatures.md) before proceeding. No certificate installation is required.
3. If .NET 9 Desktop x64 is missing, Setup offers the included Microsoft installer. It may ask for administrator approval.
4. Choose **Install** or **Update**. The updater keeps a recognized installation in its original folder and moves the previous files to a recovery folder alongside it. Save that path. Open Studio and choose **Settings → Language → English** or **Nederlands**.
5. Link the extracted folder containing `extraction_manifest.json`. Choose **PAL** for SCES-53409 or **USA** for SCUS-97464. Playtests use a separate profile. You can change editing language without changing the disc.

## Open your first project

![The New project window offers different starting points, including an advanced template picker](media/sly3-new-project.png)

Open an existing `.slyn` to change a sample. For a fresh project choose **New project** and select a goal. **Advanced…** opens the full template list. If you are writing C++, the [searchable SDK](https://mr-shakos.github.io/SafeHouse/slyforge/sdk/) lists the header, permissions and examples for each documented API.

## Build a scoring beacon without code

Start from the main Studio window. The built-in example runs locally without an AI app.

1. Choose **Tools → Connect an AI (MCP)… → Control Studio · editors and controls**.
2. Open **Local demo → Play example**. Review the steps. They open Logic Studio, place a beacon and connect a proximity event to a score change and a rotation. The HUD includes a score label and a bar.
3. Choose **Run in Studio**. Follow the highlighted controls. **Pause** and **Resume** control the sequence. **Stop** leaves completed edits in the editor.
4. In Logic Studio, inspect the connections and change the score increment from 10 to 5. Choose **Validate**, save a copy and press **F5**. In the temporary Test World, walk into range and check that the beacon turns and the score goes up by five. Stop the playtest before exporting.

To build your own graph from scratch, choose **Logic Studio · no-code mod…**. Connect matching ports, start each action chain at an event and resolve validation errors before export.

### Connect an AI app (optional)

Studio has no AI of its own and never asks for an account. Any AI app that supports [MCP](https://modelcontextprotocol.io) (Model Context Protocol) over stdio can connect to the project that is open. Nothing is connected until you start it.

1. Choose **Tools → Connect an AI (MCP)…** and select what you are working on: **Current project**, a new level, model, HUD or shader project, or **Control Studio**.
2. Choose **Create temporary connection** and copy the text for your app. **Any MCP app · JSON** fits most of them:

   ```json
   {
     "mcpServers": {
       "slyforge": {
         "command": "C:\\...\\SlySdk.exe",
         "args": ["--studio-mcp", "<code of this connection>"]
       }
     }
   }
   ```

   **Any MCP app · command** is the same as one line, for apps that ask for a command. The other entries are ready-made examples for single apps.
3. Your app appears in Studio with its name and process number. Approve only the app that you started yourself. Its name is not verified.
4. Ask for a change in your app, for example *“Add a beacon that rotates when I enter its radius. Award ten points and show the score on the HUD.”* The proposal appears in Studio. Nothing changes until you choose **Apply changes** or **Run in Studio**.

An approved app can read the project context (see **Shared data**), search the bundled reference with `search_sdk` and `read_sdk` and check a proposal with `validate_plan`. It cannot read files, apply a proposal or install a mod by itself. What the app does with the context is subject to its own terms. The connection works for programs of the same Windows account on this computer only and ends when you stop it, change the project or close the window.

Choose the destination locally and check any file or permission prompts. Verify the playtest and export result yourself before installing the package.

## Try Astra Jetpack Pro

![Astra Pro in Model Studio with selectable parts, the mounting controls and the boost timeline](media/studio-model-11.png)

1. Copy `Samples/astra-jetpack-pro` to your projects folder. Open **Astra Jetpack Pro.slyn**. Keep the adjacent C++ headers, source and model files with your copy.
2. In **Model Studio**, select a part. Use **Edit parts** for geometry, **UV** to inspect the texture layout and **On rig** to check the mount. Play **Boost** and drag the timeline to see the nozzles move. Open **Effects** for the exhaust.
3. **Save GLB** keeps the model, materials and animation. **Save .blend** creates a Blender file through the included Blender program. **Save jetpack** also keeps flight and exhaust settings. **Add to project** adds the model as an asset.
4. Choose **Test world** or press **F5**. In the test world, hold **F** on the default keyboard mapping or **L1** on a controller. Release to cool down and land to refill. In a regular game, equip the gadget first.

[Astra controls, model and source](samples/astra-jetpack-pro/README.md) · [Six gameplay examples for PAL and USA](universal/README.md)

On supported new SafeHouse installations, **Astra Jetpack Pro** is already in **Sly 3 → Mods**. Review its permissions to enable it. An earlier installation or removal is respected. [Remove or restore the jetpack](../../docs/SLY3-MODS.md#try-the-included-astra-jetpack-pro).

## Edit a character animation

1. Open **Animation Studio**, choose a character from your local game data and select a clip. Check the title. **Animation mod** allows edits. **Preview only** lets you inspect the motion.
2. Select a joint and double-click the timeline to add a key. Preview the movement, then press **Ctrl+S** to save an editable `.slyn`. Use **Ctrl+E** to export the selected animation as a `.sly3mod`.
3. For several changes, choose **Bundle…** or **Ctrl+Shift+E**. Select 2–64 edited clips from the same actor and level. Check the target editions before sharing. The game needs Motion Overlay v2 for sets and v3 for specific clip variants.

## Write a shader

[Shader guide](guide/Shader-Studio.md) · [Nederlandse handleiding](guide/Shader-Studio.nl.md) · [Capture gallery](https://mr-shakos.github.io/SafeHouse/shader-studio/)

Open an editable project from `Samples/shader-studio/`. The matching playable files are in `Packages/`. Keep older game installations on a supported format.

| Format | Projects in the offline installation | Start here |
| --- | --- | --- |
| v1 | Studio Look, Luna Notte, Venice Adaptive | Edit a single GLSL look or compare the day and night colours. |
| v2 | Studio Look v2, Luna Notte v2, Cinematic v2, Venice Weather | Edit the pass order and lighting. Try Cinematic in level 04 or inspect the response to existing precipitation in Venice Weather. |

![Editing post.frag with Check GLSL, Examples and Functions in the toolbar](media/sly3-shader-studio.png)

1. Select **New project → Advanced… → Code and HUD → Shader Studio · GLSL** or open `Samples/shader-studio/Studio Look.slyn`.
2. Change `radius` in `src/post.frag`. Choose **Check GLSL**. Follow a diagnostic to its file and line.
3. Press **F5** to review and test in a temporary profile. Use **Shift+F5** to stop. For a v2 example, open `Cinematic v2.slyn` and choose **04 · v_canal**. Compare the same camera with effects on and off.
4. To play outside Studio, [import the exported shader](../../docs/SLY3-MODS.md#choose-a-package) into a compatible game. All seven examples share the `shader-engine` ID. Keep the existing package and its settings before replacing it.

[Try it in your browser](https://mr-shakos.github.io/SafeHouse/slyforge/lab/) · [Functions and limits](samples/shader-studio/README.md) · [Compare material relief and lighting in Venice](https://mr-shakos.github.io/SafeHouse/slyforge/#materials)

## Start a level or change the light

| Goal | In Studio |
| --- | --- |
| Make a small world | Choose **New world** and **Empty map** or **Water level**. Draw land, place a start point, then add a guard under **NPCs and routes**. Select the guard's dot and click on land to add patrol points. |
| Work on an existing level | Choose **New project → Existing level from above** or open **Levels**. Select a level and choose **Open top view**. Select a placement to see its properties. Press **F5** to playtest, then stop to return to editing. |
| See the effect of water, sky, light and fog | Open **Water and lighting**. Change one setting, save the project and test the same area again. Choose **04 · v_canal** for Venice Canal. The Venice hub is **03 · v_ext**. |

| Venice hub · `v_ext` | Venice Canal · `v_canal` |
| :---: | :---: |
| ![A guard selected on the original Venice geometry in top view](media/sly3-level-top.png) | ![Water and lighting with a game capture of the chosen level and its custom colours](media/sly3-lighting.png) |

**Compare a change.** With your game connected, **Water and lighting** takes a picture of the selected level in SafeHouse. Choose **Original** and **My edits** to compare the same view. Use **Enlarge** to inspect details. For slower computers, clear **Auto** and choose **Refresh** when you finish adjusting settings. Select **Apply** and save the project to keep the change.

Matching sky, light, fog and free-standing water settings can share one package on supported levels. Water tied to specific objects, groups or basins can depend on the disc edition. Check the export target after adding those edits or changing just one edition.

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
- **Export** creates a `.sly3mod` for the selected project and supported editions. Check validation results and level limits before sharing. A code project includes compiled WebAssembly. A data-only project can contain level edits or animation corrections. See the [level format](guide/Levels.md).
- **Install** in the matching SafeHouse build via **Sly 3 → Mods → Import mod…**. Select the unopened package for the correct disc region. Review the permissions, then choose **Install → Grant and enable** if you trust it. Start the level again and check the same instance.

## Troubleshooting

| Symptom | What to check |
| --- | --- |
| The script actions are disabled | Open the level from Studio with a project connected and select an editable placement. |
| SafeHouse rejects a format 3 package | Check that your game and launcher support Sly 3 WebAssembly behaviour. Check the disc edition and conflicting level patches. |
| Lights or character surfaces flicker with OpenGL | Try Vulkan in the graphics settings and restart the game. Compare the same scene at 1280 × 720 with MSAA off. On Windows with 4 GiB of RAM or less, OpenGL avoids extra texture-array copies by default. |
| The demo is missing | Open a copy of the complete sample folder under `Samples`. The portable command-line downloads have no visual editor. |
| A Venice look has no effect | Check that only one look is enabled, restart the level and confirm **04 · v_canal** is loaded. An older game can install the package without applying the atmosphere. Compare with the included Studio playtest runtime. |

## Previous releases

[Studio 1.1.0](https://github.com/Mr-Shakos/SafeHouse/releases/tag/slyforge-studio-1.1.0) is archived for v1 shader projects. Its separate [Venice Canal archive](https://github.com/Mr-Shakos/SafeHouse/releases/download/slyforge-studio-1.1.0/Venice-Canal-1.0.0.zip) contains the Blue Hour and Afterglow level atmosphere projects. Enable one at a time in **04 · v_canal**.

[Studio 1.0.0 R2 installer](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-Studio-1.0.0-Setup.exe) · [Alpha 6 instructions](Desktop-Alpha-6.md)
