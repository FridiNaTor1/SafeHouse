# Build an original campaign on the Sly 3 runtime

A campaign combines an entry point, worlds, missions, characters, dialogue, cutscenes, menus, progress and an ending. SlyForge stores editable content in your `.slyn`. SafeHouse loads the playable features from `.sly3mod` against a connected installation.

## Make a playable route in Campaign Studio

1. Select **Campaign Studio**. Start with **Create first chapter** or open **Example** for a two-level route. Fill in the package name, author, version and closing line.
2. Each chapter occupies one zone. Use the chapter arrows to change the order. The green exit connects to the next chapter’s blue start. The final exit returns the player to their entry point.
3. Add missions and objectives on the right. Choose **Objective**, then click a tile. Select arrival or a stay of 1–10 seconds. Leaving a tile early resets its timer. The number in a gold tile belongs to the selected mission. A dot marks another mission’s objective.
4. Use **Start**, **Exit**, **+12 cm** and **−12 cm** on the map. Each cell covers 5 × 5 metres. Height ranges from 0 to 36 cm. Press **Ctrl+Z** to undo and **Ctrl+Y** to redo.
5. Save the editable `.slyn`. Open it again with **Open** in Campaign Studio. It includes the route and generated C++ source. A draft can be saved before it is playable. Separate source edits are protected from replacement. A campaign-only copy or export rebuilds the route from the editor data.
6. Connect PAL or USA on **Welcome** and select a chapter. **F5** builds a temporary version that enters that chapter directly. Review the requested permissions. Closing Test World discards the temporary library and test progress.
7. **Export .sly3mod** builds a single package for both editions. Install through **Mods** in a compatible SafeHouse build with the guest level, terrain, UI and mission APIs. Review and enable it. On foot on clear ground, hold **R1 + D-pad Down** for 0.7 seconds to enter or leave. The white mark on the map is your position. Visit the highlighted gold target, then the green exit.

The engine supports four 6 × 6 zones in one level descriptor. The editor allows eight sequential missions per zone and eight objectives per mission. In-game labels allow 31 printable ASCII characters without `&`. A checkpoint records the chapter, mission and next objective inside the mod’s own storage. Resuming begins at that chapter’s entrance. After completing the route, the next entry starts over. Changing the route data invalidates old checkpoints.

This route runs in the current world using its controlled player. It does not replace the game’s world list, retail missions or save slots. The following sections describe the separate tools for editing an existing scene.

## Build one playable scene first

1. Choose PAL or USA on **Welcome** and create a project. Set its name, author, version and cover under **Project details**.
2. Select a playable level in **Worlds**. Open **Objects** to inspect the installed group's name, object class and OID. Record which placed object you intend to change and use the world record from the same edition for Playtest.
3. Start in `v_ext`, for example. Choose **Tools → Gameplay and HUD → Add Lua world hook** to add Venice Watch. Edit the returned text, pick this level in **Live preview** and press **Playtest (F5)**. The actual game calls the hook and displays your reminder after the load.
4. Open **Textures**, choose a game texture and create a project replacement. Use the mapped textures list to compare the original and your version. The renderer matches the exact texture filename from the connected edition.
5. Save the `.slyn`. Export the playable package and try the same scene with it enabled and disabled. Repeat in each supported edition as you add more targets.

Open **Missions, Lua and Splice** for the playable Lua example and debugger. **Worlds and game code** explains the existing object overlay workflow.

## Connect scenes into a campaign

| Area | What the game needs | What to verify in a playtest |
| --- | --- | --- |
| New worlds and entries | A registered world, required native data, transitions, a player start and valid exits | Start in the intended scene, enter a second level and return with the intended world and spawn position |
| Missions and progress | Jobs, tasks, conditions, Splice or supported hooks, objectives and completion state | Complete a task, save, reload and continue from the right state |
| Player and NPCs | An actor profile, a mesh, rig, clips, collision and a movement or AI profile | Move through the level, test traversal, interaction, animation, the camera and recovery after death |
| Ships, gadgets and bosses | Native templates or adapters for behavior, input, damage, objectives and lifetimes | Activate behavior in the right scene, complete the interaction and return control to the game |
| Presentation | Textures, materials, supported shaders, water, sky, lighting, HUD, dialogue and audio | Compare real gameplay across camera positions and each supported display mode |
| Distribution | Your package ID, target editions, compatible source files and runtime | Install in a clean configuration, test enable and disable, and review reported package conflicts |

The game owns its world and mission records. Standalone GLBs and Lua source examples provide editable building blocks. A new world, playable rig or mission becomes playable once the corresponding SafeHouse adapter registers it and passes the relevant test above. See **API reference and hooks** for the available calls.

## Save and share

`MyCampaign.slyn` stores source files, asset edits and references to the original installation. Double-click it after installing the SDK.

`MyCampaign.sly3mod` contains package information, an optional PNG cover and the supported game changes. Distribute your own assets and let the connected installation provide the original game data for the package.
