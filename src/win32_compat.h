// OutRun - the small part of Win32 the port's own code uses, for Linux.
//
// On Windows this only includes <windows.h>. Elsewhere it maps the calls the
// hooks and menus use (key state, cursor, window rect, focus, ticks, module
// lookups, the XInput pad read) onto SDL3 and POSIX. HWND stands for the
// game's SDL_Window. Code that needs more than this (process relaunch, file
// staging, sockets, the player log's system details) keeps its own
// #if _WIN32 branches. Modelled on GoldenEye's src/ge_win32_compat.h.
#pragma once

#if defined(_WIN32)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#else  // !_WIN32

#include <SDL3/SDL.h>
#include "posix_platform.h"
#include <dlfcn.h>
#include <pthread.h>
#include <strings.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

#include <rex/ui/sdl_virtual_key.h>
#include <rex/ui/virtual_key.h>

using HWND = SDL_Window*;
using SHORT = int16_t;
// DXC's WinAdapter.h (native_shaders.cpp includes it first) has its own
// versions of these; the rest of the port uses these.
#ifndef LLVM_SUPPORT_WIN_ADAPTER_H
using HANDLE = void*;
using HMODULE = void*;
using DWORD = uint32_t;
using WORD = uint16_t;
using BYTE = uint8_t;
using LONG = int32_t;
using BOOL = int;
union LARGE_INTEGER { int64_t QuadPart; };
#endif
struct RECT { LONG left, top, right, bottom; };
struct POINT { LONG x, y; };
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#ifndef MAX_PATH
#define MAX_PATH 4096
#endif
#ifndef INFINITE
#define INFINITE 0xFFFFFFFFu
#endif
#ifndef ERROR_SUCCESS
#define ERROR_SUCCESS 0L
#endif
#ifndef ERROR_DEVICE_NOT_CONNECTED
#define ERROR_DEVICE_NOT_CONNECTED 1167L
#endif

// Win32 virtual-key codes, as rex::ui::VirtualKey numbers them.
#define OUTRUN_VK(name, key) constexpr int name = static_cast<int>(rex::ui::VirtualKey::key)
OUTRUN_VK(VK_LBUTTON, kLButton);
OUTRUN_VK(VK_RBUTTON, kRButton);
OUTRUN_VK(VK_MBUTTON, kMButton);
OUTRUN_VK(VK_BACK, kBack);
OUTRUN_VK(VK_TAB, kTab);
OUTRUN_VK(VK_RETURN, kReturn);
OUTRUN_VK(VK_SHIFT, kShift);
OUTRUN_VK(VK_CONTROL, kControl);
OUTRUN_VK(VK_MENU, kMenu);
OUTRUN_VK(VK_ESCAPE, kEscape);
OUTRUN_VK(VK_SPACE, kSpace);
OUTRUN_VK(VK_LEFT, kLeft);
OUTRUN_VK(VK_UP, kUp);
OUTRUN_VK(VK_RIGHT, kRight);
OUTRUN_VK(VK_DOWN, kDown);
OUTRUN_VK(VK_DELETE, kDelete);
OUTRUN_VK(VK_F8, kF8);
OUTRUN_VK(VK_F9, kF9);
#undef OUTRUN_VK

