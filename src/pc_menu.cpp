#include "generated/default/outrun_init.h"
#include "pc_menu.h"
#include "frontend_patch.h"
#include "pc_menu_patch.h"
#include "pc_settings_store.h"
#include "graphics_api.h"
#include "multiplayer_menu_patch.h"
#include "menu_pointer.h"
#include "restart_prompt.h"
#include "update_prompt.h"
#include "bindings_prompt.h"
#include "userdata_location.h"
#include "player_log.h"
#include "ultrawide.h"
#include "pad_icons.h"
#include "texture_packs.h"
#include "test_script.h"
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/xmemory.h>
#include <rex/system.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/ui/presenter.h>
#include <rex/ui/window.h>
#include <rex/ui/window_sdl.h>
#include <rex/ui/windowed_app_context.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>

REXCVAR_DEFINE_BOOL(pc_settings_prototype, false, "OutRun",
                   "Development-only native Settings spinners; requires the local renderer overlay")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REXCVAR_DEFINE_INT32(outrun_window_resolution, 0, "OutRun/Graphics",
                    "Window resolution: 0=720p, 1=1080p, 2=1440p, 3=2160p").range(0,3);

// Before Aspect Ratio had Auto (outrun_aspect, ultrawide.cpp): 0=16:9, 1=4:3. Read from older
// pc-settings files only.
REXCVAR_DEFINE_INT32(outrun_aspect_ratio, 0, "OutRun/Graphics",
                    "Older aspect setting (read from older files; see outrun_aspect): 0=16:9, 1=4:3").range(0,1);

REXCVAR_DECLARE(std::string, outrun_test_script);
REXCVAR_DECLARE(std::string, outrun_test_input_file);

