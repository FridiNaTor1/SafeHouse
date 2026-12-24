[SlyForge SDK](README.md) / Desktop editor

# SlyForge Studio v1.0.0 for Windows x64

**Windows setup R2** uses Dutch or English based on the Windows display language. If Studio is already registered, select **Update** to keep its folder. Choose whether to create a desktop shortcut and open Studio after setup. R2 updates the installer and uninstaller. You can keep using an existing Studio 1.0.0 installation.

[Download Studio Setup](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-Studio-1.0.0-Setup.exe) · [Install SafeHouse](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SafeHouse-Launcher-Windows-x86_64-Setup.exe) · [Pick a mod for your edition](../../docs/SLY3-MODS.md#choose-a-package)

**Windows publisher** · The two installers use a self-signed certificate named **Mr-Shakos**. Windows may show **Unknown publisher**. [Check your download and see what the warning means](Windows-signatures.md).

## First launch

![SlyForge Studio v1.0.0 in English](media/studio-start-v1.png)

1. Install **SlyForge Studio**. It includes the editor, C++ tools, headers, samples and Playtest runtime. Close Studio and any playtest before updating. Keep your projects in their own writable folders.
2. Install Sly 3 in SafeHouse from your own disc image. Select the extracted folder containing `extraction_manifest.json` in Studio. Use **PAL** for SCES-53409 or **USA** for SCUS-97464.
3. Choose **Settings → Language → English** or **Nederlands**. Your choice changes editor labels. Asset names come from your project and game data.
4. Copy the whole sample folder for your region, including `src`, `include` and `files`, to a writable location. Open the `.slyn` and press **F5**. The test profile is separate from the launcher profile.

## Attach behavior to one guard

![The English level editor with the second guard selected, its inspector and the context menu](media/guard-studio-en.png)

1. Open a level, select **Guards**, and place a guard available in that level. Look for its placement number in the hierarchy. A placed guard uses its original AI when the level activates it. Dropping a mesh as scenery creates a visual object.
2. Right-click that instance and choose **Create C++ script…**, or use **Behavior → Game AI + C++** in the inspector. Accept a C++ project copy if prompted. Studio keeps the source project intact.
3. Open **Go to C++ script** to edit the generated header. **Go to project code** opens the main loop. Keep your edits in your own function. Studio maintains the dispatcher.
4. Press **F5**. Check the activation message for your placement number. Duplicating the guard gives it a new identity. Switch back to **Game AI** to disconnect the callback and keep its source.

[Actor API, companion behavior and boss phases](guide/NPCs.md) · [C++ header map](guide/Headers.md) · [Function index](guide/Function-Index.md)

## Playtest and publish

- **Test World** lets you try temporary placements. Press **N** for inventory, **Tab** for categories, **Ctrl+F** to search and **Enter** to choose. Click to place, press **R** to rotate or **F** to return to play. Open NPC Arena for a programmable example.
- **Level projects** save edits in your `.slyn` project. Editing path points changes the curve. Assigning an NPC route requires its own logic. The Studio atmosphere preview stays with the project.
- **Export** builds a `.sly3mod` with its supported level changes and compiled WebAssembly. A placement patch supports up to 64 new instances per level. Keep edits to pre-existing records separate from patches that add new placement records. Check [the level format](guide/Levels.md) before sharing.
- **Install** in the matching SafeHouse build via **Sly 3 → Mods → Import mod…**. Select the unopened package for the correct disc region. Review the permissions, then choose **Install → Grant and enable** if you trust it. Start the level again and check the same instance.

## Troubleshooting

| Symptom | What to check |
| --- | --- |
| The script actions are disabled | Open the level from Studio with a project connected and select an editable placement. |
| SafeHouse rejects a format 3 package | Use the launcher and reviewer from this release. Check the disc edition and conflicting level patches. |
| Lights or character surfaces flicker with OpenGL | Try Vulkan in the graphics settings and restart the game. Compare the same scene at 1280 × 720 with MSAA off. On Windows with 4 GiB of RAM or less, OpenGL avoids extra texture-array copies by default. |
| The demo is missing | Open the complete example folder for the selected edition. The combined command-line ZIP and the Studio installer are separate downloads. |

Windows lists **SlyForge Studio** separately from older SDK builds. Keep copies of your projects before removing an older editor. [Archived Alpha 6 instructions](Desktop-Alpha-6.md) apply only to that version.
