# Older GPUs: Vulkan 1.1 / 1.2 and OpenGL drivers with low limits (2026-12-02)

A public user's Galaxy S21+ (Snapdragon 888, Adreno 660, Android, OpenGL ES 3.2 V@0530.55.1) showed Sly 2 with only the
HUD and line art: the world and the characters were missing. This note records the causes, the fixes for every game
on Android and on the desktop, the minimum versions before and after, and how each was tested.

## What went wrong on the S21+

1. **Vulkan refused**: `no suitable Vulkan device (Adreno (TM) 660: Vulkan 1.3 is required)`. The shared Vulkan
   renderer (`platform/vulkan/gl_vulkan.cpp`, used by Sly 1, Sly 2, Sly 3, the Hackpack and Sly 4) rejected any device
   below Vulkan 1.3. The Adreno 660's Qualcomm driver reports a lower version.
2. **The custom driver did not fit**: the player had chosen "Qualcomm Adreno 840 Vulkan 1.4" (`vulkan.adreno.so`,
   through libadrenotools), a Qualcomm driver for another GPU generation. It could not drive the 660; SafeHouse only
   went back to the system driver after the start failed.
3. **OpenGL ES fell back, but the world program never linked**: `shader link error (glob.vert): BufferBlock location
   or component exceeds max allowed`. Sly 2's `glob.vert` reads up to nine storage blocks in the vertex stage: records,
   draws, bones, warps, warp matrices and texture layers, plus on OpenGL ES the pulled vertices, colours and draw map.
   OpenGL 4.3 and OpenGL ES 3.1 / 3.2 guarantee **no** vertex-stage storage block (`GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS`
   may be 0). opengles.gpuinfo.org's reports: 0 is the most common value (Mali), then 4 (Adreno 5xx / 6xx), then 8.
   With no world program, only the HUD and the cel borders (`celborder.vert`, 3 blocks) were drawn: the screenshot.
