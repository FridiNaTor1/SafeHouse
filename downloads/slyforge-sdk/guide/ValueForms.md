# Custom value forms

Use a values form to edit an existing JSON file in a SlyForge project. The JSON layout defines its labels, sections and controls.

1. Open a JSON file in **Scripts** and choose **Tools → Design values form…**.
2. Edit the layout JSON. Click **Preview** to try its controls, then **Save layout**.
3. With the JSON file still open in **Scripts**, choose **Values form…**, change the fields and click **Apply values**. Press **Ctrl+S** to save both the layout and the edited JSON in your `.slyn`.

## Create a lighting form

In **Scripts**, open the new-source menu and choose **New JSON file…**. Name it `lighting.json` to create `data/lighting.json`. Paste the following JSON into the source tab and press **Ctrl+S**.

```json
{
  "light": { "intensity": 2.5 },
  "mode": "day"
}
```

With that file selected, open **Tools → Design values form…** and replace the generated layout with this one.

```json
{
  "version": 1,
  "target": "data/lighting.json",
  "title": "Lighting",
  "titleNl": "Belichting",
  "fields": [
    { "path": "/light/intensity", "label": "Intensity", "labelNl": "Intensiteit",
      "widget": "slider", "min": 0, "max": 8, "step": 0.1 },
    { "path": "/mode", "label": "Mode", "choices": ["day", "night"] },
    { "path": "/shadows", "label": "Shadows", "default": true }
  ]
}
```

Choose **Preview** and check for the intensity slider, the day/night selector and a checked Shadows box. Save the layout, then open **Values form…**. Set intensity to `4.0` and mode to `night`, then choose **Apply values**. The JSON now contains the edited intensity and mode, plus `"shadows": true`.

A path is a JSON pointer such as `/light/intensity` or `/lights/0/name`. Each field binds to text, a number or a boolean. `choices` must use that JSON type and include the current value. For a numeric slider, set `min` below `max`. Use a `default` to add a missing property to an existing object. Use optional `section` and `help` strings to group or explain controls. `titleNl`, `labelNl`, `sectionNl` and `helpNl` supply Dutch translations.

Create the editable [Survey Jetpack sample](../samples/jetpack/README.md) to try a form connected to a game feature. The layout stays in the `.slyn` project. When you export a supported game definition such as the jetpack, the mod receives its edited JSON values.
