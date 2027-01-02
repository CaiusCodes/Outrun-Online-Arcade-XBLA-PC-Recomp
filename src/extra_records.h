#pragma once
// Races that leave nothing behind: the courses in reverse (extra_courses.cpp). The game has no records for them and would
// count them as the normal direction's.
#include <cstdint>
struct PPCContext;
namespace outrun::extra::records {
// Such a race starts: keeps what the game saves and a race can change.
void Begin(const uint8_t* memory);
// Puts that back: before the game saves, and when it takes the results over. `when` is for the log.
void Restore(PPCContext& ctx, uint8_t* base, const char* when);
// Puts it back for the last time: the race is over, or another one starts.
void End(PPCContext& ctx, uint8_t* base);
}  // namespace outrun::extra::records
