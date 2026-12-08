#pragma once
#include <array>
#include <filesystem>
#include <optional>
#include <string>

namespace outrun::pc_menu {
using SettingsValues = std::array<unsigned, 15>; // fullscreen, render scale index, FPS, output size, spatial filter;
                                                // next launch: aspect, renderer (0 Plume, 1 Classic; read from older
                                                // files, never saved: outrun.toml's gpu_native), API (0 Direct3D 12, 1 Vulkan);
                                                // texture filtering (off..16x), anti-aliasing (off, 2x, 4x, 8x),
                                                // vivid colours, contrast, black level (choice indices);
                                                // HUD (0 Original, 1 Sharp, 2 HD, 3 Off);
                                                // Frame Rate (row: 60, 90, 120, 144, 165, 180, 240, Unlimited,
                                                // Display Refresh Rate; pause menu)
// Values when a key is absent (older files): 4x filtering and anti-aliasing, normal contrast.
SettingsValues DefaultSettings();
// Frame Rate rows as outrun_frame_rate takes them (0 Unlimited, 1 the screen's refresh rate).
inline constexpr unsigned kFrameRateRows = 9;
extern const int kFrameRates[kFrameRateRows];
// The row showing an outrun_frame_rate value: its own, or the nearest (60 and under: 60).
unsigned FrameRateRow(int value);
// The colour choices as the SDK's color_* cvars take them.
extern const char* const kSaturation[3];
extern const char* const kContrast[3];
extern const char* const kBlackLevel[3];
// The nearest choice to a cvar's number.
unsigned NearestChoice(const char* const choices[3], double value);
// A dedicated, validated TOML file; original outrun.toml is never rewritten.
std::optional<SettingsValues> LoadSettings(const std::filesystem::path& path);
// write_api: write the gpu line (Graphics API). It is written only once the
// player has picked it, so "auto" (Vulkan under Wine/Proton, graphics_api.h)
// stays in force until then. Files from this version say so in their first line.
void SaveSettings(const std::filesystem::path& path, const SettingsValues& values, bool write_api = true);
// How a saved file holds the Graphics API: no gpu line; a gpu line this
// version wrote (the player's choice); or a gpu line from 0.9.0 or older, which
// wrote it on every Accept (so "d3d12" there may just be the old default).
enum class SavedApi { None, Chosen, Legacy };
SavedApi SavedGraphicsApi(const std::filesystem::path& path);
// Whether a saved file sets `key` (e.g. outrun_frame_smoothing, from before Frame Rate).
bool SavedHasKey(const std::filesystem::path& path, const std::string& key);

class SettingsSession {
 public:
  explicit SettingsSession(SettingsValues initial = {}, bool api_chosen = true)
      : committed_(initial), candidate_(initial), apiChosen_(api_chosen) {}
  // Whether Accept writes the Graphics API: chosen before, or changed now.
  bool ApiChosen() const { return apiChosen_; }
  unsigned Read(size_t row) const { return committed_.at(row); }
  // A staged value that Accept would change.
  bool Changed(size_t row) const { return candidate_.at(row) != committed_.at(row); }
  void Stage(size_t row, unsigned value) {
    candidate_.at(row) = value;
  }
  bool Accept(const std::filesystem::path& path, std::string& error) {
    if (candidate_ == committed_) return true;
    const bool chosen = apiChosen_ || Changed(7);
    try { SaveSettings(path, candidate_, chosen); committed_ = candidate_; apiChosen_ = chosen; return true; }
    catch (const std::exception& e) { error = e.what(); candidate_ = committed_; return false; }
  }
 private:
  SettingsValues committed_, candidate_;
  bool apiChosen_ = true;
};
}
