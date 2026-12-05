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
};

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

// The rule, without the environment (tested in tests/graphics_api_test.cpp).
inline Choice Resolve(const std::string& requested, bool native, bool wine, bool steam_deck) {
  Choice c;
  c.requested = requested;
  c.native = native;
  c.wine = wine;
  c.steam_deck = steam_deck;
  c.chosen = requested == "d3d12" || requested == "vulkan";
#if !defined(_WIN32)
  c.resolved = "vulkan";  // the only API of the native Linux build
  return c;
#endif
  if (!native || c.chosen) c.resolved = requested;
  else c.resolved = (wine || steam_deck) ? "vulkan" : "auto";
  return c;
}

// Loads rexgpu-xenos.dll from the exe's folder (its cvars register on load).
inline bool RegisterGpuPluginCvars() {
#if !defined(_WIN32)
  // librexgpu-xenos.so sits beside the executable ($ORIGIN rpath).
  wchar_t exe[MAX_PATH] = {};
  if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return false;
  const auto plugin = std::filesystem::path(exe).parent_path() / "librexgpu-xenos.so";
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
  if (c.resolved == "auto") return "auto (NVIDIA Direct3D 12, otherwise Vulkan)";
  std::string s = c.resolved == "vulkan" ? "Vulkan" : "Direct3D 12";
#if !defined(_WIN32)
  return s + " (native Linux)";
#endif
  if (c.chosen) return s + " (chosen)";
  if (c.wine && c.steam_deck) return s + " (auto: Wine/Proton, Steam Deck)";
  if (c.wine) return s + " (auto: Wine/Proton)";
  if (c.steam_deck) return s + " (auto: Steam Deck)";
  return s + " (auto)";
}

}  // namespace outrun::graphics_api
