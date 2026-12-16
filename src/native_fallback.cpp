// OutRun Online Arcade PC - globals that src/native_gpu.cpp defines, for builds
// without the native renderer (OUTRUN_NATIVE_RENDERER=OFF, the macOS port's
// first stage). The test pad (test_script.h) and the keyboard context read them.
#include <atomic>
#include <cstdint>

std::atomic<uint64_t> g_game_steps{0};
std::atomic<int> g_test_checkpoints{-1};
std::atomic<double> g_test_stage_seconds{0.0};
