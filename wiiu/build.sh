#!/usr/bin/env bash
# Builds sly2.wuhb (for Aroma) and sly2.rpx with devkitPro. DEVKITPRO must be set, or be set in a local.sh beside this file.
#   wiiu/build.sh [make arguments, for example FFMPEG=/path/to/prefix]
set -e
here="$(cd "$(dirname "$0")" && pwd)"
[ -f "$here/local.sh" ] && . "$here/local.sh"
: "${DEVKITPRO:?set DEVKITPRO to the devkitPro folder}"
export DEVKITPRO DEVKITPPC="${DEVKITPPC:-$DEVKITPRO/devkitPPC}"
export PATH="$DEVKITPRO/tools/bin:$PATH"
[ -d "$DEVKITPRO/msys2/usr/bin" ] && export PATH="$DEVKITPRO/msys2/usr/bin:$PATH"
mkdir -p "$here/build/tmp"
export TMPDIR="$here/build/tmp"
if command -v cygpath >/dev/null; then export TMP="$(cygpath -w "$TMPDIR")" TEMP="$(cygpath -w "$TMPDIR")"; fi
export PYTHON="${PYTHON:-python3}"
cd "$here"
exec make -j"${JOBS:-8}" "$@"
