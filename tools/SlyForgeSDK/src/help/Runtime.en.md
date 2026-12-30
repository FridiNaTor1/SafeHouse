# C++ functions and permissions

Use **Game API** to search by task, C++ name or permission. **This mod** lists functions that match the project manifest. Choose **All languages** to discover functions that require additional permissions.

## Show the player's current control in the HUD

Choose **Bind events** and select a button, or select text in a **HUD Designer** label and insert an input prompt. In a C++ string, type `%{input:` to open the suggestions. Select a button with Enter or Tab. The same text works in HUD messages and canvas labels.

```cpp
sly::hud::message("Press %{input:Cross} to continue");
```

The game resolves each prompt while drawing. The active device, bindings and preferred icon style determine the picture or key name. Reading a press still needs `input.read`. Displaying a message uses `hud.write` and a canvas label uses `ui.draw`. Logs stay plain text. An older host can show the raw token. Count the complete token toward the 48-byte message or 47-byte label limit.

Names are case sensitive. Use `Cross`, `Circle`, `Square`, `Triangle`, `L1`, `R1`, `L2`, `R2`, `L3`, `R3`, `Up`, `Right`, `Down`, `Left`, `Start` or `Select`. Unknown names remain text. Write `%%{input:Cross}` to display the token literally.

## Start with a working project

Choose **Game samples → C++ mods**. Pick Canal Coupe, Canal Taxi or Survey Jetpack. Studio creates an editable copy for your game edition. Choose a new mod ID for your own release. Reusing the ID can make your package an update to the original mod.

## Use Project Explorer

- Use **Ctrl+;** to find a file or path. Type **@sly_mod_update** to jump to the update function. Select **Code** to search your project or the book icon to search SDK headers. Press **Enter** to open a result.
- Click **+ → New C++ class**. Type a class name to preview the header and source paths. Studio creates both files together. Follow the example at the bottom of the new source file to call your class.
- Search for **@turnSeconds** to find the steering setting in Canal Coupe. Right-click a file and choose **Find symbol in this file** to limit the search.
- Right-click a header to add its include to the active source file. Use **Ctrl+Z** to undo. Use the two arrows at the bottom to switch between matching source and header files.
- Right-click a file and choose **Pin file**. The pin filter lists your shortcuts for this project.

## Check missing permissions

Build with **Ctrl+Shift+B**. Studio recognizes specific imports such as reading the camera. Choose **Review permissions** at the bottom of Project Explorer or open **Configuration → Permissions and mods**. If a suggestion appears, choose **Select permissions**, review the checkboxes, click **Apply** and rebuild. Studio can also match known command numbers and service calls in compiled WASM. Check commands that choose an operation at runtime yourself. A suggestion changes your manifest only after you apply it. The player approves permissions separately when enabling the package.

## Add a level

1. Create a C++ project. Open **Permissions and mods → Game API** and search for **level.write**. For portal travel, also request **physics.write**, **player.write**, **player.read** and **entity.read**.
2. Find **SDK Headers → World and missions → level.h**. Open your own **src/main.cpp** and include the header at the top.

```cpp
#include <sly/level.h>
```

3. Search Game API for **level.enter**. The C++ call is **sly::level::enter**. Supply a registered level and a valid spawn. Check the command result on a subsequent update.
4. Open **Samples/sdk/Levels.md** in the Studio directory for a complete two-zone example. Run it in Test World.

## Find the right code

- **commands.h** covers queued requests, settings, input and events.
- Use **scene.h**, **animation.h** and **material.h** for objects, skeletons, clips and materials.
- **gameplay.h** and **story.h** handle interactions, AI, tasks, dialogue and sound in your mod.
- Use **equipment.h** for the character gadget menu and **garage_control.h** for vehicle mods.
- Use **ui.h** and **document.h** to build menus and HUD elements.
- Press **F12** to go to a definition. Keep your own headers inside your project's **include** directory.

## Test and share

Your mod requests permissions in **manifest.json**. Players approve them on activation. Test World uses an isolated profile. Editable projects live in **Samples**. Use **SlyForge.Cli.exe** in the Studio folder to work from a terminal. **SDK · IPC** lists developer tools. To use breakpoints, include **debug.h** and start a dedicated test session with debugging enabled.
