// The course commands of the game program on Linux and macOS (docs/LINUX-COURSES.md):
//   outrun --add-courses <folder or disc image>
//   outrun --remove-courses outrun2|scud-daytona|all
//   outrun --list-courses
// They need no display. With --courses-progress they write "progress <0-100> <text>" lines and at the end "done <text>" or
// "error <text>", for the launcher script's window; else plain text for a terminal. Ctrl+C or SIGTERM cancels.
#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace outrun::courses {

// The exit code (0 done, 1 not done, 2 wrong use, 130 cancelled), or nothing when `args` (without the program's name) has no
// course command in it. `resources`: the folder of the game program.
std::optional<int> RunCommand(const std::vector<std::string>& args, const std::filesystem::path& resources);

// The game's language as saved in its settings files (user_language), 1 when there is none.
unsigned SavedLanguage(const std::filesystem::path& resources);

}  // namespace outrun::courses
