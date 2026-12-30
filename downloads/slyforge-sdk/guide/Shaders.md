# Materials, shaders, and texture packs

To edit a GLSL mod, start with [Shader Studio](Shader-Studio.md) or the [Dutch guide](Shader-Studio.nl.md). For a portable colour effect, open [Luna Notte](../samples/shader-studio/Luna%20Notte.slyn). The Test World colour graph below has its own file format and preview.

SlyForge previews a GLB's base color and UVs and exports replacement PNGs for SafeHouse. In an isolated Windows Test World, developers can also preview a bounded color graph over the resolved game picture.

## Preview a shader in Test World

The `developer.trusted` permission is a local development grant. Use a Windows runtime built with behavior support, Python 3.9 or later and your extracted game data. Run these commands from the SDK folder in the repository. In a downloaded sample pack, run them from `Samples/sdk` and use `.\Shader-preview.py` for the script path. Set the first two paths to your own files. The script starts a fresh profile and grants the preview only to that child process.

```powershell
$runtime = 'C:\SafeHouse\Sly3-Release.exe'
$data = 'C:\SafeHouse\Data'
$profile = Join-Path $env:TEMP ("SlyShader-" + [guid]::NewGuid())
$mods = Join-Path $profile 'Mods'
New-Item -ItemType Directory -Path $mods | Out-Null
$previous = $env:SLYFORGE_DEV_SHADER
try {
    $env:SLYFORGE_DEV_SHADER = '1'
    $game = Start-Process -FilePath $runtime -ArgumentList @(
        '--data-dir', ('"' + $data + '"'), '--user-dir', ('"' + $profile + '"'),
        '--mods', ('"' + $mods + '"'), '--no-mod-packages', '--mod-test-world',
        '--dev-inspect', '--renderer', 'opengl'
    ) -PassThru
} finally {
    $env:SLYFORGE_DEV_SHADER = $previous
}
```

Wait for Test World to finish loading and leave it unpaused. Then run [the Python example](Shader-preview.py) in the same PowerShell window.

```powershell
python .\guide\Shader-preview.py $game.Id --backend opengl --seconds 1.5
```

Expect a cool tint across the picture, including the HUD, followed by the normal image. For Vulkan, select `vulkan` in both commands. The runtime checks the active backend, including any fallback to OpenGL. The example uses one authenticated pipe connection with a three-second idle timeout. Closing that connection, reauthenticating, pausing or leaving the world revokes the pass. Camera editing, debugging and reload sessions cannot grant this access. Packages cannot request it through a manifest.

### Make your own graph

Save this graph as `gray.json` and add `--graph .\gray.json` to the Python command to preview grayscale.

```json
{
  "stage": "postColor",
  "nodes": [
    {"op": "scene"},
    {"op": "scalar", "value": 0},
    {"op": "saturation", "a": 0, "factor": 1}
  ],
  "output": 2
}
```

Inputs and output use zero-based node indices. Every node must contribute to the output. Forward references and shared inputs are allowed. The graph must contain exactly one `scene` and at most 12 nodes. The compiler rejects cycles, unknown fields, wrong socket types, extra textures, raw shader code and bytecode.

| Operation | Inputs | Result |
| --- | --- | --- |
| `scene` | None | Resolved RGBA8 scene RGB in the game's display color space |
| `scalar` | `value` | Finite constant from −2 to 2 |
| `rgb` | `value` | Three constants, each from −2 to 2 |
| `multiply` | RGB `a`, constant scalar or RGB `b` | Channel gain |
| `add` | RGB `a` and `b` | Channel sum |
| `invert` | RGB `a` | One minus each component |
| `saturation` | RGB `a`, scalar `factor` from 0 to 2 | Grayscale at 0, original at 1 |
| `mix` | RGB `a` and `b`, scalar `factor` from 0 to 1 | Linear interpolation from `a` to `b` |

The compiler folds the graph into three rows of four coefficients. Each coefficient must stay within −8 to 8. The native fragment program samples one texture, applies the rows to `[r, g, b, 1]` and clamps the final RGB to 0–1. Black bars stay outside the effect. Screenshots use the same GPU pass on a separate target. OpenGL uses embedded GLSL and Vulkan uses SPIR-V built with the runtime.

### JSON-RPC 2.0 development protocol 2

