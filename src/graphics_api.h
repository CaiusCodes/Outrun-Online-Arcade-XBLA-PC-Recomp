#pragma once
// Which graphics API the native (Plume) renderer runs on, decided before the
// runtime starts (portable_app.h OnPreSetup) through the SDK's gpu cvar.
//
// gpu = "auto" (the first-install value, and whenever the player has not
// picked Settings > Graphics API) is Vulkan under Wine/Proton (Steam Deck,
// SteamOS, Linux) or with Steam's SteamDeck=1. There Direct3D 12 runs through
// vkd3d-proton on top of Vulkan; GoldenEye's native renderer drew 16x16
// stale/black tiles that way on AMD RDNA 4 (its issue #25, fixed in its commit
// 7c5e79b), while Vulkan goes straight to the driver. On Windows "auto" stays
// the GPU plugin's own rule, as shipped in 0.9.0: Direct3D 12 on NVIDIA,
// Vulkan otherwise (rexgpu-xenos AutomaticBackend). A player's own choice
// ("d3d12" or "vulkan") always wins. The classic Xenos renderer is left alone.
//
// The gpu cvar belongs to rexgpu-xenos.dll, which ReXApp loads only after
// OnPreSetup, so until then it cannot be read or set (its config value waits
// as a pending value). RegisterGpuPluginCvars loads the plugin DLL early so
// it can; ReXApp then loads the same, already loaded, module.
//
// Windows before 10 version 2004 (build 19041): Plume's Direct3D 12 device is
// an ID3D12Device8, which those builds do not have, so Plume cannot start on
// Direct3D 12 there with any GPU (a GoldenEye player on 1809 hit this,
// GoldenEye commit ad9b30c). OutRun's renderer always uses the presenter's API
// and falls back to the classic renderer on that same presenter, so this never
// gave a black screen here; but "auto" on NVIDIA lost Plume. On those builds
// "auto" is Vulkan when a Plume Vulkan device can be made (checked once at
// start, only there), otherwise the plugin's rule as before (Plume then falls
// back to classic). A player's own "d3d12" still wins. The build is read with
// RtlGetVersion: GetVersionEx answers by the manifest.
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <string>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "win32_compat.h"

