// The test recording (test_sound.h): logs\test-sound.wav beside the game, front left and right as 16-bit stereo. The header
// is written for the longest file a WAV can say, so a run that is closed from outside still leaves one that can be read.
#include "test_sound.h"
#include "win32_compat.h"
#include <rex/cvar.h>
#include <rex/logging.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>

REXCVAR_DEFINE_BOOL(outrun_test_sound, false, "OutRun/Diagnostics",
                    "Background tests: write the game's sound to logs\\test-sound.wav; never set in a release")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace outrun::test_sound {
namespace {
constexpr size_t kFrames = 256;
std::FILE* Open() {
  wchar_t exe[32768]{};
  GetModuleFileNameW(nullptr, exe, 32768);
  const auto path = std::filesystem::path(exe).parent_path() / "logs" / "test-sound.wav";
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  std::FILE* file = std::fopen(path.string().c_str(), "wb");
  if (!file) return nullptr;
  std::array<uint8_t, 44> head{};
  const auto word = [&](size_t at, uint32_t v, int bytes = 4) {
    for (int i = 0; i < bytes; ++i) head[at + size_t(i)] = uint8_t(v >> (8 * i));
  };
  std::memcpy(&head[0], "RIFF", 4), word(4, 0x7FFFFFFF), std::memcpy(&head[8], "WAVEfmt ", 8), word(16, 16);
  word(20, 1, 2), word(22, 2, 2), word(24, 48000), word(28, 48000 * 4), word(32, 4, 2), word(34, 16, 2);
  std::memcpy(&head[36], "data", 4), word(40, 0x7FFFFFFF - 36);
  std::fwrite(head.data(), 1, head.size(), file);
  std::setvbuf(file, nullptr, _IOFBF, 1 << 16);
  return file;
}
}  // namespace

void Record(uint32_t driver, uint32_t address, const uint8_t* base) {
  static const bool on = REXCVAR_GET(outrun_test_sound);
  if (!on || (driver & 0xFFFF0000u) != 0x41550000u || uint64_t(address) + 6 * kFrames * 4 > 0x100000000ull) return;
  static const uint32_t first = driver;  // (one output only)
  if (driver != first) return;
  static std::FILE* const file = [] {
    std::FILE* opened = Open();
    REXLOG_INFO("Test sound: recording {}", opened ? "from here" : "failed, no file");  // (its time places the file)
    return opened;
  }();
  if (!file) return;
  std::array<int16_t, kFrames * 2> out;
  for (size_t i = 0; i < kFrames; ++i)
    for (size_t c = 0; c < 2; ++c) {
      const uint8_t* b = base + address + (c * kFrames + i) * 4;
      const float v = std::bit_cast<float>(uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3]);
      out[i * 2 + c] = std::isfinite(v) ? int16_t(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767)) : int16_t(0);
    }
  std::fwrite(out.data(), sizeof(out), 1, file);
}
}  // namespace outrun::test_sound
