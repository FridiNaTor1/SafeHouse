# SlyForge SDK handbook

Start with the [installation guide](../README.md). PAL and USA mods use the original game data from the edition selected on **Start**. Press **F1** for the in-app handbook. You can search its chapters and use **Copy first example** on a chapter that includes code.

For C++ mods, see the [runtime reference](Runtime-API.md), [editable mod settings](Mod-settings.md), [HUD documents](Hud-documents.md) and [package assets](Mod-assets.md).

## Your first project

1. On **Start**, open **Mod Examples** and choose **Harbor Workshop**. This creates a working scene in the SDK. Use **New project** to choose a blank project or a template for a particular kind of mod.
2. Save your project as `Harbor-Workshop.slyn`. The project stores the scene, models, scripts and metadata. Reopen it from **Open project** or **Recent projects**.
3. Open **Project Scene** and select the harbor door. Move it along one axis and save. Use **Frame all** if you lose sight of the scene. Right-click the model to open it in **Model Builder** and edit its shape.
4. Open **Scripts → Runtime.lua** in a project with the default **Hello world** hook. Change the text and choose **Build → Validate project**. Then choose **Test World** with your game connected to see the message in the running game.

The project scene is an authoring workspace. Bind a model to a supported game feature before exporting it for use in Sly 3. See [Models, characters and vehicles](Models.md) for the routes for static replacements, drivable cars, and character assets.

## First playable example

Use **Mod Examples → Venice Bouncer** with PAL game data for a small original-world edit. Open `v_ext`, search for `v_bouncer`, and compare the example’s object position with the original. Save the project. Test the changed level with **F5**, then choose **Export mod**. Follow the [world guide](Worlds.md) for object IDs and how to verify the patched position.

For a texture example, choose **Mod Examples → Turquoise Tile Atlas**. The project already maps an authored replacement PNG to a Sly 3 atlas for the chosen edition. Open **Textures** to compare the original with the replacement, then export a texture pack. To see the edit in the game, load a level or costume that uses that atlas. See [Materials, shaders and texture packs](Shaders.md).

## Project files and exports

| File or command | What it contains |
| --- | --- |
| `.slyn` | Your editable project, including settings, assets and sources. |
| **Export mod** | A `.sly3mod` with supported game changes for the selected edition. Its `mod.json` uses the `safehouse-mod` format. |
| **Export texture pack** | A `.sly3mod` with PNG replacements for original game textures. |
| **Share project** | A project package with editable SDK data. Its `mod.json` uses the `slymod` format. |

Use the project overview to check what the build includes and which game edition it targets. Select **Test World** for supported gadgets, vehicles and Lua on a flat floor. Use an original level with **F5** for world geometry, mission changes and Splice. Close the game window to start another test.

## Continue from here

- [Worlds and native map patches](Worlds.md) covers original records, lighting, water and writing world changes.
- [Scripts, mission data and Splice](Scripts.md) covers Lua libraries, original scripts and linked C++ files.
- [API reference and hooks](API.md) explains the game and package interfaces, with Lua, JSON and C++ examples.
- [Custom value forms](ValueForms.md) explains how to put an editable form around JSON settings.
- [Survey Jetpack](../samples/jetpack/README.md) and [Canal Coupe](../samples/canal-coupe/README.md) are ready-to-play sample modpacks, with matching editable templates in the SDK.
