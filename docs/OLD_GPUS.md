# Older GPUs: Vulkan 1.1 / 1.2 and OpenGL drivers with low limits

Two rounds: drivers that have Vulkan 1.3's features as extensions, and OpenGL drivers without vertex storage blocks
(2026-12-02, from "What went wrong on the S21+" on); drivers that lack those features altogether (2027-01-01, the next
two sections).

## What a game needs now

| | Needed | Used when there, replaced when not |
|---|---|---|
| Vulkan, all games | version 1.1 with a swapchain; a graphics queue that can present; 128 push-constant bytes; as many storage buffers a stage as the game's programs bind (Sly 1 twelve in the vertex stage); D24S8 or D32S8; for a device without descriptor indexing `shaderSampledImageArrayDynamicIndexing`, 2 x N sampled images and N samplers a stage, N the most samplers of one of the game's programs | dynamic rendering, synchronization2, extended dynamic state, timeline semaphores, host query reset, timestamps, descriptor indexing, push descriptors, more than 128 push-constant bytes, multi-draw-indirect, geometry shaders, last-vertex provoking, demote, float16 and the rest of the `Vulkan: features:` log line |
| Sly 1 on Vulkan also | | writes from the vertex stage (`vertexPipelineStoresAndAtomics`): its `glob.vert` stores the cached lighting. Without them a compute stage does ("Sly 1's cached lighting" below) |
| OpenGL (desktop) | 4.3, or Mesa 4.0 - 4.2 with `ARB_shader_storage_buffer_object`, `ARB_multi_draw_indirect`, `ARB_copy_image` and `ARB_clip_control` (Linux) | |
| OpenGL ES | 3.1 (Sly 2 / Sly 3: 3.2 + `EXT_clip_control`); Sly 1: 12 vertex storage blocks | vertex storage blocks in the other games |

Device by device, as far as it follows from the code (not tried on any of them):

- **Mali-G52 and its like on drivers of 2021 / 2022** (Vulkan 1.1, no dynamic rendering, no vertex storage blocks in
  OpenGL ES): Sly 2, Sly 3 and the Hackpack ran on OpenGL ES already. Sly 1 now goes to Vulkan. Mali drivers of that
  age probably report no vertex stage writes; a compute stage then fills Sly 1's cached lighting.
- **GeForce 600 / 700 (Kepler, Windows driver 47x)**: Vulkan 1.2 without dynamic rendering. Used when the OpenGL
  driver does not run the game. (Sly 1's Windows version opened a console of its own for a shader error and sent its
  output there, so a log never showed one; it does now.)
- **Intel Ivy Bridge on Linux**: Mesa's OpenGL 4.2 (crocus) through the restart below, else Mesa's Vulkan (hasvk).
  On Windows its driver ends at OpenGL 4.0 and has no Vulkan: not supported.
- **Adreno 619 and the other Adreno 6xx**: Vulkan 1.1 is enough, whatever extensions the driver has.

## Vulkan without dynamic rendering (2027-01-01)

`platform/vulkan/vk_compat.{h,cpp}` puts a replacement behind the entry point of whatever the driver lacks. The renderer
records the same calls as ever; on a device that has everything nothing of it is installed.

| Lacking | Replacement |
|---|---|
| dynamic rendering | a render pass object and a framebuffer for each instance, made on first use and kept; pipelines made for the compatible render pass. In-place reads, MSAA on the tile, density maps and multiview are off |
| synchronization2 | `vkCmdPipelineBarrier` with the barriers' stages joined |
| extended dynamic state | the state noted as it is set; each draw binds the pipeline made for it (implies the render pass objects) |
| timeline semaphores | a fence a submission |
| host query reset, timestamps | no GPU timings in the statistics |
| descriptor indexing (or too little room for the one set of every texture) | each draw has a small set of its own textures, kept for the frame by what is in it; the programs' unbounded arrays get that size in their SPIR-V. A texture that is being drawn into is not put in a set (the black one is) |

**When it is used** (`platform/older_vulkan.h`): where OpenGL runs such a device, it still does. The replacements are for

1. a player who chose Vulkan in the settings, and a build with no OpenGL for the device;
2. Auto, when OpenGL cannot run the game: no context, limits too low, or a program the driver does not build. The
   largest program is built first in that case, so this is known before anything is shown. The same start then goes on
   with Vulkan. `<user folder>/vulkan-older.txt` notes it: the next starts take Vulkan at once, until the game is
   updated.

