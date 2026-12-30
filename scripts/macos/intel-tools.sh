#!/usr/bin/env bash
# intel-tools.sh PREFIX: glslangValidator and spirv-cross for the Intel Mac runner, built with the CMake it comes with.
# Homebrew has no Intel packages of their dependencies any more: it compiled CMake itself first (35 to 50 minutes).
set -euo pipefail
prefix=${1:?usage: intel-tools.sh PREFIX}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
fetch() {   # NAME REPOSITORY TAG COMMIT
  git -c advice.detachedHead=false clone -q --depth 1 --branch "$3" "https://github.com/KhronosGroup/$2.git" "$work/$1"
  [ "$(git -C "$work/$1" rev-parse HEAD)" = "$4" ] || { echo "$2 $3 is not commit $4" >&2; exit 1; }
}
fetch glslang glslang 16.7.0 d1af4663be4afac702c852479b233a93272165b9
fetch spirv-cross SPIRV-Cross vulkan-sdk-1.4.363.0 f11ba9f0b21ba8fc15153d50a2a1ae31ab1cf8f7
# (ENABLE_OPT needs SPIRV-Tools; the shaders are not optimised with it)
cmake -S "$work/glslang" -B "$work/glslang-build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
  -DENABLE_OPT=OFF -DGLSLANG_TESTS=OFF
cmake --build "$work/glslang-build" --target install
cmake -S "$work/spirv-cross" -B "$work/spirv-cross-build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
  -DSPIRV_CROSS_ENABLE_TESTS=OFF
cmake --build "$work/spirv-cross-build" --target install
"$prefix/bin/glslangValidator" --version | head -1
"$prefix/bin/spirv-cross" --revision
