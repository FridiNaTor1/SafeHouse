# Outback Lanterns

Add a violet accent light beside an original lamp in the Outback cave. This example uses the genuine Sly 3 level `o_cave_a` and packages the result as a world mod.

1. On **Start**, choose your extracted **Sly 3 PAL** folder and create a **World mod** project named **Outback Lanterns**.
2. Open **Worlds → o_cave_a**. In the 3D viewport's outliner, search for OID `33726` and select the point light. Press **F** to frame the selection. **Ctrl+D** adds a second light from that record and selects the copy.
3. Open **World tools → Lighting**. Set the copy's colour and strength. A hue of 252°, saturation of 240/255 and value of 200/255 give the violet used in the example. Set **Strength** to **45**. Use **Move** to position the light farther from the original if you want a wider accent.
4. Choose **Save to project** and press **Ctrl+S** to write the `.slyn`. Open **Project → Edit metadata** to give the mod a short description and a PNG cover.
5. Press **F5** for an isolated Playtest. **Export mod** packages the edited world part, original world identity and optional cover into `Outback Lanterns.sly3mod`. Reopen the `.slyn` when you want to move or recolour the new light.

The original light and cave data stay in your extraction. The new light is saved in your mod project. The editor surfaces the point light's stored colour, intensity and falloff. To explore rotation, select directional light `33704` and use **Rotate**.

See the [world editing guide](../../src/help/Worlds.en.md) for selection shortcuts and the export workflow.
