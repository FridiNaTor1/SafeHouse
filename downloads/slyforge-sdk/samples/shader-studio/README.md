[SlyForge Studio](../../Studio.md) / [SDK](../../README.md) / Shader Studio

# Studio Look

[Shader guide](../../guide/Shader-Studio.md) · [Nederlandse handleiding](../../guide/Shader-Studio.nl.md) · [Compare native captures](https://mr-shakos.github.io/SafeHouse/shader-studio/)

| Open in Studio | Playable package | Requirements |
| --- | --- | --- |
| [Studio Look](Studio%20Look.slyn) | [v1](https://mr-shakos.github.io/SafeHouse/slyforge/lab/shader-engine.sly3mod) | Compatible v1 host. Start with the glow radius. |
| [Studio Look v2](Studio%20Look%20v2.slyn) | [v2](Studio-Look-v2.sly3mod) | Studio 1.2.0 and a v2 game. Inspect the render passes. |
| [Luna Notte](Luna%20Notte.slyn) | [v1](Luna-Notte.sly3mod) | Compatible v1 host. Adjust the light radius and compare the dark stone. |
| [Luna Notte v2](Luna%20Notte%20v2.slyn) | [v2](Luna-Notte-v2.sly3mod) | Studio 1.2.0 and a v2 game. Inspect the threshold and blur passes. |
| [Cinematic v2](Cinematic%20v2.slyn) | [v2](Cinematic-v2.sly3mod) | Studio 1.2.0 and a v2 game. Try the authored lamps in level 04, `v_canal`. |

The [Studio 1.2.0 offline ZIP](../../Studio.md#write-a-shader) also includes **Venice Adaptive** (v1) and **Venice Weather** (v2). Open the editable files in `Samples/shader-studio`. Find the playable packages in `Packages`.

Use one package at a time. These projects share the `shader-engine` ID. Keep the previous package before importing a replacement.

[Try GLSL in the browser](https://mr-shakos.github.io/SafeHouse/slyforge/lab/) · [Get the editable project](https://raw.githubusercontent.com/Mr-Shakos/SafeHouse/main/downloads/slyforge-sdk/samples/shader-studio/Studio%20Look.slyn) · [Get the mod](https://mr-shakos.github.io/SafeHouse/slyforge/lab/shader-engine.sly3mod)

Write a full-screen colour effect for Sly 3. Studio Look runs on the rendered scene before the HUD. The sample gives bright lights a warm glow and cools the shadows.

[![Edit GLSL on a SafeHouse frame and compare it with the original in your browser](../../media/shader-lab-11.png)](https://mr-shakos.github.io/SafeHouse/slyforge/lab/)

## First edit

1. Choose **New project → Advanced… → Code and HUD → Shader Studio · GLSL** in [Studio 1.2.0](../../Studio.md). You can also copy the entire `Samples/shader-studio` folder and open **Studio Look.slyn**.
2. Open [src/post.frag](src/post.frag). Try changing `pixel * 2.5` to `pixel * 5.0` for a wider glow. **Examples** also offers ink outlines, rippling glass and a pass-through effect.
3. Choose **Check GLSL**. A diagnostic points to the file and line. **F5** selects Studio Look in an isolated playtest profile. Use your own PAL or USA game data.
4. Save the project. Export **.sly3mod** and [import the package in SafeHouse](../../../../docs/SLY3-MODS.md). Review its permissions before enabling it. In the launcher, select **Shaders → Studio Look** and save. Choose **Off** to return to the original image.

The [browser editor](https://mr-shakos.github.io/SafeHouse/slyforge/lab/) runs WebGL 2 on a saved frame. **Apply** or **Ctrl + Enter** refreshes the preview. Click an error to select the line. **Save project** downloads the three shader files and the C++ starter in a `.slyn`. **Get mod** combines your edits with the prebuilt starter. Save before closing the tab. Use Studio for live depth, world geometry and lights.

## A minimal effect

Replace the entire contents of `post.frag` with this function. The sample already defines `luminance` in [common.glsl](src/common.glsl).

```glsl
vec3 sfShade(vec3 rgb, vec2 uv) {
    float light = luminance(rgb);
    vec3 cyan = vec3(0.18, 0.78, 0.95);
    return mix(rgb, light * cyan, 0.35);
}
```

| File | Entry point or purpose |
| --- | --- |
| [screen.vert](src/screen.vert) | `vec2 sfVertex(vec2 uv)` returns the screen coordinates. Return `uv` to keep the picture aligned. |
| [common.glsl](src/common.glsl) | Shared functions for the fragment stage. |
| [post.frag](src/post.frag) | `vec3 sfShade(vec3 rgb, vec2 uv)` returns the new RGB colour. The host preserves alpha and blends the effect with the original using **Intensity**. |
| [main.cpp](src/main.cpp) · [manifest](manifest.json) | Guest entry point, API requirements and intensity setting. Studio packages shader sources in the approved module. |

| Available in the fragment stage | Meaning |
| --- | --- |
| `sfSample(uv)` | Read scene colour at a coordinate clamped to the screen. |
| `pixel`, `time` | One pixel in UV units and elapsed seconds. |
| `sfDepth(uv)`, `sfWorld(uv)` | Scene depth and reconstructed world position. Require the game. |
| `sfLampCount()`, `sfLampPos(i)`, `sfLampColor(i)` | Up to eight game lights. Position and radius use a `vec4`. Light colour is RGB. |

## Compatibility

- Use the updated **Windows x64** host with the Sly 3 behavior runtime. The Studio check uses Vulkan GLSL 450. OpenGL uses GLSL 330 at play time. Test on both renderers before sharing. Vulkan and **Check GLSL** require the matching `shaderc_shared.dll` shipped with Studio. Keep the executable, libraries and licenses together.
- Each source file can contain up to 16 KiB of UTF-8. The encoded shader section has a 64 KiB limit. One loop per stage is supported, with a literal upper bound of 1–8. For example, `for (int i = 0; i < 4; ++i) { ... }`. The two fragment files share that loop allowance.
- The host provides the entry point, resources and output. Use the functions above. Custom uniforms, `main`, preprocessor directives, direct texture bindings, `while`, `do` and `discard` are unavailable. This is a screen effect. Model materials and level atmosphere have [separate editors](../../Studio.md).
- All versions of Studio Look share the `shader-engine` mod ID. Back up the current package before replacing it. The launcher can request approval again after an edit. The packaged effect changes after re-export and import.
- For development on a trusted local profile, put a loose copy of the three GLSL files in `Mods/ShaderPacks/my-look/`. Use a unique lowercase folder name with 1–31 letters, digits or hyphens, beginning with a letter or digit. Select that look and enable file watching. If an edit fails after a valid load, the previous program remains active. Correct the reported line and save again.

[Open the shader host contract](../../../../Sly3-Release/shader_compile.h) · [Compare existing shader packs](../../shader-studio/README.md)