namespace outrun::pc_menu {
namespace {
rex::Runtime* runtime = nullptr;
rex::Runtime* frontendRuntime = nullptr;
bool autoloadInstalled = false;
bool leaderboardInstalled = false;
bool pauseInstalled = false;
bool mainMenuInstalled = false;
constexpr Text kFrontendTexts[] = {
    {0xEC856A99,"Local Leaderboards"},
    {0x7B52EE25,"Local Scores"},
    {0x32874472,"Color"},   // NewMM (LAN lobby footer)
    {0x58696AFD,"Color"},   // TRC (car select footer)
    {0x8B979764,"My Scores"},
    {0xC09E7C33,"View scores saved on this PC."},
    {0x07855DE7,"View Single Player scores\nsaved on this PC."},
    {0xB8D5A680,"Multiplayer rankings are not\navailable for LAN matches."},
    // Main menu B (TRC): the game's return to the console's library, which
    // now closes the game (exit_game.cpp).
    {0xC99563C8,"Exit Game"},
    {0xD5BAC512,"Exit OutRun Online Arcade?"},
};
std::array<uint32_t,std::size(kFrontendTexts)> frontendTextAddresses{};
uint32_t keyboardStartText=0;
// The title's PRESS START for keyboard prompts with a controller plugged in (Enter is START), and for
// PlayStation and Nintendo icons (pad_icons.h).
uint32_t enterStartText=0, optionsStartText=0, plusStartText=0;
// Button Prompts and Controller Icons (Help & Options > Settings and the pause menu's Settings): as saved,
// and as Accept would save them (their rows preview live).
outrun::pc_menu::PromptValues promptsCommitted, promptsCandidate;
rex::Runtime* multiplayerRuntime = nullptr;
bool multiplayerInstalled = false;
bool lobbyInstalled = false;
rex::ui::Window* window = nullptr;
std::mutex mutex;
SettingsSession session;
std::filesystem::path settingsPath;
std::filesystem::path frontendUserData;
std::array<uint32_t, std::size(kTexts)> textAddresses{};
std::array<uint32_t, kMaxPacks> packTextAddresses{};  // the Texture pack row's folder names
std::filesystem::path texturesRoot;                     // textures\ beside the game
unsigned lastOpen[2] = {0, 0};                          // the Open rows' last values (pack, dumps)
// Textures card: an Open row opens its folder each time its value changes in the popup (it is never saved;
// the popup reads 0 for it each time it opens, which sets lastOpen back). Accept and Cancel set every row with
// the commit flag, which the Open rows ignore, so neither opens a folder.
void OpenTexturesFolder(size_t index, unsigned value) {
  const bool dumps = index == kOpenDumpsRow;
  unsigned& last = lastOpen[dumps];
  if (value == last) return;
  last = value;
  auto dir = texturesRoot / (dumps ? "dumps" : "replacement");
  const unsigned pack = session.Read(kTexturePackRow);
  const auto& packs = TexturePacks();
  if (!dumps && pack >= 2 && pack-2 < packs.size()) dir /= std::filesystem::path(std::u8string(
      reinterpret_cast<const char8_t*>(packs[pack-2].data()), packs[pack-2].size()));
  // background test runs (scripted pad) log it instead: a file window would take the focus
  const bool test = !REXCVAR_GET(outrun_test_script).empty() || !REXCVAR_GET(outrun_test_input_file).empty();
  REXLOG_INFO("PC menu: Open {} folder {}{}", dumps ? "dumps" : "pack", dir.string(), test ? " (test run: not opened)" : "");
  if (!test) outrun::texture_packs::OpenFolder(dir);
}
bool IsOpenRow(size_t index) { return index == kOpenPackRow || index == kOpenDumpsRow; }
// Original localized IDs shared by menu tabs, headings and match-type labels.
// Keep these separate from the port-owned PC Settings IDs.
constexpr Text kLanTexts[] = {
    {outrun::multiplayer::kTitleId, "Multiplayer Options"},
    {outrun::multiplayer::kDescriptionId, "Player name, local address\nand ping display."},
    {0xC8CC09A1, "LAN Match"}, {0xDD0432BD, "LAN Match"},
    {0x6B436510, "LAN Match"}, {0x7AA20A23, "LAN Match"},
    {0x4FACF622, "Host LAN Match"}, {0xA92CB7CB, "Host LAN Match"},
    {0x0D047EB4, "Play OutRun via LAN or\nvirtual LAN networks."},
    {0xC13E7C11, "Play OutRun via LAN or\nvirtual LAN networks."},
};
std::array<uint32_t, std::size(kLanTexts)> lanTextAddresses{};
bool installed = false;
// The Classic renderer (gpu_native = false at launch) draws at 1x-3x only: Render Scale 25/50/75 % (outrun_render_percent)
// is the native renderer's. Its three positions then read "1x" and act as 1x; a saved below-1x value is kept for
// when the native renderer comes back, unless the player picks 2x or 3x.
bool classicRenderer = false;
bool BelowOneX(uint32_t value) { return value >= 3 && value < kRenderScaleValues; }
using ApplyFilter = bool(*)(void*);
ApplyFilter applyFilter = nullptr;
void ResizeWindow(rex::ui::Window* target, unsigned sizeIndex) {
  if (!target->IsFullscreen()) {
    if (auto* sdl = dynamic_cast<rex::ui::WindowSDL*>(target)) {
      // The game frame's aspect (16:9, or the Aspect Ratio's wider or narrower one: ultrawide.cpp).
      constexpr unsigned heights[] = {720,1080,1440,2160};
      const unsigned height = heights[std::min(sizeIndex,3u)];
      sdl->SetLogicalSize(outrun::ultrawide::WindowWidth(height), height);
    }
  }
}
// outrun_frame_rate as a number (60 if the renderer that defines it isn't built in).
int FrameRateSetting() {
  const auto v = rex::cvar::GetFlagByName("outrun_frame_rate");
  return v.empty() ? 60 : std::atoi(v.c_str());
}
void Preview(size_t index, uint32_t value) {
  // Live: texture filtering, anti-aliasing (the renderer remakes its scene
  // targets) and the picture settings (read by the output pass each frame).
  // Textures card: the renderer reads its settings each frame (native_gpu.cpp packs::update).
  if (index == kAiTexturesRow) {
    rex::cvar::SetFlagByName("outrun_ai_textures", std::to_string(std::min(value, 2u)*2));
    return;
  } else if (index == kTexturePackRow) {
    const auto& packs = TexturePacks();
    rex::cvar::SetFlagByName("outrun_custom_textures", value ? "true" : "false");
    rex::cvar::SetFlagByName("outrun_texture_pack", value >= 2 && value-2 < packs.size() ? packs[value-2] : "");
    return;
  } else if (IsOpenRow(index)) {
    OpenTexturesFolder(index, value);
    return;
  } else if (index == kDumpRow) {
    rex::cvar::SetFlagByName("outrun_dump_textures", value ? "true" : "false");
    return;
  } else if (index == kDumpFormatRow) {
    rex::cvar::SetFlagByName("outrun_texture_dump_format", value ? "1" : "0");
    return;
  } else if (index == 21) {  // Bloom: read by the renderer at each draw (native_gpu.cpp bloom_skip)
    rex::cvar::SetFlagByName("outrun_bloom", value ? "true" : "false");
    return;
  } else if (index == 22) {  // Car Shadows: read at each draw and shadow map (vehicle_detail.cpp, native_gpu.cpp)
    rex::cvar::SetFlagByName("outrun_car_shadows", std::to_string(std::min(value, 2u)));
    return;
  } else if (index >= 23 && index < kAiTexturesRow) {
    return;  // (rows not used here)
  }
  if (index == 8) {
    rex::cvar::SetFlagByName("gpu_native_texture_filtering", std::to_string(value));
    return;
  } else if (index == 9) {
    constexpr unsigned samples[] = {1, 2, 4, 8};
    rex::cvar::SetFlagByName("gpu_native_msaa", std::to_string(samples[std::min(value, 3u)]));
    return;
  } else if (index == 18) {  // Smooth Foliage: read by the renderer at each draw
    rex::cvar::SetFlagByName("gpu_native_smooth_foliage", value ? "true" : "false");
    return;
  } else if (index == 19) {  // Smooth Picture: read by the renderer each frame
    rex::cvar::SetFlagByName("gpu_native_post_aa", std::to_string(std::min(value, 2u)));
    return;
  } else if (index == 14) {  // Frame Rate: the renderer picks it up next frame
    rex::cvar::SetFlagByName("outrun_frame_rate", std::to_string(kFrameRates[std::min(value, kFrameRateRows-1)]));
    return;
  } else if (index == 13) {  // HUD: the renderer makes the HUD's textures again
    rex::cvar::SetFlagByName("outrun_hud", std::to_string(std::min(value, 3u)));
    return;
  } else if (index == 15) {  // HUD Position: read by the HUD each frame (ultrawide.cpp)
    rex::cvar::SetFlagByName("outrun_hud_position", std::to_string(std::min(value, 1u)));
    return;
  } else if (index == 16) {  // Reflections: read by the renderer at each reflection pass
    rex::cvar::SetFlagByName("outrun_reflections", std::to_string(std::min(value, 2u)));
    return;
  } else if (index == 20) {  // Vehicle Detail: read each frame (vehicle_detail.cpp)
    rex::cvar::SetFlagByName("outrun_vehicle_detail", std::to_string(std::min(value, 2u)));
    return;
  } else if (index == 17) {  // V-Sync: the SDK's vsync cvar
    // Direct3D 12 reads it at each present (tearing when off); Vulkan picks its present mode when it makes
    // the swap chain, so the presenter makes it again, as after a window resize. The game's clock stays at
    // the video mode's rate either way (fixed_guest_vblank, set at boot).
    const bool on = value != 0;
    if ((rex::cvar::GetFlagByName("vsync") == "true") == on) return;
    rex::cvar::SetFlagByName("vsync", on ? "true" : "false");
    REXLOG_INFO("PC menu: V-Sync {}", on ? "on" : "off");
    if (rex::cvar::GetFlagByName("gpu") == "vulkan" && runtime && window) {
      auto* graphics = runtime->graphics_system();
      window->app_context().CallInUIThread([graphics] {
        if (auto* presenter = graphics ? graphics->presenter() : nullptr) presenter->OnSurfaceResizeFromUIThread();
      });
    }
    return;
  } else if (index >= 10 && index <= 12) {
    const auto* const* choices = index == 10 ? kSaturation : index == 11 ? kContrast : kBlackLevel;
    rex::cvar::SetFlagByName(index == 10 ? "color_saturation" : index == 11 ? "color_contrast" : "color_black_level",
                             choices[std::min(value, 2u)]);
    return;
  }
  if (index >= 5) {
    // Native display initialization chooses its render mode, renderer and
    // graphics API once at boot (pc-settings.toml loads before it).
    // The session alone stages this value; Cancel and live controls stay safe.
    return;
  } else if (index == 0) {
    rex::cvar::SetFlagByName("fullscreen", value ? "true" : "false");
    auto* target = window;
    const auto scale = unsigned(REXCVAR_GET(outrun_window_resolution));
    target->app_context().CallInUIThread([target, value, scale] {
      target->SetFullscreen(value != 0);
      ResizeWindow(target, scale);
    });
  } else if (index == 1) {
    // Render Scale (restart): the native renderer sizes its targets at start;
    // the saved value takes effect at the next launch.

  } else if (index == 3) {
    rex::cvar::SetFlagByName("outrun_window_resolution", std::to_string(value));
    auto* target = window;
    target->app_context().CallInUIThread([target,value] { ResizeWindow(target,value); });
  } else if (index == 4) {
    rex::cvar::SetFlagByName("outrun_present_filter", std::to_string(value));
    auto* target=window;
    auto* graphics=runtime->graphics_system();
    target->app_context().CallInUIThread([graphics] {
      if (applyFilter && graphics && !applyFilter(graphics->presenter())) REXLOG_ERROR("Image filter could not be applied");
    });
  } else if (index == 2) {
    rex::cvar::SetFlagByName("show_fps", value ? "true" : "false");
  }
}
}
// The committed PC settings, for the player log's startup header.
std::array<unsigned, 30> CurrentSettings() {
  std::lock_guard lock(mutex);
  std::array<unsigned, 30> v{};
  for (size_t i = 0; i < v.size(); ++i) v[i] = session.Read(i);
  return v;
}
bool PrototypeActive() { return runtime != nullptr; }
bool SavePromptSettings(unsigned prompts, unsigned icons, std::string& error) {
  std::lock_guard lock(mutex);
  if (!installed || settingsPath.empty()) {
    error = "the PC settings are off";
    return false;
  }
  const PromptValues values{(std::min)(prompts, 2u), (std::min)(icons, 5u)};
  SettingsValues current{};
  for (size_t i = 0; i < current.size(); ++i) current[i] = session.Read(i);
  const PromptValues before = promptsCommitted;
  SetPromptValues(values);
  try {
    SaveSettings(settingsPath, current, session.ApiChosen());
  } catch (const std::exception& e) {
    SetPromptValues(before);
    error = e.what();
    return false;
  }
  promptsCommitted = promptsCandidate = values;
  REXLOG_INFO("PC settings: Button Prompts {}, Controller Icons {} (Button Mapping)", values.prompts, values.icons);
  return true;
}
void LoadPrototypeSettings(const std::filesystem::path& configPath) {
  frontendUserData=outrun::userdata_location::Resolve(configPath.parent_path());
  if (!REXCVAR_GET(pc_settings_prototype)) return;
  settingsPath = configPath.parent_path()/"pc-settings.toml";
  // The Texture pack row's folders (textures\replacement beside the game, as native_gpu.cpp's textures root).
  texturesRoot = configPath.parent_path()/"textures";
  {
    std::vector<std::string> packs;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(texturesRoot/"replacement", ec);
         !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
      if (!it->is_directory(ec)) continue;
      const auto name = it->path().filename().u8string();
      packs.emplace_back(reinterpret_cast<const char*>(name.data()), name.size());
    }
    std::sort(packs.begin(), packs.end());
    SetTexturePacks(std::move(packs));
  }
  try {
    const std::string configuredApi = rex::cvar::GetFlagByName("gpu");  // outrun.toml
    LoadReport report;
    if (const auto saved = LoadSettings(settingsPath, report)) {
      if (report.warnings.empty()) {
        rex::cvar::LoadConfig(settingsPath);
      } else {
        // One bad line no longer costs every setting: the lines taken set their cvars here (the SDK's TOML reader
        // refuses the whole file for one bad line); the rest keep their defaults.
        for (const auto& warning : report.warnings) REXLOG_WARN("PC settings: {}", warning);
        unsigned set = 0;
        for (const auto& [key, value] : report.taken) {
          // (TOML strings, as the load checked them: plain characters between two quotes)
          const bool quoted = value.size() >= 2 && value.front() == '"' && value.back() == '"';
          if (rex::cvar::SetFlagByName(key, quoted ? value.substr(1, value.size()-2) : value)) ++set;
        }
        REXLOG_WARN("PC settings: {} lines of {} loaded ({} settings set), {} left out (the next Accept rewrites "
                    "them; lines with keys this version doesn't know are kept)", report.taken.size(),
                    settingsPath.filename().string(), set, report.warnings.size());
      }
      // 0.9.0 and older wrote gpu on every Accept, so a "d3d12" there is
      // usually the old default rather than a pick: keep outrun.toml's value
      // (normally "auto": Vulkan under Wine/Proton, graphics_api.h). "vulkan"
      // was never a default, so it stays.
      if (SavedGraphicsApi(settingsPath) == SavedApi::Legacy && rex::cvar::GetFlagByName("gpu") == "d3d12") {
        rex::cvar::SetFlagByName("gpu", configuredApi);
        REXLOG_INFO("PC settings: Graphics API from an older settings file treated as not picked (gpu = {})",
                    configuredApi);
      }
      // Aspect Ratio from outrun_aspect, or from the older outrun_aspect_ratio (LoadSettings).
      rex::cvar::SetFlagByName("outrun_aspect", std::to_string((*saved)[5]));
      // Older files tied window size to render scale; preserve that size.
      rex::cvar::SetFlagByName("outrun_window_resolution",std::to_string((*saved)[3]));
      // Files from before Frame Rate hold Frame Smoothing (outrun_frame_smoothing, converted by
      // LoadSettings): Frame Rate from it.
      if (SavedHasKey(settingsPath, "outrun_frame_smoothing") && FrameRateRow(FrameRateSetting()) != (*saved)[14]) {
        rex::cvar::SetFlagByName("outrun_frame_rate", std::to_string(kFrameRates[(*saved)[14]]));
        const int rate = kFrameRates[(*saved)[14]];
        REXLOG_INFO("PC settings: Frame Smoothing from an older settings file is now Frame Rate {}",
                    rate == 0 ? std::string("Unlimited")
                              : rate == 1 ? std::string("Display Refresh Rate") : std::to_string(rate));
      }
    }
  } catch (const std::exception& error) {
    REXLOG_ERROR("PC settings were not loaded: {}", error.what());
  }
  // Game language (pc-settings.toml user_language, from the Setup screen; the game reads it at boot).
  {
    const auto language = rex::cvar::GetFlagByName("user_language");
    const char* name = language == "1" ? "English" : language == "3" ? "German" : language == "4" ? "French"
                     : language == "5" ? "Spanish" : language == "6" ? "Italian" : "English (no text for this id)";
    REXLOG_INFO("Game language: {} (user_language = {})", name, language);
  }
  const bool fourByThree=rex::cvar::GetFlagByName("outrun_aspect")=="1";
  outrun::pointer::fourByThree=fourByThree;
  rex::cvar::SetFlagByName("video_mode_width",fourByThree?"1024":"1280");
  rex::cvar::SetFlagByName("video_mode_height",fourByThree?"768":"720");
  // Ignore the removed option even when upgrading with an older overlay DLL.
  rex::cvar::SetFlagByName("presentation_vsync", "false");
  // V-Sync (Graphics; the SDK's vsync cvar) changes only how pictures reach the screen: the guest's vblank,
  // the game's clock, stays at the video mode's rate when it is off. (The SDK's vblank worker would tick every
  // millisecond with vsync off; races measured the same speed either way, so this only makes sure of it.)
  rex::cvar::SetFlagByName("fixed_guest_vblank", "true");
}
void InitializePrototype(rex::Runtime* value, rex::ui::Window* target) {
  frontendRuntime = value;
  auto title=[&](std::string_view text){
    const auto address=value->memory()->SystemHeapAlloc(uint32_t(text.size()+1));
    if(!address)throw std::runtime_error("Title prompt allocation failed");
    std::memcpy(value->memory()->virtual_membase()+address,text.data(),text.size());
    value->memory()->virtual_membase()[address+text.size()]=0;
    return address;
  };
  keyboardStartText=title("PRESS ANY KEY");
  enterStartText=title("PRESS ENTER");
  optionsStartText=title(outrun::pad_icons::PressStartText(outrun::pad_icons::kPlayStation));
  plusStartText=title(outrun::pad_icons::PressStartText(outrun::pad_icons::kNintendo));
  for(size_t i=0;i<std::size(kFrontendTexts);++i) {
    const auto text=kFrontendTexts[i].value;
    const auto address=value->memory()->SystemHeapAlloc(uint32_t(text.size()+1));
    if(!address)throw std::runtime_error("Frontend text allocation failed");
    std::memcpy(value->memory()->virtual_membase()+address,text.data(),text.size());
    value->memory()->virtual_membase()[address+text.size()]=0;
    frontendTextAddresses[i]=address;
  }
  {
    std::lock_guard lock(mutex);
    lanTextAddresses.fill(0);
    if (rex::cvar::GetFlagByName("outrun_local_sessions") == "true") {
      multiplayerRuntime = value;
      auto* memory = value->memory();
      auto* base = memory->virtual_membase();
      for (size_t i = 0; i < std::size(kLanTexts); ++i) {
        const auto text = kLanTexts[i].value;
        const auto address = memory->SystemHeapAlloc(uint32_t(text.size()+1));
        if (!address) {
          lanTextAddresses.fill(0);
          REXLOG_ERROR("LAN menu text allocation failed; retaining original labels");
          break;
        }
        std::memcpy(base+address, text.data(), text.size());
        base[address+text.size()] = 0;
        lanTextAddresses[i] = address;
      }
      if (lanTextAddresses[0]) REXLOG_INFO("LAN menu labels enabled: LAN Match / Host LAN Match");
    }
  }
  if (!REXCVAR_GET(pc_settings_prototype)) return;
  std::lock_guard lock(mutex);
  if (!rex::cvar::GetFlagInfo("outrun_live_resolution")) {
    REXLOG_ERROR("PC menu prototype needs the project-local renderer DLLs; leaving original menu intact");
    return;
  }
  applyFilter = reinterpret_cast<ApplyFilter>(GetProcAddress(GetModuleHandleW(L"rexruntime.dll"), "outrun_apply_present_filter"));
  if (!applyFilter) { REXLOG_ERROR("Image filters require the matching spatial renderer; retaining original Settings"); return; }
  runtime = value; window = target;
  classicRenderer = rex::cvar::GetFlagByName("gpu_native") == "false";
  SettingsValues initial{};
  initial[0] = rex::cvar::GetFlagByName("fullscreen") == "true";
  const auto scale = rex::cvar::GetFlagByName("resolution_scale");
  initial[1] = scale == "2" ? 1 : scale == "3" ? 2 : 0;
  for (unsigned i = 0; i < std::size(kRenderPercents); ++i)
    if (rex::cvar::GetFlagByName("outrun_render_percent") == std::to_string(kRenderPercents[i])) initial[1] = 3 + i;
  initial[2] = rex::cvar::GetFlagByName("show_fps") == "true";
  initial[3] = unsigned(REXCVAR_GET(outrun_window_resolution));
  initial[4] = unsigned(std::clamp(std::stoi(rex::cvar::GetFlagByName("outrun_present_filter")),0,2));
  initial[5] = unsigned(std::clamp(std::atoi(rex::cvar::GetFlagByName("outrun_aspect").c_str()), 0, 5));
  initial[6] = rex::cvar::GetFlagByName("gpu_native") == "false" ? 1 : 0;
  initial[7] = rex::cvar::GetFlagByName("gpu") == "vulkan" ? 1 : 0;
  initial[8] = unsigned(std::clamp(std::atoi(rex::cvar::GetFlagByName("gpu_native_texture_filtering").c_str()), 0, 4));
  {
    const int samples = std::atoi(rex::cvar::GetFlagByName("gpu_native_msaa").c_str());
    initial[9] = samples >= 8 ? 3 : samples >= 4 ? 2 : samples >= 2 ? 1 : 0;
  }
  auto colour = [](const char* name, double fallback) {
    const auto v = rex::cvar::GetFlagByName(name);
    return v.empty() ? fallback : std::atof(v.c_str());
  };
  initial[10] = NearestChoice(kSaturation, colour("color_saturation", 1.0));
  initial[11] = NearestChoice(kContrast, colour("color_contrast", 1.0));
  initial[12] = NearestChoice(kBlackLevel, colour("color_black_level", 0.0));
  initial[13] = unsigned(std::clamp(std::atoi(rex::cvar::GetFlagByName("outrun_hud").c_str()), 0, 3));
  initial[14] = FrameRateRow(FrameRateSetting());
  initial[15] = unsigned(std::clamp(std::atoi(rex::cvar::GetFlagByName("outrun_hud_position").c_str()), 0, 1));
  initial[16] = unsigned(std::clamp(std::atoi(rex::cvar::GetFlagByName("outrun_reflections").c_str()), 0, 2));
  initial[17] = rex::cvar::GetFlagByName("vsync") != "false";
  initial[18] = rex::cvar::GetFlagByName("gpu_native_smooth_foliage") == "true";
  initial[19] = unsigned(std::clamp(std::atoi(rex::cvar::GetFlagByName("gpu_native_post_aa").c_str()), 0, 2));
  initial[20] = unsigned(std::clamp(std::atoi(rex::cvar::GetFlagByName("outrun_vehicle_detail").c_str()), 0, 2));
  initial[21] = rex::cvar::GetFlagByName("outrun_bloom") != "false";
  initial[22] = unsigned(std::clamp(std::atoi(rex::cvar::GetFlagByName("outrun_car_shadows").c_str()), 0, 2));
  {  // Textures card (the cvars as pc-settings.toml or outrun.toml set them)
    const int ai = std::atoi(rex::cvar::GetFlagByName("outrun_ai_textures").c_str());
    initial[kAiTexturesRow] = ai >= 4 ? 2 : ai >= 2 ? 1 : 0;
    const auto& packs = TexturePacks();
    const auto pack = rex::cvar::GetFlagByName("outrun_texture_pack");
    const auto at = std::find(packs.begin(), packs.end(), pack);
    initial[kTexturePackRow] = rex::cvar::GetFlagByName("outrun_custom_textures") != "true" ? 0
                               : pack.empty() || at == packs.end() ? 1 : unsigned(2+(at-packs.begin()));
    initial[kDumpRow] = rex::cvar::GetFlagByName("outrun_dump_textures") == "true";
    initial[kDumpFormatRow] = rex::cvar::GetFlagByName("outrun_texture_dump_format") == "1";
  }
  // The gpu line is saved only once the player picks the API (graphics_api.h).
  session = SettingsSession(initial, outrun::graphics_api::g_choice.chosen);
  promptsCommitted = promptsCandidate = {outrun::pad_icons::ButtonPrompts(), outrun::pad_icons::ControllerIcons()};
  SetPromptValues(promptsCommitted);
  rex::cvar::SetFlagByName("outrun_live_resolution", "true");
  Preview(3, initial[3]);
  Preview(4, initial[4]);
  // Test scripts: "menu=<row>=<value>" previews a row as the cards do (test_script.h).
  outrun::test_script::menuHandler = [](size_t row, uint32_t value) {
    std::lock_guard lock(mutex);
    REXLOG_INFO("Test script: menu row {} = {}", row, value);
    Preview(row, value);
  };
  auto* base = runtime->memory()->virtual_membase();
  for (size_t i = 0; i < std::size(kTexts); ++i) {
    std::string text(kTexts[i].value);
    // (Classic: the 25/50/75 % positions of Render Scale act as 1x, and say so.)
    if (classicRenderer && (kTexts[i].id == 0xFE504360 || kTexts[i].id == 0xFE504361 || kTexts[i].id == 0xFE504362))
      text = "1x";
    // (Classic draws 16:9 or 4:3 only: the wider Aspect Ratio choices say what it draws.)
    if (classicRenderer && (kTexts[i].id == kAspect1610 || kTexts[i].id == kAspect219 || kTexts[i].id == kAspect329))
      text = "16:9";
    if (kTexts[i].id == kUpdateDescription) text += "\nThis copy: version " OUTRUN_VERSION_TEXT;
    // Window Resolution rows: the window has the game frame's aspect (ultrawide.cpp).
    if (kTexts[i].id >= kWindowSizeTexts && kTexts[i].id < kWindowSizeTexts + 4 && outrun::ultrawide::FrameWidth()) {
      constexpr unsigned heights[] = {720, 1080, 1440, 2160};
      const unsigned height = heights[kTexts[i].id - kWindowSizeTexts];
      text = std::to_string(outrun::ultrawide::WindowWidth(height)) + " x " + std::to_string(height);
    }
    const auto address = runtime->memory()->SystemHeapAlloc(uint32_t(text.size()+1));
    if (!address) { runtime = nullptr; REXLOG_ERROR("PC menu text allocation failed"); return; }
    std::memcpy(base+address, text.data(), text.size());
    base[address+text.size()] = 0;
    textAddresses[i] = address;
  }
  packTextAddresses.fill(0);
  for (size_t i = 0; i < TexturePacks().size() && i < kMaxPacks; ++i) {
    const auto& text = TexturePacks()[i];
    const auto address = runtime->memory()->SystemHeapAlloc(uint32_t(text.size()+1));
    if (!address) break;
    std::memcpy(base+address, text.data(), text.size());
    base[address+text.size()] = 0;
    packTextAddresses[i] = address;
  }
  REXLOG_INFO("PC menu prototype enabled with atomic saves and experimental live renderer controls");
}
void ShutdownPrototype() {
  std::lock_guard lock(mutex);
  runtime = nullptr; window = nullptr; installed = false;
  frontendRuntime = nullptr; autoloadInstalled = false;
  keyboardStartText=0;enterStartText=optionsStartText=plusStartText=0;
  leaderboardInstalled = false; frontendTextAddresses.fill(0);
  packTextAddresses.fill(0);
  pauseInstalled = false;
  mainMenuInstalled = false;
  multiplayerRuntime = nullptr; multiplayerInstalled = false;
  lobbyInstalled = false;
  lanTextAddresses.fill(0);
  // System heap allocations live for the runtime, since native text widgets and
  // script registry entries retain guest pointers until the runtime is destroyed.
}
}

