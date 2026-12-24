# Sly SDK — developer handbook

Select a chapter on the left. Search also matches the chapter text and
examples. Select code or put the cursor inside a fenced block and choose
**Copy example**.

## Your first project

1. Choose **New project → Practice scene**. Use **First playable mod · texture** to start with a mapped SafeHouse replacement instead.
2. Save the project as `Harbor-Workshop.slyn`. This editable file holds
   the scene, models, scripts, metadata and texture mappings. Double-click
   it when the Windows file association is installed.
3. In **Scene**, select **Wooden crate**, change its X position to 0.39,
   click **Apply**, save and reopen the project to see the change.
4. In **Assets → Meshes**, choose **Add to scene** to create a second
   placement that shares the same model source.
5. Edit `Mission.lua` in **Scripts** and choose **Validate project** to
   check Lua and JSON syntax and model references.

In **Recent projects**, double-click a project to open it. Right-click for
actions including **Show in File Explorer** and **Remove from recent projects**.

## First playable example — replace a game texture

1. Choose your installed PAL or USA edition under **SafeHouse installation**
   on the welcome screen. Then create a project for that region.
2. Open **Textures**, select **Original SafeHouse textures** and search for
   `000daebd420aebeb`. Both tested installations contain the original PNG
   `128x128_000daebd420aebeb.png`.
3. Right-click that tile and choose **Edit in image editor**. Choose your
   editor on first use. Save over the same working PNG and click
   **Apply saved edit** in Sly SDK. You can also use **Choose replacement
   PNG** if you already have an image.
4. Choose **Export texture pack**. The resulting package contains
   `mod.json` and `files/Textures/128x128_000daebd420aebeb.png`. The
   SafeHouse runtime reads this format as a replacement overlay.
5. Select a world in **Worlds** and press **F5**. The selected installation and
   current texture mappings launch in a separate test session. Press F5
   without a selected world to start the game at boot.

The runtime accepted the Harbor sample package in PAL. This verifies package
loading. The exact scene that displays this texture is still unidentified.
For a visible original-world change, the **Worlds and game code** chapter
moves the Venice Bouncer and verifies its position after reopening.

## Project files and exports

| File | Purpose |
| --- | --- |
| `.slyn` | Editable mod project with assets, scene and sources. |
| `.sly3mod` via **Export SDK project package** | Shareable SDK package with project metadata and data (`slymod`). |
| `.sly3mod` via **Export texture pack** | SafeHouse overlay with replacement images (`safehouse-mod`). |

Both package types use `.sly3mod`. The `format` field in `mod.json` identifies
the package type. SafeHouse Playtest loads supported world edits and the current texture mappings.
The general project export also holds scenes, GLBs and SDK Lua, which the
current Sly 3 runtime cannot load directly.

## Find the right chapter

- **Worlds and game code** — world index, original Sly 3 object records,
  Venice and a reproducible SafeHouse Bouncer patch.
- **Characters, ships and objects** — Blender to GLB, skeletons, geometry,
  materials and the original ship and cannon code.
- **Missions, Lua and Splice** — testable project Lua, native Splice and
  game missions identified by OID, with SafeHouse syntax checks.
- **Materials, UVs and shaders** — edit albedo, check UVs, build a texture
  pack and try GLSL examples with the documented runtime requirements.
