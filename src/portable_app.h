#pragma once
#include <rex/rex_app.h>
#include <rex/input/input_system.h>
#include <rex/input/sdl/sdl_input_driver.h>
#include "keyboard_input.h"
#include "controller_presence.h"
#include "pc_menu.h"
#include "ultrawide.h"
#include "multiplayer_options.h"
#include "menu_affordances.h"
#include "build_label.h"
#include "keyboard_prompt.h"
#include "restart_prompt.h"
#include "texture_dump_panel.h"
#include "update_prompt.h"
#include "bindings_prompt.h"
#include "exit_game.h"
#include "ui_font.h"
#include "pad_icons.h"
#include "injected_input.h"
#include "runtime_shortcuts.h"
#include "userdata_location.h"
#include "player_log.h"
#include "extra_courses.h"
#if OUTRUN_COURSES_SCREEN
#include "courses/install.h"
#include "courses_prompt.h"
#endif
#include "graphics_api.h"
#include "gpu_preference.h"
#include "recomp_achievements.h"
#include "audio_start_latency.h"
#include "gpu_hang_watch.h"
#include "config_recovery.h"
#include "log_privacy.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include "win32_compat.h"
#if OUTRUN_HAS_NATIVE && defined(_WIN32)
namespace outrun { bool PlumeVulkanUsable(std::string* detail); }  // native_gpu.cpp
#endif
REXCVAR_DECLARE(bool,outrun_runtime_shortcuts);