The log says which: `Renderer: OpenGL cannot run the game here (why): Vulkan on the older driver instead` and
`Vulkan: an older driver, used with render pass objects, ...; N storage buffers in a shader, vertex stage writes yes,
...`. When neither runs the game, the line `graphics: Vulkan: why; OpenGL: why` ends the log and the launcher shows
"The graphics chip of this device, or its driver, cannot run this game" with both reasons, in its 15 languages.

**Mesa 4.0 - 4.2 (Linux)**, `platform/mesa_gl_version.h`: such a driver can have all that the games use of 4.3 as
extensions and only lack something they never use (Ivy Bridge: stencil texturing). When no 4.3 window can be made the
game looks for the four extensions above and starts itself again with `MESA_GL_VERSION_OVERRIDE=4.3`. A game that runs
through Proton cannot do that for itself: put `MESA_GL_VERSION_OVERRIDE=4.3 MESA_GLSL_VERSION_OVERRIDE=430` before its
command, or better use the Linux version.

**Not done, and what it would take**

- *OpenGL 4.0 - 4.2 without those extensions, OpenGL 3.3*: a second renderer. All draws go through multi-draw-indirect
  with storage blocks, in every program of every game.
- *Sly 1 on OpenGL ES without vertex storage blocks*: eleven of its twelve blocks are only read and could be texture
  buffers as in Sly 2. The twelfth, the cached lighting, is written in the vertex stage, so it would have to come from
  a compute stage as on Vulkan (next section).

## Sly 1's cached lighting without writes from the vertex stage (2027-01-01)

The game lights a static object once, where it stands at that time, and keeps the result for each vertex (the PS2's
relight packets; `glob.trlk` Relight, then Baked). The port's `glob.vert` writes that cache (storage binding 7) in the
draw that relights and reads it in later ones. On a device without `vertexPipelineStoresAndAtomics`:

- `cmake/vulkan_shaders.py` (`CACHE_FILL`) builds a compute stage from `glob.vert` itself (`CANE_CACHEFILL`): the vertex
  inputs are fetched from the vertex buffer, the outputs are plain variables, what `main` does not reach is left out.
  The lighting code exists once.
- The game calls `FillCache` before each relighting draw: one dispatch over the draw's vertices, with the draw's own
  buffers, record and uniforms. The layer puts it ahead of the render pass the draw is in, also when that pass is
  already being recorded (the commands are replayed later, a list stands before the pass). Only when an earlier draw of
  the same pass has read the same cache, or without the worker thread (`SLY2N_VKTHREAD=0`), the pass is split.
