#!/usr/bin/env bash
# Final ELF link check for the test pattern only. The ELF stays on the runner.
set -euo pipefail
export LC_ALL=C
: "${OPENORBIS:?}" "${PSB:?}"
out="$PWD/build/port-check"
exec > >(tee -a "$out/report.txt") 2>&1
ld.lld-18 -m elf_x86_64 -pie --eh-frame-hdr --no-undefined --error-limit=16 \
    --script="$OPENORBIS/link.x" -L"$OPENORBIS/lib" -o "$out/probe.elf" \
    "$OPENORBIS/lib/crt1.o" "$out/videoout.o" "$PSB/lib/radv.o" "$PSB/lib/libz.a" \
    -lc++ -lc++abi -lunwind -lpthread -lc -lm -lclang_rt.builtins-x86_64 \
    -lkernel -lSceLibcInternal -lSceVideoOut -lSceSystemService -lSceGnmDriver -lSceSysmodule -lScePosix
readelf -h "$out/probe.elf" | tee "$PSB/elf-header"
grep -Eq 'Type:.*DYN ' "$PSB/elf-header"
grep -Eq 'Machine:.*X86-64' "$PSB/elf-header"
grep -Eq 'Entry point address: +0x[1-9a-fA-F]' "$PSB/elf-header"
readelf -d "$out/probe.elf" | grep NEEDED
echo "Linked the PS4 display test only. Not run on hardware. No game or installable package."