REX_HOOK_RAW(sub_821DC338) {
  using namespace outrun::pc_menu;
  {
    std::lock_guard lock(mutex);
    const auto package = ctx.r3.u32;
    if (frontendRuntime && (!autoloadInstalled || !leaderboardInstalled || !pauseInstalled || !mainMenuInstalled) && std::memcmp(base+package,"smospkg2",8)==0 &&
        REX_LOAD_U32(package+8)==0x20 && REX_LOAD_U32(package+12)==27) {
      for(uint32_t i=0;i<27;++i) {
        const auto row=package+0x28+i*32;
        const auto hash=REX_LOAD_U32(row+16);
        const bool leaderboard=hash==outrun::frontend::kLeaderboardHash;
        const bool pause=hash==outrun::frontend::kPauseHash;
        const bool mainMenu=hash==outrun::frontend::kMainMenuHash;
        if(mainMenu?mainMenuInstalled:pause?pauseInstalled:leaderboard?leaderboardInstalled:(hash!=outrun::frontend::kAutoloadHash || autoloadInstalled))continue;
        const auto expectedSize=mainMenu ? outrun::frontend::kMainMenuSize : pause ? outrun::frontend::kPauseSize : leaderboard ? outrun::frontend::kLeaderboardSize : outrun::frontend::kAutoloadSize;
        const auto scriptAddress=row+28+REX_LOAD_U32(row+28);
        try {
          if(REX_LOAD_U32(scriptAddress+8)!=expectedSize)
            throw std::runtime_error("Unrecognized frontend script size");
          const auto script=mainMenu ? outrun::frontend::BuildMainMenuScript({base+scriptAddress,expectedSize}) : pause ? outrun::frontend::BuildPauseScript({base+scriptAddress,expectedSize}) : leaderboard ? outrun::frontend::BuildLeaderboardScript({base+scriptAddress,expectedSize}) :
              outrun::frontend::BuildAutoloadScript({base+scriptAddress,expectedSize},
                  outrun::frontend::CanCreateFirstGameData(frontendUserData));
          const auto replacement=frontendRuntime->memory()->SystemHeapAlloc(uint32_t(script.size()));
          if(!replacement)throw std::runtime_error("Autoload script allocation failed");
          std::memcpy(base+replacement,script.data(),script.size());
          REX_STORE_U32(row+28,replacement-(row+28));
          if(mainMenu) {
            mainMenuInstalled=true;
            REXLOG_INFO("Main menu: removed Achievements from trial/full tab, heading and description arrays");
          } else if(pause) {
            pauseInstalled=true;
            REXLOG_INFO("Pause menu: removed Achievements; remaining action mappings preserved");
          } else if(leaderboard) {
            leaderboardInstalled=true;
            REXLOG_INFO("Frontend: Local Scores default, My Scores filter, no Xbox LIVE Friends filter");
          } else {
            autoloadInstalled=true;
            REXLOG_INFO("Frontend: quiet autosave notice; first-data creation {}, existing save recovery retained",
                outrun::frontend::CanCreateFirstGameData(frontendUserData) ? "automatic" : "original recovery choices");
          }
        } catch(const std::exception& e){REXLOG_ERROR("Frontend patch skipped: {}",e.what());}
      }
    }
    if (multiplayerRuntime && (!multiplayerInstalled || !lobbyInstalled) && lanTextAddresses[0] &&
        std::memcmp(base+package, "smospkg2", 8)==0 &&
        REX_LOAD_U32(package+8)==0x20 && REX_LOAD_U32(package+12)==27) {
      for(uint32_t i=0;i<27;++i) {
        const auto row=package+0x28+i*32;
        const auto hash=REX_LOAD_U32(row+16);
        const bool lobby=hash==outrun::multiplayer::kLobbyHash;
        if(lobby ? lobbyInstalled : (hash!=outrun::multiplayer::kScriptHash || multiplayerInstalled))continue;
        const auto expectedSize=lobby ? outrun::multiplayer::kLobbySize : outrun::multiplayer::kScriptSize;
        const auto oldScript=row+28+REX_LOAD_U32(row+28);
        try {
          if(REX_LOAD_U32(oldScript+8)!=expectedSize)
            throw std::runtime_error("Unrecognized multiplayer script size");
          const auto script=lobby ? outrun::multiplayer::BuildLobbyScript({base+oldScript,expectedSize}) :
              outrun::multiplayer::BuildMenuScript({base+oldScript,expectedSize});
          const auto replacement=multiplayerRuntime->memory()->SystemHeapAlloc(uint32_t(script.size()));
          if(!replacement)throw std::runtime_error("Multiplayer menu allocation failed");
          std::memcpy(base+replacement,script.data(),script.size());
          REX_STORE_U32(row+28,replacement-(row+28));
          if(lobby) {
            lobbyInstalled=true;
            REXLOG_INFO("LAN lobby: removed Gamer Card footer and X action at guest {:08X}",replacement);
          } else {
            multiplayerInstalled=true;
            REXLOG_INFO("Multiplayer Options: installed third native tab at guest {:08X}",replacement);
          }
        } catch(const std::exception& e){REXLOG_ERROR("Multiplayer Options patch skipped: {}",e.what());}
      }
    }
    if (runtime && !installed && std::memcmp(base+package, "smospkg2", 8) == 0 &&
        REX_LOAD_U32(package+8) == 0x20 && REX_LOAD_U32(package+12) == 27) {
      const auto table = package+0x28;
      for (uint32_t i = 0; i < 27; ++i) {
        const auto row = table+i*32;
        if (REX_LOAD_U32(row+16) != kOptionsHash) continue;
        const auto oldScript = row+28+REX_LOAD_U32(row+28);
        if (REX_LOAD_U32(oldScript+8) != kOriginalSize) break;
        try {
          const auto patched = BuildOptionsScript({base+oldScript, kOriginalSize}, unsigned(TexturePacks().size()));
          const auto& script = patched.bytes;
          const auto replacement = runtime->memory()->SystemHeapAlloc(uint32_t(script.size()));
          if (!replacement) throw std::runtime_error("PC Options allocation failed");
          std::memcpy(base+replacement, script.data(), script.size());
          outrun::pointer::optionsEditorStart = patched.editorStart;
          outrun::pointer::optionsSpinnerPc = patched.spinnerPc;
          // Only the loaded package's relative pointer changes. The disk asset
          // and original script bytes are preserved. Original loader relocates
          // the clone's constant pool and registers it normally.
          REX_STORE_U32(row+28, replacement-(row+28));
          installed = true;
          REXLOG_INFO("PC menu: Help & Options with the PC cards (Display, Graphics, Textures ({} pack folders), "
                      "Button Mapping, Check for Updates, Setup) at guest {:08X}", TexturePacks().size(), replacement);
        } catch (const std::exception& error) {
          REXLOG_ERROR("PC menu patch skipped: {}", error.what());
        }
        break;
      }
    }
  }
  const auto package=ctx.r3.u32;
  if(std::memcmp(base+package,"smospkg2",8)==0 && REX_LOAD_U32(package+12)==27) {
    for(uint32_t i=0;i<27;++i){const auto row=package+0x28+i*32;outrun::pointer::RegisterScript(row+28+REX_LOAD_U32(row+28),REX_LOAD_U32(row+16));}
  }
  __imp__sub_821DC338(ctx, base);
}

