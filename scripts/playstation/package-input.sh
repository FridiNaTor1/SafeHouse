#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C

build_root="${BUILD_ROOT:-$PWD/build}"
out="$build_root/ps4-package-input"
rm -rf "$out"
mkdir -p "$out"

test -s "$build_root/port-check/probe.elf"
cp "$build_root/port-check/probe.elf" "$out/SafeHouse-PS4-USB-Test.elf"
cp "$build_root/port-check/report.txt" "$out/compile-report.txt"

python3 - "$out/manifest.json" "$GITHUB_SHA" <<'PY'
import json
import pathlib
import sys

path = pathlib.Path(sys.argv[1])
path.write_text(json.dumps({
    "title": "SafeHouse PS4 USB diagnostic",
    "content_id": "IV0000-SAFEHOUSE_00-USBTEST00000001",
    "source_commit": sys.argv[2],
    "executable": "SafeHouse-PS4-USB-Test.elf",
    "package_status": "input-only",
    "diagnostic_pkg": "SafeHouse-PS4-USB-Test.pkg",
    "full_safehouse_port": False,
    "requires": [
        "a PS4 application entry executable produced by an authorized build environment",
        "authorized PS4 package metadata and signing tools"
    ],
    "installable_pkg": False,
}, indent=2) + "\n", encoding="utf-8")
PY

cat > "$out/README.txt" <<'EOF'
SafeHouse PS4 package input

This artifact contains the verified PS4 diagnostic ELF and its build report.
It is not an installable PKG. The complete SafeHouse PS4 runtime is not yet a
PS4 target in CMake, and this repository does not contain an authorized PS4
package signer. Do not rename the ELF to eboot.bin.
EOF

(cd "$out" && sha256sum SafeHouse-PS4-USB-Test.elf compile-report.txt manifest.json > SHA256SUMS.txt)
