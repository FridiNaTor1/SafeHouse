#!/usr/bin/env bash
# Builds the small FFmpeg the Linux and Windows packages ship, from the pinned release: shared, LGPL,
# with only what the games use:
#   - MPEG-1/2 video (the movies), with the raw MPEG video / program stream demuxers and the file protocol (Sly 1 opens
#     its .m2v cutscenes through libavformat);
#   - FLAC (European dialog and movie sound; the converter also writes it);
#   - MP3 (decoder + parser: Bentley's Hackpack's XVAG streams, MPEG-1 layer III frames; ape-common/audio).
#   - Bink (demuxer, video and DCT audio decoders: Sly 4's movies and their sound tracks, Sly4-Release/game/movie.cpp).
#   - SBC and libopus (Windows only, Sly 3 controller dialogue on DualShock 4 and DualSense).
#     The build host needs pkg-config. Link the pinned Opus archive into avcodec, with no extra runtime DLL.
# A system or full FFmpeg pulls in dozens of codec libraries (x265, aom, vpx, codec2, ...), most of the packages' size.
# macOS builds its own copy with scripts/macos/ffmpeg.sh (no libavformat there: Sly 1 isn't built on macOS).
#
#   scripts/ffmpeg-minimal.sh linux   <prefix>   native build for Linux
#   scripts/ffmpeg-minimal.sh linux-aarch64 <prefix>   cross build for 64-bit ARM Linux (aarch64-linux-gnu-gcc)
#   scripts/ffmpeg-minimal.sh windows <prefix>   cross build with LLVM/MinGW (x86_64-w64-mingw32-clang on PATH, or
#                                                CANE_MINGW_ROOT set to the toolchain)
#   scripts/ffmpeg-minimal.sh windows-arm64 <prefix>   the same for Windows on ARM (aarch64-w64-mingw32-clang)
#   scripts/ffmpeg-minimal.sh --print-args       the configure arguments, one per line
# The result is cached: nothing is rebuilt when <prefix>/RECIPE matches.
set -euo pipefail

FFMPEG_VERSION="${FFMPEG_VERSION:-7.1.1}"
FFMPEG_SHA256="${FFMPEG_SHA256:-733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1}"
FFMPEG_URL="https://ffmpeg.org/releases/ffmpeg-${FFMPEG_VERSION}.tar.xz"

CONFIGURE_ARGS=(
  --disable-everything --disable-programs --disable-doc --disable-network --disable-autodetect
  --enable-shared --disable-static --enable-pic
  --disable-gpl --disable-nonfree --disable-version3 --disable-debug
  --disable-avdevice --disable-avfilter --disable-postproc --disable-swresample
  --enable-avcodec --enable-avformat --enable-avutil --enable-swscale
  --enable-decoder=mpeg2video --enable-decoder=mpeg1video --enable-parser=mpegvideo
  --enable-demuxer=mpegvideo --enable-demuxer=mpegps --enable-protocol=file
  --enable-decoder=flac --enable-encoder=flac --enable-parser=flac --enable-demuxer=flac
  --enable-decoder=mp3float --enable-parser=mpegaudio
  --enable-demuxer=bink --enable-decoder=bink --enable-decoder=binkaudio_dct
)

if [ "${1:-}" = "--print-args" ]; then
  printf '%s\n' "${CONFIGURE_ARGS[@]}"
  exit 0
fi

TARGET="${1:?usage: ffmpeg-minimal.sh linux|windows <prefix> | --print-args}"
PREFIX="${2:?usage: ffmpeg-minimal.sh linux|windows <prefix>}"
PREFIX="$(mkdir -p "$PREFIX" && cd "$PREFIX" && pwd)"
case "$TARGET" in
  linux) CHECK="$PREFIX/lib/libavcodec.so" ;;
  linux-aarch64)
    CONFIGURE_ARGS+=(--enable-cross-compile --target-os=linux --arch=aarch64 --cross-prefix=aarch64-linux-gnu-)
    CHECK="$PREFIX/lib/libavcodec.so" ;;
  windows|windows-arm64)
    if [ "$TARGET" = windows ]; then MINGW_ARCH=x86_64; else MINGW_ARCH=aarch64; fi
    if [ -n "${CANE_MINGW_ROOT:-}" ]; then export PATH="$CANE_MINGW_ROOT/bin:$PATH"; fi
    command -v $MINGW_ARCH-w64-mingw32-clang >/dev/null || { echo "ffmpeg: $MINGW_ARCH-w64-mingw32-clang not found (set CANE_MINGW_ROOT)" >&2; exit 1; }
    OPUS_VERSION=1.6.1
    OPUS_SHA256=6ffcb593207be92584df15b32466ed64bbec99109f007c82205f0194572411a1
    OPUS_URL="https://downloads.xiph.org/releases/opus/opus-$OPUS_VERSION.tar.gz"
    OPUS_ARGS=(--host="$MINGW_ARCH-w64-mingw32" --disable-shared --enable-static --disable-doc
      --disable-extra-programs --disable-asm --disable-intrinsics)
    CONFIGURE_ARGS+=(--enable-encoder=sbc --enable-libopus --enable-encoder=libopus --pkg-config=pkg-config
      --pkg-config-flags=--static --enable-cross-compile --target-os=mingw32 --arch=$MINGW_ARCH --cross-prefix=$MINGW_ARCH-w64-mingw32-
      --cc=$MINGW_ARCH-w64-mingw32-clang --cxx=$MINGW_ARCH-w64-mingw32-clang++ --ar=llvm-ar --ranlib=llvm-ranlib --nm=llvm-nm
      --strip=llvm-strip)
    CHECK="$PREFIX/bin/avcodec-61.dll" ;;
  *) echo "ffmpeg: unknown target $TARGET (linux, linux-aarch64, windows or windows-arm64)" >&2; exit 2 ;;
