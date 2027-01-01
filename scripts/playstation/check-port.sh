#!/usr/bin/env bash
# Manual Linux CI check. Compile real translation units without packaging
# a game, running a console binary or distributing toolchain files.
set -euo pipefail
export LC_ALL=C
build_root="${BUILD_ROOT:-$PWD/build}"
out="$build_root/port-check"
mkdir -p "$out"
check() {
    local target=$1 url digest arch prefix cc cxx
    local -a flags=()
    case "$target" in
        ps3)
            url=https://github.com/ps3dev/ps3dev/releases/download/nightly-2026-12-28/ps3dev-linux-X64.tar.gz
            digest=d0160b732a991568ea13f94b53b72c12f84fa0d8d29c58e26de9ecec2150c4d5
            arch=PowerPC
            ;;
        ps4)
            url=https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases/download/v0.5.4/toolchain-llvm-18.tar.gz
            digest=3c7cd5bb593ca74fa1c13fd59f3938dc0fc07985167f7275063019e63abe4526
            arch=X86-64
            ;;
        *) echo "Choose ps3 or ps4" >&2; return 2 ;;
    esac
    echo "$target: $url"
    local work
    work=$(mktemp -d "$RUNNER_TEMP/port-check.XXXXXXXX")
    curl -fsSL --retry 3 --max-time 360 -o "$work/sdk.tar.gz" "$url"
    echo "$digest  $work/sdk.tar.gz" | sha256sum --check
    tar -xzf "$work/sdk.tar.gz" --no-same-owner -C "$work"
    if [[ $target == ps3 ]]; then
        cxx=$(find "$work" -name ppu-g++ -print -quit)
        test -n "$cxx"
        export PS3DEV="${cxx%/ppu/bin/ppu-g++}"
        export PSL1GHT="$PS3DEV"
        export PATH="$PS3DEV/ppu/bin:$PS3DEV/bin:$PATH"
        cc=ppu-gcc
    else
        local header
        header=$(find "$work" -path '*/include/c++/v1/cstddef' -print -quit)
        test -n "$header"
        prefix="${header%/include/c++/v1/cstddef}"
        if [[ -n ${GITHUB_ENV:-} ]]; then
            printf 'OPENORBIS=%s\nPSB=%s/build/ps4-driver\n' "$prefix" "$PWD" >> "$GITHUB_ENV"
        fi
        cc=clang-18
        cxx=clang++-18
        # The OpenOrbis BSD feature set exposes both nanosleep (atomics) and vasprintf (locale).
        flags=(--target=x86_64-pc-freebsd12-elf -D_BSD_SOURCE=1
               -fPIC --sysroot="$prefix" -isystem "$prefix/include")
    fi
    "$cc" --version
    "$cc" "${flags[@]}" -std=c11 -O2 -c Libraries/lz4/lz4.c -o "$out/lz4.o"
    if [[ $target == ps4 ]]; then
        flags=(-nostdinc++ -isystem "$prefix/include/c++/v1" "${flags[@]}")
    fi
    "$cxx" --version
    "$cxx" "${flags[@]}" -std=c++20 -O2 -c Sly3-Release/regionids.cpp -o "$out/regionids.o"
    local -a objects=("$out/lz4.o" "$out/regionids.o")
    if [[ $target == ps4 ]]; then
        local kit="${PS4_KIT_ROOT:-$PWD/build/ps4-kit}/gpu"
        flags+=(-std=c++20 -DCANE_PS4_VIDEOOUT=1 -DCANE_VULKAN=1 -march=btver2
                -I Libraries/include -I platform -I platform/vulkan -I "$kit" -O2)
        local generated="$build_root/ps4-shaders"
        if [[ ! -s "$generated/vk_shaders.cpp" ]]; then
            local glslang="${GLSLANG_VALIDATOR:-$(command -v glslangValidator)}"
            test -n "$glslang"
            python3 cmake/vulkan_shaders.py --source "$PWD" --output "$generated" \
                --glslang "$glslang" --game Sly3-Release
        fi
        for unit in vk_loader vk_compat gl_vulkan; do
            "$cxx" "${flags[@]}" \
                -c "platform/vulkan/$unit.cpp" -o "$out/$unit.o"
            objects+=("$out/$unit.o")
        done
        "$cxx" "${flags[@]}" -c "$kit/ps4_vk_wsi.cpp" -o "$out/wsi.o"
        "$cxx" "${flags[@]}" -c "$generated/vk_shaders.cpp" -o "$out/shaders.o"
        "$cxx" "${flags[@]}" -c scripts/playstation/videoout_probe.cpp -o "$out/probe.o"
        ld -r -m elf_x86_64 -o "$out/videoout.o" "$out"/{probe,wsi,shaders,vk_loader,vk_compat,gl_vulkan}.o
        objects+=("$out/videoout.o")
        # A dynamically loaded desktop Vulkan library isn't available on this target.
        nm -uC "$out/vk_loader.o" "$out/gl_vulkan.o" > "$work/imports"
        grep -F ps4kit::vk_get_instance_proc_addr "$work/imports"
        nm -uC "$out/videoout.o" > "$work/unresolved"
        if grep -E 'ps4kit_|ps4kit::|CaneVk::|cane::vk::' "$work/unresolved"; then return 1; fi
        grep -w vk_icdGetInstanceProcAddr "$work/unresolved"
        echo "VideoOut partial link passed. Mesa RADV and console runtime still required."
        if grep -Ew 'dlopen|dlsym|glfw[A-Za-z0-9_]+' "$work/imports"; then return 1; fi
    fi
    for obj in "${objects[@]}"; do
        echo "Checking ${obj##*/}"
        readelf -h "$obj" | tee "$work/header"
        grep -Eq "Machine:.*$arch" "$work/header"
        grep -Eq 'Type:.*REL ' "$work/header"
    done
    echo "$target object compilation passed. No linked application or installable package."
}
check "$1" 2>&1 | tee "$out/report.txt"
