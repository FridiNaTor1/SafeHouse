# Materials, shaders and texture packs

The native Windows Sly SDK previews GLB base color and UVs and exports SafeHouse replacement textures in their own package. The earlier Electron editor also includes an experimental GLSL preview. A new shader program for Sly 3 requires a separate integration with the game's renderer.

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
