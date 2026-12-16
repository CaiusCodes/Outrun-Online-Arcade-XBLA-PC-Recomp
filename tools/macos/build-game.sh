#!/bin/bash
# OutRun for macOS (Apple Silicon). Run tools/macos/build-sdk.sh first, and
# generate generated/default from your own default.xex:
#   out/dependencies/rexglue-sdk/out/mac-arm64/rexglue codegen outrun_manifest.toml
# "build-game.sh reconfigure" after a flag change.
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
LLVM="${LLVM:-$(brew --prefix llvm)}"
B="$ROOT/out/build/mac-arm64-release"
if [ ! -f "$B/build.ninja" ] || [ "$1" = reconfigure ]; then
  echo "== configure $(date)"
  cmake -S "$ROOT" -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="$LLVM/bin/clang" -DCMAKE_CXX_COMPILER="$LLVM/bin/clang++" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-26.0}" \
    -DOUTRUN_SDK_PREFIX="$ROOT/out/sdk-install" -DBUILD_TESTING=OFF \
    -DOUTRUN_NATIVE_RENDERER=OFF ${EXTRA}
fi
echo "== build $(date)"
cmake --build "$B" --parallel "${JOBS:-$(sysctl -n hw.ncpu)}" --target outrun
echo "== GAME-DONE $(date)"
