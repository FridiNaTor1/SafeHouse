#!/usr/bin/env bash
# wiiu/ffmpeg.sh <FFmpeg 7.1 source folder> <work folder>   (devkitPro's MSYS2 shell, or Linux; DEVKITPRO must be set)
# Builds the one part of FFmpeg the movies need, the MPEG-2 video decoder (LGPL 2.1 or later, no GPL part), into
# <work folder>/prefix. Then: make -C wiiu FFMPEG=<work folder>/prefix
set -e
src=$(cd "$1" && pwd); mkdir -p "$2/build/tmp"; out=$(cd "$2" && pwd)
export PATH="$DEVKITPRO/devkitPPC/bin:$PATH" TMPDIR=./tmp TEMP=./tmp TMP=./tmp
m() { cygpath -m "$1" 2>/dev/null || echo "$1"; }
wut=$(m "$DEVKITPRO/wut")
cd "$out/build"
# (no folder names of the PC in the library)
maps="-fmacro-prefix-map=$(m "$src")/= -fmacro-prefix-map=$src/="
sh "$src/configure" --prefix="$(m "$out/prefix")" --enable-cross-compile --host-cc=powerpc-eabi-gcc --cross-prefix=powerpc-eabi- \
  --arch=ppc --cpu=750 --target-os=none --disable-shared --enable-static --disable-autodetect --disable-everything \
  --disable-programs --disable-doc --disable-debug --disable-network --disable-pthreads --disable-w32threads \
  --disable-os2threads --disable-runtime-cpudetect --disable-asm --disable-avdevice --disable-avfilter --disable-postproc \
  --disable-avformat --disable-swresample --disable-swscale --enable-avcodec --enable-avutil --enable-decoder=mpeg2video \
  --enable-parser=mpegvideo --optflags=-O3 \
  --extra-cflags="-mcpu=750 -meabi -mhard-float -I$wut/include -ffunction-sections -fdata-sections $maps" \
  --extra-ldflags="-L$wut/lib -specs=$wut/share/wut.specs" --extra-libs="-lwut -lm"
make -j"${JOBS:-5}" install-libs install-headers
