# SafeHouse PS4 display and USB diagnostic

This is a read-only hardware test. It contains no disc data, game launcher, gameplay, installer or console package. GitHub only builds and links it. A green run does not verify physical video output or USB access.

Select **PlayStation port checks** in Actions, choose **Run workflow** on main and leave **ps4** and **Link the PS4 display and USB test** selected. The workflow saves the diagnostic ELF, its checksum and a separate build report. Other choices allow object-only checks, including PowerPC compilation for PS3.

When **Export the PS4 package input and manifest** is enabled, the run also saves
`SafeHouse-PS4-package-input`. This is a verified package-input bundle containing
the diagnostic ELF, an OpenOrbis-built development `.pkg`, compiler report,
manifest and checksums. It is not the full SafeHouse game package: the complete
runtime is not yet a PS4 CMake target. The package contains only the USB/VideoOut
diagnostic and has not been tested on physical hardware by CI.

The same target is available locally through CMake on Linux:

```sh
cmake -S . -B build/ps4-cmake -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/openorbis-ps4-toolchain.cmake -DCANE_PS4=ON
cmake --build build/ps4-cmake --target SafeHouse-PS4-PackageInput
```

The OpenOrbis toolchain and the already-built RADV library must be supplied by
the environment; CMake does not download a console runtime or game data. The
OpenOrbis package tools create the development package when they are present.

## Expected behaviour on supported hardware

1. VideoOut displays black and teal. The test checks a framebuffer readback of both colours and counts submitted flips.
2. The disc list searches accessible USB mounts 0 through 7. Use a complete PS2 ISO at the root or in SafeHouse/PS2. Each drive is searched up to two directories deep, 2,500 entries and 25 recognised images. Hidden entries and symlinks are skipped.
3. Up and Down move the selection. Triangle rescans after inserting or removing a drive. Circle exits. The screen closes after 90 seconds of inactivity.
4. The list identifies supported releases by SYSTEM.CNF and checks file bounds. Identification alone does not establish that the full game data is intact. This test never extracts, modifies or starts an image.

Exit codes 1 and 2 indicate renderer startup or missing clear functions. Codes 3 and 4 indicate failed readback or too few flips. Codes 5 through 8 cover the font, drawing functions, viewport and framebuffer respectively.

## Sources

The toolchain and driver source versions are pinned in the workflow and build scripts. The PS4 Kit VideoOut interface is used with the OpenOrbis runtime, Mesa RADV and the existing SafeHouse shader table. The embedded Atkinson Hyperlegible font comes from launcher/assets.
