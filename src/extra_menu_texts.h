#pragma once
#include "extra_menu_lang.h"
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// What the game's own menu texts add while extra course sets are in the menu (extra_menu.h), so that every screen
// after the main menu still names the chosen set. `own` is the game's text in the player's language (UTF-8); what is
// added is in the same language (extra_menu_lang.h).
namespace outrun::extra_menu {
// The headers of the screens between the main menu and the race.
inline constexpr uint32_t kHeaderTexts[] = {
    0xAB42D0AE,   // Select your car
    0xF79FB438,   // Select Transmission
    0x3D6C92A6,   // Select Game Mode
    0x8CB26DE8,   // Select car setting
    0xFE504580,   // Select Direction (extra_menu.h kSelectDirectionText)
    0xC05EFA42};  // Select your music
// The header bar's length in characters (at the font's average width; 31 can touch the stripes at its end).
inline constexpr size_t kHeaderLength = 30;
// "Try to reach the goal with your girlfriend.": OutRun Mode in the mode select, the only one Scud Race and Daytona have.
inline constexpr uint32_t kOutRunModeTexts[] = {0x84DEFDCC, 0xA1CC0430};
// "OutRun Online Arcade for 1 player!" under Single Player (the second one: the trial's).
inline constexpr uint32_t kSinglePlayerTexts[] = {0xE2D674AB, 0x9CB27723};
// "View Single Player Leaderboards." under Leaderboards, "View the OutRun Mode Leaderboards." and so on inside, which the
// pause menu opens in a race too: they hold the original courses' scores only.
inline constexpr uint32_t kLeaderboardTexts[] = {0xAC6681A9, 0x22A494D4, 0xAE527255, 0x91FD46EC};

constexpr bool IsOneOf(uint32_t id, const auto& ids) {
  for (const auto one : ids) if (one == id) return true;
  return false;
}
constexpr bool HasAddition(uint32_t id) {
  return IsOneOf(id, kHeaderTexts) || IsOneOf(id, kOutRunModeTexts) || IsOneOf(id, kSinglePlayerTexts) ||
         IsOneOf(id, kLeaderboardTexts);
}
// Characters, not bytes, of UTF-8 text.
constexpr size_t Characters(std::string_view text) {
  return size_t(std::count_if(text.begin(), text.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}
// The text to show instead of `own`, or nothing to leave it. `setName`: the chosen set's name, empty for the original
// courses; `saved`: whether its results are saved; `language`: the game's (user_language); `reversed`: Reverse is chosen.
inline std::optional<std::string> WithCourseSet(uint32_t id, std::string_view own, std::string_view setName, bool saved,
                                                uint32_t language, bool reversed = false) {
  const auto with = [&](const Translated& line) { return std::string(own) + "\n" + std::string(line.In(language)); };
  if (IsOneOf(id, kSinglePlayerTexts)) return with(kTheOriginals);
  if (IsOneOf(id, kLeaderboardTexts)) return with(kOriginalsOnly);
  if (IsOneOf(id, kHeaderTexts)) {
    auto name = std::string(setName);
    if (reversed) name += (name.empty() ? "" : ": ") + std::string(kReverse.In(language));
    if (name.empty()) return {};
    auto text = name + ": " + std::string(own);
    return Characters(text) <= kHeaderLength ? text : name;
  }
  if (setName.empty()) return {};
  if (IsOneOf(id, kOutRunModeTexts) && !saved) return with(kNotSaved);
  return {};
}
}  // namespace outrun::extra_menu
