#!/bin/bash
# build-sdk.sh host : the PC's own rexglue tool, which generates the game's C++ (docs/LINUX-ARM64.md, step 3)
# build-sdk.sh      : the ARM64 runtime, installed to $OUTRUN_ROOT/sdk-arm64
set -e
. "$(dirname "$0")/env.sh"
cd "$ROOT/rexglue-sdk"
MAP="-ffile-prefix-map=$ROOT/rexglue-sdk=rexglue-sdk"
CPU=$ARM64_FLAGS
[ "$1" = host ] && CPU=-march=x86-64-v2
COMMON=(-G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_FLAGS=$CPU $MAP" "-DCMAKE_CXX_FLAGS=$CPU $MAP"
  -DCMAKE_EXPORT_NO_PACKAGE_REGISTRY=ON -DREXGLUE_USE_VULKAN=ON -DREXGLUE_OUTRUN_SPATIAL_FILTERS=ON -DREXGLUE_BUILD_TESTS=OFF)
if [ "$1" = host ]; then
  B=out/build/linux-amd64
  cmake -S . -B $B "${COMMON[@]}" -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20 -DCMAKE_LINKER_TYPE=LLD
  cmake --build $B --parallel ${JOBS:-5} --target rexglue
else
  arm64_pkg_config
  B=out/build/linux-arm64
  cmake -S . -B $B "${COMMON[@]}" -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" -DCMAKE_INSTALL_PREFIX="$ROOT/sdk-arm64"
  cmake --build $B --parallel ${JOBS:-5}
  cmake --install $B
fi
echo "== SDK-DONE $(date)"
