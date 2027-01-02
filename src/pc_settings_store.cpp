#include "pc_settings_store.h"
#if defined(_WIN32)
#include <windows.h>
#else
#include "atomic_file_posix.h"
#endif
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>

namespace outrun::pc_menu {
namespace {
constexpr unsigned kSamples[] = {1, 2, 4, 8};
// First line of files that write gpu only when the player picked it.
constexpr char kHeader[] = "# OutRun PC display settings (gpu only once picked in Settings).";
std::vector<std::string> g_packs;
void Validate(const SettingsValues& v) {
  if (v[0] > 1 || v[1] >= kRenderScaleValues || v[2] > 1 || v[3] > 3 || v[4] > 2 || v[5] > 5 || v[6] > 1 || v[7] > 1 || v[8] > 4 ||
      v[9] > 3 || v[10] > 2 || v[11] > 2 || v[12] > 2 || v[13] > 3 || v[14] >= kFrameRateRows || v[15] > 1 ||
      v[16] > 2 || v[17] > 1 || v[18] > 1 || v[19] > 2 || v[20] > 2 || v[21] > 1 || v[22] > 2 || v[kAiTexturesRow] > 2 ||
      v[kTexturePackRow] > 1+g_packs.size() || v[kOpenPackRow] > 1 || v[kDumpRow] > 1 || v[kDumpFormatRow] > 1 ||
      v[kOpenDumpsRow] > 1 || v[kSunHighlightsRow] > 1 || v[kDumpAllRow] > 1)
    throw std::runtime_error("Invalid PC settings value");
}
// outrun_texture_pack's TOML string: plain characters only (no quotes, backslashes or control characters).
bool PackNameOk(const std::string& s) {
  if (s.empty() || s.size() > 64) return false;
  for (const unsigned char c : s)
    if (c < 0x20 || c == '"' || c == '\\' || c == 0x7F) return false;
  return true;
}
std::string Trim(std::string s) {
  const auto first = s.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return {};
  return s.substr(first, s.find_last_not_of(" \t\r\n")-first+1);
}
// The line without its comment. A '#' inside a TOML string ("C:\\Games #1") belongs to the value.
std::string WithoutComment(const std::string& line) {
  bool quoted = false;
  for (size_t i = 0; i < line.size(); ++i) {
    if (quoted && line[i] == '\\') ++i;  // (the escaped character)
    else if (line[i] == '"') quoted = !quoted;
    else if (line[i] == '#' && !quoted) return line.substr(0, i);
  }
  return line;
}
// extra_c2c_folder and extra_or2_image: the path in a TOML string, "" for none, with doubled backslashes as its only
// escape (Setup writes it so). Nothing when the value isn't such a string.
std::optional<std::string> PathValue(const std::string& value) {
  if (value.size() < 2 || value.front() != '"' || value.back() != '"') return {};
  std::string place;
  for (size_t i = 1; i+1 < value.size(); ++i) {
    const unsigned char c = value[i];
    if (c < 0x20 || c == '"' || c == 0x7F) return {};
    if (c == '\\' && (++i+1 >= value.size() || value[i] != '\\')) return {};
    place += char(c);
  }
  if (place.size() > 1024) return {};
  return place;
}
// The value of `key` in a saved file, or empty.
std::string SavedValue(const std::filesystem::path& path, const std::string& key) {
  std::ifstream file(path);
  std::string line;
  while (std::getline(file, line)) {
    line = WithoutComment(line);
    const auto equals = line.find('=');
    if (equals != std::string::npos && Trim(line.substr(0, equals)) == key) return Trim(line.substr(equals+1));
  }
  return {};
}
#if defined(_WIN32)
[[noreturn]] void WinError(const char* action, DWORD code) {
  throw std::system_error(int(code), std::system_category(), action);
}
#endif
}
void SetTexturePacks(std::vector<std::string> names) {
  std::vector<std::string> ok;
  for (auto& n : names)
    if (PackNameOk(n) && ok.size() < 6) ok.push_back(std::move(n));
  g_packs = std::move(ok);
}
const std::vector<std::string>& TexturePacks() { return g_packs; }
namespace {
std::atomic<unsigned> promptValues{0};  // prompts | icons << 8
}
void SetPromptValues(PromptValues values) { promptValues = (std::min)(values.prompts, 2u) | (std::min)(values.icons, 5u) << 8; }
PromptValues GetPromptValues() {
  const unsigned v = promptValues.load();
  return {v & 0xFF, v >> 8};
}
const int kFrameRates[kFrameRateRows] = {60, 90, 120, 144, 165, 180, 240, 0, 1};
unsigned FrameRateRow(int value) {
  if (value == 0) return 7;
  if (value == 1) return 8;
  unsigned best = 0;
  for (unsigned i = 1; i < 7; ++i)
    if (std::abs(kFrameRates[i] - value) < std::abs(kFrameRates[best] - value)) best = i;
  return best;
}
const char* const kSaturation[3] = {"1.0", "1.15", "1.3"};
const char* const kContrast[3] = {"0.9", "1.0", "1.15"};
const char* const kBlackLevel[3] = {"0.0", "0.03", "0.06"};
SettingsValues DefaultSettings() {
  SettingsValues v{};
  v[8] = 2;
  v[9] = 2;
  v[11] = 1;
  v[17] = 1;  // V-Sync on (outrun.toml's vsync = true)
  v[21] = 1;  // Bloom on (the Xbox 360's picture)
  return v;
}
unsigned NearestChoice(const char* const choices[3], double value) {
  unsigned best = 0;
  for (unsigned i = 1; i < 3; ++i)
    if (std::abs(std::atof(choices[i])-value) < std::abs(std::atof(choices[best])-value)) best = i;
  return best;
}
namespace {
// strict: the first bad line throws (the file as a whole, as before 0.9.5); otherwise `report` gets each bad
// line's warning and the line is left out.
std::optional<SettingsValues> Load(const std::filesystem::path& path, LoadReport* report) {
  if (!std::filesystem::exists(path)) return {};
  if (std::filesystem::file_size(path) > 16384) throw std::runtime_error("PC settings file is too large");
  std::ifstream file(path);
  if (!file) throw std::runtime_error("Cannot read PC settings");
  SettingsValues result = DefaultSettings();
  uint64_t seen = 0;  // (bit per key index: the rows, and 50, 51, 52 for keys without a row of their own)
  unsigned olderAspect = 0;
  bool seenLanguage = false, seenWheel = false;
  std::optional<unsigned> renderPercent;  // (Render Scale below 1x: 3-5)
  bool seenPrompts = false, seenIcons = false;  // (Settings rows; their own, not SettingsValues rows)
  bool seenCourseSet = false, seenC2cFolder = false, seenOr2Image = false;
  bool customTextures = false;  // (Textures card: Texture pack = outrun_custom_textures + outrun_texture_pack)
  std::string packName;
  std::string line;
  for (unsigned number = 1; std::getline(file, line); ++number) {
    line = WithoutComment(line);
    line = Trim(line);
    if (line.empty()) continue;
    const uint64_t seenBefore = seen;
    const std::string packBefore = packName;
    try {
      const auto equals = line.find('=');
      if (equals == std::string::npos) throw std::runtime_error("Malformed PC settings");
      const auto key = Trim(line.substr(0, equals));
      const auto value = Trim(line.substr(equals+1));
      if (report) report->taken.emplace_back(key, value);  // (taken back out below if it fails)
      // Game language (Setup screen): the SDK cvar itself, outside the menu's rows (rex::cvar::LoadConfig sets it).
      if (key == "user_language") {
        if (seenLanguage) throw std::runtime_error("Duplicate PC settings field");
        if (!IsGameLanguage(value)) throw std::runtime_error("Invalid language");
        seenLanguage = true;
        continue;
      }
      // Steering wheel (Setup screen, wheel_input.h): the cvar itself, as the language.
      if (key == "outrun_wheel") {
        if (seenWheel) throw std::runtime_error("Duplicate PC settings field");
        if (value != "true" && value != "false") throw std::runtime_error("Invalid steering wheel setting");
        seenWheel = true;
        continue;
      }
      if (key == "outrun_button_prompts" || key == "outrun_controller_icons") {
        bool& seenKey = key == "outrun_button_prompts" ? seenPrompts : seenIcons;
        if (seenKey) throw std::runtime_error("Duplicate PC settings field");
        seenKey = true;
        if (value.size() != 1 || value[0] < '0' || value[0] > (key == "outrun_button_prompts" ? '2' : '5'))
          throw std::runtime_error("Invalid controller prompt setting");
        continue;
      }
      // Extra courses (docs/EXTRA-COURSES.md): the set the next race uses (the game's menu) and where the player's own
      // copies are (Setup). The cvars themselves, as the language.
      if (key == "outrun_course_set") {
        if (seenCourseSet) throw std::runtime_error("Duplicate PC settings field");
        if (value.size() != 1 || value[0] < '0' || value[0] > '3') throw std::runtime_error("Invalid course set");
        seenCourseSet = true;
        continue;
      }
      if (key == "extra_c2c_folder" || key == "extra_or2_image") {
        bool& seenKey = key == "extra_c2c_folder" ? seenC2cFolder : seenOr2Image;
        if (seenKey) throw std::runtime_error("Duplicate PC settings field");
        const auto place = PathValue(value);
        if (!place) throw std::runtime_error("Invalid path");
        seenKey = true;
        if (report) report->taken.back().second = '"' + *place + '"';  // (as pc_menu.cpp reads it: no escapes)
        continue;
      }
      if (key == "outrun_render_percent") {
        if (renderPercent) throw std::runtime_error("Duplicate PC settings field");
        // 0 = resolution_scale (RecompLauncher's 1x-3x choices write it; never saved here).
        if (value == "0") renderPercent = kRenderScaleValues;
        for (unsigned i = 0; i < std::size(kRenderPercents); ++i)
          if (value == std::to_string(kRenderPercents[i])) renderPercent = 3 + i;
        if (!renderPercent) throw std::runtime_error("Invalid render percentage");
        continue;
      }
      size_t index;
      if (key == "fullscreen") index = 0;
      else if (key == "resolution_scale") index = 1;
      else if (key == "show_fps") index = 2;
      else if (key == "outrun_window_resolution") index = 3;
      else if (key == "outrun_present_filter") index = 4;
      else if (key == "outrun_aspect") index = 5;
      else if (key == "outrun_aspect_ratio") index = 50;  // (before Auto; outrun_aspect wins when both are there)
      else if (key == "gpu_native") index = 6;
      else if (key == "gpu") index = 7;
      else if (key == "gpu_native_texture_filtering") index = 8;
      else if (key == "gpu_native_msaa") index = 9;
      else if (key == "color_saturation") index = 10;
      else if (key == "color_contrast") index = 11;
      else if (key == "color_black_level") index = 12;
      else if (key == "outrun_hud") index = 13;
      else if (key == "outrun_frame_rate" || key == "outrun_frame_smoothing") index = 14;  // (the second: before Frame Rate)
      else if (key == "outrun_hud_position") index = 15;
      else if (key == "outrun_reflections") index = 16;
      else if (key == "vsync") index = 17;  // V-Sync (Graphics): the SDK cvar, read live by the presenters
      else if (key == "gpu_native_smooth_foliage") index = 18;  // Smooth Foliage (Graphics): off when absent
      else if (key == "gpu_native_post_aa") index = 19;  // Smooth Picture (Graphics): off when absent
      else if (key == "outrun_vehicle_detail") index = 20;  // Vehicle Detail (Settings): Original when absent
      else if (key == "outrun_bloom") index = 21;  // Bloom (Settings): On when absent
      else if (key == "outrun_car_shadows") index = 22;  // Car Shadows (Settings): Original when absent
      else if (key == "outrun_sun_highlights") index = kSunHighlightsRow;  // Sun Highlights (Settings): Off when absent
      // Textures card: Off when absent (files from 0.9.3b and older).
      else if (key == "outrun_ai_textures") index = kAiTexturesRow;
      else if (key == "outrun_custom_textures") index = kTexturePackRow;
      else if (key == "outrun_dump_textures") index = kDumpRow;
      else if (key == "outrun_texture_dump_format") index = kDumpFormatRow;
      else if (key == "outrun_texture_pack") index = 52;  // (not a row: the Texture pack row's folder)
      else if (key == "presentation_vsync") index = 51;
      else throw std::runtime_error("Unknown PC settings field");
      if (seen & (1ull << index)) throw std::runtime_error("Duplicate PC settings field");
      seen |= 1ull << index;
      if (index == 1) {
        if (value != "1" && value != "2" && value != "3") throw std::runtime_error("Invalid resolution scale");
        result[index] = unsigned(value[0]-'1');
      } else if (index == 3) {
        if (value.size()!=1 || value[0]<'0' || value[0]>'3') throw std::runtime_error("Invalid window resolution");
        result[3]=unsigned(value[0]-'0');
      } else if (index == 4) {
        if (value.size()!=1 || value[0]<'0' || value[0]>'2') throw std::runtime_error("Invalid spatial filter");
        result[4]=unsigned(value[0]-'0');
      } else if (index == 50) {
        // Before Auto: 0 16:9 (written on every Accept, so usually the default: now Auto, which is
        // 16:9 on any display not wider than that) or 1 4:3.
        if(value!="0" && value!="1") throw std::runtime_error("Invalid aspect ratio");
        olderAspect=value=="1" ? 1 : 0;
      } else if (index == 5) {
        if (value.size()!=1 || value[0]<'0' || value[0]>'5') throw std::runtime_error("Invalid aspect ratio");
        result[5]=unsigned(value[0]-'0');
      } else if (index == 15) {
        if (value!="0" && value!="1") throw std::runtime_error("Invalid HUD position");
        result[15]=unsigned(value[0]-'0');
      } else if (index == 19) {
        if (value != "0" && value != "1" && value != "2") throw std::runtime_error("Invalid picture smoothing");
        result[19] = unsigned(value[0]-'0');
      } else if (index == 20) {
        if (value != "0" && value != "1" && value != "2") throw std::runtime_error("Invalid vehicle detail");
        result[20] = unsigned(value[0]-'0');
      } else if (index == 22) {
        if (value != "0" && value != "1" && value != "2") throw std::runtime_error("Invalid car shadows");
        result[22] = unsigned(value[0]-'0');
      } else if (index == kSunHighlightsRow) {
        if (value != "0" && value != "1") throw std::runtime_error("Invalid sun highlights");
        result[kSunHighlightsRow] = unsigned(value[0]-'0');
      } else if (index == 16) {
        if (value!="0" && value!="1" && value!="2") throw std::runtime_error("Invalid reflections");
        result[16]=unsigned(value[0]-'0');
      } else if (index == kAiTexturesRow) {
        if (value != "0" && value != "2" && value != "4") throw std::runtime_error("Invalid AI textures setting");
        result[kAiTexturesRow] = unsigned(value[0]-'0')/2;
      } else if (index == kTexturePackRow) {
        if (value != "true" && value != "false") throw std::runtime_error("Invalid texture pack switch");
        customTextures = value == "true";
      } else if (index == kDumpFormatRow) {
        if (value != "0" && value != "1") throw std::runtime_error("Invalid texture dump format");
        result[kDumpFormatRow] = unsigned(value[0]-'0');
      } else if (index == 52) {  // a TOML string: "" (every folder) or one folder's name
        if (value.size() < 2 || value.front() != '"' || value.back() != '"') throw std::runtime_error("Invalid texture pack");
        packName = value.substr(1, value.size()-2);
        if (!packName.empty() && !PackNameOk(packName)) throw std::runtime_error("Invalid texture pack");
      } else if (index == 6) {
        if (value != "true" && value != "false") throw std::runtime_error("Invalid renderer");
        result[6] = value == "true" ? 0 : 1;
      } else if (index == 7) {
        // "auto" (RecompLauncher's Graphics API row, recomplauncher.json) is the same as no gpu line:
        // the row reads as the cvar shows it, and the game writes gpu only once the player picks it.
        if (value != "\"d3d12\"" && value != "\"vulkan\"" && value != "\"auto\"")
          throw std::runtime_error("Invalid graphics API");
        result[7] = value == "\"vulkan\"" ? 1 : 0;
      } else if (index == 8) {
        if (value.size()!=1 || value[0]<'0' || value[0]>'4') throw std::runtime_error("Invalid texture filtering");
        result[8]=unsigned(value[0]-'0');
      } else if (index == 9) {
        const auto at = std::find(std::begin(kSamples), std::end(kSamples), unsigned(std::atoi(value.c_str())));
        if (at == std::end(kSamples)) throw std::runtime_error("Invalid anti-aliasing");
        result[9] = unsigned(at-std::begin(kSamples));
      } else if (index == 13) {
        if (value.size()!=1 || value[0]<'0' || value[0]>'3') throw std::runtime_error("Invalid HUD setting");
        result[13]=unsigned(value[0]-'0');
      } else if (index == 14 && key == "outrun_frame_smoothing") {
        // Frame Smoothing, which Frame Rate replaced: 0 Off, 1 Auto (the screen's rate), 2-4 = 120/180/240.
        if (value.size()!=1 || value[0]<'0' || value[0]>'4') throw std::runtime_error("Invalid frame smoothing setting");
        constexpr unsigned rows[] = {0, 8, 2, 5, 6};
        result[14]=rows[value[0]-'0'];
      } else if (index == 14) {  // outrun_frame_rate: 0-1000 (a value not in the list shows as the nearest row)
        if (value.empty() || value.size() > 4 || value.find_first_not_of("0123456789") != std::string::npos ||
            std::atoi(value.c_str()) > 1000)
          throw std::runtime_error("Invalid frame rate setting");
        result[14]=FrameRateRow(std::atoi(value.c_str()));
      } else if (index >= 10 && index <= 12) {
        // Numbers as the cvars take them; a hand-edited value takes the nearest choice.
        char* end = nullptr;
        const double number = std::strtod(value.c_str(), &end);
        if (value.empty() || *end) throw std::runtime_error("Invalid colour setting");
        result[index] = NearestChoice(index == 10 ? kSaturation : index == 11 ? kContrast : kBlackLevel, number);
      } else {
        if (value != "true" && value != "false") throw std::runtime_error("Invalid PC settings switch");
        // Older prototypes saved host VSync. Validate but discard this removed field.
        if (index < result.size()) result[index] = value == "true";
      }
    } catch (const std::exception& error) {
      if (!report) throw;
      const auto equals = line.find('=');
      if (equals != std::string::npos && !report->taken.empty() && report->taken.back().first == Trim(line.substr(0, equals)))
        report->taken.pop_back();
      seen = seenBefore;
      packName = packBefore;
      report->warnings.push_back("line " + std::to_string(number) + " (" + line + "): " + error.what() + ", left out");
    }
  }
  if (file.bad() || (!report && (seen & 7) != 7)) throw std::runtime_error("Incomplete PC settings file");
  if (!(seen & 8)) result[3] = result[1] == 0 ? 0 : result[1]+1; // Preserve old window size.
  if (!(seen & (1u << 5))) result[5] = olderAspect;
  // Texture pack row: Off, All, or the named folder (kept even while the folder is missing).
  if (customTextures) {
    result[kTexturePackRow] = 1;
    if (!packName.empty()) {
      auto at = std::find(g_packs.begin(), g_packs.end(), packName);
      if (at == g_packs.end() && g_packs.size() < 6) at = g_packs.insert(g_packs.end(), packName);
      if (at != g_packs.end()) result[kTexturePackRow] = unsigned(2+(at-g_packs.begin()));
    }
  }
  result[kOpenPackRow] = result[kOpenDumpsRow] = result[kDumpAllRow] = 0;
  if (renderPercent && *renderPercent < kRenderScaleValues) result[1] = *renderPercent;
  Validate(result);
  return result;
}
}
std::optional<SettingsValues> LoadSettings(const std::filesystem::path& path) { return Load(path, nullptr); }
std::optional<SettingsValues> LoadSettings(const std::filesystem::path& path, LoadReport& report) {
  report = {};
  return Load(path, &report);
}
bool KnownSettingsKey(const std::string& key) {
  static const char* const keys[] = {
      "user_language", "outrun_wheel", "outrun_button_prompts", "outrun_controller_icons", "outrun_render_percent",
      "outrun_course_set", "extra_c2c_folder", "extra_or2_image",
      "fullscreen", "resolution_scale", "show_fps", "outrun_window_resolution", "outrun_present_filter",
      "outrun_aspect", "outrun_aspect_ratio", "gpu_native", "gpu", "gpu_native_texture_filtering", "gpu_native_msaa",
      "color_saturation", "color_contrast", "color_black_level", "outrun_hud", "outrun_frame_rate",
      "outrun_frame_smoothing", "outrun_hud_position", "outrun_reflections", "vsync", "gpu_native_smooth_foliage",
      "gpu_native_post_aa", "outrun_vehicle_detail", "outrun_bloom", "outrun_car_shadows", "outrun_ai_textures", "outrun_custom_textures",
      "outrun_dump_textures", "outrun_texture_dump_format", "outrun_texture_pack", "presentation_vsync",
      "outrun_sun_highlights"};
  for (const char* k : keys)
    if (key == k) return true;
  return false;
}
bool IsGameLanguage(const std::string& value) {
  return value == "1" || value == "3" || value == "4" || value == "5" || value == "6";
}
SavedApi SavedGraphicsApi(const std::filesystem::path& path) {
  std::ifstream file(path);
  std::string line;
  bool marked = false, api = false;
  for (bool first = true; std::getline(file, line); first = false) {
    if (first && Trim(line) == kHeader) marked = true;
    line = WithoutComment(line);
    const auto equals = line.find('=');
    if (equals != std::string::npos && Trim(line.substr(0, equals)) == "gpu") api = true;
  }
  return !api ? SavedApi::None : marked ? SavedApi::Chosen : SavedApi::Legacy;
}
bool SavedHasKey(const std::filesystem::path& path, const std::string& key) {
  std::ifstream file(path);
  std::string line;
  while (std::getline(file, line)) {
    line = WithoutComment(line);
    const auto equals = line.find('=');
    if (equals != std::string::npos && Trim(line.substr(0, equals)) == key) return true;
  }
  return false;
}
void SaveSettings(const std::filesystem::path& path, const SettingsValues& values, bool write_api) {
  Validate(values);
  std::ostringstream contents;
  contents << kHeader << '\n'
           << "fullscreen = " << (values[0] ? "true" : "false") << '\n'
           << "resolution_scale = " << (values[1] < 3 ? values[1]+1 : 1) << '\n'
           << "show_fps = " << (values[2] ? "true" : "false") << '\n'
           << "outrun_window_resolution = " << values[3] << '\n'
           << "outrun_present_filter = " << values[4] << '\n'
           << "outrun_aspect = " << values[5] << '\n';
  if (write_api) contents << "gpu = " << (values[7] ? "\"vulkan\"" : "\"d3d12\"") << '\n';
  contents << "gpu_native_texture_filtering = " << values[8] << '\n'
           << "gpu_native_msaa = " << kSamples[values[9]] << '\n'
           << "color_saturation = " << kSaturation[values[10]] << '\n'
           << "color_contrast = " << kContrast[values[11]] << '\n'
           << "color_black_level = " << kBlackLevel[values[12]] << '\n'
           << "outrun_hud = " << values[13] << '\n'
           << "outrun_frame_rate = " << kFrameRates[values[14]] << '\n'
           << "outrun_hud_position = " << values[15] << '\n'
           << "outrun_reflections = " << values[16] << '\n'
           << "vsync = " << (values[17] ? "true" : "false") << '\n'
           << "gpu_native_smooth_foliage = " << (values[18] ? "true" : "false") << '\n'
           << "gpu_native_post_aa = " << values[19] << '\n'
           << "outrun_vehicle_detail = " << values[20] << '\n'
           << "outrun_bloom = " << (values[21] ? "true" : "false") << '\n'
           << "outrun_car_shadows = " << values[22] << '\n'
           << "outrun_sun_highlights = " << values[kSunHighlightsRow] << '\n'
           << "outrun_ai_textures = " << values[kAiTexturesRow]*2 << '\n'
           << "outrun_custom_textures = " << (values[kTexturePackRow] ? "true" : "false") << '\n'
           << "outrun_texture_pack = \""
           << (values[kTexturePackRow] >= 2 ? g_packs[values[kTexturePackRow]-2] : std::string()) << "\"\n"
           << "outrun_dump_textures = " << (values[kDumpRow] ? "true" : "false") << '\n'
           << "outrun_texture_dump_format = " << values[kDumpFormatRow] << '\n';
  if (values[1] >= 3) contents << "outrun_render_percent = " << kRenderPercents[values[1]-3] << '\n';
  // Game language: set by the Setup screen, not the pause menu, so carried over as it was.
  if (const auto language = SavedValue(path, "user_language"); IsGameLanguage(language))
    contents << "user_language = " << language << '\n';
  // Steering wheel: also the Setup screen's, carried over (only "true" is ever written there).
  if (SavedValue(path, "outrun_wheel") == "true") contents << "outrun_wheel = true\n";
  const PromptValues prompts = GetPromptValues();
  if (prompts.prompts) contents << "outrun_button_prompts = " << prompts.prompts << '\n';
  if (prompts.icons) contents << "outrun_controller_icons = " << prompts.icons << '\n';
  // Extra courses: the set a session starts with and Setup's folders, carried over.
  if (const auto set = SavedValue(path, "outrun_course_set"); set == "1" || set == "2" || set == "3")
    contents << "outrun_course_set = " << set << '\n';
  for (const char* key : {"extra_c2c_folder", "extra_or2_image"}) {
    const auto value = SavedValue(path, key);
    if (value != "\"\"" && PathValue(value)) contents << key << " = " << value << '\n';
  }
  // Lines this version doesn't read (a newer version's setting, or one added by hand): kept as they were, each
  // key once (the load left them out with a warning).
  {
    std::ifstream old(path);
    std::vector<std::string> kept;
    for (std::string line; std::getline(old, line);) {
      const std::string bare = WithoutComment(line);
      const auto equals = bare.find('=');
      if (equals == std::string::npos) continue;
      const auto key = Trim(bare.substr(0, equals));
      if (key.empty() || KnownSettingsKey(key) || std::find(kept.begin(), kept.end(), key) != kept.end()) continue;
      kept.push_back(key);
      contents << Trim(line) << '\n';
    }
  }
  const auto bytes = contents.str();
#if !defined(_WIN32)
  files::WriteStaged(path, bytes, true, "Save PC settings");
#else
  static std::atomic<unsigned> sequence{};
  std::filesystem::path staging;
  HANDLE file = INVALID_HANDLE_VALUE;
  for (unsigned attempt = 0; attempt < 32; ++attempt) {
    staging = path;
    staging += L".tmp-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(sequence++);
    file = CreateFileW(staging.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                       FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (file != INVALID_HANDLE_VALUE) break;
    const auto error = GetLastError();
    if (error != ERROR_FILE_EXISTS) WinError("Create PC settings", error);
  }
  if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot create PC settings staging file");
  DWORD written = 0;
  DWORD error = ERROR_SUCCESS;
  if (!WriteFile(file, bytes.data(), DWORD(bytes.size()), &written, nullptr)) error = GetLastError();
  else if (written != bytes.size()) error = ERROR_WRITE_FAULT;
  else if (!FlushFileBuffers(file)) error = GetLastError();
  if (!CloseHandle(file) && error == ERROR_SUCCESS) error = GetLastError();
  if (error == ERROR_SUCCESS &&
      !MoveFileExW(staging.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    error = GetLastError();
  }
  if (error != ERROR_SUCCESS) {
    DeleteFileW(staging.c_str()); // Only this invocation's exclusively created staging file.
    WinError("Save PC settings", error);
  }
#endif
}
}
