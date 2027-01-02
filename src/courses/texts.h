// The player's texts of adding extra courses, in the game's five languages (docs/LANGUAGE.md). The code has the English text;
// Say() gives the player's. Most are Windows Setup's own (texts_setup.inc, made from setup/portable/ExtraTexts.cs).
#pragma once
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace outrun::courses {

// `id`: the game's user_language (1 English, 3 German, 4 French, 5 Spanish, 6 Italian; others: English).
void SetLanguage(uint32_t id);
// `english` in the player's language, with {0} and {1} filled in. A text without a translation stays English.
std::string Say(std::string_view english, std::initializer_list<std::string> values = {});

// For the tests: every English text, and the texts asked for that have no translation.
std::vector<std::string_view> AllTexts();
std::vector<std::string> MissingTexts();
std::string SayIn(uint32_t language, std::string_view english);

// Texts used in more than one place.
namespace text {
inline constexpr const char* kNotAnImage =
    "This isn't an Xbox disc image. Choose the image of your own OutRun 2 disc for the original Xbox (an .iso file).";
inline constexpr const char* kNotOutRun2 =
    "This isn't an OutRun 2 disc image. Choose the image of your own OutRun 2 disc for the original Xbox.";
inline constexpr const char* kNotAC2cImage =
    "This isn't an Xbox disc image. Choose the image of your own Coast 2 Coast disc for the original Xbox (an .iso file), or the "
    "folder of the installed PC version.";
inline constexpr const char* kPlayStationC2c =
    "This is a PlayStation 2 or PSP version, and those don't work. Choose Coast 2 Coast for the original Xbox (an .iso file), or the "
    "folder of the PC version.";
inline constexpr const char* kPlayStationOutRun2 =
    "This is a PlayStation 2 or PSP version, and those don't work. Choose OutRun 2 for the original Xbox (an .iso file).";
inline constexpr const char* kPacked =
    "This file is packed or compressed (such as zip, 7z, rar or chd). Unpack it first, then choose what was in it.";
inline constexpr const char* kUnpackedXbox =
    "This folder was unpacked from an Xbox disc. Choose the disc image itself (the .iso file), or the folder of the PC version.";
inline constexpr const char* kNotC2c =
    "This isn't a Coast 2 Coast disc image. Choose the image of your own Coast 2 Coast disc for the original Xbox, or the folder of "
    "the PC version.";
inline constexpr const char* kC2cInstead = "This is a Coast 2 Coast disc image. Choose it above, for the OutRun 2 courses.";
inline constexpr const char* kOutRun2Instead =
    "This is an OutRun 2 disc image. Choose it below, for Scud Race and Daytona. The OutRun 2 courses need Coast 2 Coast.";
inline constexpr const char* kAddAgain = "Add your copy again to get the courses in reverse.";
inline constexpr const char* kCutOff = "This disc image is cut off or damaged. Make the image again from your disc.";
}  // namespace text

}  // namespace outrun::courses
