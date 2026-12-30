# Build your first mod

**Before you play** — Choose the PAL or USA installation under **Start → Game data**. If the list is empty, choose the extracted folder containing `extraction_manifest.json`. You can try the HUD preview without launching the game.

## Make a speedometer that reacts to movement

1. Open **HUD and camera**. Choose **Speedometer**. Switch between **Standing still** and **Running** to compare the values. This preview uses sample movement.
2. Review the permissions. The meter reads the player and entity with `player.read` and `entity.read`. It draws its own interface with `ui.draw`. You can leave the camera off.
3. Enter a name and author. Choose the parent folder. Studio creates a project folder with editable sources. In `src/main.cpp`, follow a function with **F12** to see how the meter gets its value.
4. Save, build with **Ctrl+Shift+B** and check the build log. Use **F5** for the selected playtest. Review the permissions before continuing. Stand still, run and stop. The speed should rise and fall with real movement.

**If the meter stays blank** — Check that you can control the player, then check the three permissions in `manifest.json` and the test approval. [Read about permissions and feedback from the game](./Runtime.en.md).

## Change a HUD message in C++

1. Choose **Ctrl+N → C++ mod → First message**. Studio opens `src/message.cpp`. Replace the return line inside `show_message()` with this one.

```cpp
return sly::hud::message("My first mod");
```

2. Save and build. Open `src/main.cpp` and find the call to `show_message()` in `sly_mod_init()`. This is what connects your text to the start of the mod.
3. Launch with **F5**. Look for **My first mod** in the selected level. Choose free roam in Venice if you want to skip the introduction.

**If the build passes but nothing appears** — Look up `sly_hud_set_message` in **Game API**. Check `hud.write` and keep the text within 48 printable ASCII bytes. If another mod owns the HUD line, test this one on its own.

Prefer a form? Use **Create HUD message** in **Gameplay and HUD**. Choose a level and launch that level. [See how Lua hooks run](./Scripts.en.md).

## Arrange your workspace

- Open **View → Workspace layouts** or click the panel icon beside **Expand editor**. Choose **World**, **Modeling**, **Materials**, **Code**, **Environment**, **Gameplay** or **Debug**. Each opens the matching editor and sizes its panels. Debug gives the output panel more room.
- Drag a divider. SlyForge remembers the sizes for that layout. **Reset pane sizes** restores the preset. **Original layout** takes this editor out of preset mode. On a small screen, expand **Material and UV** when you need the tools.
- In **Levels**, search by code or number, select a row and press **Enter** to open the 3D editor. **Ctrl+F** focuses search. In a loaded level it opens the object list.
- **Settings → Keyboard shortcuts** lets you change 14 commands. Select a key box and press a new combination. Correct conflicts before applying. This guide uses the defaults. The separate Model Builder, 3D level editor and debugger keep their local controls.
- If you also edit files in VS Code, save there first. When SlyForge reports a change on disk, keep your own work with **Save a copy** or reopen the external version. Check the warning before discarding local edits.

## See the game while you work

- The arrow beside **Test mod (F5)** chooses between **Venice · free roam** and **Normal level start**. Press **F5** after choosing. Level edits, Splice and RC tests keep their own level.
- During play, click **Live Game** to display the game window in SlyForge. Click the picture to focus the game. Closing the preview leaves the test running. **Offline Preview** shows the local project.
- To inspect a C++ mod, use **Debug → Start test with inspection** and approve local access. Open **Live Game**. Click **Player** for the current player or **Pick object** for a fresh list. Choose a row within ten seconds. Filter by OID or CID first if needed. Repeat for a new frame.
- The list and positions belong to the displayed frame number. The game continues to move. A regular **F5** launch shares no inspection data.

When the live image disconnects or is minimized, SlyForge clears the list and cancels any pending selection. Restore the window. Choose **Player** or **Pick object** again to read a new frame.

### Try a different camera angle

1. Choose **Debug → Start test with camera preview** and allow camera access for this test.
2. Open **Live Game**. Move **Vertical FOV** between 20° and 110° and click **Preview 8 s**. A lower value zooms in.
3. Click **Reset** to return early. The game also restores the original angle when the countdown ends or this preview loses its picture. If the connection drops, select **Player** again after reconnecting to read the current state.

This temporary view leaves your mod settings unchanged. The slider is hidden in regular play and read-only inspection.

## Change a real level

1. Choose **Start → Edit level** and open `v_ext` for Venice. Select an object and press **F** to frame it.
2. Press **W** to move, **E** to rotate or **R** to scale. Press **Ctrl+S** and save your project.
3. Reopen that level and check the object. Launch **F5** from the level project to check the change in play.

[Place objects, change water and inspect original scripts](./Worlds.en.md). The **Project scene** holds your own model placements. To change the original world, work in the level editor.

## Build a model or edit a character

- **Start → Model Builder** opens the part editor. To practice on an existing object, choose **Project → Mod examples → Harbor Workshop**, select the door in **Project scene** and choose **Edit model…**.
- **Assets → Characters** lists game records. A static 3D preview shows a pose. To edit animation keys, open a model that contains a skeleton and clips.
- [Inspect a GLB, place a vehicle or replace a game model](./Models.en.md). [Edit a material or replace a texture](./Shaders.en.md).

## Change the Jetpack or Canal Coupe

For flight or driving logic, open **Project → Game samples → C++ mods**. These copies keep the original mod ID. To start with your own ID without an input package, choose **Project → Mod examples** and filter by **Standalone · PAL + USA**. [Open the C++ workflow](./Wasm.en.md).

For settings such as fuel or lift, choose **Project → Mod examples → Outback Survey Jetpack**. [Adjust the HUD, sounds and translations](./Gadgets.en.md).

## Save, test and share

- **Edit later** — Save with **Ctrl+S**. Reopen the `.slyn` with **Ctrl+O**. For C++ mods keep the entire project folder, including `slyforge.project.json`, `src` and `include`.
- **Play a C++ mod** — **Build** creates a `.sly3mod` under `dist`. Use **Package** for installation or a copy. [Check permissions and dependencies](./Wasm.en.md).
- **Play a level, texture or Lua mod** — Choose **Export mod**. Use the same game edition and original extraction when testing world changes.
- **Share a project** — A project archive can also end in `.sly3mod`. Its `mod.json` identifies `slymod` for an SDK archive and `safehouse-mod` for a runtime package. An unbound model or script stays in the editor.

## Recover your work

After an interruption, choose **Restore** to review your edits. Press **Ctrl+S** when you want to save them. **Later** keeps the draft under **File → Recover → Unsaved project**. You can also find Model Builder drafts under **File → Recover**.

- SlyForge takes a recovery copy after a short pause. The time in the status bar marks the last completed copy. The latest keystrokes may be missing.
- If someone edited the original in another window, choose **Save a copy**. Pick a parent folder. Open the copy from **Recent projects** and compare it with the original. For C++ mods, the copy contains the editable source and a separate project ID.
- The first save of an older project asks before updating its editor information. Keep the `.slyn.pre-v2-….bak` file. To go back, copy it to a separate folder and give the copy its original `.slyn` name. For C++ projects copy the whole checkout first, including its marker. Keep your own backup of loose files. When you open a C++ project, the adjacent loose files take precedence.

## Find a tool or function

Press **Ctrl+K** for tools, **F1** for the [API reference](./API.en.md) or **Ctrl+F1** to return here. In the handbook, use **Ctrl+F** to search. Choose a matching section above the page or use **Enter** and **Shift+Enter** in the search box. Press **Esc** there to clear the filter. Use **Copy code** on the exact example you want.
