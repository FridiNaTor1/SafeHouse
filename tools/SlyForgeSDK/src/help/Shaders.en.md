# Materials, shaders and texture packs

Open **Shader Studio** above to return to the source of your current shader project. To start fresh, choose **Project → New shader project**. Pick **Blank GLSL**, **Studio Look** or **Cinematic v2** if that sample is installed. The online editor has a separate button.

## Check the effect before a playtest

1. Create a new shader project for this test. In the editor, choose **Examples → Luna Notte**. Fix the preview time, pick one still image and move the divider to compare the original and the result.
2. Change only the intensity from 0% to 65%. Check bright edges and dark areas. An unchanged picture can mean the GLSL look is disabled or the preview cannot reproduce your custom code.
3. Run **Check GLSL**. Compilation checks the source. Use a compatible SafeHouse playtest to check the actual game output. Effects that depend on scene data need the game.

## Edit Luna Notte

1. Press **Ctrl+O** and choose your shader project’s `.slyn`. Keep a copy before experimenting. Use **Tools → Shader Studio** to return to the source. When your project includes **src/post.frag**, the handbook offers a button that opens that file directly.
2. Select **Examples → Luna Notte** to start over. This replaces three GLSL files and the intensity setting together. **Ctrl+Z** restores them in one step. For an existing look, edit the sliders or numbers instead. Try 65% intensity and a radius of 4 px. Use **Reset** for the look defaults or the arrow beside one number for its individual default.
3. **Preview** compares RGB colour on a local image, a synthetic quay or a game still. With a linked installation, choose **Capture · Venice** or the name of your selected level. The bundled OpenGL runtime takes an isolated capture without mods. The slider between the images moves the divider independently. A pinned time makes Ripple repeatable. A stored frame may include the HUD. The colour approximation recognises the shipped kernels and their bound values. A custom shader requires a game test.
4. Edit `sfShade(rgb, uv)` in `post.frag`. Keep the `// @sf` lines for the controls you need. If one disappears or becomes ambiguous, restore that line to use its slider again. Comments and other handwritten code survive slider changes. Shared helpers belong in `common.glsl`. Without local libraries, the two files share one bounded loop with a literal limit of 1–8. Each source file can use up to 16 KiB in UTF-8. The encoded shader section, including its name, must fit in 64 KiB.
5. Press **Check GLSL** or **Ctrl+Enter**. The bundled checker checks the source policy and compiles Vulkan GLSL 450 to SPIR-V in a separate process. Select a diagnostic to jump to the offending line. You can cancel a pending check or save a broken draft for later repair.

## Make a v2 copy

Choose **v2 copy…** in the inspector and select a folder outside the source project. SlyForge creates a separate project and adds `src/pipeline.json`. Its mod uses the `slyforge.shaders.2` section. Before export, check that the receiving host supports v2. Keep the original v1 project as well.

1. Select the technique and choose **Add pass**. Choose a pass under **Local colour reference** or **Game data required**. Use the arrows to move a pass. Uncheck a pass to remove it while retaining its settings. Keep at least one active pass. The GLSL look always comes first when enabled. Depth effects stay dormant with the original raster technique. World lighting requires hybrid or software tracing.
2. Expand **Multiscale glow** or **Local lights** to adjust the corresponding parameters. The arrow beside a value restores its default. The multiscale blur radius is independent of the GLSL look radius. **Ctrl+Z** also undoes pass order and JSON edits.
3. Compare the GLSL look, multiscale glow, colour grade and lens effects on the local quay. The game is required for intermediate views after a pass that uses game data. The preview buffer selector is local. The **Game output** view is saved in the mod. Choose **Final image** before export.
4. Choose **New variant…** to try a recipe such as **Soft glow** in a separate project. The copy keeps your technique, GLSL, debug view and any settings outside the recipe.
5. Choose **v1 copy…** to make a portable version and review the warning. The copy uses the three original GLSL files and intensity. A disabled GLSL look becomes active again. The v2 passes and debug output remain in your separate v2 project. The three sources must pass the v1 check without libraries.

## Use a 3D LUT

Add **Colour grade** in v2, expand it and choose **Import 3D LUT…**. Use an SDR sRGB table with 2 to 65 samples per axis in a UTF-8 file up to 12 MiB. Avoid 1D curves, HDR and log tables.

After confirmation SlyForge stores a **9 × 9 × 9** table with 8 bits per channel in your project. The original .cube stays intact. **3D LUT mix** adjusts the blend. The table remains stored and inactive at zero or without the pass. Remove the table with **×** before making a v1 copy. **Ctrl+Z** restores the last edit.

## Place point lights

In v2 open **Local lights → Point lights → New**. Give the light a unique ID and select its game world. Enter coordinates in centimetres with Z as height. Choose the radius, sRGB colour and power. Use **Add to list** to prepare another light. **Apply** writes your edited list to the design. **Ctrl+Z** restores the whole edit.