REX_HOOK_RAW(sub_8226E8D0) {
  using namespace outrun::pc_menu;
  {
    std::lock_guard lock(mutex);
    if(ctx.r4.u32==0xE9F4569D && keyboardStartText) {
      // PRESS START: PRESS ANY KEY for keyboard prompts (any key starts only without a controller, else
      // Enter, which is START), the controller's own START for PlayStation and Nintendo icons (pad_icons.h).
      namespace pad=outrun::pad_icons;
      const bool connected=outrun::pointer::controllerConnected.load() || pad::ControllerPresent();
      const int style=pad::PadStyle();
      const uint32_t text=!connected || pad::PromptsForKeyboard() ? (connected ? enterStartText : keyboardStartText)
                          : style==pad::kPlayStation ? optionsStartText : style==pad::kNintendo ? plusStartText : 0;
      if(text){ctx.r3.u64=text;return;}
    }
    for(size_t i=0;i<std::size(kFrontendTexts);++i) {
      if(frontendTextAddresses[i] && ctx.r4.u32==kFrontendTexts[i].id) {
        ctx.r3.u64=frontendTextAddresses[i]; return;
      }
    }
    for (size_t i = 0; i < std::size(kLanTexts); ++i) {
      if (lanTextAddresses[i] && ctx.r4.u32 == kLanTexts[i].id) {
        ctx.r3.u64 = lanTextAddresses[i];
        return;
      }
    }
    if (installed) {
      for (size_t i = 0; i < std::size(kTexts); ++i) {
        if (ctx.r4.u32 == kTexts[i].id) { ctx.r3.u64 = textAddresses[i]; return; }
      }
      if (ctx.r4.u32 >= kPackNameText && ctx.r4.u32 < kPackNameText+kMaxPacks &&
          packTextAddresses[ctx.r4.u32-kPackNameText]) {
        ctx.r3.u64 = packTextAddresses[ctx.r4.u32-kPackNameText];
        return;
      }
    }
  }
  __imp__sub_8226E8D0(ctx, base);
}

