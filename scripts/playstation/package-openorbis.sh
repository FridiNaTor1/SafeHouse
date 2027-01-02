#!/usr/bin/env bash
# Build a development/homebrew PS4 package for the standalone diagnostic only.
# This never packages the desktop SafeHouse runtime or any game data.
set -euo pipefail
export LC_ALL=C

build_root="${BUILD_ROOT:-$PWD/build}"
toolchain="${OPENORBIS:?OPENORBIS must point to OpenOrbis}"
toolbin="${OPENORBIS_BIN:-$toolchain/bin/linux}"
create_fself="${CREATE_FSELF:-$toolbin/create-fself}"
create_gp4="${CREATE_GP4:-$toolbin/create-gp4}"
pkgtool="${PKGTOOL_CORE:-$toolbin/PkgTool.Core}"
stage="$build_root/ps4-package-stage"
out="$build_root/ps4-package-input"

for tool in "$create_fself" "$create_gp4" "$pkgtool"; do
    test -x "$tool" || { echo "Missing OpenOrbis packaging tool: $tool" >&2; exit 1; }
done
test -s "$build_root/port-check/probe.elf"
rm -rf "$stage"
mkdir -p "$stage/sce_sys"

(cd "$stage" && "$create_fself" \
    -in="$build_root/port-check/probe.elf" \
    -out="$stage/probe.oelf" \
    --eboot eboot.bin \
    --paid 0x3800000000000011)

"$pkgtool" sfo_new "$stage/sce_sys/param.sfo"
"$pkgtool" sfo_setentry "$stage/sce_sys/param.sfo" APP_TYPE --type Integer --maxsize 4 --value 1
"$pkgtool" sfo_setentry "$stage/sce_sys/param.sfo" APP_VER --type Utf8 --maxsize 8 --value 0.1
"$pkgtool" sfo_setentry "$stage/sce_sys/param.sfo" ATTRIBUTE --type Integer --maxsize 4 --value 0
"$pkgtool" sfo_setentry "$stage/sce_sys/param.sfo" CATEGORY --type Utf8 --maxsize 4 --value gd
"$pkgtool" sfo_setentry "$stage/sce_sys/param.sfo" CONTENT_ID --type Utf8 --maxsize 48 --value IV0000-SAFEHOUSE_00-USBTEST00000001
"$pkgtool" sfo_setentry "$stage/sce_sys/param.sfo" DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
"$pkgtool" sfo_setentry "$stage/sce_sys/param.sfo" SYSTEM_VER --type Integer --maxsize 4 --value 0
"$pkgtool" sfo_setentry "$stage/sce_sys/param.sfo" TITLE --type Utf8 --maxsize 128 --value 'SafeHouse PS4 USB Test'
"$pkgtool" sfo_setentry "$stage/sce_sys/param.sfo" TITLE_ID --type Utf8 --maxsize 12 --value USBT00001
"$pkgtool" sfo_setentry "$stage/sce_sys/param.sfo" VERSION --type Utf8 --maxsize 8 --value 0.1

(cd "$stage" && "$create_gp4" -out pkg.gp4 \
    --content-id=IV0000-SAFEHOUSE_00-USBTEST00000001 \
    --files eboot.bin sce_sys/param.sfo)
(cd "$stage" && "$pkgtool" pkg_build pkg.gp4 .)

pkg=$(find "$stage" -maxdepth 1 -type f -name '*.pkg' -print -quit)
test -n "$pkg" || { echo "OpenOrbis did not produce a PKG" >&2; exit 1; }
cp "$pkg" "$out/SafeHouse-PS4-USB-Test.pkg"
cat > "$out/PKG-README.txt" <<'EOF'
This is an OpenOrbis-built development package for the standalone USB/VideoOut
diagnostic only. It is not the full SafeHouse game port and has not been tested
on physical hardware by this workflow. It contains no disc data or game saves.
EOF
(cd "$out" && sha256sum SafeHouse-PS4-USB-Test.pkg PKG-README.txt >> SHA256SUMS.txt)
