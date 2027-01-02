<p align="center">
  <img src="docs/images/safehouse-logo.png" alt="SafeHouse logo" height="160">
</p>

<h1 align="center">SafeHouse</h1>

<p align="center">
  A launcher and native ports of the <b>Sly Cooper</b> games.<br>
  Play from your own game files on Windows, Linux (including the Steam Deck), macOS, Android (including the Meta Quest),<br>
  the Nintendo Switch and the Nintendo Switch 2.
</p>

<p align="center">
  <a href="https://github.com/FridiNaTor1/SafeHouse/releases"><b>Download</b></a> ·
  <a href="docs/FEATURES.md">Features</a> ·
  <a href="docs/DEBUG-MENU.md">Debug menu</a> ·
  <a href="docs/MODDING.md">Modding</a> ·
  <a href="https://mr-shakos.github.io/SafeHouse/slyforge/">SlyForge Studio</a> ·
  <a href="docs/BUILDING.md">Building</a> ·
  <a href="docs/FAQ.md">FAQ</a> ·
  <a href="https://discord.com/invite/SfvzvMg7Mk">Discord</a>
</p>

<p align="center">
  <img src="docs/images/launcher.png" alt="The SafeHouse launcher" width="800">
</p>

## What it is

SafeHouse runs the Sly Cooper games as native programs. SafeHouse includes no
game data. Use your own PlayStation 2 disc images or your own USA copy of
Bentley's Hackpack for PlayStation 3.

