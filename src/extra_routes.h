#pragma once
// Scud Race and Daytona routes: OutRun 2's (Xbox) bonus stages, driven on borrowed OutRun 2 stage numbers
// (extra_routes.cpp, docs/EXTRA-COURSES.md). Used by extra_courses.cpp only.
#include "extra_courses.h"
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
namespace rex::filesystem { class VirtualFileSystem; }
namespace outrun::extra {
// Shared with extra_courses.cpp.
constexpr const char* kExtraDevice = "\\Device\\OutRunExtra";                // resources\extra
constexpr const char* kGameDevice = "\\Device\\Harddisk0\\Partition1";      // (the SDK's Runtime::SetupVfs)
std::filesystem::path ExtraDir();
// The manifest Setup writes last: its first line, then "path <tab> size <tab> sha256" for each file, relative to
// resources\extra. Every file has to be there with its size. Fills in the Stage folders it names; returns what is
// wrong, or nothing.
std::optional<std::string> CheckManifest(const std::filesystem::path& extra, const std::string& name,
                                         const std::string& header, std::set<std::string>& stages);
// Turns the link from one OutRun 2 stage folder to resources\extra on or off (nothing without the OutRun 2 stages).
void LinkStage(rex::filesystem::VirtualFileSystem* files, const std::string& code, bool on);
}  // namespace outrun::extra
namespace outrun::extra::routes {
bool IsRoute(CourseSet set);  // Scud Race or Daytona
// The player's converted files for the set are complete in resources\extra (checked once a session).
bool Available(CourseSet set, const std::filesystem::path& extra);
// A race is about to start: its course can still be read and the game's tables be changed. Says in the log why not.
bool Ready(CourseSet set);
// Before the course of a race loads: lends the game's stage numbers to the route / gives them back.
void Begin(uint8_t* base, CourseSet set);
void End(uint8_t* base);
bool Active();
// The course of the running route: the name of its blocks ("csc_data_scud") and of its file as the game asks for it, below
// Scripts\bin and without ".bin" ("scud\csc_data_scud", under 32 characters).
const char* CourseName();
std::string CourseFileName();
// "6A" for "LAKE" while a route runs, else empty.
std::string StageCode(const std::string& borrowed);
// "Scud Race 1 (6A)" for a borrowed stage folder while a route runs, else null; `number` = 1-4.
const char* StageName(const std::string& borrowed, int& number);
}  // namespace outrun::extra::routes