1. Authenticate with `session.hello({token, shader: true})` on a dedicated local connection. Keep the token private. Check `runtime.getCapabilities` and obtain a fresh `world` from `world.getCurrent`.
2. Call `shader.validate({backend, graph})`. Inspect `valid`, `backend` and `diagnostics`. Node −1 identifies a graph or backend error. Success includes the compiled `rows`. Validation leaves the renderer unchanged.
3. Call `shader.installPass({world, backend, graph})`. A successful reply reports `status: "installed"`, the simulation `frame` and an opaque `ticket` that also serves as the `pass` handle. Installation confirms native program preparation and publication for subsequent draws. A rejected replacement preserves the previous pass. A successful replacement invalidates the old handle.
4. Call `shader.releasePass({world, pass})` on the same connection. Success reports `active: false` and the release frame. The next picture uses the ordinary presentation path.

Errors include −32602 for invalid descriptors, −32004 for stale handles, −32007 for denied access and −32008 for an unavailable preview. On −32009 the outcome is uncertain. Close the connection and inspect the scene before trying again.

## Inspect a material in SlyForge

1. Choose **Start → Mod Examples**, select **Harbor Workshop**, and create the example project. Open **Assets → Models**, select **Project assets** as the source, and select a GLB. Open **Material and UV** to inspect its UV layout and material. To see an embedded base color image on a model, import a textured GLB. [Model and asset formats](Mod-assets.md)
2. Turn on **Unlit** to inspect base color without the preview lighting. Turn on **UV grid** to check how the texture maps to the mesh. If the model has multiple materials, choose a material swatch to inspect each one.
3. Open **Assets → Textures** and choose **Import PNG…**. Use `Assets\Textures\purple-fabric-albedo.png` from the directory containing `SlySdk.exe` or use your own PNG. Select the imported texture under **Project assets** and switch between RGBA, R, G, B, and A to inspect the channels. The matching `purple-fabric-normal.png` is a separate sample file in the same folder.

The material preview uses glTF's `baseColorFactor`, `baseColorTexture`, and alpha settings. Use a game playtest to check the final appearance under the game's lighting, fog, and filtering. To reuse a Blender material as a static texture, bake its base color to a PNG and use the PNG in a GLB or as a replacement texture.

## Export a replacement texture for SafeHouse

1. Connect the extracted game data for the target edition. Open **Assets → Textures** and choose **Import PNG…**. Use an edited copy of the texture you want to replace so you can recognize the change in the game. [SDK setup](../README.md)
2. Right-click the imported PNG and choose **Map to a game texture…**. Select the original PNG from the connected installation's `Textures` directory. SafeHouse matches the original's exact file name, which has the format `<width>x<height>_<16-digit-hex-hash>.png`. Your replacement PNG can have a different file name.
3. In **Mapped replacements**, use **Original** and **Replacement** to compare the images. Save the mappings in your `.slyn` project, then choose **Export texture pack…** and save as `Harbor-Textures.sly3mod`. The texture pack is a ZIP containing a `safehouse-mod` manifest named `mod.json` and the replacement PNGs under `files/Textures/`.
4. Enable the texture pack for the same game and edition in SafeHouse and play a scene that uses the original texture. If two packages replace the same texture, the later package wins. A loose file in `Mods/Textures` takes precedence. Test with one replacement active if you need to isolate a conflict.

Run this in PowerShell from the folder containing your exported texture pack to list the target editions and packaged replacements.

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

With a separately obtained matching SafeHouse checkout, read `docs/MODDING.md` for the overlay format. The runtime implements water and sky rendering in `Sly3-Release/water.cpp` and `Sly3-Release/sky.cpp`.

## Troubleshooting

| Symptom | Check |
| --- | --- |
| The PNG opens and the model stays a flat color | In the authoring tool, connect the PNG to **Base Color** and export the relevant UVs in the GLB. |
| The texture picker shows no original PNGs | Check the connected game's data folder and whether the installation contains exported originals under `Textures`. |
| The texture pack loads and the game still shows the original image | Check the edition, original file name, and enabled packages. Visit a scene that uses the mapped texture. |
| Transparency differs between the preview and the game | Inspect the alpha channel and GLB alpha settings. In the game, check which material controls blending for the original surface. |