class OutrunPortableApp : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;
  static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<OutrunPortableApp>(new OutrunPortableApp(ctx, "outrun", PPCImageConfig));
  }
 protected:
  void OnKeyDown(rex::ui::KeyEvent& event) override {
    outrun::DispatchRuntimeShortcut(runtimeShortcutsEnabled_,event);
  }
  bool OnWindowCloseRequested() override {
    outrun::diagnostics::SavePCM();
    outrun::player_log::OnWindowClose();
    return true;
  }
  void OnConfigureFonts(ImFontAtlas* atlas) override {
    outrun::ui_font::Load(atlas);
    outrun::pad_icons::LoadFonts(atlas);  // the prompts' Kenney icons (prompt_bar.h)
  }
  // Before the SDK logs the game, user data and cache folders: the log file without the user folder.
  void OnPostInitLogging() override {
    outrun::log_privacy::Install();
    outrun::config_recovery::Check(config_path());  // (an outrun.toml the SDK refused as a whole)
    if (!userdataUnusable_.empty())
      REXLOG_WARN("Save & user data: the folder chosen in Setup ({}) could not be used (not found or not made: a "
                  "drive not plugged in?); the saves are in the default folder this time",
                  reinterpret_cast<const char*>(userdataUnusable_.u8string().c_str()));
  }
  void OnPreLaunchModule() override {
    // The runtime creates an SDL window; explicitly apply our embedded icon
    // to both title-bar and taskbar slots rather than the SDL default icon.
#if defined(_WIN32)
    if(window()) {
      const auto handle=static_cast<HWND>(window()->GetNativeWindowHandle());
      if(handle) {
        const auto instance=GetModuleHandleW(nullptr);
        for(const auto kind:{ICON_SMALL,ICON_BIG}) {
          const int size=GetSystemMetrics(kind==ICON_SMALL?SM_CXSMICON:SM_CXICON);
          const auto icon=LoadImageW(instance,MAKEINTRESOURCEW(101),IMAGE_ICON,size,size,LR_SHARED);
          if(icon)SendMessageW(handle,WM_SETICON,kind,reinterpret_cast<LPARAM>(icon));
        }
      }
    }
#endif
    outrun::gpu_hang::WatchSdkDevice();  // (the SDK's Direct3D 12 device, if it has one; else retried)
    outrun::multiplayer::Initialize(imgui_drawer(), window());
    outrun::menu_affordances::Initialize(imgui_drawer());
    outrun::build_label::Initialize(imgui_drawer());
    outrun::keyboard_prompt::Initialize(imgui_drawer(), window());
    outrun::restart_prompt::Initialize(imgui_drawer(), window());
    outrun::texture_dump_panel::Initialize(imgui_drawer(), window());
    outrun::update_prompt::Initialize(imgui_drawer(), window());
    outrun::bindings_prompt::Initialize(imgui_drawer(), window());  // after update_prompt (test open= handler)
#if OUTRUN_COURSES_SCREEN
    outrun::courses_prompt::Initialize(imgui_drawer(), window(), config_path().parent_path());
#endif
    outrun::exit_game::Initialize(window());
    // The game frame (Aspect Ratio) before pc_menu sizes the window for it.
    outrun::ultrawide::Initialize(window());
    outrun::pc_menu::InitializePrototype(runtime(), window());
    // Which controller is held and which device was used last, for the button prompts (pad_icons.h).
    outrun::pad_icons::Start();
    // Keys and clicks another program sends, logged (issue #19, injected_input.h).
    outrun::injected_input::Start();
    outrun::player_log::Startup(runtime(), window(), imgui_drawer());
    outrun::extra::Startup(runtime());  // the extra courses' stage files (extra_courses.h)
    // RecompLauncher achievements: the list, earlier unlocks and new ones (recomp_achievements.h).
    if (runtime() && runtime()->kernel_state()) outrun::recomp_achievements::Start(achievements());
  }
  void OnShutdown() override {
    outrun::texture_dump_panel::Shutdown();  // stops a running Dump all textures (its .part file is removed next time)
    outrun::recomp_achievements::Stop();
    outrun::pad_icons::Stop();
    outrun::injected_input::Stop();
    outrun::wheel::Stop();  // its forces end with the game
    outrun::multiplayer::Shutdown();
    outrun::menu_affordances::Shutdown();
    outrun::build_label::Shutdown();
    outrun::keyboard_prompt::Shutdown();
    outrun::pc_menu::ShutdownPrototype();
    outrun::player_log::Shutdown();
    outrun::update_prompt::Shutdown();
    outrun::bindings_prompt::Shutdown();
#if OUTRUN_COURSES_SCREEN
    outrun::courses_prompt::Shutdown();
#endif
    outrun::exit_game::Shutdown();
    outrun::restart_prompt::Shutdown();  // last: may start the game again
  }
  void OnPreSetup(rex::RuntimeConfig& config) override {
    // GPU hang diagnostics (issue #12): DRED must be on before any Direct3D 12 device exists.
    outrun::gpu_hang::EnableDred();
    runtimeShortcutsEnabled_=REXCVAR_GET(outrun_runtime_shortcuts);
    // The gpu cvar lives in the GPU plugin: load it first so pc-settings and
    // the Graphics API rule below can read and set it (graphics_api.h).
    if (!outrun::graphics_api::RegisterGpuPluginCvars())
      REXLOG_WARN("rexgpu-xenos.dll could not be loaded early; Graphics API left to the plugin");
#if OUTRUN_COURSES_SCREEN
    // Extra courses added or removed in the last session are put in place, with their line of pc-settings.toml.
    for (const auto& line : outrun::courses::AtGameStart(config_path().parent_path())) REXLOG_INFO("{}", line);
#endif
    outrun::pc_menu::LoadPrototypeSettings(config_path());
    // Setup's Steering wheel option (pc-settings.toml outrun_wheel; off: nothing starts), before the
    // controller reader below is made (wheel_input.h).
    outrun::wheel::Start(config_path().parent_path());
    // Help & Options > Button Mapping: input-bindings.toml beside pc-settings.toml.
    outrun::bindings::Load(config_path().parent_path());
#if defined(_WIN32)
    // The most powerful graphics card on multi-GPU PCs (gpu_preference.h); not under Wine/Proton.
    if (!outrun::graphics_api::RunningUnderWine(nullptr)) {
      const auto t0 = std::chrono::steady_clock::now();
      const std::string picked = outrun::gpu_preference::PickMostPowerful();
      REXLOG_INFO("Graphics card: {} ({:.0f} ms)", picked,
                  std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
#endif
    outrun::multiplayer::Load(config_path());
    // XMA start latency off for installs whose outrun.toml predates the line
    // (audio_start_latency.h): the runtime's own default still holds 6 ms.
    {
      namespace oa = outrun::audio;
      std::ifstream toml(config_path(), std::ios::binary);
      const std::string text((std::istreambuf_iterator<char>(toml)), std::istreambuf_iterator<char>());
      if (!oa::TomlSetsKey(text, oa::kXmaStartLatencyKey) &&
          !rex::cvar::SetFlagByName(std::string(oa::kXmaStartLatencyKey),
                                    std::string(oa::kXmaStartLatencyDefault)))
        REXLOG_WARN("Audio: could not set {} to {}", oa::kXmaStartLatencyKey, oa::kXmaStartLatencyDefault);
    }
    config.gpu_plugin = "xenos";
    // The native Plume renderer (native_gpu.cpp) hands its frames to the SDK's
    // presenter and runs on its API. The Xenos plugin still supplies the vblank
    // and stays the fallback if Plume cannot start. "auto": Vulkan under
    // Wine/Proton or on a Steam Deck, Direct3D 12 on an Intel GPU, otherwise
    // the plugin's own rule (NVIDIA Direct3D 12, others Vulkan); a player's
    // own pick always wins (graphics_api.h). (0.9.0 tried to force Direct3D 12 here, but the cvar
    // was not registered yet, so that never took effect.)
    {
      using namespace outrun::graphics_api;
      std::string wineVersion;
      const bool wine = RunningUnderWine(&wineVersion);
      // Windows before build 19041 has no Plume Direct3D 12 (graphics_api.h); test value 1 pretends so.
      const std::string requested = rex::cvar::GetFlagByName("gpu");
      const bool native = rex::cvar::GetFlagByName("gpu_native") == "true";
      const bool deck = SteamDeckEnvironment();
      const bool testOld = rex::cvar::GetFlagByName("gpu_native_test_no_d3d12") == "1";
      const uint32_t build = testOld ? kTestOldBuild : WindowsBuild();
      bool vulkanOk = false;
      if (NeedsVulkanCheck(requested, native, wine, deck, build)) {
        std::string detail = "no native renderer in this build";
        const auto t0 = std::chrono::steady_clock::now();
#if OUTRUN_HAS_NATIVE && defined(_WIN32)
        vulkanOk = outrun::PlumeVulkanUsable(&detail);
#endif
        REXLOG_INFO("Graphics API: Windows build {}{} has no Plume Direct3D 12; Vulkan check: {} ({:.0f} ms)", build,
                    testOld ? " (test: gpu_native_test_no_d3d12 = 1)" : "", detail,
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
      }
      // The vendor of the GPU the game will use (Intel: Direct3D 12 under auto); test value 1 pretends Intel.
      uint32_t vendor = 0;
#if defined(_WIN32)
      const bool chosen = requested == "d3d12" || requested == "vulkan";
      if (!chosen && !wine && !deck) {  // (the classic renderer too: Intel gets Direct3D 12 there as well)
        std::string adapter = "?";
        const bool testIntel = rex::cvar::GetFlagByName("gpu_native_test_intel") == "1";
        vendor = testIntel ? kVendorIntel : outrun::gpu_preference::GameAdapterVendor(&adapter);
        REXLOG_INFO("Graphics API: auto, GPU vendor {:04X}{}", vendor,
                    testIntel ? std::string(" (test: gpu_native_test_intel = 1)") : " (" + adapter + ")");
      }
#endif
      g_choice = Resolve(requested, native, wine, deck, build, vulkanOk, vendor);
      g_choice.wine_version = wineVersion;
      // Under Wine/Proton the Vulkan hand-off waited ~7 ms a frame for the GPU at Swap
      // (Steam Deck): hand over the previous frame instead, as the Linux build does.
      if (wine && !rex::cvar::SetFlagByName("gpu_native_vk_deferred_present", "true"))
        REXLOG_WARN("Graphics API: could not set gpu_native_vk_deferred_present under Wine");
      if (g_choice.resolved != "auto" && g_choice.resolved != g_choice.requested && !rex::cvar::SetFlagByName("gpu", g_choice.resolved))
        REXLOG_WARN("Graphics API: could not set gpu = {}", g_choice.resolved);
    }
    config.input_factory = [](bool) {
      auto input = std::make_unique<rex::input::InputSystem>(nullptr);
      auto pad = std::make_unique<rex::input::OutrunControllerInput>();
      if (pad->Setup() == 0) input->AddDriver(std::move(pad));
      auto keyboard = std::make_unique<rex::input::OutrunKeyboardInput>();
      if (keyboard->Setup() == 0) input->AddDriver(std::move(keyboard));
      return input;
    };
  }
  // ReXGlue's achievement popup, hidden while RecompLauncher shows its own (outrun.toml achievement_popup).
  std::unique_ptr<rex::ui::AchievementNotificationDialog> CreateAchievementNotificationDialog() override {
    return outrun::recomp_achievements::CreateNotificationDialog(imgui_drawer(), immediate_drawer(), runtime());
  }
  std::string GetWindowTitle() const override { return "OutRun Online Arcade PC"; }
  void OnConfigurePaths(rex::PathConfig& paths) override {
    wchar_t executable[32768] = {};
    GetModuleFileNameW(nullptr, executable, 32768);
    const auto root = std::filesystem::path(executable).parent_path();
    // A folder the game can't write to (Program Files, a read-only drive or share): it keeps saves, settings,
    // logs and caches there, and the SDK's log file then ended the process at once with no window or message
    // (found 27 Dec 2026: 0xC0000409 two seconds in). Say so and stop instead.
#if defined(_WIN32)
    {
      const auto probe = root / (L".write-test-" + std::to_wstring(GetCurrentProcessId()));
      const HANDLE file = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                      FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
      if (file == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error == ERROR_ACCESS_DENIED || error == ERROR_WRITE_PROTECT || error == ERROR_DISK_FULL) {
          const std::wstring text = L"OutRun Online Arcade can't write to its folder:\n\n" + root.wstring() +
                                    L"\n\nIts saves, settings, logs and caches are kept there. Move the OutRun Online "
                                    L"Arcade folder somewhere you can write to (such as Desktop or Documents) and "
                                    L"start it again.";
          MessageBoxW(nullptr, text.c_str(), L"OutRun Online Arcade", MB_OK | MB_ICONERROR);
          ExitProcess(1);
        }
      } else {
        CloseHandle(file);
      }
    }
#endif
    paths.game_data_root = root / "assets";
    const auto userdata = outrun::userdata_location::Choose(root);
    paths.user_data_root = userdata.path;
    userdataUnusable_ = userdata.unusable;
#if defined(_WIN32)
    // A save folder chosen in Setup that can't be written (read-only share, changed permissions): the game read
    // the save, failed to write it and called it damaged, offering to delete it (found 28 Dec 2026). Say so.
    if (userdata.path != root / "userdata") {
      const auto probe = userdata.path / (L".write-test-" + std::to_wstring(GetCurrentProcessId()));
      const HANDLE file = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                      FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
      if (file == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error == ERROR_ACCESS_DENIED || error == ERROR_WRITE_PROTECT || error == ERROR_DISK_FULL) {
          const std::wstring text = L"OutRun Online Arcade can't write to its save folder:\n\n" +
                                    userdata.path.wstring() +
                                    L"\n\nThis folder was chosen in Setup (Save & user data). Choose a folder you can "
                                    L"write to there, or make this one writable, and start the game again.";
          MessageBoxW(nullptr, text.c_str(), L"OutRun Online Arcade", MB_OK | MB_ICONERROR);
          ExitProcess(1);
        }
      } else {
        CloseHandle(file);
      }
    }
#endif
    paths.cache_root = root / "cache";
    paths.update_data_root = root / "updates";
    paths.config_path = root / "outrun.toml";
    std::error_code ignored;  // (a folder that can't be made shows up where it is used, not as an exception here)
    std::filesystem::create_directories(paths.user_data_root, ignored);
    std::filesystem::create_directories(paths.cache_root, ignored);
  }
 private:
  bool runtimeShortcutsEnabled_=false;
  std::filesystem::path userdataUnusable_;  // the Setup save folder when it could not be used (logged later)
};
