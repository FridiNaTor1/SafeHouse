#!/usr/bin/env bash
# Build the pinned PS4 Kit Mesa port from verified source distributions.
# This stage runs only on explicit request. No game content, console upload or package step.
set -euo pipefail
export LC_ALL=C
: "${OPENORBIS:?OpenOrbis toolchain required}" "${PSB:?PS4 build directory required}"
export PS4_KIT="$PWD/build/ps4-kit" CLANG_VER=18
export PS4_SYSROOT="$PSB/sysroot"
mkdir -p "$PSB/src" "$PSB/lib" "$PS4_SYSROOT"
fetch() {
    local url=$1 sha=$2 dest=$3 archive="$PSB/src/${1##*/}"
    curl -fsSL --retry 3 --max-time 240 "$url" -o "$archive"
    echo "$sha  $archive" | sha256sum --check
    mkdir -p "$dest"
    tar -xf "$archive" --no-same-owner --strip-components=1 -C "$dest"
}

# OpenOrbis supplies the LLVM 18 C++ headers and static runtimes. Keep one ABI
# across the renderer, loader and Mesa. Only the libc overlay comes from PS4 Kit.
ln -s "$OPENORBIS/include" "$PS4_SYSROOT/include"
ln -s "$OPENORBIS/lib" "$PS4_SYSROOT/lib"
bash "$PS4_KIT/toolchain/prepare-sysroot.sh"
fetch https://zlib.net/fossils/zlib-1.3.1.tar.gz \
    9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23 "$PSB/src/zlib"
(
    cd "$PSB/src/zlib"
    export CC=clang-18 AR=llvm-ar-18 RANLIB=llvm-ranlib-18 CHOST=x86_64-pc-freebsd12
    export CFLAGS="--target=x86_64-pc-freebsd12-elf --sysroot=$OPENORBIS -isystem $OPENORBIS/include -fPIC -march=btver2 -D_BSD_SOURCE=1 -O2"
    ./configure --static
    make -j"$(nproc)" libz.a
    cp libz.a "$PSB/lib/"
    cp zlib.h zconf.h "$PS4_SYSROOT/libc-overlay/"
)

# Use the release tarball instead of pulling Mesa's entire git history.
fetch https://archive.mesa3d.org/mesa-26.0.8.tar.xz \
    caf1c0061a68e88dfa74967a7e780c0e85d65b6c4e334cd69095a5dc54ad78bc "$PSB/src/mesa"
fetch https://dri.freedesktop.org/libdrm/libdrm-2.4.125.tar.xz \
    d4bae92797a50f81a93524762e0410a49cd84cfa0f997795bc0172ac8fb1d96a "$PSB/src/libdrm"
(
    cd "$PSB/src/mesa"
    git init -q
    git config user.name "SafeHouse CI"
    git config user.email "ci@localhost"
    git add -f .
    git commit -qm mesa-26.0.8
    git tag mesa-26.0.8
    git am -q "$PS4_KIT"/gpu/mesa-patches/*.patch
)
git -C "$PSB/src/libdrm" init -q
# SceLibcInternal exports qsort_s but the OpenOrbis C headers only declare
# qsort. Select Mesa's portable, thread-local qsort implementation.
sed -i "/^  'qsort_s': '',/d" "$PSB/src/mesa/meson.build"
# Report independent compiler errors in the same run.
sed -i 's/^ninja -C /ninja -k 0 -C /' "$PS4_KIT/gpu/build-mesa.sh"
# Meson uses the sysroot's zlib for the shader cache.
cp "$PSB/lib/libz.a" "$OPENORBIS/lib/"
bash "$PS4_KIT/gpu/build-mesa.sh" > "$PSB/mesa.log" 2>&1 || {
    grep -E 'error:|ERROR:' "$PSB/mesa.log" | sort -u | head -40 || true
    tail -30 "$PSB/mesa.log"
    exit 1
}
# Use the same static driver set as ps4_kit_link_mesa.
cd "$PSB/build/mesa"
mapfile -t libs < <(sed -n '/^function(ps4_kit_link_mesa /,/^endfunction()/p' "$PS4_KIT/ps4-kit.cmake" | grep -oE 'src/[-_a-zA-Z0-9/]+\.a')
test "${#libs[@]}" -ge 10
ld.lld-18 -r -m elf_x86_64 --whole-archive "${libs[@]}" --no-whole-archive -o "$PSB/lib/radv.o"
nm -g --defined-only "$PSB/lib/radv.o" > "$PSB/exports"
grep -w vk_icdGetInstanceProcAddr "$PSB/exports"
grep -w vk_common_GetDeviceProcAddr "$PSB/exports"
