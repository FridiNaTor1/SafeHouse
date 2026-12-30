# Shader Studio for Windows and the browser

[Nederlands](Shader-Studio.nl.md) · [Studio 1.2.0 setup](../Studio.md) · [Download for Windows x64](https://mr-shakos.github.io/SafeHouse/slyforge/#download)

**Start with a copy.** To try a look on your own level, open [Luna Notte.slyn](../samples/shader-studio/Luna%20Notte.slyn) and follow steps 1–3. To place lights on a real canal wall, open [Cinematic v2.slyn](../samples/shader-studio/Cinematic%20v2.slyn) and follow steps 1 and 5–7. Step 3 covers testing.

| What you have | What to use |
| --- | --- |
| Studio 1.2.0 for Windows x64 | Use v1 and v2 projects with the included compiler and F5 runtime. Keep the matching game and `shaderc_shared.dll` together in `WorldEditor` and `GuestRuntime`. |
| A separate SafeHouse installation | Check support for v2 before replacing a shader. Older Windows builds such as `94e3b92` accept v1 only. |
| [Browser lab](https://mr-shakos.github.io/SafeHouse/slyforge/lab/) with WebGL 2 | Preview a saved image or work from a capture. Download the project and open it in Windows Studio to test in game. |

An editor version and a game version are independent. Look for **v2 copy…** in a v1 project and **Save F5 capture…** in a v2 project. Point lights, local libraries and 3D LUTs each need a game build that understands them. Keep v1 for an older installation.

## 1. Open a project and connect your game

1. In Windows Studio choose **File → Open project or package…**. Open a `.slyn` and choose an empty destination for your editable copy if asked. Keep the whole project folder together.
2. To start from scratch choose **File → New mod… → Advanced… → Code and HUD → Shader Studio · GLSL**. Open `src/post.frag` for the controls. **Studio guide** opens help. **Shader Studio · Open online** opens the published lab.
3. For a real game frame or F5, choose **Settings → Game installations…**. Under **Sly 3 game data**, choose your PAL or USA installation. If it is missing, use **Detect again** or **Choose extracted game folder…** with your own extracted files.
4. In the browser choose **Open project** for a `.slyn`. **Save project** downloads an editable snapshot. Save before closing the tab. A `.sly3mod` is the playable package.

Earlier v1 screenshots · [Windows editor](../media/sly3-shader-studio.png) · [Browser comparison](../media/shader-lab-11.png)

## 2. Try Luna Notte and compare

1. In Studio choose **Examples → Luna Notte** only when starting over. It replaces three GLSL files and intensity together. **Ctrl+Z** restores them. Set **Intensity** to 65% and change **Radius** from 3 to 4 px.
2. Choose **Preview** then **Quay** for the synthetic scene or **Image…** for your own PNG or JPEG. Drag the divider or use the arrow keys. **Center** returns it to 50%. **Difference ×4** amplifies the change on the right. Hold Shift with the arrows to inspect a pixel.
3. Watch bright edges as you adjust **Glow threshold** and **Glow amount**. Try **Cool shadows** and **Warm highlights**, then **Saturation**, **Contrast** and **Fine detail**. Reset one number with its arrow or use **Reset** for the look and intensity.
4. For a real still double-click a playable level in **Levels**, return to `post.frag` and choose **Capture · Venice** or the displayed level. Studio uses frame 120 of a separate OpenGL session without mods. **Recapture** takes a fresh still. **Restore** recalls a cached frame.
5. **Save game frame…** writes the original PNG. **Save result…** writes the complete current colour result from the final buffer. Both exclude the comparison controls. In the browser choose **Use game capture** and open the original to avoid applying a look twice.

**Examples** also offers Bypass, Original+, Performance, Balanced, Cinematic, World Real, World Real Extreme, Lantern, Ink and Ripple. Use **Pinned time** to repeat the same ripple. These are colour looks. The separate Cinematic v2 menu action opens a whole project.

Studio approximates supported looks on the CPU. Check the status before comparing. For custom GLSL, missing depth or a previous result, test with F5. A screenshot can include the HUD. For an older build, turn the effect off and use **Win+Shift+S**.

## 3. Check and test in an isolated profile

1. Edit `sfShade` in `src/post.frag`. Keep the `// @sf` lines for the sliders. Use `src/common.glsl` for helpers and `src/screen.vert` for screen coordinates. In the browser, **Functions** and **Suggest** help with code. **Apply** or **Ctrl+Enter** updates WebGL 2.
2. In Studio choose **Check GLSL** or **Ctrl+Enter**. This checks source rules and compiles Vulkan GLSL 450 to SPIR-V. Click a diagnostic to jump to its line. Correct the first error, check again and save.
3. Choose **Test renderer → OpenGL**. Press **F5** in Studio. Review the requested permissions and approve only a trusted build. Wait for **Live Game** and the renderer confirmation. Compare the selected look with effects off. The game applies the look before the HUD.
4. Stop with **Shift+F5**. Repeat with **Vulkan** and check the reported renderer. **Auto** allows a fallback.

### Change a shader while playing

1. Use the bundled Shader Studio starter with its original C++ and permissions. Enable **Live GLSL** before **F5**. Review the build and wait for the renderer to confirm the package. Finish any requested capture first.
2. Adjust a setting and choose **Apply**. The editor sends the three shaders together. In v2 the same revision includes `pipeline.json`, any libraries, the colour table and the point lights. Wait for the new revision to be confirmed in the running session.
3. Choose **Package** to compare with the approved version. The editor keeps your changes. Stop the test to remove the temporary profile.

Restart **F5** for intensity changes or if your host cannot confirm a live revision. Use a regular F5 test for projects with different C++ or permissions.

### Compare the two Venice projects

Open `Samples/shader-studio/Venice Adaptive.slyn` for the v1 look. Compare a bright exterior with a darker street. The project samples visible sky and water to adjust its colours.

Open `Venice Weather.slyn` in the same folder for v2. In `lib/weather.glsl`, set `rainResponse` to `0`, save and repeat the same rainy scene with **F5**. Restore the original value after the comparison. The other controls are `cloudResponse`, `snowResponse` and `flashResponse`. Rain, snow and lightning respond to existing game events. A dry scene can show no difference.

## 4. Choose a v2 technique and passes

Choose **v2 copy…** outside the source project or open [Luna Notte v2.slyn](../samples/shader-studio/Luna%20Notte%20v2.slyn). Expand **Render passes · v2**. A new v2 copy adds `src/pipeline.json` and starts with the GLSL look, local lights and multiscale glow. Use **Add pass**, move passes with the arrows and uncheck one to disable it while keeping its settings. Keep at least one active pass. The enabled GLSL look always comes first. Expand **F5 · game passes** to see which enabled steps require a scene in the game.

| Technique | When to use it |
| --- | --- |
| **Original raster** | Compare colour, glow and lens effects. Depth effects stay off. |
| **Enhanced screen space** | Try local lights, ambient occlusion, screen reflections, focus, atmosphere and canal water on visible surfaces. |
| **Hybrid · world + screen** | Add **World lighting** to include loaded geometry beyond the image. |
| **Software tracing · BVH** | Test **World lighting** against the available triangle set. Unloaded areas and some deformations are missing. |

**New variant…** creates a separate project for **Soft glow**, **Lantern walk**, **Lagoon** or **World light**. It keeps the original technique, GLSL, debug selection and unrelated settings. Check the technique after choosing a variant. **Surface materials** needs compatible mapped materials. Existing level atmospheres can override the sky.

For a quick colour test select **Soft glow**, add **Colour grade** and adjust **Exposure (EV)**. Add **Lens effects** last. For distortion start at 100% overall intensity. The local buffer selector changes the preview. **Game output** is saved with the mod. Choose **Final image** before export.

### Import a 3D LUT

Expand **Colour grade → Import 3D LUT…** in Studio or use **Import .cube…** in the lab. Choose a UTF-8 SDR sRGB `.cube` up to 12 MiB, with 2–65 samples per axis and RGB values from 0 to 1. Keep the original file. The project embeds a resampled **9 × 9 × 9** table with 8 bits per channel. Confirm the conversion in Studio.

Compare **3D LUT mix** at 0 and 1, then try 0.65. Zero mix or a disabled grade leaves the table stored. Remove it with **×** in Studio or **Remove LUT** in the lab. Undo restores the previous table.

## 5. Capture the real canal for lighting

1. If you already opened Cinematic v2, continue with the level selection. Otherwise save your work, choose **Examples → Cinematic v2 · project copy…** in Studio and select a new location. You can also open `Samples/shader-studio/Cinematic v2.slyn` from the installation. The example uses Hybrid, 90% intensity, eleven passes and nine lamps in world **04 · v_canal**.
2. In **Levels**, search for `v_canal`, double-click **04 · v_canal** and return to `post.frag`. At the F5 start selector choose **Normal level start**. **Venice · free roam** starts in **03 · v_ext**, a different world.
3. Choose **Save F5 capture…**. Give the `.sfcapture` a new filename in an existing local folder outside the project. **Cancel capture** cancels the request before launch.
4. Press **F5**, review the permissions and keep the game open until Studio reports **Saved**. Check **world 4** and the dimensions. Then stop the test.

This run uses native resolution with MSAA and upscaling off. The file records one pre-HUD view, depth and submitted lights at view 87 after startup or a camera cut. Keep it private. A PNG contains colour only.

**Cinematic v2** works on original models. Select the same level and camera when comparing changes. The shader leaves the geometry alone.

## 6. Place one lamp in Studio

1. Open **Local lights → Point lights → New → Pick from capture…**. For a selected lamp choose **Set position from capture…**. Load the `.sfcapture` from step 5.
2. Click the pavement beside a wall. With the keyboard, move the crosshair using the arrows and press Enter or Space to measure. Hold Shift to move faster. Pick another surface if the sky or missing depth prevents measurement.
3. **Use surface** takes the measured XYZ in centimetres. **Use lamp** takes the proposal with its settings, initially 50 cm higher along Z. Adjust **Extra height · Z**. Turn **Preview lamp** on and off as you vary radius, power and colour. This comparison shows only the chosen lamp’s diffuse contribution. Use F5 for shadows, reflections and the complete effect.
4. Check the world and unique ID. Try a radius of 225 cm, sRGB **255, 140, 75** and power **60%**. Choose **Add to list** or **Update list**, then **Apply**. **Ctrl+Z** undoes the entire applied edit. The lamp stays at its coordinates when an object moves.
5. Start F5 again. In **Game lights**, compare **Submitted**, **overflow** and **contributing lights**. A project can store 128 points. Visible lights share the renderer’s budget. If the contribution is unknown, compare **Game output → Diffuse lighting** with **Final image** in separate tests.

## 7. Inspect the same capture in the browser

1. Open the v2 `.slyn`. In the frame list select **Captured buffers… → Open capture**. Open a `.sfcapture` up to 64 MiB. Compare **Original colour**, **View distance**, **Normals** and **Recorded lights**.
2. To edit, use **Local lights → Your lights**. Open the same capture and choose **Pick a surface**. Click the ground or use the arrows and Enter. Choose **Edit lights → Add here**. Check the measured Z and raise it by 50 cm if desired. Choose **Apply**.
3. Compare **Your lights on capture** with **Your contribution only**. **Use as colour image** sends the original colour to the divider. **Use game capture** also opens a `.sfcapture` for this colour comparison. For a colour image the browser accepts PNG, JPEG or WebP up to 32 MiB, 4096 pixels per side and 8,388,608 pixels in total. Keep your private frame separate from the project.

## 8. Export, enable and restore

1. Set **Game output → Final image** for v2. Select **Author** to check the name and version. Save the `.slyn`. In Studio choose **Export mod**. In the browser choose **Get mod** if available. If the lab can only save your project, build it in Studio.
2. **Back up the active `.sly3mod` and `.slyn` first.** Record the selected look, intensity and settings. All seven bundled shader projects and the Shader Engine loader use `shader-engine`. If you cannot restore the current package, cancel replacement and test with F5.
3. Close the game. In the intended SafeHouse profile choose **Sly 3 → Mods → Import mod…** and select the new `.sly3mod`. Check the author, version, replacement and permissions. Enable only a trusted package. With **Shader Engine** enabled, open **Shaders**, choose the installed look, save and launch. To replace it later, use **Import shader…** in that panel and review the new build.
4. To revert, select **Shaders → Off**, close the game and disable the replacement. Reimport your backup, review and enable it, then restore the original shader selection and settings. Check the same level again. Installed and portable launchers use separate profiles.

## 9. Tune the image from the pause menu

In a compatible Windows game, open **Pause → Shader Studio**. Choose an approved v2 package for the advanced effects. Camera and display options remain available without one. A v1 look retains its original GLSL functions.

Move up and down to select a row. Use left and right to adjust values. Confirm to open a group, cycle a choice or restore a number from the project. Back returns one level. Resume play to see the result in motion.

| Goal | Where to look |
|---|---|
| Compare | **Active shader → Show effects** temporarily bypasses the selected look. Switching looks requires **Select look**. |
| Surface relief | **Light and materials → PBR and parallax**. Quality limits the applied strength. Relief and roughness require compatible material maps. |
| Light and shadows | **Light and materials** contains local lights, ambient occlusion, reflections and global illumination. **Renderer and buffers** selects a method. Hybrid and BVH use loaded triangles with limited coverage. |
| Sky and fog | **Sky, fog and water → Light shafts** controls strength and separate red, green and blue multipliers. One preserves sun or moon colour. Visible beams require a light source, a gap and a scattering medium. |
| Water | **Water surface** and **Underwater and foam** affect recognised water surfaces. The controls cannot add water to a level. |
| Colour and lens | Adjust bloom, colour, focus and exposure. Add a colour table in the project before adjusting its contribution. |
| Point of view | **Camera and AA → First-person view** follows the head during normal movement on foot. **Vertical FOV** defaults to the game lens and supports 40° to 100°. Special cameras and blocked eye positions take priority. |
| TAA or MSAA | Select Custom in **Display options**. Turn off MSAA and upscaling for temporal AA. Choose a method in **Camera and AA → Post-process AA**. MSAA is a separate native setting. |
| View depth | Cycle through available outputs in **Renderer and buffers → Buffer view**. Select **Show final image** when done. Inspection is temporary. |

Use **Save and restore → Save settings** to keep changes for the next launch. The camera applies to this profile. Shader adjustments are tied to the exact look revision. A different package gets its own settings. The game stores them in `Settings.ini` and leaves the `.slyn` and `.sly3mod` intact. Use **Revert changes** to undo unsaved changes or **Restore defaults** then save to return to the project settings. Native display and mod choices have their own storage.

## Quick fixes

| Symptom | Check |
| --- | --- |
| Missing slider | Open `post.frag`. Restore the unique `// @sf` line for that value. **Ctrl+Z** undoes an edit. |
| No light on the wall | Check world 4, a depth-enabled technique, **Local lights**, **Diffuse strength**, radius and intensity. A point under the pavement may need a higher Z. |
| Capture failed | Choose a fresh local filename outside the project. Use a v2 project and the playtest runtime supplied with Studio 1.2.0, then start a new F5 test. |
| Compile or size error | Each shader file and `src/pipeline.json` can use up to 16 KiB of UTF-8, including any BOM. The encoded shader section has 64 KiB including its name and escaping. In v1, `common.glsl` and `post.frag` share one loop with a literal upper bound of 1–8. |
| Need a shared function | In v2 choose **GLSL libraries… → Enable → Example**. The first application creates a copy. Call `glow(rgb)` inside `sfShade`. Up to eight local files share the pipeline limit. |
| Need v1 again | Reopen your original v1. Alternatively save v2, remove its point lights and LUT in a working copy, and make the GLSL self-contained. **v1 copy…** keeps the three shaders and intensity, omits the pipeline and turns the GLSL look back on. |
