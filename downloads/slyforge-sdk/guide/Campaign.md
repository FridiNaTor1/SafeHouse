# Prototype a campaign scene in Sly 3

Start with one playable scene in an existing Sly 3 level. SlyForge can combine a Lua world hook, supported world edits, and mapped textures in a `.sly3mod`. Keep the editable files and settings in a `.slyn` project. An original campaign with new world entries, playable rigs, missions, or other native behaviors needs matching SafeHouse runtime support for each of those features. [SDK setup](../README.md)

## Build one playable scene

1. Connect your extracted PAL or USA game data on **Start** and create a project. Set a name, author, version, and optional cover under **Project details**.
2. In **Project Explorer → Worlds → Levels**, open the level you want to change, for example Venice (`v_ext`). Open **Objects**, find a placed object, and note the group name, object class, and object ID (OID). Use the same edition for editing and playtesting. For a first level edit, follow the world guide to move one existing object where the change is easy to see. [World and object editing](Worlds.md)
3. Open `scripts/Runtime.lua` under **Scripts**. If the source file is missing, choose **Tools → Add Lua world hook** to create it. Paste the example below, save with **Ctrl+S**, and press **F5** with `v_ext` selected. The hook displays the briefing in the HUD after the level loads.
4. Make a PNG replacement in **Assets → Textures** and map it to an original texture the scene uses. In **Mapped replacements**, compare the original with your project PNG. Keep the original file name as the mapping target. [Texture guide](Shaders.md)
5. Save the `.slyn`, choose **Build → Validate project**, and test with **F5**. Export the `.sly3mod`, enable it for the matching edition in SafeHouse, and revisit the same scene. Check the scene with the package disabled as well. If you target both editions, repeat the test against each installation.

```lua
local Mod = {}

function Mod.on_world_ready(context)
    if context.world == "v_ext" then
        return "Venice Watch: inspect the boats by the canal"
    end
end

return Mod
```

The message is a briefing. To change native objectives or the game's mission state, use the level's native job and task data and its supported Splice workflow. Use the Lua debugger to step through the world hook. [Scripts and Splice](Scripts.md) · [Game API](API.md)

## Plan additional scenes

Use these checks for each feature you add. Assemble and verify one scene before making gameplay depend on a transition to another.

| Area | Data or runtime support | What to verify in a playtest |
| --- | --- | --- |
| World entries and transitions | A registered world, required native data, a player start, and valid exits | Start the scene, enter a second level, then return to the intended world and spawn position. |
| Missions and progress | Jobs, tasks, conditions, supported hooks or Splice, and completion state | Complete a task, save, reload, and resume at the intended objective. |
| Player and NPCs | An actor profile, a mesh, rig, animation clips, collision, and movement or AI | Check traversal, interactions, animations, the camera, and recovery after death. |
| Ships, gadgets, and bosses | Supported native templates or adapters for input, behavior, damage, objectives, and lifetimes | Activate the interaction, complete it, and confirm control returns to the player. |
| Presentation | In-game support for the textures, materials, lighting, HUD, dialogue, and audio you use | Check the intended game views and supported display modes. |
| Distribution | A package ID, target editions, and a compatible runtime | Install in a clean configuration, test enable and disable, and review package conflicts. |

Use GLBs and Lua source as editable building blocks. SafeHouse must load the corresponding native data or register an adapter before separate world, rig, or mission assets can support gameplay.

## Save and share

`MyCampaign.slyn` stores source files, asset edits, and references to the original installation. Open it in SlyForge to keep editing.

`MyCampaign.sly3mod` contains package information, an optional PNG cover, and the supported game changes you exported. Share assets you own or have permission to distribute. Players supply their own game data for the target edition and need the matching runtime for any engine changes.
