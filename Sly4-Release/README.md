# Sly4-Release (in development)

Sly Cooper: Thieves in Time as a native port on the shared Sanzaru engine (`ape-common`, shared with
`Bentley-Release`), running the user's own installed copy. In development: `CANE_BUILD_SLY4` (off by default), Linux
only for now; of the release packages only Linux x86_64 has it. The launcher says that it is in development;
`SAFEHOUSE_SLY4=1` in the environment opens it (install, play, settings, cloud saves, trophies; also needed by the commands
below), and says "Not in this version" where the package has none. Milestones and the work log are kept in `notes/` (development checkouts only).

## Layout

| Path | What |
|---|---|
| `main.cpp` | command line, window + renderer, mount the installation, the main loop |
| `game/game.h`, `game/gameapp.cpp` | `Config` (the command line), `GameApp`: phases = the retail GameApp state byte, the GUI scenes, tuning, strings, options, audio |
| `game/startup.*`, `game/movie.*` | the epilepsy / Sony cards and the Sanzaru Bink movie (phases 5, 6) |
| `game/frontend.*` | the FrontEnd level, the title, the main menu, Options, New Game (phases 7, 8, 10, 13, 16-18) |
| `game/level.*` | the level registry and `LevelSession` (world, directors, HUDs of one level): the front end and the game's levels |
| `game/data.*` | the installation (asset version 3, [notes/FORMATS.md](notes/FORMATS.md)): manifest, the shared install reader (`ape::InstallPack`), bounded member / XMB reads, cooked levels from the packs, loose files |
| `game/input.*`, `game/options.*`, `game/tuning.h` | the pad (keyboard / gamepad / `--input`), `sly4-options.ini`, `Scripts/Tuning.xmb` |
| `install/` | the launcher's installer (`cane-extractor --game sly4`, `safehouse --install-sly4`), its test (`ctest -R sly4-install`) |
| `install.cmake` | the build switch, the installer's targets, the game |
| `tools/` | development harnesses and the RPCS3 reference routes (development checkouts only) |

## Build and run

```sh
cmake -S . -B build/dev -DCANE_BUILD_SLY4=ON -DCANE_BUILD_GAME=ON -DCANE_BUILD_BENTLEY=ON
cmake --build build/dev --target Sly4-Release cane-launcher cane-extractor -j4
safehouse --install-sly4 SOURCE      # a decrypted USA PS3 ISO (BCUS98247) or the game folder
safehouse --verify sly4              # every installed file against its SHA-256
cane-extractor --sly4-check-install installations/sly4 [SOURCE]   # every archive member rebuilt from the packs
cane-extractor --game sly4 --output installations/sly4            # upgrade an older install in place (no disc)
safehouse --play sly4                # or Play on the launcher's Sly 4 page
Sly4-Release --data-dir installations/sly4 --user-dir PROFILE
```

Options (`Sly4-Release --help`), as `Bentley-Release`: `--data-dir`, `--user-dir`, `--headless` (GLFW's null platform,
lavapipe, fixed steps; also `SLY4_HEADLESS=1`, `SLY4_HEADLESS_ICD`), `--hidden`, `--fixed-step`, `--size WxH`,
`--frames N`, `--input SPEC`, `--shots LABEL@FRAME,... --shot-dir DIR`, `--skip-intro`, `--level PATH`
(`Paris/Streets`), `--trace FILE`, `--dump-render PREFIX@FRAME`, `--env NAME=VALUE`; `SLY4_RENDERER=vulkan|opengl`.

```sh
# the boot to the title, then the main menu, headless (the title at frame ~1222)
Sly4-Release --headless --frames 1500 --input start@1300 --shots title@1290,menu@1400 --shot-dir SHOTS \
    --trace TRACE.txt --data-dir INSTALLATION --user-dir PROFILE
# New Game -> Paris/Streets
Sly4-Release --headless --skip-intro --frames 400 --input start@60,cross@120 --shots paris@390 --shot-dir SHOTS ...
```
