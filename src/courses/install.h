// Adding and removing the extra courses on Linux and macOS (docs/LINUX-COURSES.md). (Windows: Setup, setup/portable.)
//
// `resources` is the folder of the game program: the courses go into its extra folder, the place of the player's copy into
// its pc-settings.toml. Everything is made beside the old files first, in extra/.<part>.work. When it is whole it becomes
// extra/.<part>.next with a file "plan" in it, written last: from then on the change is certain. Applying it is only renames,
// one line of pc-settings.toml and deleting .next, and can be cut off anywhere: the next start of the game goes on with it.
// A running game reads the course files while it runs, so with one running the change waits for the next start.
#pragma once
#include "convert.h"
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace outrun::courses {

// Nothing was changed; what() says why, in the player's language.
struct Refused : std::runtime_error {
  using std::runtime_error::runtime_error;
};

struct State {
  enum class Waiting { kNothing, kAdd, kRemove };
  int files = -1;        // of the courses in place, -1 when they are not there or not whole (those in reverse only count when they are)
  bool reverse = true;   // the courses in reverse that come with the OutRun 2 ones are there too
  bool present = false;  // anything of them, whole or not
  std::string place;     // the player's copy, as saved
  Waiting waiting = Waiting::kNothing;  // for the next start of the game
};
State Look(const std::filesystem::path& resources, Part part);
// What to say while the OutRun 2 courses are there without all in reverse: the import was made before there were any, or the copy
// doesn't have them (nothing: they are all there).
std::string ReverseMissing(const std::filesystem::path& resources);

enum class Outcome { kDone, kNextStart };
using Progress = std::function<void(int percent, const std::string& text)>;  // from any thread, one at a time

// Checks and converts the player's copy at `source` and puts the courses in place: at once when `now` and no game runs in
// this folder, else at its next start. Throws Refused, or Cancelled: then everything is as it was. `left_out`: gets what to tell the
// player about courses in reverse that the copy doesn't have; earlier ones go, what is there always comes from one copy.
Outcome AddCourses(const std::filesystem::path& resources, Part part, const std::filesystem::path& source, bool now,
                   const Progress& progress, const std::atomic<bool>& cancel, std::string* left_out = nullptr);
// Takes the courses and the saved place away. The player's copy is not touched. Throws Refused.
Outcome RemoveCourses(const std::filesystem::path& resources, Part part, bool now);

// The game's start, before it reads its settings: finishes what waits for it, clears away what a cut-off import left, and
// notes until the program ends that a game runs here. Never throws. Returns what there is to say in the log.
std::vector<std::string> AtGameStart(const std::filesystem::path& resources);

// The text of pc-settings.toml with `place` as the part's copy (nothing: without that line), and the place it has.
std::string WithPlace(const std::string& settings, Part part, const std::optional<std::string>& place);
std::string PlaceIn(const std::string& settings, Part part);

namespace test {
// Called before every step that changes a file in place; throws to cut the work off there.
inline std::function<void()> before_step;
}  // namespace test
}  // namespace outrun::courses
