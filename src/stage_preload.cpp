// Next-stage preload (checkpoint stutter, GitHub issue #5, December 2026).
//
// At each fork the game opens the two signs for the next stages (COMMON\obj_OBJ_<code>_BUNKI_TX_smt.sz,
// docs/PLAYER_LOG.md) about a minute before it opens those stages' files (Stage\<code>\*, 3-8 MB a stage),
// one after the other on the game's main thread, shortly before the checkpoint. On a PC with a slow drive,
// or a virus scanner that checks each file as it opens, each of those opens can stop the game. Here, when a
// sign opens, a background thread at low priority reads that stage's folder once, so the files are in
// Windows' file cache (and already scanned) by the time the game wants them. It changes no game data and
// reads each stage at most once a session. outrun_stage_preload = false turns it off.
#include "stage_preload.h"
#include "extra_courses.h"
#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_BOOL(outrun_stage_preload, true, "OutRun",
                    "Read the next stages' files ahead in the background at each fork, so slow drives do not "
                    "stutter before checkpoints");

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace outrun::stage_preload {
namespace {
std::mutex g_mutex;
std::condition_variable g_cv;
std::deque<std::string> g_queue;  // stage codes
std::set<std::string> g_seen;
bool g_started = false;

void Preload(const std::string& code) {
  const auto start = std::chrono::steady_clock::now();
  const std::filesystem::path dir = outrun::extra::StageDir(code);  // (assets, or resources\extra)
  std::error_code ec;
  uint64_t bytes = 0;
  uint32_t files = 0;
  std::vector<char> buffer(1 << 20);
  for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (!entry.is_regular_file(ec)) continue;
    HANDLE h = CreateFileW(entry.path().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) continue;
    DWORD got = 0;
    while (ReadFile(h, buffer.data(), DWORD(buffer.size()), &got, nullptr) && got) {
      bytes += got;
      std::this_thread::sleep_for(std::chrono::milliseconds(2));  // (gentle on a slow drive the game shares)
    }
    CloseHandle(h);
    ++files;
  }
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  REXLOG_INFO("Stage preload: Stage\\{} read ahead, {} files, {:.1f} MB in {:.0f} ms", code, files,
              double(bytes) / 1048576.0, ms);
}

void Run() {
  // Background mode: low CPU and low I/O priority, so the game's own reads go first.
  SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
  for (;;) {
    std::string code;
    {
      std::unique_lock lock(g_mutex);
      g_cv.wait(lock, [] { return !g_queue.empty(); });
      code = std::move(g_queue.front());
      g_queue.pop_front();
    }
    Preload(code);
  }
}
}  // namespace

void OnFile(const std::string& guest_path) {
  if (!REXCVAR_GET(outrun_stage_preload)) return;
  // ...\COMMON\obj_OBJ_SANF_BUNKI_TX_smt.sz -> SANF
  std::string p = guest_path;
  std::transform(p.begin(), p.end(), p.begin(), [](char c) { return char(std::toupper(static_cast<unsigned char>(c))); });
  const size_t at = p.find("OBJ_OBJ_");
  if (at == std::string::npos || p.find("_BUNKI", at) != at + 12) return;
  const std::string code = p.substr(at + 8, 4) + (outrun::extra::RaceReverse() ? "_R" : "");
  std::lock_guard lock(g_mutex);
  if (!g_seen.insert(code + outrun::extra::CourseSetName(outrun::extra::RaceCourseSet())).second) return;  // (a set can lend a code)
  g_queue.push_back(code);
  if (!g_started) {
    g_started = true;
    std::thread(Run).detach();
  }
  g_cv.notify_one();
}
}  // namespace outrun::stage_preload

#else
namespace outrun::stage_preload {
void OnFile(const std::string&) {}
}  // namespace outrun::stage_preload
#endif
