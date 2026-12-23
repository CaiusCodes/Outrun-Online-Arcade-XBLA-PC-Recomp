#include "pc_settings_store.h"
#if defined(_WIN32)
#include <windows.h>
#else
#include "atomic_file_posix.h"
#endif
#include <algorithm>
#include <atomic>
#include <cmath>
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
void Validate(const SettingsValues& v) {
  if (v[0] > 1 || v[1] >= kRenderScaleValues || v[2] > 1 || v[3] > 3 || v[4] > 2 || v[5] > 5 || v[6] > 1 || v[7] > 1 || v[8] > 4 ||
      v[9] > 3 || v[10] > 2 || v[11] > 2 || v[12] > 2 || v[13] > 3 || v[14] >= kFrameRateRows || v[15] > 1 ||
      v[16] > 2 || v[17] > 1)
    throw std::runtime_error("Invalid PC settings value");
}
std::string Trim(std::string s) {
  const auto first = s.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return {};
  return s.substr(first, s.find_last_not_of(" \t\r\n")-first+1);
}
// The value of `key` in a saved file, or empty.
std::string SavedValue(const std::filesystem::path& path, const std::string& key) {
  std::ifstream file(path);
  std::string line;
  while (std::getline(file, line)) {
    const auto comment = line.find('#');
    if (comment != std::string::npos) line.resize(comment);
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
  return v;
}
unsigned NearestChoice(const char* const choices[3], double value) {
  unsigned best = 0;
  for (unsigned i = 1; i < 3; ++i)
    if (std::abs(std::atof(choices[i])-value) < std::abs(std::atof(choices[best])-value)) best = i;
  return best;
}
std::optional<SettingsValues> LoadSettings(const std::filesystem::path& path) {
  if (!std::filesystem::exists(path)) return {};
  if (std::filesystem::file_size(path) > 4096) throw std::runtime_error("PC settings file is too large");
  std::ifstream file(path);
  if (!file) throw std::runtime_error("Cannot read PC settings");
  SettingsValues result = DefaultSettings();
  unsigned seen = 0, olderAspect = 0;
  bool seenLanguage = false;
  std::optional<unsigned> renderPercent;  // (Render Scale below 1x: 3-5)
  bool seenPrompts = false, seenIcons = false;  // (Settings rows; their own, not SettingsValues rows)
  std::string line;
  while (std::getline(file, line)) {
    const auto comment = line.find('#');
    if (comment != std::string::npos) line.resize(comment);
    line = Trim(line);
    if (line.empty()) continue;
    const auto equals = line.find('=');
    if (equals == std::string::npos) throw std::runtime_error("Malformed PC settings");
    const auto key = Trim(line.substr(0, equals));
    const auto value = Trim(line.substr(equals+1));
    // Game language (Setup screen): the SDK cvar itself, outside the menu's rows (rex::cvar::LoadConfig sets it).
    if (key == "user_language") {
      if (seenLanguage) throw std::runtime_error("Duplicate PC settings field");
      if (!IsGameLanguage(value)) throw std::runtime_error("Invalid language");
      seenLanguage = true;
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
    if (key == "outrun_render_percent") {
      if (renderPercent) throw std::runtime_error("Duplicate PC settings field");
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
    else if (key == "outrun_aspect_ratio") index = 30;  // (before Auto; outrun_aspect wins when both are there)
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
    else if (key == "presentation_vsync") index = 31;
    else throw std::runtime_error("Unknown PC settings field");
    if (seen & (1u << index)) throw std::runtime_error("Duplicate PC settings field");
    seen |= 1u << index;
    if (index == 1) {
      if (value != "1" && value != "2" && value != "3") throw std::runtime_error("Invalid resolution scale");
      result[index] = unsigned(value[0]-'1');
    } else if (index == 3) {
      if (value.size()!=1 || value[0]<'0' || value[0]>'3') throw std::runtime_error("Invalid window resolution");
      result[3]=unsigned(value[0]-'0');
    } else if (index == 4) {
      if (value.size()!=1 || value[0]<'0' || value[0]>'2') throw std::runtime_error("Invalid spatial filter");
      result[4]=unsigned(value[0]-'0');
    } else if (index == 30) {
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
    } else if (index == 16) {
      if (value!="0" && value!="1" && value!="2") throw std::runtime_error("Invalid reflections");
      result[16]=unsigned(value[0]-'0');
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
  }
  if (file.bad() || (seen & 7) != 7) throw std::runtime_error("Incomplete PC settings file");
  if (!(seen & 8)) result[3] = result[1] == 0 ? 0 : result[1]+1; // Preserve old window size.
  if (!(seen & (1u << 5))) result[5] = olderAspect;
  if (renderPercent) result[1] = *renderPercent;
  Validate(result);
  return result;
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
    const auto comment = line.find('#');
    if (comment != std::string::npos) line.resize(comment);
    const auto equals = line.find('=');
    if (equals != std::string::npos && Trim(line.substr(0, equals)) == "gpu") api = true;
  }
  return !api ? SavedApi::None : marked ? SavedApi::Chosen : SavedApi::Legacy;
}
bool SavedHasKey(const std::filesystem::path& path, const std::string& key) {
  std::ifstream file(path);
  std::string line;
  while (std::getline(file, line)) {
    const auto comment = line.find('#');
    if (comment != std::string::npos) line.resize(comment);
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
           << "vsync = " << (values[17] ? "true" : "false") << '\n';
  if (values[1] >= 3) contents << "outrun_render_percent = " << kRenderPercents[values[1]-3] << '\n';
  // Game language: set by the Setup screen, not the pause menu, so carried over as it was.
  if (const auto language = SavedValue(path, "user_language"); IsGameLanguage(language))
    contents << "user_language = " << language << '\n';
  const PromptValues prompts = GetPromptValues();
  if (prompts.prompts) contents << "outrun_button_prompts = " << prompts.prompts << '\n';
  if (prompts.icons) contents << "outrun_controller_icons = " << prompts.icons << '\n';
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
