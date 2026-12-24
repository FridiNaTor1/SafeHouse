# SlyForge Shader Studio

[Open the interactive comparison](https://mr-shakos.github.io/SafeHouse/shader-studio/) · [Get the offline kit](https://github.com/Mr-Shakos/SafeHouse/releases/download/slyforge-shader-studio-v1/SlyForge-Shader-Studio-4.zip) · [Nederlandse handleiding](LEESMIJ.md)

Drag the divider across the scene to see how each profile changes the same frame. You can also tap the image or focus the divider and use the arrow keys. Choose OpenGL or Vulkan and switch between two camera positions. Each comparison uses game captures. No game installation is needed for the viewer. For offline use, extract the ZIP first and open `Galerij.html` with its folders alongside it.

**Playing the profiles requires a shader-capable SafeHouse build** and your own Sly 3 game data. The e4bd6bc campaign build and the R2 tools predate these new effects. An older build may accept a package without changing the image. This kit contains examples, with no game executable or game data.

| Profile | What to look for | Editable project | Mod |
| --- | --- | --- | --- |
| Amber Hour | Warm light around windows and lamps | [AmberHour.slyn](AmberHour/AmberHour.slyn) | [amberhour.sly3mod](AmberHour/dist/amberhour.sly3mod) |
| Blue Hour | Cooler shadows, smaller highlights and darker corners | [BlueHour.slyn](BlueHour/BlueHour.slyn) | [bluehour.sly3mod](BlueHour/dist/bluehour.sly3mod) |
| Silver Print | High contrast with a trace of colour | [SilverPrint.slyn](SilverPrint/SilverPrint.slyn) | [silverprint.sly3mod](SilverPrint/dist/silverprint.sly3mod) |
| Lantern Skies | Moonlight, clouds, water and indirect light in Venice | [LanternSkies.slyn](LanternSkies/LanternSkies.slyn) | [lanternskies.sly3mod](LanternSkies/dist/lanternskies.sly3mod) |

## Try a profile

1. Import one `.sly3mod` in the SafeHouse mod library. Review its permissions and enable it for Sly 3 PAL or USA. Open Seas is optional. Enable one profile at a time to keep the comparison meaningful.
2. Open **Edit config**, change one value, save and restart the game. The Lantern Skies captures use **Path tracing** set to **High**. This optional effect estimates indirect light from visible colour and depth. It cannot sample off-screen geometry. Leave it off on slower GPUs.
3. To make your own version, open a `.slyn` project in SlyForge Studio. Give the project a unique mod ID, adjust the settings in `manifest.json`, then build and test your package. The examples expose built-in shader parameters. They do not execute arbitrary GLSL.

The [checksums](SHA256SUMS.txt) cover the original files in the offline kit. To verify the ZIP itself, use the SHA-256 file on the [release page](https://github.com/Mr-Shakos/SafeHouse/releases/tag/slyforge-shader-studio-v1).