REX_HOOK_RAW(sub_82192DA0) {
  using namespace outrun::pc_menu;
  {
    std::lock_guard lock(mutex);
    const auto call = ctx.r4.u32;
    if (installed && REX_LOAD_U32(call+16) == 1) {
      const auto id = REX_LOAD_U32(REX_LOAD_U32(call+12));
      if (id == kButtonPromptsSetting || id == kControllerIconsSetting) {  // (no popup has these rows now: Button Mapping)
        REX_STORE_U32(call+20, id == kButtonPromptsSetting ? promptsCommitted.prompts : promptsCommitted.icons);
        REX_STORE_U32(call+24, 2); // VM integer type.
        return;
      }
      if (id >= kFirstSetting && id < kFirstSetting+SettingsValues{}.size()) {
        const auto index = id-kFirstSetting;
        auto stored = session.Read(index);
        if (index == 1 && classicRenderer && BelowOneX(stored)) stored = 0;  // (Classic: shown as 1x)
        const auto value = index == 1 ? RenderScaleChoice(stored) : stored;
        if (IsOpenRow(index)) lastOpen[index == kOpenDumpsRow] = value;
        REX_STORE_U32(call+20, value);
        REX_STORE_U32(call+24, 2); // VM integer type.
        REXLOG_DEBUG("PC menu: read {} = {}", id, value);
        return;
      }
    }
  }
  __imp__sub_82192DA0(ctx, base);
}