esac
command -v nasm >/dev/null 2>&1 || CONFIGURE_ARGS+=(--disable-x86asm)

RECIPE="$(printf 'ffmpeg-%s %s\n' "$FFMPEG_VERSION" "$TARGET"; printf '%s\n' "${CONFIGURE_ARGS[@]}")"
if [[ "$TARGET" == windows* ]]; then
  RECIPE+=$'\n'"# $OPUS_URL SHA-256 $OPUS_SHA256"$'\n'"# ${OPUS_ARGS[*]}"
fi
if [[ "$TARGET" != windows* || -s "$PREFIX/COPYING.libopus.txt" ]] && [ -f "$PREFIX/RECIPE" ] && [ "$(cat "$PREFIX/RECIPE")" = "$RECIPE" ] && [ -f "$CHECK" ]; then
  echo "ffmpeg: cached at $PREFIX"
  exit 0
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
echo "ffmpeg: downloading $FFMPEG_URL"
curl -fsSL --retry 3 -o "$WORK/ffmpeg.tar.xz" "$FFMPEG_URL"
echo "$FFMPEG_SHA256  $WORK/ffmpeg.tar.xz" | sha256sum -c -
tar -xJf "$WORK/ffmpeg.tar.xz" -C "$WORK"
if [[ "$TARGET" == windows* ]]; then
  command -v pkg-config >/dev/null || { echo "ffmpeg: pkg-config not found" >&2; exit 1; }
  echo "ffmpeg: downloading $OPUS_URL"
  curl -fsSL --retry 3 -o "$WORK/opus.tar.gz" "$OPUS_URL"
  echo "$OPUS_SHA256  $WORK/opus.tar.gz" | sha256sum -c -
  tar -xzf "$WORK/opus.tar.gz" -C "$WORK"
  (
    cd "$WORK/opus-$OPUS_VERSION" &&
    CC="$MINGW_ARCH-w64-mingw32-clang" AR=llvm-ar RANLIB=llvm-ranlib NM=llvm-nm STRIP=llvm-strip \
      ./configure --build="$(./config.guess)" --prefix="$WORK/opus" "${OPUS_ARGS[@]}" &&
    make -j"$(nproc)" && make install
  ) > "$WORK/opus.log" 2>&1 || { tail -n 40 "$WORK/opus.log"; exit 1; }
  # Never resolve the Linux host's Opus library for the Windows target.
  export PKG_CONFIG_PATH= PKG_CONFIG_LIBDIR="$WORK/opus/lib/pkgconfig"
  test -s "$WORK/opus/lib/libopus.a"
  pkg-config --exact-version="$OPUS_VERSION" opus
fi
cd "$WORK/ffmpeg-$FFMPEG_VERSION"
find "$PREFIX" -mindepth 1 -delete
echo "ffmpeg: configure ($TARGET)"
./configure --prefix="$PREFIX" "${CONFIGURE_ARGS[@]}" > "$WORK/configure.log" 2>&1 || { tail -n 40 "$WORK/configure.log"; exit 1; }
if [[ "$TARGET" == windows* ]]; then
  grep -qx '#define CONFIG_SBC_ENCODER 1' config_components.h
  grep -qx '#define CONFIG_LIBOPUS_ENCODER 1' config_components.h
  cp "$WORK/opus-$OPUS_VERSION/COPYING" "$PREFIX/COPYING.libopus.txt"
fi
echo "ffmpeg: build"
make -j"$(nproc)" > "$WORK/build.log" 2>&1 || { tail -n 40 "$WORK/build.log"; exit 1; }
make install > "$WORK/install.log" 2>&1
# The import libraries go beside the .def files in lib/, as in the prebuilt Windows FFmpeg the build used before
# (CMakeLists.txt links Sly 1 from <root>/lib; cmake/ffmpeg.cmake looks there too).
case "$TARGET" in windows*) mv "$PREFIX"/bin/*.lib "$PREFIX/lib/" ;; esac
[ -f "$CHECK" ] || { echo "ffmpeg: $CHECK missing after install" >&2; ls -R "$PREFIX" | head -40; exit 1; }
printf '%s\n' "$RECIPE" > "$PREFIX/RECIPE"
cp COPYING.LGPLv2.1 "$PREFIX/COPYING.LGPLv2.1"
echo "ffmpeg: installed into $PREFIX"
