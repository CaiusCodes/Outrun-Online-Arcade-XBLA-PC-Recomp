#!/bin/bash
# OutRun's SDK copy, built for macOS (Apple Silicon) with Homebrew LLVM.
# Needs: Xcode command line tools, brew install llvm cmake ninja molten-vk vulkan-loader.
# The SDK checkout (out/dependencies/rexglue-sdk) must carry the Windows and
# Linux patch layers plus patches/sdk-macos.patch (see docs/MACOS.md).
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SDK="$ROOT/out/dependencies/rexglue-sdk"
LLVM="${LLVM:-$(brew --prefix llvm)}"
B="$SDK/out/build/mac-arm64"
# Short source paths in the binaries; skipped when the path has spaces (CMake
# splits compiler flags on spaces).
MAP=""; case "$SDK" in *" "*) ;; *) MAP="-ffile-prefix-map=$SDK=rexglue-sdk" ;; esac
echo "== configure $(date)"
cmake -S "$SDK" -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER="$LLVM/bin/clang" -DCMAKE_CXX_COMPILER="$LLVM/bin/clang++" \
  -DCMAKE_OSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-26.0}" \
  "-DCMAKE_C_FLAGS=$MAP" "-DCMAKE_CXX_FLAGS=$MAP" \
  -DCMAKE_INSTALL_PREFIX="$ROOT/out/sdk-install" -DCMAKE_EXPORT_NO_PACKAGE_REGISTRY=ON \
  -DREXGLUE_USE_VULKAN=ON -DREXGLUE_OUTRUN_SPATIAL_FILTERS=ON -DREXGLUE_BUILD_TESTS=OFF
echo "== build $(date)"
cmake --build "$B" --parallel "${JOBS:-$(sysctl -n hw.ncpu)}"
echo "== install $(date)"
cmake --install "$B"
echo "== SDK-DONE $(date)"
