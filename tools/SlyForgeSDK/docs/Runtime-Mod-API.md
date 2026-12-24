# SlyForge runtime mod API for Sly 3

This specification covers SafeHouse's native Sly 3 runtime. A mod can alter a world by supplying compatible game data or use supported runtime hooks. A SlyForge project contains editable source. The SDK builds a separate, region-compatible `.sly3mod` that SafeHouse can install.

## What works today

| Status | Capability | Where it runs |
|---|---|---|
| Verified | Import and enable or disable `.sly3mod` packages. Report overlapping replacement paths and which package wins. | SafeHouse launcher. The runtime reads the extracted, enabled package. |
| Verified | Replace an original texture by its exact size and hash, or move an existing world object. Keep source installation files intact. | SlyForge SDK exports replacement files. SafeHouse loads them. |
| Verified | Receive `world.ready` in Lua and show an authored HUD message. | SafeHouse Lua API 1 in the original `v_ext` on PAL and USA. The SDK builds the [Venice Watch sample](../samples/runtime/VeniceWatch.lua). |
| Verified | Pause the Lua world hook, step, read scalar locals and the call stack, and jump to a runtime error. | SlyForge's debugger and the actual SafeHouse game in the isolated PAL preview. |
| Native support | Override localized text and language files. Author links from existing use objects to a task, existing script or state machine. Validate original Splice. Preserve progress for editor-created tasks. | SafeHouse runtime and native world editor. These workflows need their own SDK integration and end-to-end fixtures before they receive a verified badge. |
| SDK authoring | Import authored GLB, edit materials and bind positions, play animations, edit existing translation keys and save the edited GLB. | The SDK. An edited rig or clip is an authoring asset until the corresponding runtime adapter exists. |
| In progress | Direct SDK authoring for native links and a library of callable, documented native capabilities. | The underlying editor commands and examples already exist. An entry becomes available in the SDK when its wrapper, diagnostics and Playtest fixture pass. |
| Design | New HUD widgets, contextual in-game Mods actions, character replacement or spawning via a supported adapter, custom animation registration, first-class scripted object actions, built-in gadget notifications, ship and boss authoring. | The runtime contracts and acceptance tests below are proposals. Existing packages cannot call these proposed hooks. |

The package reader and ordering rules are in [platform/mod_package.h](../../../platform/mod_package.h). Sly 3 resolves the package directories in [disc.cpp](../../../Sly3-Release/disc.cpp) and accepts `--mod-package DIR` in [main.cpp](../../../Sly3-Release/main.cpp). Sly 3 consumes `custom_tasks`. The current runtime consumers of `new_worlds`, `map_states`, `entries` and `guests` are in [Sly 2's disc.cpp](../../../Sly2-Release/disc.cpp). Listing these shared manifest fields in a Sly 3 project does not activate that support. See [SafeHouse's modding guide](../../../docs/MODDING.md) for the native editor workflow.

### A loadable overlay

This example describes the PAL Venice Bouncer fixture. Supply the actual editor-produced part and the actual source-world hash for your installation. The values below come from the verified PAL `v_ext` example. The example contains no original game files.

```json
{
  "format": "safehouse-mod",
  "format_version": 1,
  "id": "slyforge.venice-bouncer",
  "name": "Venice Bouncer Move",
  "version": "1.0.0",
  "game": "sly3",
  "regions": ["Europe"],
  "files_format": 3,
  "worlds": [
    {
      "path": "Worlds/v_ext/v_ext.world.json",
      "record": 3,
      "fnv64": "cd379d81af131f1d"
    }
  ]
}
```

In the ZIP, put `mod.json` at the root and the generated patch at `files/Worlds/v_ext/World/002 v_bouncer/Objects.bin`. The sample moves the region's Bouncer to X = 125 and checks the position after reopening. [Build the example from your PAL installation](../samples/world/Build-VenicePatch.ps1)

For a pure texture example, use the same package structure with `files/Textures/<width>x<height>_<hash>.png` and the target edition. A package can contain both original world-part and texture overlays. The launcher installs a package directory, and the game resolves the files from that directory. [Texture pack example](../samples/texture-pack/mod.json)

Use the install's exact `Europe` or `USA` value, file paths and source hashes. A format-1 Sly 3 runtime currently passes `0` as its expected `files_format` when resolving packages. A generated hash records the expected source, but this runtime path does not enforce it. For world edits, the SDK and launcher must report edition, converted-format and hash mismatches before Playtest or export claims compatibility. Native `--world-check` checks the conversion against the original disc.

## Executable Lua package

The SDK local source `scripts/Runtime.lua` becomes `scripts/main.lua` in a ZIP-based `.sly3mod`. The package uses the ordinary metadata plus these fields.

