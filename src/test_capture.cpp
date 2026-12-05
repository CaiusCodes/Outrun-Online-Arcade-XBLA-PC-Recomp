// Test screenshots: "<s>:shot=<name>" in outrun_test_script or a "shot=<name>"
// line in outrun_test_input_file saves the SDK presenter's latest guest output
// (what the game drew, before scaling and the PC overlays; either renderer)
// as <exe folder>/screenshots/<name>.bmp. For runs where nobody can see the
// screen (Steam Deck over SSH); GoldenEye's CAPTURE=<name> works the same way.
#include "test_script.h"

#include <rex/graphics/graphics_system.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/presenter.h>

#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include "win32_compat.h"
#endif

namespace outrun::test_script {

static std::filesystem::path ExeFolder() {
#if defined(_WIN32)
  wchar_t exe[MAX_PATH] = {};
  const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
  return std::filesystem::path(std::wstring(exe, exe + n)).parent_path();
#else
  std::error_code ec;
  return std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
#endif
}

static void CaptureNow(std::string name) {
  auto* ks = rex::system::kernel_state();
  auto* gs = ks && ks->emulator() ? ks->emulator()->graphics_system() : nullptr;
  rex::ui::Presenter* presenter = gs ? gs->presenter() : nullptr;
  rex::ui::RawImage image;
  if (!presenter || !presenter->CaptureGuestOutput(image) || !image.width || !image.height) {
    REXLOG_WARN("Test shot {}: no presenter output to capture", name);
    return;
  }
  const auto dir = ExeFolder() / "screenshots";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const auto path = dir / (name + ".bmp");
  const auto tmp = dir / (name + ".bmp.part");
#if defined(_WIN32)
  FILE* f = _wfopen(tmp.c_str(), L"wb");
#else
  FILE* f = std::fopen(tmp.c_str(), "wb");
#endif
  if (!f) {
    REXLOG_WARN("Test shot {}: cannot write {}", name, path.string());
    return;
  }
  const uint32_t w = image.width, h = image.height, line = (w * 3 + 3) & ~3u, size = line * h;
  uint8_t hd[54] = {'B', 'M'};
  auto put = [&](int at, uint32_t v) { std::memcpy(hd + at, &v, 4); };
  put(2, 54 + size);
  put(10, 54);
  put(14, 40);
  put(18, w);
  put(22, uint32_t(-int32_t(h)));  // top-down
  hd[26] = 1;
  hd[28] = 24;
  put(34, size);
  std::fwrite(hd, 1, 54, f);
  std::vector<uint8_t> out(line, 0);
  for (uint32_t y = 0; y < h; ++y) {
    const uint8_t* src = image.data.data() + size_t(y) * image.stride;  // R8 G8 B8 X8
    for (uint32_t x = 0; x < w; ++x) {
      out[x * 3 + 0] = src[x * 4 + 2];
      out[x * 3 + 1] = src[x * 4 + 1];
      out[x * 3 + 2] = src[x * 4 + 0];
    }
    std::fwrite(out.data(), 1, line, f);
  }
  std::fclose(f);
  std::filesystem::rename(tmp, path, ec);  // whole files only, for the script waiting on it
  REXLOG_INFO("Test shot {}: {}x{} -> {}", name, w, h, path.string());
}

static void RequestShot(const std::string& raw_name) {
  std::string name;
  for (char c : raw_name) name += (std::isalnum(uint8_t(c)) || c == '-' || c == '_') ? c : '_';
  if (name.empty()) name = "shot";
  // Off the input thread: the capture waits for the presenter.
  std::thread(CaptureNow, name).detach();
}

[[maybe_unused]] static const bool registered = [] {
  shotHandler = &RequestShot;
  return true;
}();

}  // namespace outrun::test_script
