#!/bin/bash
# OutRun for Linux ARM64, after build-sdk.sh, build-dxc.sh and the code generation (docs/LINUX-ARM64.md).
set -e
. "$(dirname "$0")/env.sh"
arm64_pkg_config
cd "$GAME"
B=out/build/linux-arm64-release
cmake -S . -B $B -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
  -DOUTRUN_SDK_PREFIX="$ROOT/sdk-arm64" -DOUTRUN_DXC_LIB="$ROOT/dxc-arm64/lib/libdxcompiler.so" \
  -DBUILD_TESTING=OFF -DOUTRUN_NATIVE_RENDERER=ON
cmake --build $B --parallel ${JOBS:-5} --target outrun
echo "== GAME-DONE $(date)"
