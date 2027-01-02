#!/usr/bin/env bash
# Final ELF link check for the test pattern only. The artifact is an unsigned technical diagnostic.
set -euo pipefail
export LC_ALL=C
: "${OPENORBIS:?}" "${PSB:?}"
build_root="${BUILD_ROOT:-$PWD/build}"
out="$build_root/port-check"
exec > >(tee -a "$out/report.txt") 2>&1
clang++-18 --target=x86_64-pc-freebsd12-elf -D_BSD_SOURCE=1 -fPIC -march=btver2 \
    -nostdinc++ -isystem "$OPENORBIS/include/c++/v1" --sysroot="$OPENORBIS" -isystem "$OPENORBIS/include" \
    -std=c++20 -O2 -c scripts/playstation/probe_runtime.cpp -o "$out/runtime.o"
ld.lld-18 -m elf_x86_64 -pie --eh-frame-hdr --no-undefined --error-limit=16 \
    --script="$OPENORBIS/link.x" -L"$OPENORBIS/lib" -o "$out/probe.elf" \
    "$OPENORBIS/lib/crt1.o" "$out/videoout.o" "$out/runtime.o" "$PSB/lib/radv.o" "$PSB/lib/libz.a" \
    -lc++ -lc++abi -lunwind -lpthread -lc -lm -lclang_rt.builtins-x86_64 \
    -lkernel -lSceLibcInternal -lSceVideoOut -lSceSystemService -lSceGnmDriver -lSceSysmodule -lScePosix -lScePad -lSceUserService
readelf -h "$out/probe.elf" | tee "$PSB/elf-header"
grep -Eq 'Type:.*DYN ' "$PSB/elf-header"
grep -Eq 'Machine:.*X86-64' "$PSB/elf-header"
grep -Eq 'Entry point address: +0x[1-9a-fA-F]' "$PSB/elf-header"
readelf -d "$out/probe.elf" | grep NEEDED
echo "Linked the PS4 display test only. Not run on hardware. No game or installable package."
