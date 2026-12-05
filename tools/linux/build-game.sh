#!/bin/bash
# OutRun for Linux inside the ge-build distrobox (home = ~/ge-build-home).
# CPU baseline x86-64-v2 (GitHub issue #4); an existing build folder keeps its old
# flags until "build-game.sh reconfigure".
set -e
cd ~/outrun/game
B=out/build/linux-amd64-release
if [ ! -f $B/build.ninja ] || [ "$1" = reconfigure ]; then
  echo "== configure $(date)"
  cmake -S . -B $B -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20 -DCMAKE_LINKER_TYPE=LLD \
    -DCMAKE_C_FLAGS=-march=${MARCH:-x86-64-v2} -DCMAKE_CXX_FLAGS=-march=${MARCH:-x86-64-v2} \
    -DOUTRUN_SDK_PREFIX=$HOME/outrun/sdk-install -DBUILD_TESTING=OFF \
    -DOUTRUN_NATIVE_RENDERER=${NATIVE:-ON} ${EXTRA}
fi
echo "== build $(date)"
cmake --build $B --parallel ${JOBS:-5} --target outrun -- -k 0 2>&1 | grep -v -E '^\[[0-9]+/[0-9]+\] Building CXX object CMakeFiles/outrun.dir/generated' 
echo "== GAME-DONE ${PIPESTATUS[0]} $(date)"
