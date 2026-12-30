# Jetpack settings, HUD, and translations

Create a **Custom gadget · Jetpack** project, or follow the Survey Jetpack guide to play the PAL or USA sample package and create an editable project from SlyForge's built-in example. [Survey Jetpack sample](../samples/jetpack/README.md)

## Choose the character for a WASM ability

In the ability definition, set the character field to one of the values below. The game places the approved ability in the original gadget grid for that character. Assign L1, L2 or R2 in the grid. Unbinding a slot stops activation through that button. Each character keeps separate assignments.

| Character | Value |
| --- | --- |
| Sly | sly |
| Bentley | bentley |
| Murray | murray |
| Custom character using the Sly rig | custom: followed by the character ID |

Each behavior.2 package supplies one definition. Include the equipment.write permission to let the mod manage its own entry with the gadget helpers in [commands.h](../samples/sdk/include/sly/commands.h). The gadget.read permission inspects stock items. See [Mod settings](Mod-settings.md) to expose fuel, cooling and custom parameters to players.

## Set up the jetpack

1. Choose **Variants and HUD** in **Project Overview**, or choose **Tools → Custom gadgets…**. Toggle **Fuel percentage** and **Heat meter** to preview the gauge. In the game, the gauge shows the assigned control and follows keyboard remapping.
2. Set fuel capacity, fuel use and recovery, heat and cooldown, lift, and maximum climb speed. Choose **+ Jetpack** to add a variant, then give it a stable ID. Variants have separate settings and can be bound to separate buttons. The mod ID and variant ID together identify a gadget.
3. Use **Choose WAV…** or drag a WAV onto the start, stop, or overheat slot. Each WAV must be 16-bit PCM, mono or stereo, 8–48 kHz, and at most 10 seconds and 4 MiB. SlyForge copies the file into the project and includes it in the export. An attached sound takes priority over the sample ID from the current level's sound bank. If you leave the overheat sound unset, the game uses the stop sound.
4. Choose **Apply to project** and save with **Ctrl+S**.

Open **Values form** in the project overview to edit settings through the project's form. Choose **Tools → Design values form…** to edit the labels, help text, groups, or input types. A path such as `/fuelCapacity` points to the matching value in the gadget JSON. Applying the form updates the gadget JSON. The form layout travels with the editable `.slyn` project. [Values form guide](ValueForms.md)

## Translate the gadget menu text

1. Open a variant and choose **JSON and languages…**.
2. Select a language and click **Add translation** to create its entry. Under `localized`, edit the language's `name` and `description`. The top-level `name` and `description` provide the fallback.
3. Choose **Apply JSON**, then **Apply to project**, and save. SlyForge includes the definition in the mod export.

SafeHouse uses the selected game-text language. Built-in language codes include `en`, `nl`, `fr`, `de`, and `es`. A language pack can match its own lowercase code, such as `nl-be`.

Use the fields below as a starting point. In an existing variant, merge the keys you want to change and keep the definition's other settings, including any model and sound attachments.

```json
{
  "schema": 1,
  "behavior": "jetpack",
  "name": "Survey Jetpack",
  "description": "Reach ledges in short bursts.",
  "fuelCapacity": 80,
  "showFuelPercent": true,
  "showHeatMeter": true,
  "localized": {
    "nl": {
      "name": "Verkennersjetpack",
      "description": "Bereik richels in korte vluchten."
    },
    "fr": {
      "name": "Jetpack de reconnaissance",
      "description": "Atteignez les rebords par petites impulsions."
    }
  }
}
```

## Test and export

1. Press **F5** for a level playtest. With no level selected, the Jetpack project defaults to Venice (`v_canal`). Choose **Build → Test world** to try the gadget on a flat floor.
2. While playing as Sly, press **Select**, highlight your jetpack, and press **L1**, **L2**, or **R2** to bind it. Press **Triangle** to close the menu and hold the assigned control to rise. The game saves the binding. Try a short burst and wait for fuel and heat to recover.
3. Change the game-text language and repeat the test to check the menu translation and fallback. The configurable HUD and gadget translations require a SafeHouse runtime with `sly3-gadget-hud:1`.
4. Choose **Export mod** to create the `.sly3mod` for the selected edition. Keep your `.slyn` project for future edits.

The handbook's **Jetpack runtime (C++)** explains the native flight functions. To change the flight code, use **Flight behavior · C++** in Project Explorer with a separately obtained matching SafeHouse checkout. The checkout contains the implementation at `Sly3-Release/gadget.cpp`. Engine changes require a rebuilt runtime. A new gadget behavior needs a runtime adapter to read its settings and run its behavior. [SDK installation and C++ workflow](../README.md)
