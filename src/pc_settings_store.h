#pragma once
#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace outrun::pc_menu {
using SettingsValues = std::array<unsigned, 36>; // fullscreen, render scale (kRenderScale*), FPS, output size, spatial filter;
                                                // next launch: aspect (0 Auto, 1 4:3, 2 16:9, 3 16:10, 4 21:9,
                                                // 5 32:9), renderer (0 Plume, 1 Classic; read from older
                                                // files, never saved: outrun.toml's gpu_native), API (0 Direct3D 12, 1 Vulkan);
                                                // texture filtering (off..16x), anti-aliasing (off, 2x, 4x, 8x),
                                                // vivid colours, contrast, black level (choice indices);
                                                // HUD (0 Original, 1 Sharp, 2 HD, 3 Off);
                                                // Frame Rate (row: 60, 90, 120, 144, 165, 180, 240, Unlimited,
                                                // Display Refresh Rate; pause menu);
                                                // HUD Position (0 screen edges, 1 centred 16:9; pause menu);
                                                // Reflections (0 Original, 1 High, 2 Ultra; pause menu);
                                                // V-Sync (0 Off, 1 On; the SDK's vsync cvar, live);
                                                // Smooth Foliage (0 Off, 1 On; gpu_native_smooth_foliage, live);
                                                // Smooth Picture (0 Off, 1 FXAA, 2 SMAA; gpu_native_post_aa, live);
                                                // Vehicle Detail (0 Original, 1 High, 2 Ultra;
                                                // outrun_vehicle_detail, live); Bloom (0 Off, 1 On; outrun_bloom false/true,
                                                // live; On when absent); Car Shadows (row 22: 0 Original, 1 High,
                                                // 2 Ultra; outrun_car_shadows, live); row 23 (setter 1047): Dump all textures (Textures card, an action like the Open rows: never saved);
                                                // Textures card (rows 24-29, setters 1048-1053): AI textures
                                                // (0 Off, 1 2x, 2 4x), texture pack (0 Off, 1 All, 2+ the folder
                                                // TexturePacks()[n-2]), Open pack folder (an action: never saved),
                                                // dumps (0 Off, 1 On), dump format (0 PNG, 1 DDS), Open dumps
                                                // folder (an action); rows 30-34 kept free, 0 (setters 1054-1058: another
                                                // branch's); Sun Highlights (row 35, setter 1059: 0 Off, 1 On;
                                                // outrun_sun_highlights, live; Off when absent)
// The Textures card's rows (setter id = 1024 + row, pc_menu_patch.cpp).
inline constexpr size_t kAiTexturesRow = 24, kTexturePackRow = 25, kOpenPackRow = 26, kDumpRow = 27,
                        kDumpFormatRow = 28, kOpenDumpsRow = 29;
// Dump all textures (texture_dump_all.h): shown after Dump textures, in the row Car Shadows left free.
inline constexpr size_t kDumpAllRow = 23;
// Sun Highlights (Settings, main menu and pause menu).
inline constexpr size_t kSunHighlightsRow = 35;
// The texture pack folders the Texture pack row offers (textures\replacement, sorted, at most 6), set before
// LoadSettings: a saved pack name not among them is added (it may come back).
void SetTexturePacks(std::vector<std::string> names);
const std::vector<std::string>& TexturePacks();
// Render Scale values: 0-2 are 1x-3x (resolution_scale), 3-5 are 25, 50 and 75 % (outrun_render_percent, saved
// only then, with resolution_scale 1: other files read as before).
inline constexpr unsigned kRenderScaleValues = 6;
inline constexpr unsigned kRenderPercents[] = {25, 50, 75};
// The menu row runs from the smallest to the largest (25 % ... 3x): its position for a value, and back.
constexpr unsigned RenderScaleChoice(unsigned v) { return (v + 3) % kRenderScaleValues; }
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
// Help & Options > Button Mapping (in Settings and the pause menu's Settings until 29 Dec 2026): Button Prompts (outrun_button_prompts: 0 Automatic, 1 Keyboard and Mouse,
// 2 Controller) and Controller Icons (outrun_controller_icons: 0 Automatic, 1 Xbox 360, 2 Xbox, 3 PlayStation,
// 4 Nintendo, 5 Steam Deck), pad_icons.h. Kept apart from SettingsValues (their own setter ids, pc_menu.cpp);
// LoadSettings checks them (the cvars load from the file), SaveSettings writes the values set here, only when
// not Automatic.
struct PromptValues { unsigned prompts = 0, icons = 0; };
void SetPromptValues(PromptValues values);
PromptValues GetPromptValues();
// outrun_course_set (the course set a session starts with: 0 Original, 1 OutRun 2, 2 Scud Race, 3 Daytona;
// extra_courses.h) is no row either: LoadSettings checks it (the cvar loads from the file), SaveSettings carries it over.
// A dedicated, validated TOML file; original outrun.toml is never rewritten.
std::optional<SettingsValues> LoadSettings(const std::filesystem::path& path);
// What a forgiving load (LoadSettings with a report) found: the lines it took, as key and TOML value (a string is its
// plain text between two quotes: a path's doubled backslashes are undone), in file order, and one warning per line
// it left out (malformed, an unknown key, a bad value or a repeated key), which names the line. A file with warnings
// can't go to the SDK's TOML reader as it is (one bad line fails it all): the game sets the taken lines' cvars itself
// (pc_menu.cpp).
struct LoadReport {
  std::vector<std::pair<std::string, std::string>> taken;
  std::vector<std::string> warnings;
};
// Forgiving: each line on its own; a bad one is left out with a warning, the rest kept; a missing key takes its
// default. Throws only when the file can't be read (or is over 16 KB).
std::optional<SettingsValues> LoadSettings(const std::filesystem::path& path, LoadReport& report);
// Whether this version reads `key` in pc-settings.toml. Lines with any other key are kept by SaveSettings as
// they were (a newer version's setting, say), so an Accept doesn't lose them.
bool KnownSettingsKey(const std::string& key);
// write_api: write the gpu line (Graphics API). It is written only once the
// player has picked it, so "auto" (Vulkan under Wine/Proton, graphics_api.h)
// stays in force until then. Files from this version say so in their first line.
void SaveSettings(const std::filesystem::path& path, const SettingsValues& values, bool write_api = true);
// Game language, as the SDK's user_language cvar (Xbox 360 language ids) takes it: 1 English (the
// default, as before), 3 German, 4 French, 5 Spanish, 6 Italian: the languages the game's files hold
// (other ids show English). Optional in pc-settings.toml; written by the Setup screen, kept by Accept.
bool IsGameLanguage(const std::string& value);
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
