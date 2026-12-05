#!/bin/bash
# OutRun's SDK copy, built for Linux inside the ge-build distrobox.
# CPU baseline x86-64-v2 (SSE4.2 + POPCNT, no AVX; GitHub issue #4). MARCH=x86-64-v3 builds the old way.
set -e
cd ~/outrun/rexglue-sdk
B=out/build/linux-amd64
echo "== configure $(date)"
cmake -S . -B $B -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20 -DCMAKE_LINKER_TYPE=LLD \
  "-DCMAKE_C_FLAGS=-march=${MARCH:-x86-64-v2} -ffile-prefix-map=$HOME/outrun/rexglue-sdk=rexglue-sdk" "-DCMAKE_CXX_FLAGS=-march=${MARCH:-x86-64-v2} -ffile-prefix-map=$HOME/outrun/rexglue-sdk=rexglue-sdk" \
  -DCMAKE_INSTALL_PREFIX=$HOME/outrun/sdk-install -DCMAKE_EXPORT_NO_PACKAGE_REGISTRY=ON \
  -DREXGLUE_USE_VULKAN=ON -DREXGLUE_OUTRUN_SPATIAL_FILTERS=ON -DREXGLUE_BUILD_TESTS=OFF
echo "== build $(date)"
cmake --build $B --parallel ${JOBS:-5} -- -k 0
echo "== install $(date)"
cmake --install $B
echo "== SDK-DONE $(date)"
