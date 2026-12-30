# Sly 3 resource packages

See [installing textures and shaders](SLY3-MODS.md#install-hd-textures-and-an-optional-shader) for player instructions. The desktop launcher supports texture packs (resource format 1) and a separate [native material pack](#native-material-packs) (resource format 2).

## Optional shader samples

Windows builds with the Sly 3 guest runtime and Android builds with that runtime and shaderc offer Shader Engine once per profile. It starts disabled. Open **Manage mods**, review the permissions for **Shader Engine** and enable it. On desktop open **Shaders**, choose a profile and save. In game, use the shader options in the pause menu. Select **Off** to return to the original rendering.

- **Venice Adaptive** uses the V1 post-processing path.
- **Venice Weather** uses the V2 pipeline and requires a compatible renderer. Keep the four files in its folder together. If the device cannot run it, use Adaptive or turn shaders off.

Both profiles work independently of an HD texture pack. The launcher preserves existing files, approvals, selections and removal choices. To restore a removed engine, import [shader-engine.sly3mod](../downloads/slyforge-sdk/samples/shader-studio/dist/shader-engine.sly3mod). The [sample profiles](../downloads/slyforge-sdk/samples/shader-studio/profiles) belong in individual subfolders of `Mods/ShaderPacks`. No Studio installation is required.

## Package your own artwork

Use Python 3.10 or newer. Start with a ZIP containing regular files in one pack. Paths are relative to the ZIP root and case-sensitive. Omit directory entries. No game data is required for the packer tests.

```text
ResourcePacks/example/Textures/128x64_0123456789abcdef.png
ResourcePacks/example/Textures/128x64_fedcba9876543210.png
ResourcePacks/example/Materials.json
ResourcePacks/example/Materials/door.png
ShaderPacks/evening/post.frag
```

For format 1, only `Textures/` is required. Each texture name uses the **original** width, height and lowercase 16-digit texture ID. A 4× version of each example above is 512 × 256 pixels. Keep the UV layout, transparency, palette and animation timing. Export still, non-interlaced RGB8 or RGBA8 PNGs up to 8192 pixels on each axis.

Place a `SHA256SUMS.txt` beside the ZIP. Each line contains a lowercase SHA-256 digest, two spaces and the plain filename. Pass the digest from your trusted source separately. In this example, replace `DIGEST` with that value. Choose a new output name.

```sh
python scripts/sly3/pack_resources.py example.zip example.sly3mod --source-sha256 DIGEST --name "Workshop" --version 1.0.0 --author "Your name" --description "Wood and plaster" --scale 4
```

The packer checks the source, compresses one file at a time, verifies the result and rechecks the input. It writes the finished package only after these checks pass. Use a staging folder on the same volume as the output. The printed SHA-256 covers the complete package. Share that value independently with players. Internal checks detect damage but cannot identify who made a package.

## Check texture IDs across worlds

Run the game with your own installed data. The inventory reads the normal material bindings without writing images.

```text
Sly3-Release --headless --data-dir <installation> --no-mod-packages --texture-index all
Sly3-Release --headless --data-dir <installation> --no-mod-packages --texture-index v_canal
python scripts/sly3/verify_texture_identity.py <game-executable> <installation> --all
```

Each `texture-id` line gives the world, shader, animation frame, texture pass, bitmap and PNG filename. Use the complete key to associate a replacement with a surface. A bitmap may have multiple palettes. The index follows the shader's textured passes. Legacy texture dumps can include extra probes that the renderer never selects.

The verifier uses the disc's world keys, empty temporary profiles and separate processes. It checks each selected world's bindings against a sequential inventory. Run it separately on each region you support. A matching inventory confirms stable names across load orders. Check your actual images, shader, draw calls and frame times in the game as well.

Older sequential exports could inherit the previous world's lightness, contrast or saturation. If an existing texture stops matching, compare the same shader, frame and pass under the corrected world palette. Recalibrate both diffuse layers together, preserve the alpha mask and update the material's filenames. Keep shared normals, height and roughness aligned with those layers.

## Materials

The example uses a colour layer and its matching grayscale layer from one opaque surface. Both rules must reference real filenames in the pack. Choose the IDs from your own texture export.

```json
{
  "format": 1,
  "applyToReplacements": true,
  "materials": {
    "128x64_0123456789abcdef.png": {
      "palettePair": true, "atlas": "door", "tileAxes": "none",
      "heightScale": 0.015, "normalScale": 0.6, "roughness": 0.7
    },
    "128x64_fedcba9876543210.png": {
      "palettePair": true, "atlas": "door", "tileAxes": "none",
      "heightScale": 0.015, "normalScale": 0.6, "roughness": 0.7
    }
  }
}
```

For a palette pair, each quadrant uses the 4× dimensions. The full RGBA8 atlas in the example is 1024 × 512. The top row holds ambient colour and tangent-space normals with height in alpha. The bottom row holds ambient occlusion, roughness and metallic data, then lit colour. Keep the four quadrants aligned.

Set `tileAxes` on a pair to specify which UV directions repeat. Use `x` for horizontal repetition, `y` for vertical, `xy` for both and `none` for an isolated panel. Match the setting on both layers. The renderer confines offset samples on non-repeating axes and softens relief near their edges. Omitting the field preserves the older response. Check repeated edges independently and view nearby seams at a shallow angle.

Set `heightScale` to zero to disable displacement. A single-layer material can use `"heightSource": "luma"` without an atlas. Avoid derived height on lettering, faces, animation, cutouts, reflective glass and light masks. The renderer limits resident material atlases to 320 MiB. Test the set used together in each scene.

## Native material packs

Choose resource format 2 to bind your own single-layer atlases to original texture IDs. The atlas contains your opaque base colour and surface maps. Each quadrant has the same size. Supply a non-interlaced RGBA8 PNG with even dimensions up to 8192 × 8192. The upper quadrants hold albedo and tangent normals with height in alpha. The lower quadrants hold occlusion, roughness, metallic and specular in RGBA, then emission. Use your own artwork and check that the surface is static and opaque.

Create a ZIP containing just `ResourcePacks/tiles/Materials.json` and `ResourcePacks/tiles/Materials/ceramic.png`. For example, replace this placeholder texture ID in `Materials.json` with an ID from your game.

```json
{
  "format": 1,
  "applyToReplacements": false,
  "materials": {
    "128x64_0123456789abcdef.png": {
      "atlas": "ceramic", "roughness": 0.7, "heightScale": 0.025
    }
  }
}
```

Keep the same source checksum process. Pass `--material-only` explicitly. Omit `--scale`, textures and shader files. Every rule must reference an included atlas and every atlas must be used. Leave `palettePair`, `tileAxes`, `heightSource` and `grain` out. Keep `heightScale` between 0 and 0.05. Changing between resource formats requires a new pack ID.

```sh
python scripts/sly3/pack_resources.py tiles.zip tiles.sly3mod --source-sha256 DIGEST --name "Tiles" --author "Your name" --description "Ceramic material" --material-only
```

On a desktop build with material support, import the package through **Sly 3 → Mods**, check **Enabled** and restart the game. This selects the resource pack for both regions and leaves Shader Engine selection separate. A missing original ID, an existing texture replacement or an ineligible draw can prevent the atlas from appearing. Older launchers reject resource format 2. Metal and Switch lack the atlas shader. Check the actual result separately on each target.

## Package checks and updates

- The packer writes a `safehouse-mod` version 1 manifest for Sly 3 with both Europe and USA. The `resource_pack` object records the resource format, texture and atlas file counts, a preset ID or empty string and the SHA-256 of `SHA256SUMS`. The latter lists every payload, including any optional preset. It excludes itself and `mod.json`.
- Use 1–31 lowercase ASCII letters, digits or hyphens for pack, atlas and preset IDs. Begin with a letter or digit and avoid reserved device names. Keep the pack ID and preset ID stable across updates. Increment the three-part numeric version. The launcher retains one previous installation.
- A format 1 pack may include one optional `post.frag` with a `vec3 sfShade(...)` entry point. The launcher checks the shader language on import. Distribute the shader loader separately. Do not mix guest binaries or executable scripts into a resource package.
- Limits apply to both compressed and extracted sizes (4 GiB each), entry count (50,000), textures (32,768), material atlases (8,192), individual PNGs (96 MiB), material rules (4 MiB), shader source (16 KiB), index (8 MiB) and manifest (32 KiB). The launcher checks free space for staging before replacing a version.
- Validation includes file paths, PNG dimensions, pixel data, checksums and references. The launcher stages the new files, verifies managed files before replacing them and records recovery steps. If a folder or file conflicts, preserve your edits and resolve the conflict before retrying.

## Recover after an interruption

Reopen the launcher and return to Mods. An unfinished change of the active version rolls back. Retry the same package if extraction stopped before the version change. Once the new selection is committed, it stays active and cancellation is disabled while the launcher checks the retired files. If cleanup was interrupted or a file was locked, close any application holding that file. The next resource import or installed-version check retries cleanup against the saved manifest and file hashes. It leaves changed files, links and unrecognized content alone.

Run `python scripts/sly3/test_pack_resources.py` for the synthetic package checks. The native launcher package tests also exercise installation, updates and recovery.
