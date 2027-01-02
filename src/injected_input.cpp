#include "injected_input.h"
#include <rex/cvar.h>
#include <rex/logging.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

REXCVAR_DEFINE_BOOL(outrun_log_injected_input, true, "OutRun/Input",
                    "Log Escape/Enter/Space/Backspace and mouse clicks that another program sent to the game "
                    "(Windows' injected flag), to find a helper app's keys (issue 19)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(outrun_test_injected_input, "", "OutRun/Diagnostics",
                      "Test hook: seconds at which the injected-input log notes a made-up injected Escape, "
                      "comma separated (no key is sent)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace outrun::injected_input {
namespace {
struct Seen { std::atomic<uint32_t> vk{0}; std::atomic<uint32_t> flags{0}; std::atomic<uint64_t> extra{0}; std::atomic<int64_t> at{0}; std::atomic<bool> mouse{false}; };
std::array<Seen, 16> g_seen;
std::atomic<uint32_t> g_written{0};
uint32_t g_read = 0;
uint32_t g_total = 0;
int64_t g_start = 0;
std::string g_tests;
int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
const char* Name(uint32_t vk, bool mouse) {
  if (mouse) return vk == 2 ? "right click" : vk == 3 ? "middle click" : "left click";
  switch (vk) {
    case 0x1B: return "Escape";
    case 0x0D: return "Enter";
    case 0x20: return "Space";
    case 0x08: return "Backspace";
    default: return "key";
  }
}
#ifdef _WIN32
std::thread g_thread;
std::atomic<DWORD> g_thread_id{0};
bool OurWindowInFront() {
  DWORD pid = 0;
  const HWND w = GetForegroundWindow();
  return w && GetWindowThreadProcessId(w, &pid) && pid == GetCurrentProcessId();
}
LRESULT CALLBACK KeyHook(int code, WPARAM wp, LPARAM lp) {
  if (code == HC_ACTION && (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN)) {
    const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
    if ((k->flags & LLKHF_INJECTED) && (k->vkCode == VK_ESCAPE || k->vkCode == VK_RETURN || k->vkCode == VK_SPACE ||
                                         k->vkCode == VK_BACK) && OurWindowInFront())
      Note(k->vkCode, false, k->flags, k->dwExtraInfo);
  }
  return CallNextHookEx(nullptr, code, wp, lp);
}
LRESULT CALLBACK MouseHook(int code, WPARAM wp, LPARAM lp) {
  if (code == HC_ACTION && (wp == WM_LBUTTONDOWN || wp == WM_RBUTTONDOWN)) {
    const auto* m = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
    if ((m->flags & LLMHF_INJECTED) && OurWindowInFront())
      Note(wp == WM_RBUTTONDOWN ? 2 : 1, true, m->flags, m->dwExtraInfo);
  }
  return CallNextHookEx(nullptr, code, wp, lp);
}
#endif
}  // namespace

void Note(uint32_t vk, bool mouse, uint32_t flags, uintptr_t extra) {
  auto& s = g_seen[g_written.load() % g_seen.size()];
  s.vk = vk; s.mouse = mouse; s.flags = flags; s.extra = uint64_t(extra); s.at = NowMs();
  g_written.fetch_add(1);
}

void Start() {
  g_start = NowMs();
  g_tests = REXCVAR_GET(outrun_test_injected_input);
#ifdef _WIN32
  if (!REXCVAR_GET(outrun_log_injected_input) || g_thread.joinable()) return;
  // Low-level hooks are called on the thread that set them, from its message loop: this thread does nothing else,
  // so a key or click is passed on at once (each hook only reads its arguments).
  g_thread = std::thread([] {
    g_thread_id = GetCurrentThreadId();
    const HINSTANCE self = GetModuleHandleW(nullptr);
    HHOOK keys = SetWindowsHookExW(WH_KEYBOARD_LL, KeyHook, self, 0);
    HHOOK mouse = SetWindowsHookExW(WH_MOUSE_LL, MouseHook, self, 0);
    if (!keys || !mouse) REXLOG_WARN("Injected input: hook not set (error {}); not logged", GetLastError());
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {}
    if (keys) UnhookWindowsHookEx(keys);
    if (mouse) UnhookWindowsHookEx(mouse);
  });
#endif
}

void Stop() {
#ifdef _WIN32
  if (!g_thread.joinable()) return;
  for (int i = 0; i < 100 && !g_thread_id.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  PostThreadMessageW(g_thread_id.load(), WM_QUIT, 0, 0);
  g_thread.join();
#endif
}

void LogPending() {
  // Test hook: "12,30.5" notes a made-up injected Escape at those seconds.
  while (!g_tests.empty()) {
    const double at = std::atof(g_tests.c_str());
    if (NowMs() - g_start < int64_t(at * 1000)) break;
    Note(0x1B, false, 0x10, 0);
    const auto comma = g_tests.find(',');
    g_tests = comma == std::string::npos ? std::string() : g_tests.substr(comma + 1);
  }
  const uint32_t written = g_written.load();
  if (written - g_read > g_seen.size()) g_read = written - uint32_t(g_seen.size());
  for (; g_read != written; ++g_read) {
    const auto& s = g_seen[g_read % g_seen.size()];
    ++g_total;
    if (g_total > 20 && g_total % 50 != 0) continue;
    REXLOG_INFO("Input: {} sent by another program (injected{}, extra info 0x{:X}) - a controller helper, Steam "
                "Input or a macro tool ({} so far)",
                Name(s.vk.load(), s.mouse.load()), (s.flags.load() & 0x2) ? ", from a lower integrity level" : "",
                s.extra.load(), g_total);
  }
}
}  // namespace outrun::injected_input