```json
{
  "format_version": 2,
  "runtime": { "api": 1, "entry": "scripts/main.lua" },
  "cover": "cover.png"
}
```

`cover` is optional. Its PNG and `mod.json` live at the package root. The enabled loader calls `on_world_ready(context)` when the selected world has loaded successfully. The module returns the table that contains the function. `context` contains `world`, `record` and `region`. Return a string of up to 80 printable ASCII characters for the HUD or `nil` for no message. Each package has its own VM and the instruction and allocation limits are enforced in the native callback. [Runtime implementation](../../../Sly3-Release/modlua.cpp)

The SDK checks `--mod-api-version` for `sly3-lua-api:1` before Playtest. The debugger checks `--mod-lua-debug-version` as a separate capability. The debugger runs the same native hook as Playtest and attaches only to the project package in the isolated preview session. Use the Lua workflow in [the SDK handbook](../src/help/Scripts.en.md).

## Next native mission tools

1. **Expose the native link tools.** In an existing world, select a use object and connect it to an existing task, an existing script, or an object's state machine. The native editor accepts `link:task:TASK_OID:STATE`, `link:script:SCRIPT_OID` and `link:sm:OBJECT_OID:MACHINE:STATE`. It validates selections in `FAddLink`. Expose those typed choices and the matching target browser in SlyForge. Build the resulting world part in an isolated editor project, run native Splice validation if applicable, then verify the interaction in the game. [Editor commands](../../../editor/game/editor_shell.inc) · [Link validation](../../../editor/game/editor_options.inc)
2. **Support native mission events.** Queue `task.changed` after the actual Sly 3 state change in `SetTaskState3`, during the same controlled dispatch phase. Provide the task and job identities, prior and resulting states and world generation. A mod can then connect its HUD reminder or a contextual activation action to a real native objective. [Sly 3 task state](../../../Sly3-Release/game/task3.cpp)

A callback is observational at first. Requests to change game state go to a command queue, validate again against the current world, and execute at the next safe point. This keeps callbacks out of native object creation, transition and task-update stacks.

## Runtime and package contract

- **Compatibility.** Format 1 serves ordinary overlays and format 2 declares executable Lua API 1. The loader checks supported versions before applying the package. Future capabilities also need explicit negotiation between the SDK and the running game during Playtest.
- **Names and references.** Use a unique package ID such as `author.venice-workshop`. Prefix every new logical asset, menu action, recipe and widget ID with that package ID. Resolve native objects by game, edition, converted installation, world record/code and native object identity. Validate expected group/class when available. Resolve native task, animation and gadget IDs through an edition-specific adapter or verified alias table. Logical IDs never become unrestricted paths.
- **Loading.** Before launch, validate safe relative paths, the manifest game and region, matching source-world guards, dependency versions and the package's declared capabilities. Resolve package order before registering any assets or hooks. A later file overlay wins under existing SafeHouse rules. A file-level collision covers the whole replacement part even when the mods edit different objects. Reject duplicate new logical IDs and explain missing or disabled dependencies. Show winning and losing package names in the launcher and API diagnostics.
- **Isolation.** Playtest creates a separate profile with its own save and package folders. The runtime treats installation files as read-only. Compiled packages must contain their manifest and requested overlay, with no machine-specific absolute paths. Save state, when introduced, is namespaced by package and schema version in the isolated slot or the game's existing mod sidecar. Disabling a package stops its hooks on the next launch and leaves base saves intact.
- **Execution.** Splice stays the native world script format. SDK Lua syntax checking currently uses MoonSharp. The SafeHouse Lua API 1 VM executes the optional entry in a separate, bounded environment per package. It exposes the world hook and selected standard libraries. A fault disables the package's hook for the session and logs a location when Lua can supply one.
- **Lifetime.** A world has a generation ID. Despawn and transition invalidate handles, queued actions targeting the old generation, and world-scoped HUD elements. Suppress gameplay-changing mod actions in boot, transitions, incompatible scripted sequences or unsupported multiplayer modes. Return a localized reason so the SDK and game can report the same restriction.

## Domain contracts and shipping checks

Each proposed extension below needs a real runtime handler, a discoverable contract, an authoring example and separate PAL and USA Playtest evidence. The world-ready HUD message is the existing first implementation of the HUD contract.

