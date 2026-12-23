#!/bin/bash
# libdxcompiler.so for ARM64 (XenosRecomp ships the x86-64 one): DXC v1.8.2407, its table generators
# built for the PC first.
set -e
. "$(dirname "$0")/env.sh"
cd "$ROOT"
[ -d dxc ] || git clone -q --depth 1 -b v1.8.2407 https://github.com/microsoft/DirectXShaderCompiler.git dxc
cd dxc
git submodule update -q --init --depth 1
COMMON=(-G Ninja -C cmake/caches/PredefinedParams.cmake -DCMAKE_BUILD_TYPE=Release
  -DSPIRV_BUILD_TESTS=OFF -DHLSL_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_TESTS=OFF -DCLANG_INCLUDE_TESTS=OFF
  -DSPIRV_WERROR=OFF -DHLSL_ENABLE_DEBUG_ITERATORS=OFF)
cmake -S . -B ../dxc-host "${COMMON[@]}" -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20 -DCMAKE_CXX_FLAGS=-w
ninja -C ../dxc-host -j ${JOBS:-5} llvm-tblgen clang-tblgen
cmake -S . -B ../dxc-arm64 "${COMMON[@]}" -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" "-DCMAKE_CXX_FLAGS=$ARM64_FLAGS -w" \
  -DLLVM_TABLEGEN="$ROOT/dxc-host/bin/llvm-tblgen" -DCLANG_TABLEGEN="$ROOT/dxc-host/bin/clang-tblgen" \
  -DLLVM_DEFAULT_TARGET_TRIPLE=dxil-ms-dx -DLLVM_USE_HOST_TOOLS=OFF
ninja -C ../dxc-arm64 -j ${JOBS:-5} dxcompiler
echo "== DXC-DONE $(date)"
