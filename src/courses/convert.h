// Extra courses from the player's own copies of other games (docs/EXTRA-COURSES.md), on every system:
//   the 15 OutRun 2 stages from OutRun 2006: Coast 2 Coast: the folder of the PC edition, or a disc image of the original
//   Xbox edition. Both have the same stage folders. With them the same stages and the game's own 15 in reverse, in two sets
//   of their own: a copy that doesn't have those still has the others;
//   the Scud Race and Daytona stages (6A-6D, 7A-7C) from a disc image of OutRun 2 for the original Xbox.
// The same as Or2Courses and Or2XboxCourses in setup/portable. The player's copy is only read.
#pragma once
#include "course_sets.h"
#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace outrun::courses {

enum class Part { kOutRun2, kScudAndDaytona };
std::span<const SetFiles* const> SetsOf(Part part);

struct FileError {
  std::string path, message;
};
struct Converted {
  std::vector<std::string> written;  // relative to the output folder, '/' separated
  std::vector<FileError> errors;
  std::vector<const SetFiles*> without;  // sets the copy doesn't have whole (the courses in reverse): nothing of them is in `written`
  std::string reverse_problem;           // says so to the player
};
using Report = std::function<void(int percent, const std::string& file)>;  // from any thread, one at a time

// Nothing when `source` is a copy with every file this needs, else why not, in the player's language. Only the files' names
// count: other editions of the games may have other contents.
std::string CheckSource(Part part, const std::filesystem::path& source);
// How many of the two sets in reverse a copy of Coast 2 Coast (CheckSource passed) has whole, by the files' names, and what to tell
// the player when it isn't both.
struct ReverseSets {
  int sets = 0;
  std::string problem;
};
ReverseSets ReverseIn(const std::filesystem::path& source);
// What a copy takes in the game's folder, in MB. `reverse`: the sets in reverse it has.
constexpr int SizeMb(Part part, int reverse) { return part == Part::kOutRun2 ? 65 * (reverse + 1) - reverse / 2 * 5 : 30; }
// Whether `folder` looks like a PC folder of Coast 2 Coast (a quick look, for the folder list).
bool LooksLikeCoast2Coast(const std::filesystem::path& folder);

// Converts a copy (CheckSource passed) into output/Stage/<code> and output/Scripts. Writes only below `output`. A file that
// is damaged or not understood is an error in the result, in reverse it only leaves out its set; Cancelled and DiskError are
// thrown.
Converted Convert(Part part, const std::filesystem::path& source, const std::filesystem::path& output, const Report& report,
                  const std::atomic<bool>& cancel);

}  // namespace outrun::courses