namespace outrun::compat {

// Virtual key -> the SDL scancodes that produce it (built once from the SDK's
// own scancode table, so both directions agree). Generic Shift/Control/Alt
// also answer for their left and right keys, as on Windows.
struct KeyTable {
  SDL_Scancode codes[256][4];
  int count[256] = {};
  KeyTable() {
    for (int sc = 0; sc < SDL_SCANCODE_COUNT; ++sc) {
      const int vk = static_cast<int>(rex::ui::TranslateSDLScancode(static_cast<SDL_Scancode>(sc)));
      Add(vk, sc);
    }
    Add(VK_SHIFT, SDL_SCANCODE_LSHIFT);
    Add(VK_SHIFT, SDL_SCANCODE_RSHIFT);
    Add(VK_CONTROL, SDL_SCANCODE_LCTRL);
    Add(VK_CONTROL, SDL_SCANCODE_RCTRL);
    Add(VK_MENU, SDL_SCANCODE_LALT);
    Add(VK_MENU, SDL_SCANCODE_RALT);
  }
  void Add(int vk, int sc) {
    if (vk <= 0 || vk > 255 || count[vk] >= 4) return;
    for (int i = 0; i < count[vk]; ++i)
      if (codes[vk][i] == sc) return;
    codes[vk][count[vk]++] = static_cast<SDL_Scancode>(sc);
  }
};
inline const KeyTable& Keys() {
  static const KeyTable table;
  return table;
}

// The game's window. The SDK's WindowSDL returns no native handle outside
// Windows; the game has exactly one SDL window.
inline HWND GameWindow() {
  int count = 0;
  SDL_Window** windows = SDL_GetWindows(&count);
  HWND w = (windows && count > 0) ? windows[0] : nullptr;
  SDL_free(windows);
  return w;
}

}  // namespace outrun::compat

// High bit set while the key or mouse button is held (the only bit used here).
inline SHORT GetAsyncKeyState(int vk) {
  if (vk <= 0 || vk > 255) return 0;
  SDL_MouseButtonFlags buttons = 0;
  switch (vk) {
    case VK_LBUTTON: buttons = SDL_BUTTON_LMASK; break;
    case VK_RBUTTON: buttons = SDL_BUTTON_RMASK; break;
    case VK_MBUTTON: buttons = SDL_BUTTON_MMASK; break;
    default: break;
  }
  if (buttons) return (SDL_GetGlobalMouseState(nullptr, nullptr) & buttons) ? SHORT(0x8000) : 0;
  int numkeys = 0;
  const bool* state = SDL_GetKeyboardState(&numkeys);
  if (!state) return 0;
  const auto& keys = outrun::compat::Keys();
  for (int i = 0; i < keys.count[vk]; ++i) {
    const int sc = keys.codes[vk][i];
    if (sc < numkeys && state[sc]) return SHORT(0x8000);
  }
  return 0;
}

// The game window while it has keyboard focus, else none.
inline HWND GetForegroundWindow() { return SDL_GetKeyboardFocus(); }
inline DWORD GetCurrentProcessId() { return static_cast<DWORD>(getpid()); }
#if defined(__APPLE__)
inline DWORD GetCurrentThreadId() {
  uint64_t tid = 0;
  pthread_threadid_np(nullptr, &tid);
  return static_cast<DWORD>(tid);
}
#else
inline DWORD GetCurrentThreadId() { return static_cast<DWORD>(gettid()); }
#endif
inline DWORD GetWindowThreadProcessId(HWND hwnd, DWORD* pid) {
  if (pid) *pid = hwnd ? GetCurrentProcessId() : 0;
  return 0;
}
// Physical pixels, as Win32's client rect is for the DPI-aware Windows build.
inline BOOL GetClientRect(HWND hwnd, RECT* rc) {
  int w = 0, h = 0;
  if (!hwnd || !SDL_GetWindowSizeInPixels(hwnd, &w, &h)) return 0;
  *rc = {0, 0, w, h};
  return 1;
}
// The cursor in the game window's pixels: Linux has no reliable global cursor
// position under Wayland, so "screen" here is the window's own space and
// ScreenToClient / ClientToScreen only scale between window points and pixels.
inline BOOL GetCursorPos(POINT* pt) {
  float x = 0.f, y = 0.f;
  SDL_GetMouseState(&x, &y);
  *pt = {static_cast<LONG>(x), static_cast<LONG>(y)};
  return 1;
}
inline float WindowPixelScale(HWND hwnd) {
  const float d = hwnd ? SDL_GetWindowPixelDensity(hwnd) : 1.f;
  return d > 0.f ? d : 1.f;
}
inline BOOL ScreenToClient(HWND hwnd, POINT* pt) {
  if (!hwnd) return 0;
  const float s = WindowPixelScale(hwnd);
  pt->x = LONG(pt->x * s);
  pt->y = LONG(pt->y * s);
  return 1;
}
inline BOOL ClientToScreen(HWND hwnd, POINT* pt) {
  if (!hwnd) return 0;
  const float s = WindowPixelScale(hwnd);
  pt->x = LONG(pt->x / s);
  pt->y = LONG(pt->y / s);
  return 1;
}
inline BOOL SetCursorPos(int x, int y) {
  HWND w = SDL_GetMouseFocus();
  if (!w) return 0;
  SDL_WarpMouseInWindow(w, float(x), float(y));
  return 1;
}