| Domain | Proposed first contract | Existing engine owner | Acceptance for a supported badge |
|---|---|---|---|
| HUD | On successful world readiness, register a package-owned text slot with an ID, text or localization key, constrained anchor, visibility conditions and bounded lifetime. Set text through a typed request. | `InitHudWidgets`, `UpdateHud` and `DrawHud` in [hudwidget.cpp](../../../Sly3-Release/hudwidget.cpp). Existing text replacement is in [textmod.cpp](../../../Sly3-Release/textmod.cpp). | Text and safe anchors work at verified aspect ratios, pause and transition cleanly, and leave the base HUD intact when the mod is disabled. Compare masked or split views before enabling those modes. |
| Contextual Mods menu | Show actions registered by enabled, compatible packages. Each action names a supported typed command plus world, optional native objective predicate, repeat policy and optional confirmation. Show why a registered action is unavailable. | Integrate a dedicated local screen through [frontend.cpp](../../../Sly3-Release/frontend.cpp), [HUD widgets](../../../Sly3-Release/hudwidget.cpp) and gameplay input ownership in [game.cpp](../../../Sly3-Release/game.cpp). Check actual native task state through [task3.cpp](../../../Sly3-Release/game/task3.cpp). | An action is gated to the intended scene and objective, controller and keyboard focus return to the game, invalid requests trigger no game mutation, and disabling the mod removes the action. An action can instantiate a registered scene object, while replacing installed overlay files still requires a reload or restart. |
| Objects | Resolve an existing instance through a scoped reference or place a spawnable, declared native template at an inspected transform. Commands carry world generation, template identity, position and rotation, with explicit coordinate-space conversion. | Native placement and options in [editor_shell.inc](../../../editor/game/editor_shell.inc) and [editor_options.inc](../../../editor/game/editor_options.inc). Existing template spawners use `PloSpawn` in [spawner.cpp](../../../Sly3-Release/spawner.cpp). | An existing template spawns exactly once, collides, saves only through an explicit package-owned rule, and is cleaned up through native lifetime handling. Refuse missing group, unresolved reference or unsupported template before mutation. Keep the existing movement overlay verified independently. |
| Characters | First expose an inspected native profile, and then support one verified native character template as an opt-in replacement or spawned instance. Declare base archetype, rig and animation compatibility, playable/NPC intent and required world resources. | Native player and actor behavior in [player3.cpp](../../../Sly3-Release/player3.cpp), [actor.cpp](../../../Sly3-Release/actor.cpp) and [pccharacter.cpp](../../../Sly3-Release/pccharacter.cpp). Existing model import support is disabled for Sly 3 in [editor_game.h](../../../Sly3-Release/editor_game.h). | Both editions load a supported replacement with compatible hitboxes, controls or AI, rig, camera and appearance. Reject a mismatched model or unsafe scene. Original actor behavior returns when the package is disabled. |
| Animation | First list and play an existing compatible native clip on a permitted actor. Later accept converted clips with a skeleton fingerprint, channel mapping, root-motion policy, looping/blending and resource limits. | Native animation records and updates in [anim.cpp](../../../Sly3-Release/anim.cpp), `SetActorAnim` in [actanim.cpp](../../../Sly3-Release/actanim.cpp), and `PlayActorScriptAnim3` in [player3.cpp](../../../Sly3-Release/player3.cpp). | Compare clip events, loop timing, root-motion placement and end-state recovery in both editions. Reject a mismatched skeleton or unsupported bone channel before playback. Preview success in the SDK alone is insufficient. |
| Built-in gadgets | Start with read-only notification of an accepted native ability start/end and an inventory view. If a request API follows, accept a verified built-in alias and actor handle. Use the original ownership, available-power, cooldown, input and mission restrictions. | `StartAbility`, `EndAbility`, `SetAbilityState` and `UpdateActorAbilities` in [gadget.cpp](../../../Sly3-Release/gadget.cpp). | A supported ability behaves identically to native input, rejected activations produce no start event, and save/inventory remain correct after the package is removed. Author a separate contract before allowing any brand-new gadget implementation. |
| Pirates ships | First expose a verified existing ship actor in its native Pirates scene. The authored data selects a compatible hull/role, the permitted existing cannon profile and a bounded HP profile. A contextual action may spawn or replace only the acknowledged template at a validated water anchor. | Reuse [ship3.cpp](../../../Sly3-Release/game/ship3.cpp), [ship3.h](../../../Sly3-Release/game/ship3.h) and [water.cpp](../../../Sly3-Release/water.cpp). Locate each exposed field against the selected edition's native data before adding it. Editor option fields and runtime structure members have separate roles. | In a real Pirates scene on PAL and USA, verify player/NPC control as intended, water alignment, correct cannon firing/reload/damage, HP display, destruction and restoration after reload. Reject unsupported templates, wrong scene, invalid HP/cannon profiles and orphaned objectives. |
| Boss encounters | Bind a world-scoped boss actor, its native entry task and completion task, a health profile and ordered phases. Each phase has a condition plus validated state/clip and a native behavior reference. Start by editing one existing encounter through native tools, then allow authored profiles against verified actor families. | Native job and task linkage in [task3.cpp](../../../Sly3-Release/game/task3.cpp) and [editor_mission.inc](../../../editor/game/editor_mission.inc). Native script execution and validation in [scptgame3.cpp](../../../Sly3-Release/game/scptgame3.cpp), [spliceglue.cpp](../../../Sly3-Release/spliceglue.cpp) and [editor_script.inc](../../../editor/game/editor_script.inc). | Start from the intended mission checkpoint, progress through all phases exactly once, resume correctly after death or reload, and complete the native mission once. Verify health updates and expected animation transition. Reject missing actor, dangling OID, duplicate phase, invalid phase order or incompatible Splice reference. |