| Game | Status |
| --- | --- |
| **Sly Cooper and the Thievius Raccoonus** | Playable. Built on [ProjectCane](https://github.com/theclub654/ProjectCane) by **theclub654**, the native PC port of Sly 1 that made SafeHouse possible. |
| **Sly 2: Band of Thieves** | A native port, fully playable from start to finish. |
| **Bentley's Hackpack** | Includes Alter Ego, System Cracker and Spark Runner. The mobile HUD is a work in progress. |
| **Sly 3: Honor Among Thieves** | Playable, on the USA, European and Korean discs. The newest port, built on the Sly 2 port's engine: it has been tested less than the other two, so please [report](https://github.com/FridiNaTor1/SafeHouse/issues) any problem you find. |

Supported discs: Sly 1 from the USA, Europe, Japan and Korea; Sly 2 from the USA, Europe (v1.00 and v2.01), Japan and
Korea; Sly 3 from the USA (`SCUS-97464`), Europe (`SCES-53409`) and Korea
(`SCKA-20063`). Bentley's Hackpack uses the USA release (NPUA80882).

## Download and play

1. Get the latest package from the **[Releases page](https://github.com/FridiNaTor1/SafeHouse/releases)**:

   | System | Package |
   | --- | --- |
   | Windows | `SafeHouse-Launcher-Windows-x86_64-Setup.exe` (installer) or `...-Portable.zip` (unzip and open `SafeHouse.exe`) |
   | Windows on ARM | `SafeHouse-Launcher-Windows-arm64-Setup.exe` or `...-Portable.zip` |
   | Linux / Steam Deck | `SafeHouse-Launcher-Linux-x86_64.AppImage` (make it executable and open it) or `...-Linux-x86_64.tar.gz` |
   | Linux on ARM (Steam Frame) | `SafeHouse-Launcher-Linux-aarch64.AppImage` or `...-Linux-aarch64.tar.gz` |
   | macOS | `SafeHouse-Launcher-macOS-arm64.dmg` (Apple Silicon) or `...-macOS-x86_64.dmg` (Intel) |
   | Android / Meta Quest (preview) | `SafeHouse-Android-arm64-v8a.apk` |
   | Nintendo Switch (homebrew) | `SafeHouse.nro`, copied to `sdmc:/switch/SafeHouse/` |
   | Nintendo Switch 2 (kaiHEN homebrew) | `SafeHouse-NX2.nro`, copied to `sdmc:/switch/SafeHouse/` |
   | Wii U (homebrew, Sly 2 only) | `SafeHouse-WiiU-Sly2.zip`, unzipped onto the SD card of a console with Aroma (its `README.txt` says how the game gets there); tried with the European 2.01 disc on one console |

2. Open **SafeHouse**, pick a game, choose **Install** and select (or drag in) your disc image (`.iso` or `.chd`).
   The image is checked first: the game, the region, the free space and whether the image is complete.
3. Choose **Play**.

For Bentley's Hackpack, open its game page and choose **Install** to check for
the USA version (NPUA80882) in RPCS3. You can also choose a folder or ZIP
containing the game .pkg, unlock .pkg and full-game .rap license. After
installing, **Reinstall** opens the same source choices. On Nintendo Switch and Switch 2,
install the game on your computer, then copy the installed `hackpack` folder
next to the SafeHouse `.nro` on the SD card, so that the card has
`hackpack/data/index.hpi` there. Until then its cover is dimmed and says "Not installed".

The launcher keeps itself up to date: it checks for a new release at startup and updates in place, leaving your saves
and games alone ([details](docs/FAQ.md#how-do-i-update)).
On the Steam Deck, install in Desktop Mode, then use **Add to Steam** on the game's page. More help:
[FAQ and troubleshooting](docs/FAQ.md).

## SlyForge Studio for Sly 3

[Download Studio](https://mr-shakos.github.io/SafeHouse/slyforge/#download) · [Get started](https://mr-shakos.github.io/SafeHouse/slyforge/#start) · [Play a mod](https://mr-shakos.github.io/SafeHouse/slyforge/#mods) · [Shader Studio](https://mr-shakos.github.io/SafeHouse/slyforge/lab/) · [SDK reference](https://mr-shakos.github.io/SafeHouse/slyforge/sdk/)

**Astra Jetpack Pro** is an example mod that comes with SafeHouse, switched off. To try it, open **Sly 3 → Mods**, review its permissions and enable it. Equip it in the gadget menu, jump and hold its assigned button. You can [remove or restore it](docs/SLY3-MODS.md#try-the-included-astra-jetpack-pro) at any time.

| [Fly over Venice with Astra](docs/SLY3-MODS.md#try-the-included-astra-jetpack-pro) | [Plan a patrol in the original level](downloads/slyforge-sdk/Studio.md#start-a-level-or-change-the-light) |
| :---: | :---: |
| ![In-game flight over a Venetian canal with the jetpack's fuel gauge visible](downloads/slyforge-sdk/media/sly3-astra-flight.png) | ![The Venice hub from above with a guard selected in SlyForge](downloads/slyforge-sdk/media/sly3-level-top.png) |

| What you want to do | Where to start |
| --- | --- |
| Make your first mod | [Install Studio on Windows x64](downloads/slyforge-sdk/Studio.md), open a sample and press **F5** to playtest using your own game files. |
| Build a car | [Explore the Canal Coupé GT in 3D](https://mr-shakos.github.io/SafeHouse/slyforge/garage/), [compare its headlights in Venice](https://mr-shakos.github.io/SafeHouse/slyforge/garage/#road) or [get the Blender file, Studio project and matching Windows preview](downloads/slyforge-sdk/samples/canal-coupe-gt/). |
| Design a level or gadget | [Draw patrols and edit lighting](downloads/slyforge-sdk/Studio.md#start-a-level-or-change-the-light) or [edit Astra’s model, animation and effects](downloads/slyforge-sdk/samples/astra-jetpack-pro/README.md) with the included tools. |
| Write a shader | [Try GLSL in your browser](https://mr-shakos.github.io/SafeHouse/slyforge/lab/), open [Studio Look](downloads/slyforge-sdk/samples/shader-studio/README.md) or [compare POM and PBR in Venice](https://mr-shakos.github.io/SafeHouse/slyforge/#materials). |
| Test light and colour | Open [Luna Notte](downloads/slyforge-sdk/samples/shader-studio/Luna%20Notte.slyn) in Studio, [compare captures](https://mr-shakos.github.io/SafeHouse/shader-studio/) or follow the [Shader guide](downloads/slyforge-sdk/guide/Shader-Studio.md) · [Nederlandse handleiding](downloads/slyforge-sdk/guide/Shader-Studio.nl.md). |
| Write a C++ mod | Follow [Harbor Light](downloads/slyforge-sdk/guide/Harbor-Light.md), then [search the API and browse the headers](https://mr-shakos.github.io/SafeHouse/slyforge/sdk/#headers). |
| Share your work | Keep the editable `.slyn` project. Export a `.sly3mod` and check the target game version and disc region. See the [examples for both PAL and USA](downloads/slyforge-sdk/universal/README.md). |

<details>
<summary><b>Inside SlyForge</b> · Models, lighting, shaders and the mod manager</summary>

| [Model Studio](downloads/slyforge-sdk/Studio.md#try-astra-jetpack-pro) | [Water and lighting](downloads/slyforge-sdk/Studio.md#start-a-level-or-change-the-light) |
| :---: | :---: |
| ![Astra's individual parts and boost timeline](downloads/slyforge-sdk/media/studio-model-11.png) | ![Exposure and moonlight controls with an in-game shot of Venice Canal](downloads/slyforge-sdk/media/sly3-lighting.png) |
| **[Shader Studio](downloads/slyforge-sdk/Studio.md#write-a-shader)** | **[SafeHouse Mods](docs/SLY3-MODS.md)** |
| ![Editing a GLSL shader in the desktop editor](downloads/slyforge-sdk/media/sly3-shader-studio.png) | ![Astra enabled in the launcher with controls to configure or remove it](downloads/slyforge-sdk/media/sly3-mods.png) |

[Explore the editor gallery in English or Dutch](https://mr-shakos.github.io/SafeHouse/slyforge/#tools)

</details>

### Carmelita Khaki 1.3.1

This optional Sly 3 mod includes Carmelita and her compact navy and gold shock pistol. Watch her brows, eyes and mouth react as she speaks. These screenshots show the same frame in Venice with the same camera.

| Original | Carmelita Khaki 1.3.1 |
| :---: | :---: |
| [![Original Carmelita in Venice](https://github.com/Mr-Shakos/SafeHouse/releases/download/slyforge-carmelita-1.3.1/Carmelita-1.3.1-Venice-before.png)](https://github.com/Mr-Shakos/SafeHouse/releases/download/slyforge-carmelita-1.3.1/Carmelita-1.3.1-Venice-before.png) | [![Carmelita Khaki reacting to the same line in Venice](https://github.com/Mr-Shakos/SafeHouse/releases/download/slyforge-carmelita-1.3.1/Carmelita-1.3.1-Venice-after.png)](https://github.com/Mr-Shakos/SafeHouse/releases/download/slyforge-carmelita-1.3.1/Carmelita-1.3.1-Venice-after.png) |

**[PAL (Europe) · .sly3mod](https://github.com/Mr-Shakos/SafeHouse/releases/download/slyforge-carmelita-1.3.1/Carmelita-Khaki-PAL.sly3mod)** · **[USA · .sly3mod](https://github.com/Mr-Shakos/SafeHouse/releases/download/slyforge-carmelita-1.3.1/Carmelita-Khaki-USA.sly3mod)** · [Video, release notes and checksums](https://github.com/Mr-Shakos/SafeHouse/releases/tag/slyforge-carmelita-1.3.1)

For facial expressions, braid and tail motion, use [SafeHouse with the updated renderer](https://github.com/Mr-Shakos/SafeHouse/actions/runs/53298595958) (commit `a38e8337` or later). Choose one mod file for your disc region. Remove older versions from the same library, even if disabled. In SafeHouse, open **Sly 3 → Mods → Import mod**, select the file and enable it.

## PC features

<p align="center">
  <img src="docs/images/ultrawide-hud-placement.webp" alt="Paris at 32:9 with the HUD placed at 4:3, 16:9, 16:10 and Match Screen" width="900"><br>
  <sub>Super ultrawide at 32:9, with the HUD at 4:3 (default), 16:9, 16:10 or out to the edges.</sub>
</p>

- **Full keyboard and mouse support:** remappable keys and buttons, mouse camera and aim, and separate invert
  options for the camera, the binocucom and the turrets, for the controller and the mouse.
- **Controller button icons** for Xbox, Steam Controller, Steam Deck, Nintendo Switch, PS5, PS4 and PS3, or the
  original PS2 icons if you prefer them.
- **Sly 3 on a PlayStation controller:** the light bar shows the character you play (red and blue in a chase), and on
  Windows a DualShock 4 or DualSense can play the dialogue through its speaker (**Settings > Audio > Controller speaker**).
- **Dynamic input icons** that switch instantly to whatever you're playing with.
- **Windows, Linux, SteamOS, macOS, Android, the Meta Quest, the Nintendo Switch and Switch 2.**
- **VR (Sly 2)** on PC headsets and the Meta Quest.
- **High refresh rates:** 30, 60, 90, 120, 144, 240 FPS, uncapped or your monitor's refresh rate; the game speed
  stays the same.
- **Super ultrawide (up to 32:9):** the HUD can sit at 4:3 (default), 16:9, 16:10 or match your screen, with
  improvements to the binocucom, effects and cutscene bars at wider aspect ratios.
- **A debug menu with PC extras:** play as Carmelita, guards and bosses, fly Bentley's RC chopper anywhere, noclip,
  a free camera and warps.
- **Replay Jobs:** jump back into your favourite jobs.
- **Astra Jetpack Pro** is an optional, removable starter mod for Sly 3. [Controls and source](downloads/slyforge-sdk/samples/astra-jetpack-pro/README.md).
- **Every region:** USA (NTSC), both PAL versions in every language, the Japanese Kaitou Sly Cooper 2 and the Korean
  release.
- **Mod support:** texture, music, dialog, text and movie replacements, texture packs, and a built-in import of the
  HD textures from the PS3 Sly Collection. On Windows, Sly 3 also runs C++ mods (new vehicles, gadgets, characters and
  levels): **[docs/SLY3-MODS.md](docs/SLY3-MODS.md)**.
- **Import your old saves** for Sly 1, Sly 2 and Sly 3 from PlayStation 2 memory cards and save files:
  **[docs/SAVE-IMPORT.md](docs/SAVE-IMPORT.md)**.
- **Optional ShadowNet account:** move saves between your devices and take part in the leaderboards of Bentley's
  Hackpack. Everything plays offline and without an account.
- **And more:** long shadows, 30 save slots, Add to Steam and desktop shortcuts.

<table>
  <tr>
    <td width="50%"><img src="docs/images/dynamic-input-icons.webp" alt="Prompts switching between keyboard and controllers"><br><sub>Input icons switch instantly to what you're using</sub></td>
    <td width="50%"><img src="docs/images/controller-icons.webp" alt="Every controller icon set"><br><sub>Icons for every major controller, or the original PS2 ones</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/keyboard-mouse.jpg" alt="Keyboard prompt in the safe house"><br><sub>Full keyboard and mouse support</sub></td>
    <td><img src="docs/images/high-refresh.jpg" alt="Frame-rate choices"><br><sub>High refresh rates, up to uncapped</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/pc-extras-carmelita-aim.webp" alt="Playing as Carmelita in aim mode"><br><sub>Extras: play as Carmelita</sub></td>
    <td><img src="docs/images/debug-menu.jpg" alt="The debug menu"><br><sub>The debug menu (F10)</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/replay-jobs.jpg" alt="Replay Jobs with an operation"><br><sub>Replay Jobs, with operations</sub></td>
    <td><img src="docs/images/regions.jpg" alt="Sly 2's title screen in every region"><br><sub>Every region and language</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/ps3-hd-textures.jpg" alt="PS2 and PS3 HD textures side by side"><br><sub>PS3 HD texture import (Sly 1, Sly 2 and Sly 3)</sub></td>
    <td><img src="docs/images/platforms.jpg" alt="SafeHouse on Linux, Windows and the Steam Deck"><br><sub>Windows, Linux and the Steam Deck</sub></td>
  </tr>
</table>

The full list is in **[docs/FEATURES.md](docs/FEATURES.md)**, the debug menu in
**[docs/DEBUG-MENU.md](docs/DEBUG-MENU.md)** and modding in **[docs/MODDING.md](docs/MODDING.md)**.

## Level editor (Sly 2)

<p align="center">
  <img src="docs/images/editor-cutscene.webp" alt="The cutscene editor playing the end of Rajan's boss fight on its timeline: Neyla brings the Contessa" width="800"><br>
  <sub>The cutscene editor playing the end of Rajan's boss fight: Neyla brings the Contessa (Episode 3)</sub>
</p>

The launcher comes with a level editor for Sly 2 (Windows and Linux): fly through any level, move and add objects,
build with brushes, edit guards, jobs and map states, make new levels and edit cutscenes on a timeline. Your changes
are saved as a mod package that plays on every platform. How to use it:
**[docs/MODDING.md](docs/MODDING.md#the-map-editor-desktop)**.

## Community

- **Discord:** join us on the [ThiefRush Discord](https://discord.com/invite/SfvzvMg7Mk). ThiefRush is also the name
  of the multiplayer fork that is on its way.
- **Patreon:** [Support us on Patreon](https://www.patreon.com/cw/thiefrush).

Bug reports are welcome in the [issues](https://github.com/FridiNaTor1/SafeHouse/issues). Turn on **Save logs** in
**Settings > Advanced**, reproduce the problem, and attach `launcher.log` from **Log folder**.

## Building from source

See **[docs/BUILDING.md](docs/BUILDING.md)**. In short, on Ubuntu 22.04 or newer:

```sh
cmake --preset linux-release
cmake --build --preset linux-release --parallel 4
```

## Credits

- **[ProjectCane](https://github.com/theclub654/ProjectCane) by theclub654:** the native PC port of Sly 1. SafeHouse
  grew out of it; without it none of this would exist.
- **[Mr Shakos](https://github.com/Mr-Shakos):** co-developer. Major contributions to the project and finishing Sly 3: the
  European disc, gameplay fixes, campaign testing and the SlyForge mod tools.
- **Antonio Mena:** work on the Sly 2 port and the macOS port.
- **NaGaa95:** Sly 2 - 3 decompilation, the Switch, Switch 2 and Windows ARM ports.
- **thematuu:** Sly 2 fixes.
- **cooperbooperscooper:** the First Person VR mode.
- **fyrnas:** the Mali GPU shader fix on Android.
- **maxigasparini:** configurable game and disc image folders.
- **eliasm4r:** many Sly 3 fixes, Android and launcher improvements.
- **ridwanc12:** PS3 HD textures for Sly 3.
- **borjavelez:** the fix for the crash at the end of Sly 2's prologue.
- **Xarishark:** RecompLauncher support.
- **LittleSixfie:** the fix for Sly 2 installs on the Switch.
- **hchalin:** the fix for Sly 1's shadow on macOS.
- **[Bachel0r](https://github.com/Bachel0r):** the Wii U port of Sly 2.
- **HoshiYumeHime** (DeviantArt): the SafeHouse logo and the app icon.
- **SteamGridDB artists** (ctwoafiveb, Benuno, AnimeFan69, Spaghetti Overlord, Pedrogon18, RealSayakaMaizono, Nuke,
  simenfje, FrostWolf): the Steam library artwork (`launcher/assets/steam/CREDITS.md`).
- **Kenney** ([kenney.nl](https://kenney.nl)): Input Prompts (CC0), the controller button icons.
- **SDL_GameControllerDB:** the controller mappings.
- **The Braille Institute:** the Atkinson Hyperlegible typeface.
- **The libraries** SafeHouse uses: GLFW, SDL2, FAudio, Dear ImGui, GLAD, GLM, stb, nlohmann/json, miniz, PicoSHA2,
  libchdr, LZ4, FFmpeg, and the Vulkan and OpenXR headers and the OpenXR loader.
  Their licences are in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) and [`licenses/`](licenses).

And at the root of the Sly 2 port: the **[Sly 2 decompilation](https://github.com/Komasia/sly2-decomp)**.
The Sly 3 port is built with the help of the **[Sly 3 decompilation](https://github.com/NaGaa95/sly3-decomp)**.
Thanks to everyone who contributed to these projects.

## Legal

SafeHouse is an unofficial fan project. It is not affiliated with or endorsed by Sony Interactive Entertainment,
Sucker Punch Productions or Sanzaru Games. Sly Cooper and the related names, logos and characters are their
trademarks, used here only to identify the games.

SafeHouse contains no game data. You must own the games and use your own disc images.
