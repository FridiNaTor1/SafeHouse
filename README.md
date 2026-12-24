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
  <a href="https://github.com/Mr-Shakos/SafeHouse/releases/tag/sly3-pal-usa-abfac6f"><b>Download SafeHouse for Windows (PAL + USA)</b></a> ·
  <a href="https://github.com/Mr-Shakos/SafeHouse/releases/tag/sly3-slyforge-v1.0.0-windows-r2"><b>SlyForge Studio and tools (R2)</b></a> ·
  <a href="https://mr-shakos.github.io/SafeHouse/shader-studio/"><b>Shader Studio comparison</b></a> ·
  <a href="docs/FEATURES.md">Features</a> ·
  <a href="docs/DEBUG-MENU.md">Debug menu</a> ·
  <a href="docs/MODDING.md">Modding</a> ·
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
| **Sly 3: Honor Among Thieves** | [Windows campaign preview for PAL and USA](progress.md#windows-downloads). All 38 playable maps load on both editions. Some missions may still block progress. See [gameplay results by episode](progress.md#implementation-and-gameplay-progress). |

Sly 1 supports retail discs from the USA, Europe, Japan and Korea. Sly 2 supports the USA, Europe (v1.00 and v2.01),
Japan and Korea. For Sly 3, SafeHouse installs the USA (`SCUS-97464`), Europe v1.00 (`SCES-53409`) and Korea (`SCKA-20063`)
retail discs. It also identifies the second Korean release (`SCKA-20111`) and the European and USA demos. Bentley's Hackpack uses the USA release
(`NPUA80882`).

## Sly 3 campaign progress

**PAL and USA both load 38 of 38 playable maps.** The blue and green bars show the share of maps that load in each chapter. The orange bar shows [all seven implementation milestones](progress.md#implementation-milestones) accepted for Windows x64.

The [gameplay results](progress.md#recorded-gameplay-scores) track mission checks and playtest sign-offs. Both editions passed the [four-key vault delivery and the Doctor M ending](Sly3-Release/STATUS.md#campaign-checks) in separate checkpoint runs. The shared runtime uses each disc’s own scripts and object IDs.

**Legend** · 🟧 Implementation · 🟦 PAL map coverage · 🟩 USA map coverage

```mermaid
---
config:
  xyChart:
    width: 860
    height: 658
    xAxis:
      labelFontSize: 13
  themeVariables:
    xyChart:
      plotColorPalette: '#d47627, #416dce, #14826e'
  themeCSS: |
    .bar-plot-0 rect:not(:first-child),
    .bar-plot-1 rect:nth-of-type(odd),
    .bar-plot-2 rect:first-child,
    .bar-plot-2 rect:nth-of-type(even) { display: none; }
---
xychart-beta horizontal
    x-axis ["Implementation · 100%", "Overall · PAL 100%", "Overall · USA 100%", "Prelude · PAL 100%", "Prelude · USA 100%", "Hazard Room · PAL 100%", "Hazard Room · USA 100%", "Venice · PAL 100%", "Venice · USA 100%", "Outback · PAL 100%", "Outback · USA 100%", "Holland · PAL 100%", "Holland · USA 100%", "China · PAL 100%", "China · USA 100%", "Pirates · PAL 100%", "Pirates · USA 100%", "Kaine finale · PAL 100%", "Kaine finale · USA 100%"]
    y-axis "Progress (%)" 0 --> 100
    bar [100, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]
    bar [0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0]
    bar [0, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100]
```

## Download and play

1. **[Download SafeHouse for Windows x64](https://github.com/Mr-Shakos/SafeHouse/releases/tag/sly3-pal-usa-abfac6f)** for Sly 3 PAL and USA. Choose the [installer](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-pal-usa-abfac6f/SafeHouse-Launcher-Windows-x86_64-Setup.exe) or [portable ZIP](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-pal-usa-abfac6f/SafeHouse-Launcher-Windows-x86_64-Portable.zip). Run Setup or extract the entire ZIP into a new folder and open `SafeHouse.exe`. Use the same type of installation as before to keep using your existing profile. Windows may show a publisher warning for the self-signed Mr-Shakos installer.

   **Edit levels, models and C++ in Studio.** [Install SlyForge Studio v1.0.0](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-Studio-1.0.0-Setup.exe) · [Studio guide with screenshots](downloads/slyforge-sdk/Studio.md). Studio includes the compiler, SDK headers, editable examples and a separate Playtest runtime. Supply your own game data.

   **Install a mod.** [Choose the Coupe, Taxi, Jetpack or NPC Arena for your disc region](docs/SLY3-MODS.md#choose-a-package). Choose **Sly 3 → Mods → Import mod…**, review permissions, then **Install → Grant and enable**. Press **L3 + R3** during free play for the garage. For the Jetpack, press **Select** as Sly and assign **L1**, **L2** or **R2**. [Controls and troubleshooting](docs/SLY3-MODS.md) · [PAL campaign progress](progress.md#pirates).

   **R2 launcher and command-line tools.** This bundle contains an older game build. [Get the combined ZIP](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SafeHouse-SlyForge-Windows-x86_64.zip). Extract the entire folder for the launcher, Guest Kit, eight editable projects across PAL and USA, SDK headers and eight packages. Use the separate Studio installer for the visual editor.

   **Make a mod.** Use the [Windows Guest Kit](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-GuestKit-Windows-x86_64.zip) with the matching [C++ projects and SDK headers](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1.0.0-windows-r2/SlyForge-WASM-Samples.zip). [Build your first package](downloads/slyforge-sdk/samples) · [Runtime API reference](downloads/slyforge-sdk/guide/Runtime-API.md).

   The **[upstream releases](https://github.com/FridiNaTor1/SafeHouse/releases)** offer these packages:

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

2. Open **SafeHouse**, pick a game, choose **Install** and select (or drag in) your disc image (`.iso` or `.chd`).
   The image is checked first: the game, the region, the free space and whether the image is complete.
3. Choose **Play**.

For Bentley's Hackpack, open its game page and choose **Install** to check for
the USA version (NPUA80882) in RPCS3. You can also choose a folder or ZIP
containing the game .pkg, unlock .pkg and full-game .rap license. After
installing, **Reinstall** opens the same source choices. On Nintendo Switch and Switch 2,
install the game on your computer, then copy the installed `hackpack` folder
next to the SafeHouse `.nro` on the SD card. On the Nintendo launcher, select
Hackpack and use L/R to change its language.

The launcher keeps itself up to date: it checks for a new release at startup and updates in place, leaving your saves
and games alone ([details](docs/FAQ.md#how-do-i-update)).
On the Steam Deck, install in Desktop Mode, then use **Add to Steam** on the game's page. More help:
[FAQ and troubleshooting](docs/FAQ.md).

## PC features

<p align="center">
  <img src="docs/images/ultrawide-hud-placement.webp" alt="Paris at 32:9 with the HUD placed at 4:3, 16:9, 16:10 and Match Screen" width="900"><br>
  <sub>Super ultrawide at 32:9, with the HUD at 4:3 (default), 16:9, 16:10 or out to the edges.</sub>
</p>

- **Full keyboard and mouse support:** remappable keys and buttons, mouse camera and aim, and separate invert
  options for the camera, the binocucom and the turrets, for the controller and the mouse.
- **Controller button icons** for Xbox, Steam Controller, Steam Deck, Nintendo Switch, PS5, PS4 and PS3, or the
  original PS2 icons if you prefer them.
- **Sly 3 controller speaker on Windows.** Connect a DualShock 4 v2 or DualSense over USB or Bluetooth and turn on
  **Controller speaker** in **Settings → Audio** for Sly 3. Keep your preferred speakers under **Output device** for
  music and effects. In-game dialogue returns to that output if the wireless connection drops. Bluetooth playback uses
  the controller's speaker mode and can interrupt a separate DualSense Bluetooth microphone stream. Dialogue was heard
  on a physical DualShock 4 v2 over both connections. DualSense audio has only been checked in software.
- **Sly 3 light bar.** On supported PlayStation pads the light is blue for Sly, green for Bentley and purple for Murray.
  During a pursuit it alternates between red and blue, then returns to the current character's color.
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
- **Every region:** USA (NTSC), both PAL versions in every language, the Japanese Kaitou Sly Cooper 2 and the Korean
  release.
- **Mod support:** texture, music, dialog, text and movie replacements, texture packs, and a built-in import of the
  HD textures from the PS3 Sly Collection.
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
    <td><img src="docs/images/ps3-hd-textures.jpg" alt="PS2 and PS3 HD textures side by side"><br><sub>PS3 HD texture import (Sly 2 and Sly 1)</sub></td>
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