- The vertex stage only reads the cache (`CANE_CACHEREAD`), in the relighting draw too.
- Without a working compute stage either: `CANE_NOVTXSTORE`, no cache; each baked draw computes the lighting for where
  the object is now. An object that has moved since it was lit then looks different (the sliding doors of "Into the
  Machine": purple insides in place of black), and it costs more GPU time. It is only the last resort.

The start check of phones (`Sly1-Release/safehouse/gpucheck.h`) goes the same way when a driver's vertex stage writes do
not work: as usual, compute stage, no cache. Log: `Vulkan: glob_cacheread: no storage writes in the vertex stage, a
compute stage makes them`. Switches: `SLY2N_VKNOFEAT=vstores` (the compute stage), `vstores,computefill` (no cache),
`SLY2N_VKFAIL=computefill` (its pipeline fails), `SLY1_GPUCHECK=1` with `SLY1_GPUCHECK_FAIL=N` (the check's steps).

Tests (Linux, RX 9070, Mesa 26.2.8, 1170x540). The cache filled by the compute stage against the one the vertex stage
writes, same draws, levels 103, 106, 201, 302, 401, 505: 1.3 million vertices, largest difference 6e-7. Pictures: equal
to the normal path's but for single values of the last bit, also with the whole profile of an old phone. GPU time of a
frame, normal / compute stage / no cache: title 0.19 / 0.19 / 0.38 ms, 103 0.39 / 0.40 / 0.75, 401 0.39 / 0.40 / 0.74.
Validation with synchronization checks: no message. Not yet seen on a real Mali.

**Switches for a test** (any device plays an older one): `SLY2N_VKNOFEAT=rendering,sync2,dynstate,timeline,hostquery,
descindex` (each alone or together, beside the names it had: `eds3,dualsrc,provoking,geometry,demote,float16,nonuniform,
depthbounds,multiview,vstores,computefill`), `SLY2N_VKAPI=1.1` / `1.2`, `SLY2N_VKNOPUSHDESC=1`, `SLY2N_VKPUSHBYTES=128`, `SLY2N_VKTILER=1`;
an OpenGL that fails: `SLY2N_GLFORCEFAIL=1` (Sly 2, Sly 3), `SLY1_GLFORCEFAIL=1`, `AGL_GLFORCEFAIL=1` (Hackpack); Mesa
4.2: `MESA_GL_VERSION_OVERRIDE=4.2 SAFEHOUSE_MESA_VERSION=test` (`SAFEHOUSE_MESA_VERSION=0` never starts again).

**Tests (2027-01-01, Linux, RX 9070, Mesa 26.2.8)**. "Older" is `SLY2N_VKAPI=1.1` with all six features off; "phone" also
without push descriptors, geometry shaders, dual-source and dynamic blend, last-vertex provoking, demote, float16,
bindless textures and depth bounds, with 128 push-constant bytes and as a tile-based GPU. Each against the same scene
on the normal path; 6 pictures a scene, Sly 1 40.

| Check | Result |
|---|---|
| Normal path, build before vs after: Sly 1 (6 levels), Sly 2 (7 scenes, with MSAA and FSR), Sly 3 (7 scenes), Hackpack (3 games and the menu) | pixel-identical |
| Older: Sly 1, Sly 3, Hackpack | pixel-identical (Sly 1's Piranha Lake: 8 pixels by 2 levels in 2 of 40) |
| Older: Sly 2 | identical, or at most 21 pixels by 3 levels (the scaled and shaded dark areas) |
| Phone, against the same device with dynamic rendering and the rest | Sly 2, Sly 3 pixel-identical; Sly 1 as the normal path |
| Sly 2, Sly 3: each feature off alone; frames recorded without the worker thread; the hidden window's swapchain on and off; the software renderer (lavapipe) | as above |
| Khronos validation layer 1.4: Sly 1 (6 levels), Sly 2, Sly 3, Hackpack on the older and the phone path | no message |
| Which renderer a start takes (all four games): OpenGL good / bad / none, Mesa 4.2, neither, Vulkan chosen | as described above |
| CPU time of 600 frames, median of 5, before / after / older: Sly 2 disco, Sly 2 Prague, Sly 3 Holland | 6.22 / 6.18 / 6.85 s, 6.03 / 5.87 / 6.64 s, 3.00 / 2.96 / 3.36 s |
| Sly 1's Windows build under Proton with a driver that refuses GLSL 4.30 | before: the log ends at `OpenGL version`; after: the compiler's message and the reason |
| ctest; Android arm64 (all targets); Windows x64 (all targets) | pass; build; build |

The pictures of two runs differ in what runs by the voices' clock (subtitles, mouths) and in the radio pictures' noise.

**Only a device can show**: whether a real Mali-G52, Kepler or Ivy Bridge driver keeps to what it reports, and how fast
it is. The two log lines above say what it has.

---

# The first round: the Galaxy S21+ (2026-12-02)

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
- A device without dynamic rendering, synchronization2 or extended dynamic state was still refused in this round, with
  the missing piece named, and fell back to OpenGL / GLES. Since 2027-01-01 see above.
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
  `Sly1-Release/gl.cpp` reports a device below the limits. On Android, Sly 1 was built Vulkan-only
  then (since: with OpenGL ES 3.1 as the fallback, for drivers with 12 vertex storage blocks), so the Vulkan 1.1 change
  is what reaches older Adreno / Mali phones. It needs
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
  `VK_KHR_synchronization2` and `VK_EXT_extended_dynamic_state`. If it lacks one, OpenGL ES (now fixed) runs, or
  Vulkan with its replacement (above).
- **Validation layers.** The Khronos validation layer was not installed on this machine then, so the 1.1 / 1.2 runs were
  checked by their pictures. It is used in the tests of 2027-01-01 above.

## Intel HD Graphics 620 on Windows: blocks of wrong light (2027-01-01)

Two players with this GPU saw screen-aligned rectangles (32 x 16 pixels at 1080p) in the Hackpack's sky and minigames.
They are 8 x 4 texels of the quarter-size targets that the god rays, the bloom and the depth of field draw and sample in
turn; the full-size layers are clean. That is the unit of this generation's lossless colour compression.

- Not reproduced: no such GPU here. Checked without a finding: Khronos validation with synchronisation validation over
  the title and the three minigames, and new images filled with a loud colour (`SLY2N_VKPOISON=1`: the same pictures).
- A precaution, not a proven repair: on Intel's Windows driver with a ninth-generation GPU, colour targets of up to
  960 x 540 are made with the storage usage, which that generation cannot compress. `SLY2N_VKSMALLPLAIN=0` switches it
  off, `=1` switches it on with any GPU (same pictures on an AMD GPU).
