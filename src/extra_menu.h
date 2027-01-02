#pragma once
#include "extra_menu_lang.h"
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

// Main menu entries for the extra course sets (OutRun 2, Scud Race, Daytona), one per set the player has
// added from their own copy. Each opens the game's own Single Player flow (car, transmission, the five game
// modes, music); the set is sent with the setter (native 64) when an entry is chosen, and 0 with the game's
// own entries. This file only edits the script and holds the texts; pc_menu.cpp does the rest.
namespace outrun::extra_menu {
// The setter's id: value = the course set (extra_courses.h CourseSet as a number).
inline constexpr uint32_t kCourseSetSetting = 1120;
// The getter's id: 1 while the chosen set has the OutRun Mode only (Scud Race, Daytona), else 0.
inline constexpr uint32_t kOneModeSetting = 1121;
// The getter's id: the shown card of the set chosen last, 0 (Single Player) without one.
inline constexpr uint32_t kFirstCardSetting = 1122;
// The mode select, singleplayer_game.
inline constexpr uint32_t kModeSelectHash = 0x0732D2DF;
inline constexpr size_t kModeSelectSize = 2698;

// Normal or Reverse: after the mode, for the modes below, while the chosen set has its reverse stages (extra_courses.h
// ReverseAvailable). The screen is the game's own two-card box, the one Time Attack asks for the car setting with
// (singleplayer_tuning), with other texts; the music select behind it opens, goes back and shows the choice at its side as it
// does for the car setting. Only its Reverse card turns Reverse on: a mode, a main menu entry and the box itself, each time
// it opens, turn it off.
// The modes that can be driven in reverse, by the mode select's card: 0 OutRun Mode, 1 Heart Attack, 2 Time Attack, 3 OutRun
// Mode 15 stages, 4 Time Attack 15 stages. THE PLACE TO CHANGE THE LIST. (Not 2 and 4: their car setting needs the box itself.)
constexpr bool ModeHasReverse(uint32_t mode) { return mode == 0 || mode == 3; }
static_assert(!ModeHasReverse(2) && !ModeHasReverse(4), "the car setting and the direction can't both use the box");
// The setter's id: value = the mode just chosen (its card). The getter's: 1 if this mode's direction has to be asked.
inline constexpr uint32_t kAskDirectionSetting = 1150;
// The setter's id: value = 1 Reverse, 0 Normal (extra_courses.h SetReverse).
inline constexpr uint32_t kDirectionSetting = 1151;
// The box shows the chosen car on both cards; on Reverse it drives the other way. The setter's id: value = the car's picture,
// which the picture id kMirroredPicture then stands for, turned round (pc_menu.cpp).
inline constexpr uint32_t kMirrorSetting = 1152;
inline constexpr uint32_t kMirroredPicture = 0xFE504583;
// The car setting, singleplayer_tuning.
inline constexpr uint32_t kCarSettingHash = 0xE6BC369C;
inline constexpr size_t kCarSettingSize = 2266;
// The box's texts: header, the card's name, what Reverse means (extra_menu_lang.h). "Normal" is the game's own text.
inline constexpr uint32_t kSelectDirectionText = 0xFE504580, kReverseText = 0xFE504581, kReverseAboutText = 0xFE504582;
inline constexpr uint32_t kNormalText = 0x2C2F7AAF;
struct DirectionText { uint32_t id; const Translated& text; };
inline constexpr DirectionText kDirectionTexts[] = {
    {kSelectDirectionText, kSelectDirection}, {kReverseText, kReverse}, {kReverseAboutText, kReverseAbout}};

struct Entry {
  int set;                   // 1 OutRun 2, 2 Scud Race, 3 Daytona
  uint32_t text, description;  // tab and heading; the text under it
  uint32_t icon;             // one of the game's own card pictures, another one for each set
  std::string_view name;       // the same in every language
  const Translated& about;
};
inline constexpr Entry kEntries[] = {
    {1, 0xFE504500, 0xFE504501, 0xF4D0C7B2, "OutRun 2", kOutRun2About},  // a car and palms (OutRun Mode)
    {2, 0xFE504502, 0xFE504503, 0x8613F10A, "Scud Race", kScudRaceAbout},  // an arcade stick (Controls)
    {3, 0xFE504504, 0xFE504505, 0x1D126103, "Daytona", kDaytonaAbout},  // checkered flags (Quick Match)
};
// The main menu with an entry after Single Player for each set in `sets` (numbers of kEntries, in that
// order). `mainMenu` is frontend_patch.cpp's script (Achievements removed); it comes back unchanged when
// `sets` is empty, unless `send`: then its own entries still send set 0 (which also turns Reverse off). Throws on
// any other script.
std::vector<uint8_t> AddCourseSets(std::span<const uint8_t> mainMenu, std::span<const int> sets, bool send = false);
// The mode select. `limit`: with one card, OutRun Mode, while kOneModeSetting reads 1. `direction`: a chosen mode goes on to
// the box if kAskDirectionSetting then reads 1 (never in the trial). Throws on any other script.
std::vector<uint8_t> ChangeModeSelect(std::span<const uint8_t> modeSelect, bool limit, bool direction);
// The car setting, which asks for the direction instead while kAskDirectionSetting reads 1. Throws on any other script.
std::vector<uint8_t> AddDirection(std::span<const uint8_t> carSetting);
}