A project can store 128 points. The game selects lights within a shared budget for each view. Choose a technique with depth and test with F5 in the selected world. Disabling the pass retains your points. A v1 copy requires removing them first. Save your v2 design before doing so.

Use **Pick from capture…** to select a surface from a private F5 .sfcapture with depth. A PNG or the example quay has no usable depth. Click a surface or move the crosshair with the arrow keys. Hold Shift to move faster. Press Enter or Space to measure. Sky or missing depth leaves the choice disabled. **Use surface** copies the measured position. **Use lamp** takes the separate proposal, initially 50 cm higher. Adjust the height first or refine any coordinate afterwards. **Apply** stores only the point data in your design. The light stays at those coordinates even if the object moves.

Enable **Preview lamp** to see your proposal on the captured geometry. Adjust height, radius, power and sRGB colour. Turn it off to compare with the source. This local view computes only the diffuse light from this lamp at the current light gain and shader intensity. It excludes other lights, specular effects, shadows, bloom and styling. Use F5 in the selected world for the full result. **Use surface** keeps your existing light settings. **Use lamp** takes the proposed position and settings together.

Set **Geometry shadows** above zero. Enable **World lighting** with hybrid or software tracing. **Game lights** shows up to four shadow candidates per view. When geometry is unavailable or a ray test is incomplete, **Contact shadow** can take over if enabled. **Lamp shadows · unknown** means there is no per-pixel measurement. A `.sfcapture` contains no shadow measurement.

## Add a local GLSL function

In v2 choose **GLSL libraries… → Enable → Example**. Applying this for the first time creates a separate project. The function `glow` lives in `lib/glow.glsl` and the include goes at the top of `post.frag`. Call `glow(rgb)` inside `sfShade` at the point where you want to change the colour. Select a diagnostic to open the corresponding line. After **Apply**, **Ctrl+Z** undoes a library edit together with new includes.

Libraries are text inside `pipeline.json`. Choose up to eight unique names of 1–32 lowercase letters, digits or `_` starting with a letter. The entire file must fit in 16 KiB. Use every library and include it once per stage. `common.glsl` and `post.frag` share a stage. Avoid cycles. Earlier v2 hosts reject this extension.

## Test in the game and restore

Connect your PAL or USA installation and choose the test renderer. **Auto** retains the existing fallback. Press **F5**, inspect the permissions and approve only your intended build. **Live Game** shows that game window. The inspector reports the renderer once the game confirms the effect. Compare **Studio Look** and **Off** under **Shaders**. The game applies the shader before the HUD. Native depth, world position and the eight v1 lamp records require real game data.

For v2 use the full kit with matching runtime and shaderc files in WorldEditor and GuestRuntime. Without Live GLSL, restart F5 after edits. The light panel reports which lamps reached the renderer. Only a known pixel contribution confirms that a light affects the image.

Choose **Save F5 capture…** to examine depth and lights in the browser lab. Pick a new local `.sfcapture` file outside your project. You can cancel the request before launch. Start F5, review the permissions and keep the game open until Studio confirms the save. This one test uses native resolution with MSAA and upscaling off. The capture contains pre-HUD scene colour, depth and submitted lights for view 87 after startup or a camera cut. Keep it private. Open it from the lab’s frame menu to inspect a still image with reconstructed normals and direct lighting. Check the full effect in the game.

**Live GLSL** is optional for one F5 session. Start with the bundled Shader Studio starter and its original C++ and permissions. Enable the checkbox before launch and review the prompt. With v2, wait for the renderer to confirm the pipeline and any requested capture to finish. Older hosts without this confirmation can play the approved package with F5. Restart F5 to test their next revision.

Use **Apply** to check and send the three shaders to the temporary profile. V2 sends pipeline.json in the same revision, including its libraries, colour table and point lights. Wait for confirmation before editing again. **Package** restores the approved version in the game and keeps the editor changes. For a different intensity restart F5. Use ordinary F5 for other C++ or permissions. Closing the game removes the test profile.

Edit your author and version from the inspector. Save the **.slyn** to keep editing on desktop or reopen it in the web lab. **Export mod** builds a playable **.sly3mod**. It shares the `shader-engine` slot with other Shader Engine packages. Back up the existing package and settings before accepting a replacement. Review and enable the desired package in SafeHouse, then choose **Studio Look**. To undo an installation, choose **Off**, disable the replacement and restore your previous package and selection.

## Inspect a material in the native SDK

