# Building SafeHouse

[Back to the README](../README.md)

Most players should use the packages on the [Releases page](https://github.com/FridiNaTor1/SafeHouse/releases), which
are built by this repository's GitHub Actions workflows (`.github/workflows/`). This page is for building it yourself.

You need CMake 3.22 or newer, a C++20 compiler and Ninja (or Visual Studio 2022 for the launcher and Sly 1 on
Windows). GLFW 3.4, FAudio 25.02 and the SDL 2.30.11 fallback are downloaded at configure time, pinned by SHA-256, so
the first configure needs internet access. Dear ImGui, GLAD, GLM, stb, nlohmann/json, miniz, the Windows FFmpeg build
and the launcher's typeface are in the repository.

## Getting the sources

Sly 1 is a git submodule (`Sly1/`: [FridiNaTor1/Sly1-safehouse](https://github.com/FridiNaTor1/Sly1-safehouse), a fork
of [theclub654/ProjectCane](https://github.com/theclub654/ProjectCane) whose `safehouse` branch is upstream plus
SafeHouse's patches). Clone with `--recursive`:

```sh
git clone --recursive https://github.com/FridiNaTor1/SafeHouse.git
# an existing clone, or after a pull that moved the submodule:
git submodule update --init
```

Without it `Sly1/` is empty and configuring stops with a message (or configure with `-DCANE_BUILD_GAME=OFF` to build
without Sly 1). `cmake/sly1.cmake` builds the game from `Sly1/Sly1-Release` under SafeHouse's own CMake (the fork's
top-level CMake is not used) with `CANE_SAFEHOUSE` defined: the fork's `platform/platform.h` then forwards to SafeHouse's
`platform/platform.h`. Updating the fork from upstream: `tools/sly1-update.sh` (fetch, fast-forward `master`, tag
`safehouse-YYYY-MM-DD`, rebase `safehouse`, optionally re-pin `Sly1/`; see the script's header).

To build against a local clone of the fork (commits not pushed yet), point the submodule there in this checkout only:

```sh
git config submodule.Sly1.url /path/to/Sly1-safehouse-clone
git -c protocol.file.allow=always submodule update --init Sly1
```

(`.gitmodules` keeps the GitHub URL; `git config --unset submodule.Sly1.url` and `git submodule sync` go back to it.)

## Linux

Ubuntu 22.04 or newer (install `file` and `desktop-file-utils` as well to make AppImages):

```sh
sudo apt install build-essential cmake ninja-build libgl1-mesa-dev libxrandr-dev libxinerama-dev libxcursor-dev \
  libxi-dev libwayland-dev libxkbcommon-dev wayland-protocols libsdl2-dev libavformat-dev libavcodec-dev \
  libavutil-dev libswscale-dev
cmake --preset linux-release
cmake --build --preset linux-release --parallel 4
ctest --test-dir build/linux-release --output-on-failure
```

The programs are in `build/linux-release/bin`: `safehouse` (the launcher), `Sly1-Release`, `Sly2-Release` and the disc
tools. If your Wayland development packages are too old, configure with `-DGLFW_BUILD_WAYLAND=OFF` (X11 / XWayland).

## Windows

The release packages are cross-compiled from Linux with [LLVM/MinGW](https://github.com/mstorsjo/llvm-mingw) (Sly 2
and Sly 3 do not build with MSVC). Point `CANE_MINGW_ROOT` at an LLVM/MinGW toolchain and use the `windows-cross`
preset:

```sh
export CANE_MINGW_ROOT=/path/to/llvm-mingw
cmake --preset windows-cross -DCANE_BUILD_SLY2=ON
cmake --build --preset windows-cross --parallel 4
```

The cross build downloads Microsoft's pinned XAudio2 redistributable. The Visual Studio 2022 preset
(`windows-release`) builds the launcher and Sly 1 natively.

## macOS

`.github/workflows/macos.yml` is the reference: Homebrew's `ninja`, `nasm`, `glslang` and `spirv-cross` (Sly 1's
programs are translated to Metal Shading Language at build time: `cmake/metal_shaders.py`), FFmpeg built by
`scripts/macos/ffmpeg.sh`, then

```sh
scripts/macos/ffmpeg.sh "$PWD/build/ffmpeg"
cmake --preset macos-release -DCANE_FFMPEG_ROOT="$PWD/build/ffmpeg"
cmake --build --preset macos-release --parallel 4
```

On macOS the games' OpenGL runs on Metal (`platform/metal`). The macOS build has the launcher, Sly 1 (the `Sly1/`
submodule), Sly 2 and Sly 3.

## Wii U

Sly 2 only, with [devkitPro](https://devkitpro.org) (devkitPPC, wut and the Wii U portlibs) and Python 3. It has its own
makefile, `wiiu/Makefile`; CMake only writes two headers. The movies need FFmpeg 7.1's MPEG-2 decoder, built once from
its sources (7.1 or 7.1.1); devkitPro's image `docker.io/devkitpro/devkitppc` has everything else:

```sh
export DEVKITPRO=/path/to/devkitPro
wiiu/ffmpeg.sh /path/to/ffmpeg-7.1 /path/to/ffmpeg-wiiu
wiiu/build.sh FFMPEG=/path/to/ffmpeg-wiiu/prefix
```

`wiiu/out/sly2.wuhb` starts from the Homebrew Launcher in Aroma, with the game's files (the folder SafeHouse installs, or
the disc's own files) in `wiiu/sly2/data` on the SD card. `wiiu/builder` is a
Windows program that makes an installable title from the player's own disc image. The picture needs CafeGLSL's
`glslcompiler.rpl` (from its releases) in the SD card's `wiiu/libs` folder (`GFX=stub` builds the game without a picture, to test its logic). The Wii U's code is in
`platform/wiiu`; in the shared files it is inside `#ifdef __WIIU__`.

`wiiu/package.py` puts the two into a zip for the SD card, as the release's `SafeHouse-WiiU-Sly2.zip`.

The Wii U version was tried with the European 2.01 disc on one console. It has no ShadowNet, trophies, speedrunner mode
or local co-op.

## Options

| Option | Default | What it does |
| --- | --- | --- |
| `CANE_BUILD_GAME` | ON | Sly 1 (`Sly1-Release`) |
| `CANE_BUILD_SLY2` | ON | Sly 2 (`Sly2-Release`) |
| `CANE_BUILD_SLY3` | ON | Sly 3 (`Sly3-Release`) |
| `CANE_BUILD_LAUNCHER` | ON | The launcher |
| `CANE_LTO` | auto | Link-time optimization (on when supported and the machine has at least 6 GB of RAM) |
| `CANE_X86_64_V2` | OFF | Build for x86-64-v2 CPUs (SSE4.2, POPCNT; GCC / Clang) |
| `CANE_FFMPEG_ROOT` | | Another FFmpeg build. The release packages use `scripts/ffmpeg-minimal.sh linux PREFIX` (or `windows`) (the games' codecs only, much smaller than a system FFmpeg); macOS uses `scripts/macos/ffmpeg.sh` |
| `CANE_LAUNCHER_SOURCE_BUILD` | OFF | Development builds: the launcher's **Settings > Advanced > Custom runtime** builds and uses the games from a source checkout |

CMake's `FETCHCONTENT_SOURCE_DIR_GLFW`, `FETCHCONTENT_SOURCE_DIR_FAUDIO` and `FETCHCONTENT_SOURCE_DIR_SDL2` use local
copies of those dependencies instead of downloading them.

## Packages

```sh
python3 scripts/package.py --build build/linux-release                                   # tar.gz
python3 scripts/package.py --build build/linux-release --appimagetool /path/to/appimagetool  # + AppImage
python3 scripts/package.py --build build/windows-cross --windows                         # Setup.exe + Portable.zip
python3 scripts/macos/package.py --build build/macos-release --ffmpeg build/ffmpeg       # SafeHouse.app
```

The packages land in `dist/`. The Windows setup needs NSIS 3 (`apt install nsis`; `--makensis PATH` for another
location; `--windows-package portable` makes only the zip). The setup accepts `/S` (silent) and `/DESKTOP` (desktop
shortcut). Linux packages carry their shared libraries but use the system's C / C++ runtime and graphics drivers, so
build them on the oldest distribution you want to support (the releases use Ubuntu 22.04).

## Command line

The launcher: `--install ISO` (the disc decides the game), `--verify [sly1|sly2|sly3]`, `--play [sly1|sly2|sly3]`,
`--add-to-steam GAME` and `--steam-status`.

The disc installer:

```sh
cane-extractor --iso game.iso --output /path/to/data --non-interactive --progress=jsonl
cane-extractor --iso game.iso --validate-only
cane-extractor --iso game.iso --identify    # which game a disc image is, as JSON
```

The games take `--data-dir PATH` and `--user-dir PATH`; the launcher passes them.

## Tests

`ctest` checks the disc installer's input rejection, the launcher's profile locations, disc identification, the install
and launch contracts, the Steam and desktop shortcuts, the PS3 HD import's disc reader, Sly 2's rumble timing and the
launcher's copy of the settings format. `scripts/test-launcher-games.py` and `scripts/test-extractor.py` can also check
real disc images.