For a first design-level ship example the UI would show `Template → Cannon profile → Health → Activation`. The package records logical IDs and a target world/objective. The adapter binds those values to verified native fields for each edition. It is the only layer allowed to translate a health value into game data. Fail validation when a field or range has not been verified. This example only becomes an exportable mod after the ship acceptance checks pass.

For Pirates, the native `SHIP` class is `0x58`. The source's cannon option `1989` associates a side, relative cannon object OID, muzzle child OID and firing state-machine OID, with up to six cannons per side. The current ship source reads health-related options in the `1963–1971` range. These are implementation references for the adapter. A supported preset must still prove the option meaning, units and selected ship/resource references against both editions before writing game data. [Native ship implementation](../../../Sly3-Release/game/ship3.cpp)

For a boss phase, use explicit trigger and action fields such as a descending health threshold, a checked native state-machine reference, an animation chosen from that actor's rig, and an existing Splice handler selected from its group. Native task activation and completion remain owned by the game's task manager. The Outback encounter is one concrete investigation target. The original boss script has OID `2870`, and the native dart proxy reads its running state to set Bentley's dart speed. Preserve this dependency when editing the encounter. For a first playable example, inspect its actual actor and task records, then change one verified transition. Free-form phase graphs and new bosses require an adapter that can serialize their complete native records. [Outback boss script integration](../../../Sly3-Release/game/scptgame3.cpp#L1465)

## Project starters

The new project screen should allow a blank project or any combination of starters. A single `.slyn` can hold a character, animation, gadget, ship and encounter. Each starter adds properly namespaced example assets and opens its first task in the editor. It does not configure the actual game until the user chooses the installation and binds the required game references.

| Starter | First supported or explainable action | Proposed workflow |
|---|---|---|
| Gadgets | Inspect a built-in ability and configure a native use-object link. | Bind an allowed ability to a contextual action and test native availability and activation. |
| Characters and animations | Import an authored GLB, inspect a rig and preview a joint move with the sample. | Bind a compatible native actor or animation and validate playback in the selected edition. |
| Shaders | Edit and run the authored standalone GLSL preview. Use an ordinary texture overlay for a verified visual mod. | Add a versioned material adapter with restricted uniforms, platform checks and a default fallback. Existing native shader sources belong to the game renderer. |
| Boats | Place the authored boat as a project model, or inspect a native Pirates-world object and build an existing-object patch. | Pick a native ship template, cannon profile, health and water anchor, and bind a context-sensitive activation. |
| Boss fights | Open an existing task/script example with native validation steps. | Bind actor and mission, edit and test phases, then export a native region-bound overlay. |

Starters should offer a short first-success path and leave detailed inspection available as an advanced option. Adding another discipline later preserves the current project's assets, target regions and namespace. Optional starter guidance belongs to the project editor, while the mod export contains only verified runtime content.

## Reference and beginner workflow

- A searchable reference entry should show its status, execution environment, compatible editions and minimum runtime, parameters and units, suggested editable values, expected errors, conflicts, and a linked fixture. The same catalogue should drive hover tooltips, API completion, generated forms and Playtest checks.
- Use the exact capabilities registered for the selected target to drive SDK completion and diagnostics. Validate JSON shape and cross-references against that catalogue, use MoonSharp for SDK Lua syntax, and report native `scriptcheck` diagnostics for Splice. Preserve the native command's source line when available. Run authoring examples through an SDK test harness and game examples in an isolated SafeHouse profile before marking them verified.
- Put each workflow on a repeatable path. Start with a preset, bind an engine asset or native object through a filtered picker, run the correct validator, show changed paths and detected conflicts, test in an isolated profile, then export. Have the validator say which checks ran in the SDK, native editor and actual game.
- Start with the texture replacement, Venice object move and Venice Watch world hook. Each authoring sample describes where it can be run and which native capability it uses. [Authoring samples](../samples/README.md)