namespace outrun::graphics_api {

struct Choice {
  std::string requested = "auto";  // gpu as configured (outrun.toml / pc-settings.toml)
  std::string resolved = "auto";   // gpu after this rule
  bool native = true;              // gpu_native (Plume)
  bool wine = false;               // ntdll exports wine_get_version
  std::string wine_version;
  bool steam_deck = false;         // Steam's SteamDeck=1 (set on a Deck, also under Proton)
  bool chosen = false;             // the player picked the API (d3d12 / vulkan)
  uint32_t windows_build = 0;      // RtlGetVersion's build number (0: not Windows / unknown)
  bool old_windows = false;        // build below kPlumeD3D12MinBuild: no Plume Direct3D 12
  bool vulkan_checked = false;     // old_windows and auto: a Plume Vulkan device was tried
  bool vulkan_ok = false;          // ... and could be made
};

// ID3D12Device8 (Plume's Direct3D 12 device) arrived with Windows 10 version 2004.
inline constexpr uint32_t kPlumeD3D12MinBuild = 19041;
// gpu_native_test_no_d3d12 = 1 pretends to run on this build (Windows 10 1809).
inline constexpr uint32_t kTestOldBuild = 17763;

// The real Windows build number (RtlGetVersion ignores the manifest); 0 if unknown.
inline uint32_t WindowsBuild() {
#if !defined(_WIN32)
  return 0;
#else
  struct OsVersion {
    ULONG size, major, minor, build, platform;
    WCHAR csd[128];
  } v{};
  v.size = sizeof(v);
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  using RtlGetVersionFn = LONG(WINAPI*)(OsVersion*);
  const auto fn = ntdll ? reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
  if (!fn || fn(&v) != 0) return 0;
  return v.build;
#endif
}

inline bool RunningUnderWine(std::string* version = nullptr) {
#if !defined(_WIN32)
  (void)version;
  return false;  // the native Linux build
#else
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  using WineVersion = const char*(__cdecl*)();
  const auto fn = ntdll ? reinterpret_cast<WineVersion>(GetProcAddress(ntdll, "wine_get_version")) : nullptr;
  if (fn && version) {
    const char* v = fn();
    *version = v ? v : "";
  }
  return fn != nullptr;
#endif
}

inline bool SteamDeckEnvironment() {
  const char* deck = std::getenv("SteamDeck");
  return deck && deck[0] == '1' && deck[1] == 0;
}

// Whether OnPreSetup must try a Plume Vulkan device before Resolve: only for
// "auto" with Plume on Windows below build 19041, outside Wine/Proton and Deck.
inline bool NeedsVulkanCheck(const std::string& requested, bool native, bool wine, bool steam_deck,
                             uint32_t windows_build) {
#if !defined(_WIN32)
  return false;
#endif
  const bool chosen = requested == "d3d12" || requested == "vulkan";
  return native && !chosen && !wine && !steam_deck && windows_build != 0 && windows_build < kPlumeD3D12MinBuild;
}

// The rule, without the environment (tested in tests/graphics_api_test.cpp).
// windows_build: RtlGetVersion's (0 = unknown, treated as new); vulkan_ok: the
// result of the Plume Vulkan check (only read where NeedsVulkanCheck is true).
inline Choice Resolve(const std::string& requested, bool native, bool wine, bool steam_deck,
                      uint32_t windows_build = 0, bool vulkan_ok = false) {
  Choice c;
  c.requested = requested;
  c.native = native;
  c.wine = wine;
  c.steam_deck = steam_deck;
  c.chosen = requested == "d3d12" || requested == "vulkan";
  c.windows_build = windows_build;
#if !defined(_WIN32)
  c.resolved = "vulkan";  // the only API of the native Linux build
  return c;
#endif
  c.old_windows = !wine && windows_build != 0 && windows_build < kPlumeD3D12MinBuild;
  c.vulkan_checked = NeedsVulkanCheck(requested, native, wine, steam_deck, windows_build);
  c.vulkan_ok = c.vulkan_checked && vulkan_ok;
  if (!native || c.chosen) c.resolved = requested;
  else if (wine || steam_deck) c.resolved = "vulkan";
  else if (c.vulkan_checked) c.resolved = c.vulkan_ok ? "vulkan" : "auto";
  else c.resolved = "auto";
  return c;
}

// Loads rexgpu-xenos.dll from the exe's folder (its cvars register on load).
inline bool RegisterGpuPluginCvars() {
#if !defined(_WIN32)
  // librexgpu-xenos.so sits beside the executable ($ORIGIN rpath).
  wchar_t exe[MAX_PATH] = {};
  if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return false;
#if defined(__APPLE__)
  const auto plugin = std::filesystem::path(exe).parent_path() / "librexgpu-xenos.dylib";
#else
  const auto plugin = std::filesystem::path(exe).parent_path() / "librexgpu-xenos.so";
#endif
  return dlopen(plugin.c_str(), RTLD_NOW | RTLD_GLOBAL) != nullptr;
#else
  wchar_t exe[MAX_PATH] = {};
  const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
  if (!n || n >= MAX_PATH - 20) return false;
  wchar_t* slash = wcsrchr(exe, L'\\');
  if (!slash) return false;
  wcscpy_s(slash + 1, MAX_PATH - size_t(slash + 1 - exe), L"rexgpu-xenos.dll");
  return LoadLibraryW(exe) != nullptr;
#endif
}

// Set by OnPreSetup, read by the Settings menu and the player log header.
inline Choice g_choice;

// "Vulkan (auto: Wine/Proton)", "Direct3D 12 (auto)", "Vulkan (chosen)", ...
inline std::string Describe(const Choice& c) {
  if (!c.native) return "classic renderer, gpu = " + (c.requested.empty() ? std::string("?") : c.requested);
  if (c.resolved == "auto") {
    if (c.vulkan_checked)
      return "auto (NVIDIA Direct3D 12, otherwise Vulkan; Windows build " + std::to_string(c.windows_build) +
             " has no Plume Direct3D 12 and no Plume Vulkan device could be made, so Plume may fall back to classic)";
    return "auto (NVIDIA Direct3D 12, otherwise Vulkan)";
  }
  std::string s = c.resolved == "vulkan" ? "Vulkan" : "Direct3D 12";
#if !defined(_WIN32)
  return s + " (native Linux)";
#endif
  if (c.chosen && c.old_windows && c.resolved == "d3d12")
    return s + " (chosen; Windows build " + std::to_string(c.windows_build) +
           " has no Plume Direct3D 12, Plume falls back to classic)";
  if (c.chosen) return s + " (chosen)";
  if (c.vulkan_ok)
    return s + " (auto: Windows build " + std::to_string(c.windows_build) + ", Plume Direct3D 12 needs " +
           std::to_string(kPlumeD3D12MinBuild) + ")";
  if (c.wine && c.steam_deck) return s + " (auto: Wine/Proton, Steam Deck)";
  if (c.wine) return s + " (auto: Wine/Proton)";
  if (c.steam_deck) return s + " (auto: Steam Deck)";
  return s + " (auto)";
}

}  // namespace outrun::graphics_api
