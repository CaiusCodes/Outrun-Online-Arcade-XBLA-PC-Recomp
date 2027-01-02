#pragma once
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace outrun::pc_menu {
inline constexpr uint32_t kOptionsHash = 0x6B185A6B;
inline constexpr uint32_t kOriginalSize = 7410;
inline constexpr uint32_t kFirstSetting = 1024;
// Help & Options' sixth card, Check for Updates, calls the setter (native 64)
// with this id; pc_menu.cpp opens the update box (update_prompt.cpp).
inline constexpr uint32_t kUpdateSetting = 1100;
inline constexpr uint32_t kUpdateText = 0xFE504318, kUpdateDescription = 0xFE504319;
// The seventh card, Setup, sends this id; pc_menu.cpp asks to close the game
// and open the launcher's setup screen (update_prompt.cpp ShowSetup). On Linux
// and macOS, which have no setup window, it is Extra Courses (courses_prompt.cpp).
inline constexpr uint32_t kSetupSetting = 1101;
inline constexpr uint32_t kSetupText = 0xFE50431A, kSetupDescription = 0xFE50431E;
// Button Mapping sends this id; pc_menu.cpp opens its box (bindings_prompt.cpp).
inline constexpr uint32_t kBindingsSetting = 1102;
inline constexpr uint32_t kBindingsText = 0xFE504402, kBindingsDescription = 0xFE504403;
// The Display card (its rows: the window and picture settings).
inline constexpr uint32_t kDisplayText = 0xFE504400, kDisplayDescription = 0xFE504401;
// The Graphics card's heading and description.
inline constexpr uint32_t kGraphicsText = 0xFE504316, kGraphicsDescription = 0xFE504317;
// Window Resolution's four sizes (1280 x 720 ... 3840 x 2160); pc_menu.cpp writes the game
// frame's width in their place when it is not 16:9 (ultrawide.cpp).
inline constexpr uint32_t kWindowSizeTexts = 0xFE50430B;
// Aspect Ratio's choices past 16:9 and 4:3, and HUD Position (pause menu Settings).
inline constexpr uint32_t kAspectAuto = 0xFE504350, kAspect1610 = 0xFE504351, kAspect219 = 0xFE504352,
                          kAspect329 = 0xFE504353, kHudPosition = 0xFE504354, kHudEdges = 0xFE504355,
                          kHudCentred = 0xFE504356;
// Reflections (pause menu Settings): Original and High are the texts above; Ultra is new.
inline constexpr uint32_t kReflections = 0xFE504357, kReflUltra = 0xFE504358;
// V-Sync (Graphics card; Off and On are the texts above).
inline constexpr uint32_t kVsyncText = 0xFE504359;
// Smooth Foliage and Smooth Picture (Graphics card, under Anti-Aliasing; Off and On are the texts above).
inline constexpr uint32_t kSmoothFoliage = 0xFE504380, kSmoothPicture = 0xFE504381, kSmoothFxaa = 0xFE504382,
                          kSmoothSmaa = 0xFE504383;
// Vehicle Detail (Settings, main menu and pause menu; Original, High and Ultra are the texts above): vehicle_detail.cpp.
inline constexpr uint32_t kVehicleDetail = 0xFE504390;
// Bloom (Settings, main menu only: Graphics and the pause menu's Settings are full; Off and On are the texts above):
// the glow the race adds to its picture, native_gpu.cpp bloom_skip.
inline constexpr uint32_t kBloom = 0xFE504391;
// Car Shadows (Original, High, Ultra: the texts above; vehicle_detail.h, docs/CAR-SHADOWS.md). Setter 1046 =
// pc_settings_store.h row 22 (after Bloom's 1045 / row 21 / 0xFE504391).
// Rows after Bloom in the main menu's Settings and after Vehicle Detail in the pause menu's (pc_menu_patch.cpp).
inline constexpr uint32_t kCarShadowsSetting = 1046, kCarShadows = 0xFE504392;
// Sun Highlights (Off and On are the texts above): the sun's shine on cars, wheels and chrome, native_gpu.cpp.
// Setter 1059 = pc_settings_store.h row 35 (1054-1058 and 0xFE5044C0-C9 kept free for another branch). After Car
// Shadows in both Settings, which are full with it (nine rows each).
inline constexpr uint32_t kSunHighlightsSetting = 1059, kSunHighlights = 0xFE5044D0;
// Button Prompts and Controller Icons (pad_icons.h), in the pause menu's Settings after its rows. Their own
// setter ids, outside the SettingsValues rows (pc_menu.cpp answers them), and texts.
inline constexpr uint32_t kButtonPromptsSetting = 1111, kControllerIconsSetting = 1112;
inline constexpr uint32_t kButtonPromptsText = 0xFE504480, kPromptsAutomatic = 0xFE504481,
                          kPromptsKeyboard = 0xFE504482, kPromptsController = 0xFE504483,
                          kControllerIconsText = 0xFE504484, kIconsXbox360 = 0xFE504485, kIconsXbox = 0xFE504486,
                          kIconsPlayStation = 0xFE504487, kIconsNintendo = 0xFE504488, kIconsSteamDeck = 0xFE504489;
// The Textures card (after Graphics): texture dumps, texture packs and AI textures (texture_packs.h). Its rows are
// settings 1048-1053 (pc_settings_store.h rows 24-29: after Vehicle Detail's 1044 and Bloom's 1045, 1046-1047 kept free). The Texture pack row's folder names are texts the game
// asks for by kPackNameText + i, filled from textures\replacement when the menu is made (kMaxPacks at most).
inline constexpr uint32_t kTexturesText = 0xFE5043A0, kTexturesDescription = 0xFE5043A1;
inline constexpr uint32_t kAiTexturesLabel = 0xFE5043A2, kAi2x = 0xFE5043A3, kAi4x = 0xFE5043A4,
                          kTexturePackLabel = 0xFE5043A5, kAllPacks = 0xFE5043A6, kOpenPackFolder = 0xFE5043A7,
                          kOpenText = 0xFE5043A8, kDumpLabel = 0xFE5043A9, kDumpFormatLabel = 0xFE5043AA,
                          kPngText = 0xFE5043AB, kDdsText = 0xFE5043AC, kOpenDumpsFolder = 0xFE5043AD;
// Dump all textures (setter 1047, texture_dump_all.h) and the Dump textures row's On: "While playing". These three
// are in the game's five languages (texture_dump_texts.h, pc_menu.cpp); the texts here are the English ones.
inline constexpr uint32_t kWhilePlayingText = 0xFE5043AE, kDumpAllLabel = 0xFE5043B6, kDumpAllStart = 0xFE5043B7;
inline constexpr uint32_t kPackNameText = 0xFE5043B0;  // (0xFE5043B0-B5)
inline constexpr unsigned kMaxPacks = 6;
struct Text { uint32_t id; std::string_view value; };
// Port-owned IDs, checked against the original English text table by the research test.
inline constexpr Text kTexts[] = {
    {0xFE504300, "Display Mode"}, {0xFE504301, "Windowed"},
    {0xFE504302, "Fullscreen"}, {0xFE504303, "Render Scale (restart)"},
    {0xFE504304, "1x"}, {0xFE504305, "2x"},
    {0xFE504306, "3x"}, {0xFE504307, "Show FPS"},
    {0xFE504360, "25%"}, {0xFE504361, "50%"}, {0xFE504362, "75%"},
    {0xFE504308, "Off"}, {0xFE504309, "On"},
    {0xFE50430A, "Window Resolution"}, {0xFE50430B, "1280 x 720"},
    {0xFE50430C, "1920 x 1080"}, {0xFE50430D, "2560 x 1440"},
    {0xFE50430E, "3840 x 2160"},
    {0xFE50430F, "Image Filter"}, {0xFE504310, "Standard"},
    {0xFE504311, "Sharpen"}, {0xFE504312, "FSR"},
    {0xFE504313, "Aspect Ratio (restart)"},
    {0xFE504314, "16:9"}, {0xFE504315, "4:3"},
    {kAspectAuto, "Auto"}, {kAspect1610, "16:10"}, {kAspect219, "21:9"}, {kAspect329, "32:9"},
    {kHudPosition, "HUD Position"}, {kHudEdges, "Screen Edges"}, {kHudCentred, "Centered 16:9"},
    {kReflections, "Reflections"}, {kReflUltra, "Ultra"}, {kVsyncText, "V-Sync"},
    {kVehicleDetail, "Vehicle Detail"}, {kBloom, "Bloom"}, {kCarShadows, "Car Shadows"},
    {kSunHighlights, "Sun Highlights"},
    {kSmoothFoliage, "Smooth Foliage"}, {kSmoothPicture, "Smooth Picture"}, {kSmoothFxaa, "FXAA"}, {kSmoothSmaa, "SMAA"},
    {kGraphicsText, "Graphics"},
    {kGraphicsDescription, "Adjust the render scale, filtering, anti-aliasing and smoothing, reflections, HUD and V-Sync."},
    {kDisplayText, "Display"},
    {kDisplayDescription, "Adjust the display mode, window size, aspect ratio, frame rate and picture."},
    {kBindingsText, "Button Mapping"},
    {kBindingsDescription, "Choose the keys and controller buttons for each driving action."},
    {kButtonPromptsText, "Button Prompts"}, {kPromptsAutomatic, "Automatic"},
    {kPromptsKeyboard, "Keyboard and Mouse"}, {kPromptsController, "Controller"},
    {kControllerIconsText, "Controller Icons"}, {kIconsXbox360, "Xbox 360"}, {kIconsXbox, "Xbox"},
    {kIconsPlayStation, "PlayStation"}, {kIconsNintendo, "Nintendo"}, {kIconsSteamDeck, "Steam Deck"},
    {0xFE504330, "Texture Filtering"}, {0xFE504331, "4x"}, {0xFE504332, "8x"}, {0xFE504333, "16x"},
    {0xFE504334, "Anti-Aliasing"}, {0xFE504335, "Vivid Colors"}, {0xFE504336, "Low"},
    {0xFE504337, "High"}, {0xFE504338, "Contrast"}, {0xFE504339, "Normal"},
    {0xFE50433D, "HUD"}, {0xFE50433E, "Original"}, {0xFE50433F, "Sharp"}, {0xFE504340, "HD"},
    {0xFE504341, "FPS (experimental)"}, {0xFE504343, "60"}, {0xFE504344, "90"}, {0xFE504345, "120"},
    {0xFE504346, "144"}, {0xFE504347, "165"}, {0xFE504348, "180"}, {0xFE504349, "240"},
    {0xFE50434A, "Unlimited"}, {0xFE50434B, "Display Refresh Rate"},
    {0xFE50433A, "Black Level"}, {0xFE50433B, "Deeper"}, {0xFE50433C, "Deepest"},
    {kUpdateText, "Check for Updates"},
    // pc_menu.cpp adds this copy's version on another line.
    {kUpdateDescription, "See whether a newer version of the PC port is available."},
#if OUTRUN_COURSES_SCREEN
    {kSetupText, "Extra Courses"},
    {kSetupDescription, "Optional: add courses and songs from your own copies of Coast 2 Coast and OutRun 2."},
#else
    {kSetupText, "Setup"},
    {kSetupDescription, "Open Setup: game files, saves, language, and optional Coast 2 Coast and OutRun 2 courses."},
#endif
    {kTexturesText, "Textures"},
    {kTexturesDescription, "Experimental. Sharper textures, upscaled by AI on this PC from your own game files. "
                           "A few signs stay original to keep them readable."},
    {kAiTexturesLabel, "Upscale the game's textures"}, {kAi2x, "AI 2x"}, {kAi4x, "AI 4x"},
    {kTexturePackLabel, "Texture pack"}, {kAllPacks, "All"}, {kOpenPackFolder, "Open pack folder"},
    {kOpenText, "Open"}, {kDumpLabel, "Dump textures"}, {kDumpFormatLabel, "Dump format"}, {kPngText, "PNG"},
    {kDdsText, "DDS"}, {kOpenDumpsFolder, "Open dumps folder"}, {kWhilePlayingText, "While playing"},
    {kDumpAllLabel, "Dump all textures"}, {kDumpAllStart, "Start"},
};
// Help & Options with the port's cards: Display and Graphics, whose native rows
// are the PC settings (Settings keeps the game's own five rows, as on the Xbox
// 360), Textures (after Graphics), Button Mapping, Check for Updates and Setup.
struct OptionsScript {
  std::vector<uint8_t> bytes;
  // Where the patched script's shared row editor starts, and where native 47
  // (menu input) returns to inside it: menu_pointer reads the VM's position.
  uint32_t editorStart = 0, spinnerPc = 0;
};
// Returns a new script. Never modifies input; rejects every unrecognized version.
// packs: the folders in textures\replacement the Texture pack row offers (0 to kMaxPacks).
OptionsScript BuildOptionsScript(std::span<const uint8_t> original, unsigned packs = 0);
}