REX_HOOK_RAW(sub_82193418) {
  using namespace outrun::pc_menu;
  {
    std::lock_guard lock(mutex);
    const auto call = ctx.r4.u32;
    if (installed && REX_LOAD_U32(call+16) == 3) {
      const auto args = REX_LOAD_U32(call+12);
      const auto id = REX_LOAD_U32(args);
      if (id == kUpdateSetting) {  // the Check for Updates card
        outrun::update_prompt::Show();
        return;
      }
      if (id == kSetupSetting) {  // the Setup card
        outrun::update_prompt::ShowSetup();
        return;
      }
      if (id == kBindingsSetting) {  // the Button Mapping card
        outrun::bindings_prompt::Show();
        return;
      }
      if (id == kButtonPromptsSetting || id == kControllerIconsSetting) {  // Settings rows: live (pad_icons.h)
        const bool prompts = id == kButtonPromptsSetting;
        const auto value = std::min(REX_LOAD_U32(args+4), prompts ? 2u : 5u);
        const auto commit = REX_LOAD_U32(args+8) != 0;
        if (prompts) outrun::pad_icons::SetButtonPrompts(value);
        else outrun::pad_icons::SetControllerIcons(value);
        if (commit) (prompts ? promptsCandidate.prompts : promptsCandidate.icons) = value;
        REXLOG_INFO("PC menu: {} {} = {}", commit ? "stage" : "preview", prompts ? "Button Prompts" : "Controller Icons", value);
        return;
      }
      if (id >= kFirstSetting && id < kFirstSetting+SettingsValues{}.size()) {
        const auto index = id-kFirstSetting;
        // (18-21: Smooth Foliage, Smooth Picture, Vehicle Detail, Bloom; 22: Car Shadows; 23: kept free, 0; 24-29: the Textures card)
        const uint32_t limits[] = {1, kRenderScaleValues-1, 1, 3, 2, 5, 1, 1, 4, 3, 2, 2, 2, 3, kFrameRateRows-1, 1, 2, 1,
                                   1, 2, 2, 1, 2, 0,
                                   2, uint32_t(1+TexturePacks().size()), 1, 1, 1, 1};
        static_assert(std::size(limits) == std::tuple_size_v<SettingsValues>, "each row needs its highest value here");
        auto value = std::min(REX_LOAD_U32(args+4), limits[index]);
        if (index == 1) value = RenderScaleChoice(value);
        const auto commit = REX_LOAD_U32(args+8) != 0;
        if (index == 1 && classicRenderer && (value == 0 || BelowOneX(value))) {
          // Classic: any 1x position. A saved 1x or below-1x value stays as it is (both draw 1x here).
          const auto saved = session.Read(index);
          if (saved == 0 || BelowOneX(saved)) {
            if (commit) session.Stage(index, saved);
            REXLOG_DEBUG("PC menu: {} {} = 1x (Classic renderer; saved value {} kept)", commit ? "stage" : "preview", id, saved);
            return;
          }
          value = 0;
        }
        const bool open = IsOpenRow(index);  // Open rows: open their folder on a change, never saved
        if (!(open && commit)) Preview(index, value);
        if (commit && !open) session.Stage(index, value);
        REXLOG_DEBUG("PC menu: {} {} = {}", commit ? "stage" : "preview", id, value);
        return;
      }
    }
  }
  __imp__sub_82193418(ctx, base);
}