inline uint64_t GetTickCount64() {
  using namespace std::chrono;
  return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
inline DWORD GetTickCount() { return static_cast<DWORD>(GetTickCount64()); }
inline BOOL QueryPerformanceFrequency(LARGE_INTEGER* f) {
  f->QuadPart = 1000000000;  // steady_clock ticks: nanoseconds
  return 1;
}
inline BOOL QueryPerformanceCounter(LARGE_INTEGER* c) {
  using namespace std::chrono;
  c->QuadPart = duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
  return 1;
}
inline int _stricmp(const char* a, const char* b) { return strcasecmp(a, b); }

// Thread priorities as nice values for this thread (Linux lets a thread lower
// its own priority only; raising it is ignored).
constexpr int THREAD_PRIORITY_LOWEST = -2, THREAD_PRIORITY_BELOW_NORMAL = -1, THREAD_PRIORITY_NORMAL = 0,
              THREAD_PRIORITY_ABOVE_NORMAL = 1, THREAD_PRIORITY_HIGHEST = 2;
inline HANDLE GetCurrentThread() { return nullptr; }
inline BOOL SetThreadPriority(HANDLE, int priority) {
  if (priority >= 0) return 1;
#if defined(__APPLE__)
  // macOS has no per-thread nice value (PRIO_PROCESS with a thread id is not
  // one); the thread keeps its priority.
  return 1;
#else
  return setpriority(PRIO_PROCESS, id_t(gettid()), -priority * 2) == 0 ? 1 : 0;
#endif
}

inline void Sleep(DWORD ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
inline void SwitchToThread() { std::this_thread::yield(); }

// GetProcAddress(GetModuleHandleW(L"rexruntime.dll"), name): the SDK runtime
// is a shared library here. The hooks look up the original of an export the
// executable itself overrides (REX_HOOK_RAW(__imp__...)), so a named module
// means "the next definition after the executable" (RTLD_NEXT), which is the
// SDK's; dlsym(RTLD_DEFAULT) would find the executable's own hook again.
inline HMODULE GetModuleHandleW(const wchar_t* name) { return name ? RTLD_NEXT : RTLD_DEFAULT; }
inline void* GetProcAddress(HMODULE module, const char* name) { return dlsym(module, name); }

// The running executable's path (the module handle is ignored: always the exe).
inline DWORD GetModuleFileNameW(void*, wchar_t* out, DWORD size) {
  const std::wstring p = outrun::posix::ExePath().wstring();
  if (!size) return 0;
  const DWORD n = static_cast<DWORD>(std::min<size_t>(p.size(), size - 1));
  std::wmemcpy(out, p.data(), n);
  out[n] = L'\0';
  return n;
}

// --- files and paths as the native renderer uses them (wide strings with '\'
// separators, as built on Windows): '\' becomes '/' on the way to the system.
namespace outrun::compat {
inline std::filesystem::path HostPath(const wchar_t* path) {
  std::wstring s(path);
  for (wchar_t& c : s)
    if (c == L'\\') c = L'/';
  return std::filesystem::path(s);
}
}  // namespace outrun::compat
#ifndef INVALID_FILE_ATTRIBUTES
#define INVALID_FILE_ATTRIBUTES 0xFFFFFFFFu
#endif
#ifndef MOVEFILE_REPLACE_EXISTING
#define MOVEFILE_REPLACE_EXISTING 0x1u
#endif
// _wfopen(path.c_str(), L"wb") for std::filesystem paths (char strings here).
inline FILE* _wfopen(const char* path, const wchar_t* mode) {
  char narrow[8] = {};
  for (size_t i = 0; i + 1 < sizeof(narrow) && mode[i]; ++i) narrow[i] = static_cast<char>(mode[i]);
  return std::fopen(path, narrow);
}
inline FILE* _wfopen(const wchar_t* path, const wchar_t* mode) {
  char narrow[8] = {};
  for (size_t i = 0; i + 1 < sizeof(narrow) && mode[i]; ++i) narrow[i] = static_cast<char>(mode[i]);
  return std::fopen(outrun::compat::HostPath(path).c_str(), narrow);
}
inline BOOL CreateDirectoryW(const wchar_t* path, void*) {
  std::error_code ec;
  return std::filesystem::create_directory(outrun::compat::HostPath(path), ec) ? 1 : 0;
}
inline BOOL DeleteFileW(const wchar_t* path) {
  std::error_code ec;
  return std::filesystem::remove(outrun::compat::HostPath(path), ec) ? 1 : 0;
}
inline BOOL MoveFileExW(const wchar_t* from, const wchar_t* to, DWORD) {
  std::error_code ec;
  std::filesystem::rename(outrun::compat::HostPath(from), outrun::compat::HostPath(to), ec);
  return ec ? 0 : 1;
}
inline DWORD GetFileAttributesW(const wchar_t* path) {
  std::error_code ec;
  return std::filesystem::exists(outrun::compat::HostPath(path), ec) ? 0x80u : INVALID_FILE_ATTRIBUTES;
}

struct SYSTEMTIME {
  uint16_t wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
};
inline void GetLocalTime(SYSTEMTIME* st) {
  const auto now = std::chrono::system_clock::now();
  const std::time_t t = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
  localtime_r(&t, &tm);
  *st = {uint16_t(tm.tm_year + 1900), uint16_t(tm.tm_mon + 1), uint16_t(tm.tm_wday), uint16_t(tm.tm_mday),
         uint16_t(tm.tm_hour), uint16_t(tm.tm_min), uint16_t(tm.tm_sec),
         uint16_t(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000)};
}

// --- XInput, for the prompts that read the pad directly (the restart, update,
// initials and multiplayer boxes). SDL gamepads in the order SDL lists them,
// with XInput's button bits and axis ranges.
#define XINPUT_GAMEPAD_DPAD_UP 0x0001
#define XINPUT_GAMEPAD_DPAD_DOWN 0x0002
#define XINPUT_GAMEPAD_DPAD_LEFT 0x0004
#define XINPUT_GAMEPAD_DPAD_RIGHT 0x0008
#define XINPUT_GAMEPAD_START 0x0010
#define XINPUT_GAMEPAD_BACK 0x0020
#define XINPUT_GAMEPAD_LEFT_THUMB 0x0040
#define XINPUT_GAMEPAD_RIGHT_THUMB 0x0080
#define XINPUT_GAMEPAD_LEFT_SHOULDER 0x0100
#define XINPUT_GAMEPAD_RIGHT_SHOULDER 0x0200
#define XINPUT_GAMEPAD_A 0x1000
#define XINPUT_GAMEPAD_B 0x2000
#define XINPUT_GAMEPAD_X 0x4000
#define XINPUT_GAMEPAD_Y 0x8000
struct XINPUT_GAMEPAD {
  WORD wButtons;
  BYTE bLeftTrigger, bRightTrigger;
  SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY;
};
struct XINPUT_STATE {
  DWORD dwPacketNumber;
  XINPUT_GAMEPAD Gamepad;
};
inline DWORD XInputGetState(DWORD index, XINPUT_STATE* out) {
  static std::mutex lock;
  static SDL_Gamepad* pads[4] = {};
  static SDL_JoystickID ids[4] = {};
  std::lock_guard guard(lock);
  if (index >= 4 || !out) return ERROR_DEVICE_NOT_CONNECTED;
  int count = 0;
  SDL_JoystickID* list = SDL_GetGamepads(&count);
  const SDL_JoystickID id = (list && int(index) < count) ? list[index] : 0;
  SDL_free(list);
  if (pads[index] && ids[index] != id) {
    SDL_CloseGamepad(pads[index]);
    pads[index] = nullptr;
  }
  if (!id) return ERROR_DEVICE_NOT_CONNECTED;
  if (!pads[index]) {
    pads[index] = SDL_OpenGamepad(id);
    ids[index] = id;
  }
  SDL_Gamepad* g = pads[index];
  if (!g) return ERROR_DEVICE_NOT_CONNECTED;
  WORD b = 0;
  const auto bit = [&](SDL_GamepadButton sb, WORD xb) {
    if (SDL_GetGamepadButton(g, sb)) b |= xb;
  };
  bit(SDL_GAMEPAD_BUTTON_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP);
  bit(SDL_GAMEPAD_BUTTON_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN);
  bit(SDL_GAMEPAD_BUTTON_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT);
  bit(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT);
  bit(SDL_GAMEPAD_BUTTON_START, XINPUT_GAMEPAD_START);
  bit(SDL_GAMEPAD_BUTTON_BACK, XINPUT_GAMEPAD_BACK);
  bit(SDL_GAMEPAD_BUTTON_LEFT_STICK, XINPUT_GAMEPAD_LEFT_THUMB);
  bit(SDL_GAMEPAD_BUTTON_RIGHT_STICK, XINPUT_GAMEPAD_RIGHT_THUMB);
  bit(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, XINPUT_GAMEPAD_LEFT_SHOULDER);
  bit(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER);
  bit(SDL_GAMEPAD_BUTTON_SOUTH, XINPUT_GAMEPAD_A);
  bit(SDL_GAMEPAD_BUTTON_EAST, XINPUT_GAMEPAD_B);
  bit(SDL_GAMEPAD_BUTTON_WEST, XINPUT_GAMEPAD_X);
  bit(SDL_GAMEPAD_BUTTON_NORTH, XINPUT_GAMEPAD_Y);
  const auto axis = [&](SDL_GamepadAxis a) { return SDL_GetGamepadAxis(g, a); };
  const auto trigger = [&](SDL_GamepadAxis a) { return BYTE(std::clamp(axis(a) / 128, 0, 255)); };
  const auto flip = [](int16_t v) { return SHORT(v == -32768 ? 32767 : -v); };  // SDL: down is +
  out->dwPacketNumber = 0;
  out->Gamepad = {b, trigger(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), trigger(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER),
                  axis(SDL_GAMEPAD_AXIS_LEFTX), flip(axis(SDL_GAMEPAD_AXIS_LEFTY)),
                  axis(SDL_GAMEPAD_AXIS_RIGHTX), flip(axis(SDL_GAMEPAD_AXIS_RIGHTY))};
  return ERROR_SUCCESS;
}

#endif  // _WIN32

// rex::ui::Window::GetNativeWindowHandle() as an HWND. Outside Windows the SDK
// returns no handle, so this is the game's SDL window.
template <class Window>
inline HWND OutrunWindowHandle(Window* window) {
#if defined(_WIN32)
  return window ? static_cast<HWND>(window->GetNativeWindowHandle()) : nullptr;
#else
  return window ? outrun::compat::GameWindow() : nullptr;
#endif
}