1. Open the Harbor demo and choose **Assets → GLB models**. Select a model and open **Material and UV**. This pane displays the UV layout, material selection and embedded base color image. The unmodified demo GLBs use flat material colors. Import a textured GLB from the [model guide](./Models.en.md) to check a texture on the mesh.
2. Use **Unlit** to inspect the base color without preview lighting. Turn on **UV grid** to check how evenly its squares map to the mesh. Choose a material swatch if the model has more than one material.
3. Open **Assets → Textures** and select **purple-fabric-albedo** from the design kit, for example. Switch between RGBA, R, G, B and A to inspect the PNG. The corresponding **purple-fabric-normal** is a separate sample file. The WPF viewport uses `baseColorFactor`, `baseColorTexture` and relevant alpha settings for a simple material preview. Normal maps, metallic/roughness, water animation and shader code are outside this material preview. [Native material preview](../../native/SlySdk.Native/GltfBaseColor.cs) · [glTF materials](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#materials)

The locally prepared PAL assets combine two original texture palettes for their base color. This gives a neutral preview of the colors. The game can apply its own lighting, fog, filtering and other passes during rendering. [PAL texture attachment](../../tools/Attach-LocalPalPreviewTextures.py)

## Export a replacement texture for SafeHouse

1. Connect the intended SafeHouse Sly 3 installation. Open **Textures** and choose **Import PNG…**. For a first test, use a copy of `purple-fabric-albedo.png` or edit your own image and save it as a PNG.
2. Choose **Map to a game texture…** and select the exact original PNG from that installation's `Textures` directory. SafeHouse identifies the original texture by its file name, which contains its original dimensions and a sixteen-digit hexadecimal hash. Choose the name from your own installation. The replacement image can have a different file name.
3. Choose **Export texture pack…** and save the package as `Harbor-Textures.sly3mod`, for example. The SDK creates a ZIP with a `safehouse-mod` manifest named `mod.json` and replacements under `files/Textures/`. Regular project export uses the separate `slymod` format.
4. Add the texture pack to your SafeHouse play profile and check the game and region. Play the scene that uses the original texture. If multiple packages replace the same texture, check load order and test with one replacement active. SafeHouse uses the later replacement, and a loose file in `Mods/Textures` takes precedence. [Texture pack exporter](../../native/SlySdk.Native/SafeHouseTexturePack.cs)

Save your texture mappings in a `.slyn` project if you plan to update them later. This PowerShell example reads the exported ZIP and lists its region and replacements.

```powershell
Add-Type -AssemblyName System.IO.Compression.FileSystem
$file = (Resolve-Path -LiteralPath '.\Harbor-Textures.sly3mod').Path
$archive = [IO.Compression.ZipFile]::OpenRead($file)
try {
    $reader = [IO.StreamReader]::new($archive.GetEntry('mod.json').Open())
    try { $manifest = $reader.ReadToEnd() | ConvertFrom-Json }
    finally { $reader.Dispose() }
    $manifest | Select-Object format, game, regions, id
    $archive.Entries |
        Where-Object FullName -like 'files/Textures/*.png' |
        Select-Object FullName, Length
}
finally { $archive.Dispose() }
```

In the SafeHouse source, `docs/MODDING.md` describes this overlay format. The runtime has separate water and sky code in `Sly3-Release/water.cpp` and `Sly3-Release/sky.cpp`. A texture pack replaces a bitmap where the game already uses it. Shader logic such as water reflections, motion parameters and sky cycle timing requires support from the runtime.

## Optional · GLSL in the earlier Electron editor

This example applies to the earlier standalone Electron editor. In that editor, create a project with the 3D demo ship, select one mesh in the scene hierarchy and open **Shaders**. Paste the fragment below and choose **Compile preview**. The built-in vertex shader passes through `vUV`, and the viewport updates `uTime` while rendering. After the test, choose **Restore material** to put the original material back.

```glsl
varying vec2 vUV;
uniform float uTime;

void main() {
  float band = 0.5 + 0.5 * sin(vUV.y * 24.0 - uTime * 2.0);
  vec3 deep = vec3(0.06, 0.17, 0.21);
  vec3 light = vec3(0.34, 0.77, 0.65);
  gl_FragColor = vec4(mix(deep, light, band), 1.0);
}
```

The Electron editor stores the GLSL source at `shaders/material.frag`. This compile action runs in Three.js/WebGL. The native Windows viewport and SafeHouse use separate rendering paths. For a static version of a Blender material, bake its base color to a PNG and use it in a GLB or as a replacement texture.

### Troubleshooting

| Symptom | Check |
|---|---|
| PNG opens, model stays a flat color | When making the GLB, connect the PNG to **Base Color** and export the relevant UVs. |
| The **Textures** directory has no game PNG to select | Check the connected SafeHouse data and whether your installation has exported the original PNGs. Use an existing target file for the mapping. |
| The texture pack appears but the image stays the same | Check the region, exact file name and enabled packages. Go to an object or scene that actually uses the atlas. |
| Transparency looks different | Inspect the alpha channel and the GLB alpha settings. Check the result in the game as well, where the material determines blending. |
| The earlier viewport reports a GLSL error | Select one visible mesh with UVs. Check the compiler diagnostics under **Shaders** and start from the short fragment above. |