REX_HOOK_RAW(sub_8223B648) {
  using namespace outrun::pc_menu;
  {
    std::lock_guard lock(mutex);
    if (installed) {
      std::string error;
      // Render Scale, Aspect Ratio and Graphics API apply at the next launch.
      const bool restart = session.Changed(1) || session.Changed(5) || session.Changed(7);
      SettingsValues before{};
      for (size_t i = 0; i < before.size(); ++i) before[i] = session.Read(i);
      // Button Prompts and Controller Icons (Settings rows) go in the same file: written by the session's
      // save, or on their own when nothing else changed.
      const bool promptsChanged = promptsCandidate.prompts != promptsCommitted.prompts ||
                                  promptsCandidate.icons != promptsCommitted.icons;
      SetPromptValues(promptsCandidate);
      bool saved = session.Accept(settingsPath, error);
      if (saved && promptsChanged) {
        bool sessionChanged = false;
        for (size_t i = 0; i < before.size(); ++i) sessionChanged = sessionChanged || session.Read(i) != before[i];
        try {
          if (!sessionChanged) SaveSettings(settingsPath, before, session.ApiChosen());
          REXLOG_INFO("PC settings: Button Prompts {}, Controller Icons {}", promptsCandidate.prompts, promptsCandidate.icons);
        } catch (const std::exception& e) { error = e.what(); saved = false; }
      }
      if (saved) promptsCommitted = promptsCandidate;
      else {
        promptsCandidate = promptsCommitted;
        SetPromptValues(promptsCommitted);
        outrun::pad_icons::SetButtonPrompts(promptsCommitted.prompts);
        outrun::pad_icons::SetControllerIcons(promptsCommitted.icons);
      }
      if (!saved) {
        for (size_t i = 0; i < SettingsValues{}.size(); ++i)
          if (!IsOpenRow(i)) Preview(i, session.Read(i));
        REXLOG_ERROR("PC settings save failed; restored previous values: {}", error);
        window->app_context().CallInUIThread([] {
          rex::ShowSimpleMessageBox(rex::SimpleMessageBoxType::Error,
              "PC settings could not be saved. Previous PC settings have been restored.");
        });
      } else {
        SettingsValues after{};
        for (size_t i = 0; i < after.size(); ++i) after[i] = session.Read(i);
        outrun::player_log::OnSettingsAccepted(before, after);
        if (restart) outrun::restart_prompt::Show();
      }
    }
  }
  __imp__sub_8223B648(ctx, base);
}
