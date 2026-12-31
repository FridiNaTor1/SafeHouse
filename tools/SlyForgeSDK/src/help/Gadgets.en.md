# Jetpack HUD and translations

Open **Project → Mod examples → Outback Survey Jetpack**. In the project overview select **Variants and HUD**, or choose **Tools → Gameplay and HUD → Custom gadgets…**. The first block previews the fuel gauge. Toggle **Fuel percentage** and **Heat meter** to decide what players see. The gauge shows the control assigned in the game and follows keyboard remapping.

The other fields tune fuel capacity, fuel use and recovery, heat and cooldown, lift, maximum climb speed and optional sounds. Sound IDs refer to the current level’s sound bank.

Choose **+ Jetpack** to add another variant and give it a stable ID. Variants have separate values and can be bound to separate buttons. The full identity combines the mod ID and the variant ID.

Open **Values form** to see a form defined by this project. **Design values form** opens the layout JSON. Each field’s path points to a value in the gadget JSON. Edit the label, help, grouping or input type in the layout. Applying a value updates the gadget JSON. The layout travels with the editable project.

For start, stop and overheat, choose **Choose WAV…** or drag a WAV onto that sound slot. Use 16-bit PCM, mono or stereo, 8–48 kHz, up to 10 seconds and 4 MiB. SlyForge copies the file into the project and embeds it in the mod export. An attached sound takes priority over the sample ID. With no overheat sound, the game uses the stop sound.

## Translate the menu text

1. Choose **JSON and languages…**. Select a language and click **Add translation** to add an editable entry.
2. Edit the language’s name and description in the localized object. The top-level name and description are the fallback.
3. Use **Apply JSON**, then **Apply to project**. Save the project. Exports carry the same definition in the mod package.

SafeHouse reads the language selected for game text. A language pack can match its own lowercase code, such as nl-be. For the built-in languages, use codes such as en, nl, fr, de or es.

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

## Try the package in the game

Press **F5** in SlyForge. If you have not selected a level, the SDK opens v_canal. Open the game’s gadget menu with **Select**, highlight your jetpack, and press **L1**, **L2** or **R2** to bind it. Close with **Triangle**, then hold the assigned control to rise. The game saves the binding. **Export mod** builds one PAL and USA package for a new standalone Jetpack project. Projects with original level files or existing regional restrictions keep their own edition. SafeHouse supports the configurable HUD and translations when the runtime reports sly3-gadget-hud:1.

Edit flight settings in the Jetpack JSON or the values form. Engine source is available separately in **Settings → Platform Developer** mode.
