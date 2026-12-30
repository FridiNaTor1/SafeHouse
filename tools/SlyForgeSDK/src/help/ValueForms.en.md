# Custom value forms

A SlyForge project can contain a form defined in JSON. The form controls its own labels, sections and input controls. It edits an existing JSON file in the project.

1. Select the JSON file and choose **Design Value Form** under **Tools**.
2. Edit the layout JSON. Click **Preview** to try its controls, then **Save layout**.
3. Use **Open Value Form** to tune the values. **Apply values** writes to the selected JSON file. Save the .slyn project to keep both files.

## Example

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

Each path points to a value, for example /light/intensity or /lights/0/name. The value in the source determines whether the form uses text, a number or a checkbox. Choices use the same type as that value. A slider requires a minimum and maximum. Define a default for a missing object property. Use optional section and help fields to group or explain controls. Add labelNl, sectionNl and helpNl to supply Dutch versions of those strings.

Jetpack ships with a form for its existing gadget JSON. Edit that form to tailor it to your project, or open a JSON file in another project and create a form for it. The form stays in .slyn. The game receives the values through the mod’s normal export.