4. The log's other lines were consequences or normal fallbacks. `near clip: the GPU's clipping (the geometry stage
   did not build)`: the geometry variant of the same `glob.vert` failed to link. `shadow volumes without the depth
   bounds test`: no `GL_EXT_depth_bounds_test` on Adreno GLES, an optimisation only (same picture, checked below).

## Fixes

### Vulkan 1.1 / 1.2 (all games, all platforms with Vulkan)

Commit "Vulkan: run on Vulkan 1.1 / 1.2 devices through the 1.3 features' extensions".

- Below 1.3 the device is used at its own version (`DeviceApi`). Required: `VK_KHR_dynamic_rendering` (with
  `VK_KHR_depth_stencil_resolve` and `VK_KHR_create_renderpass2` below 1.2), `VK_KHR_synchronization2` and
  `VK_EXT_extended_dynamic_state`. Optional: `VK_EXT_shader_demote_to_helper_invocation`. Below 1.2 also required:
  `VK_KHR_timeline_semaphore`, `VK_EXT_host_query_reset` and `VK_EXT_descriptor_indexing`. Optional there:
  `VK_KHR_shader_float16_int8` and `VK_KHR_imageless_framebuffer` (+ `image_format_list`).
- `OldFeatures` fills the renderer's Vulkan 1.1 / 1.2 / 1.3 feature sets from the extensions' own feature structures.
  The device selection therefore reads one set, and the same structures are chained for `vkCreateDevice`.
  `LoadDevice` takes the promoted entry points by their extension names (`vkCmdBeginRenderingKHR`,
  `vkCmdPipelineBarrier2KHR`, `vkCmdSetCullModeEXT` and the rest of the extended dynamic state, `vkWaitSemaphoresKHR`,
  `vkCreateRenderPass2KHR`, `vkResetQueryPoolEXT`, ...) below the version that made them core.
- A 1.3 device takes exactly the old path. The loader needs 1.1 (was 1.3).
- SPIR-V is built for `vulkan1.1` (SPIR-V 1.3; was `vulkan1.2` / SPIR-V 1.5), which every 1.1 device accepts. The
  programs only use extensions there (nonuniform indexing, demote, float16, multiview).
- The log line says when the extensions are used: `Vulkan: <GPU> (Vulkan 1.1, used as 1.1 + extensions, ...)`.
- A device without dynamic rendering, synchronization2 or extended dynamic state is still refused, with the missing
  piece named. A classic render-pass path for every pass would be needed for that; the renderer already has render
  pass objects for the in-place read (`classicFetch`), but not for every pass. Such a device falls back to OpenGL / GLES.
- Test switch: `SLY2N_VKAPI=1.1` / `1.2` uses a newer device as one of that version. This machine's Mesa 26.2 has no
  `MESA_VK_VERSION_OVERRIDE`, so the switch is the way to run the 1.1 / 1.2 paths (feature structures, extension
  names, entry points) on RADV and lavapipe.

### OpenGL / OpenGL ES: vertex-stage storage blocks as texture buffers (Sly 2, Sly 3, Hackpack, Sly 4)

Commit "OpenGL / GLES: the vertex stage's storage blocks as texture buffers where the driver allows too few".

- `platform/render/gl_vertex_storage.{h,cpp}`: after the context is up, each game states how many vertex-stage blocks
  its programs read and which bindings: Sly 2 / Sly 3 9 (OpenGL ES's pulled draws) or 6, the agl games 2. The limits
  are logged: `OpenGL: storage blocks: N in the vertex stage, ...`.
- When `GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS`, `GL_MAX_COMBINED_SHADER_STORAGE_BLOCKS` or the binding count is lower,
  `glBindBufferBase` / `glBindBufferRange` for those storage bindings are also mirrored to an `GL_RGBA32UI` texture
  buffer on texture unit 16 + the binding. The games' binding code stays the same. The vertex programs are built with
  `CANE_VTXTEX` and read the same words with `texelFetch` + `uintBitsToFloat`: the bits the blocks hold, so the
  picture is identical. Texture buffers in the vertex stage are what GL 3.1 / GLES 3.2 guarantee (16 vertex texture
  units).
- A driver with enough blocks keeps the storage blocks. Nothing is installed and the programs are as before.
- Sly 2 / Sly 3: `glob.vert` and `celborder.vert` read through accessor functions. Without `CANE_VTXTEX` these are the
  storage reads themselves. Functions are used instead of macros because the Vulkan / Switch shader preprocessors only
  take object-like defines.
- Sly 2 / Sly 3 buffers: the stream uploads are bound in whole 16-byte units, the ring segments are also aligned to
  `GL_TEXTURE_BUFFER_OFFSET_ALIGNMENT`, and the colour arenas hold an even count. On the texture path the glob textures
  use array layers, not bindless handles.
- Hackpack / Sly 4 (agl): `AglDraws` (57 texels a draw) / `AglBones` in every vertex program. The fragment stage keeps
  its block: GLES 3.1 guarantees 4 there.
- Switches: `SAFEHOUSE_VTXTEX=1` forces the texture path (a test on a driver with enough blocks), `=0` never takes it.
  `SLY2N_GLPULL=1` runs OpenGL ES's pulled draws (`CANE_PULL`) on desktop OpenGL, a test of the Android path.

### Custom driver picker (Android)

Commit "Android: refuse a custom Vulkan driver built for another Adreno generation".

- `platform/android/vulkan_driver.h`: the package's Adreno generation, read from its name, description or library
  ("Adreno 840", "A8XX", "a7xx"; a generic Turnip build names none and stays allowed), against the GPU's.
- The launcher does not choose a mismatched package, neither on import nor in the driver row, and says why in 15
  languages. Example: "Qualcomm Adreno 840 Vulkan 1.4 is for Adreno 8xx GPUs, this device has an Adreno (TM) 660:
  SafeHouse keeps using the system driver."
- A choice made before this check: the games' Vulkan device selection rejects it, and `NoteStartFailed` puts the
  system driver back with the reason for the launcher.

### Also

Commit "Android build: ape-trophies finds android_app.h". The Android build of dev main had stopped at
ShadowNet's Android code (`android_app.h` not found) since the trophies merge.

## Minimum versions per game, before → after

| Game | Vulkan | OpenGL (desktop) | OpenGL ES (Android) |
|---|---|---|---|
| Sly 1 (ProjectCane fork) | 1.3 → **1.1** + extensions | 4.3 with 12 vertex storage blocks (unchanged) | ES 3.1 with 12 vertex storage blocks (unchanged; Android builds use Vulkan) |
| Sly 2 | 1.3 → **1.1** + extensions | 4.5 (or 4.3 + ARB_clip_control); vertex storage blocks 6 → **0** | ES 3.2 + EXT_clip_control; vertex storage blocks 9 → **0** |
| Sly 3 | 1.3 → **1.1** + extensions | as Sly 2 | as Sly 2 |
| Hackpack, Sly 4 (agl) | 1.3 → **1.1** + extensions | 4.3; vertex storage blocks 2 → **0** | ES 3.1; vertex storage blocks 2 → **0** |
| Launcher, Collection launcher | (none) | 3.3 (unchanged) | ES 3.0 (unchanged) |

- **Sly 1's OpenGL path** is unchanged. Its `glob.vert` *writes* a storage buffer from the vertex stage (the cached
  lighting, binding 7), which a texture buffer cannot replace. It also reads 11 more blocks there. Its own check in
  `Sly1-Release/gl.cpp` reports a device below the limits. On Android, Sly 1 is built Vulkan-only
  (`cmake/android.cmake`), so the Vulkan 1.1 change is what reaches older Adreno / Mali phones. It needs
  `vertexPipelineStoresAndAtomics`, which Adreno 6xx has.
- **Desktop OpenGL below 4.3** (GL 3.3 / 4.0 / 4.1 / 4.2-only GPUs and drivers: GeForce 8-200, Radeon HD 2000-4000,
  Intel HD 2000-4000 on Windows) cannot run the GL renderers properly. They are built on GL 4.3: multi-draw-indirect,
  base instance, `glCopyImageSubData`, `glTexStorage`, GLSL 4.30 with `layout(binding)`, and clip control. A GL 3.3
  path would be a second renderer. Most of these GPUs have no Vulkan either. Intel Ivy Bridge / Haswell on Linux have
  Mesa's crocus (GL 4.2 / 4.6) and hasvk (Vulkan 1.2 / 1.3), so the Vulkan path is the one that reaches them.
- **macOS** uses the Metal layer (`platform/metal`) for every game. The Vulkan renderer is not built there, so
  MoltenVK does not apply.
- **Windows**: the Vulkan 1.1 path reaches Intel Haswell / Broadwell (Vulkan 1.0 / 1.1 drivers *with* dynamic
  rendering only on newer ones), NVIDIA Kepler on the 470 branch (Vulkan 1.2) and older AMD GCN drivers.

## Tests (2026-12-02, Linux, RX 9070, Mesa 26.2.8)

Screenshots and logs were kept locally (`build/t/`, `build/qol-shots/android-old/`).

| Check | Result |
|---|---|
| Sly 2 GL, Paris: storage blocks vs `SAFEHOUSE_VTXTEX=1` | pixel-identical (also bindless vs array layers) |
| Sly 2 GL, pulled draws (`SLY2N_GLPULL=1`, the Android path): blocks vs texture buffers | pixel-identical |
| Sly 2 GL, the Android set (pulled + texture buffers + `SLY2N_SHBOUNDS=0`, + `SLY2N_NEARCLIP=0`) | pixel-identical; the near-clip check passes with texture buffers |
| Sly 3 GL, Kaine Island, Sly in control: blocks vs texture buffers | pixel-identical |
| Hackpack GL, Spark Runner T: blocks vs texture buffers | pixel-identical |
| Sly 4 GL, Paris prologue (skinned Sly, frame 6000): texture buffers | correct; the run itself is not deterministic (two plain runs differ by as much) |
| Sly 2 Vulkan RADV: 1.3 vs `SLY2N_VKAPI=1.2` vs `1.1` | pixel-identical |
| Sly 2 Vulkan lavapipe: 1.3 vs `SLY2N_VKAPI=1.1` | pixel-identical |
| Hackpack Vulkan RADV: 1.3 vs 1.1 | pixel-identical |
| Sly 4 Vulkan RADV: 1.1 | correct (not deterministic, as above) |
| Sly 1 `sly1-ready.sh render` (OpenGL + Vulkan, 16:9 + 32:9) | 4/4 PASS |
| Sly 1 `sly1-ready.sh render` with `SLY2N_VKAPI=1.1` ("used as 1.1 + extensions") | 4/4 PASS |
| Sly 2 gates (Vulkan pinned): check-worlds 43 identical, actregress PASS, intro.route, visibility / ledge / bomb / hackram / velopt / bisonclimb / spintrip / episodestart, jobrecheck 304/304, progression 22/22, names 4/4 | PASS |
| Sly 3 smoke3 (play, title OpenGL / Vulkan, quit, resume, resume_start) | 6/6 PASS |
| ctest | 48/48 (sly2-language-japanese skipped: no disc) |
| launcher l10n test | PASS |
| Windows x64 cross build (llvm-mingw), every target | builds |
| Android arm64 APK (signed with the release key) | builds (`dist/android/SafeHouse-Android-arm64-v8a.apk`) |

## Not tested yet

- **On a device.** The user's phone (S26 Ultra, Adreno 840) and the Quest 3S were not connected over ADB on
  2026-12-02. To do when they are: install the APK in place (`adb install -r`), then on the phone run Sly 2 with
  `SAFEHOUSE_VTXTEX=1` (OpenGL ES, texture path) and the Vulkan renderer with `SLY2N_VKAPI=1.1`, and check that the
  Quest still keeps the storage blocks (its log line `OpenGL: storage blocks: ...`).
- **A real Adreno 6xx.** No Adreno 660 is at hand. The next log from the public user shows the driver's limits
  (`OpenGL: storage blocks: N in the vertex stage, ...`) and whether its Vulkan driver has `VK_KHR_dynamic_rendering`,
  `VK_KHR_synchronization2` and `VK_EXT_extended_dynamic_state`. If it lacks one, Vulkan is refused with that name and
  OpenGL ES (now fixed) runs. A classic render-pass path would be the next step.
- **Validation layers.** The Khronos validation layer is not installed on this machine, so the 1.1 / 1.2 runs were
  checked by their pictures, not by the validation layer.
