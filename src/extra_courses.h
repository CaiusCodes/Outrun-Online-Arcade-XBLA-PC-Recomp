#pragma once
// Extra courses (docs/EXTRA-COURSES.md): course sets from the player's own copy of another OutRun game, converted by
// Setup into resources\extra. The original routes, records and defaults stay as they are (extra_courses.cpp).
#include <filesystem>
#include <string>
namespace rex { class Runtime; }
namespace outrun::extra {
enum class CourseSet : int { kOriginal = 0, kOutRun2 = 1, kScudRace = 2, kDaytona = 3 };
// The player's converted files are complete in resources\extra (checked once a session: Setup only changes them
// while the game is closed).
bool CourseSetAvailable(CourseSet set);
// What the next single player race uses; kOriginal when the chosen set is missing.
CourseSet GetCourseSet();
// The menu's choice, for this session (outrun_course_set in pc-settings.toml is what a session starts with).
void SetCourseSet(CourseSet set);
// "Original", "OutRun 2", ... (log lines).
const char* CourseSetName(CourseSet set);
// Reverse: the original and the OutRun 2 courses driven the other way, offline only. Needs the reverse stages from a Coast 2
// Coast copy (resources\extra\Stage\<code>_R and the set's own manifest). Never for Scud Race and Daytona.
bool ReverseAvailable(CourseSet set);
// What the next single player race uses; false when the chosen set has no reverse stages.
bool GetReverse();
// The menu's choice, for this session only: the game always starts with the normal direction.
void SetReverse(bool on);
// The set of the last single player race started, and whether it is in reverse.
CourseSet RaceCourseSet();
bool RaceReverse();
bool RaceAllStages();  // it goes over all 15 stages
// Where a stage's files are on the PC: resources\extra\Stage\<code> for an extra stage, else assets\Stage\<code>.
std::filesystem::path StageDir(const std::string& code);
// Puts the extra stages into the game's file system (portable_app.h, before the game starts).
void Startup(rex::Runtime* runtime);
}  // namespace outrun::extra
