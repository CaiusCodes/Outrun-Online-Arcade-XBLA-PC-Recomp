// Graphics API rule (src/graphics_api.h): auto stays the plugin's rule on
// Windows and is Vulkan under Wine/Proton or on a Steam Deck; a pick always wins.
#include "graphics_api.h"
#include <cstdlib>
#include <iostream>
using namespace outrun::graphics_api;
int main() {
  // Windows, first install / never picked: the plugin's own auto, as in 0.9.0.
  if (Resolve("auto", true, false, false).resolved != "auto") return 1;
  if (Resolve("", true, false, false).resolved != "auto") return 2;
  // Wine/Proton (SteamOS, Linux) and Steam Deck: Vulkan.
  if (Resolve("auto", true, true, false).resolved != "vulkan") return 3;
  if (Resolve("auto", true, false, true).resolved != "vulkan") return 4;
  if (Resolve("auto", true, true, true).resolved != "vulkan") return 5;
  // The player's pick wins everywhere.
  if (Resolve("d3d12", true, true, true).resolved != "d3d12" || !Resolve("d3d12", true, true, true).chosen) return 6;
  if (Resolve("vulkan", true, false, false).resolved != "vulkan") return 7;
  if (Resolve("auto", true, true, false).chosen) return 8;
  // Classic Xenos renderer: the SDK's own choice, unchanged.
  if (Resolve("auto", false, true, true).resolved != "auto") return 9;
  if (Describe(Resolve("auto", true, true, true)) != "Vulkan (auto: Wine/Proton, Steam Deck)") return 10;
  if (Describe(Resolve("auto", true, false, false)) != "auto (NVIDIA Direct3D 12, otherwise Vulkan)") return 11;
  if (Describe(Resolve("d3d12", true, true, false)) != "Direct3D 12 (chosen)") return 12;
  // Environment: this Windows test machine is not Wine; SteamDeck must be exactly "1".
  if (RunningUnderWine()) std::cout << "note: running under Wine\n";
  _putenv_s("SteamDeck", "1");
  if (!SteamDeckEnvironment()) return 13;
  _putenv_s("SteamDeck", "0");
  if (SteamDeckEnvironment()) return 14;
  _putenv_s("SteamDeck", "");
  if (SteamDeckEnvironment()) return 15;
  std::cout << "PASS: auto = plugin rule on Windows, Vulkan under Wine/Proton or Steam Deck; picks win; classic unchanged\n";
  return 0;
}
