// What a race in reverse would change in the game's records, and how it is undone (extra_records.h).
//
// The game's save is made in sub_820F2960 from three places in its memory: the record block at 0x82851B80 (48 bytes of
// settings, then play counters, totals, rankings and time tables by layout), the player's state at 0x82A831A8, and the list
// of those states at 0x82A72940. A race writes to them from several functions (sub_82158250 counters and totals, sub_821304A8
// the rankings of the results screens, and more by mode), and none of them knows the direction. So they are not stopped one by
// one: everything but the settings is copied when such a race starts and put back before the game saves and when the race is
// over. The results screens have rankings of their own, which the game fills from the block again (sub_821306C8).
//
// Leaderboards: sub_8219FED8 takes a race's result for one (0x825A5CE0: +0x1F934 which board, +0x15B54 its rating), first reads
// the board, and sub_821A00A0 writes the result to it once that is done. Boards without a view, like those of the OutRun 2
// courses, are left out there, and so is a result in reverse. The game has room for one result, and the results screen
// (sub_82159A58) waits until it is written. So the mark for reverse, set as the result is put there, always belongs to it:
// it can't drop the result of the race before.
//
// (Achievements: extra_courses.cpp stops them. Ghosts: only Time Attack has them, and it stays in the normal direction.)
#include "generated/default/outrun_init.h"
#include "extra_courses.h"
#include "extra_records.h"
#include "extra_reverse.h"
#include <rex/hook.h>
#include <rex/logging.h>
#include <array>
#include <atomic>
#include <mutex>
#include <vector>

namespace outrun::extra::records {
namespace {
struct Area {
  const char* name;
  uint32_t address, size;
  std::vector<uint8_t> kept;
};
std::array<Area, 3> g_areas{{{"records", 0x82851BB0, 0x82854810 - 0x82851BB0, {}},
                             {"player", 0x82A831A8, 1068, {}},
                             {"players", 0x82A72940, 0x10864, {}}}};
bool g_kept = false;
std::atomic<bool> g_result_reverse{false};  // the result taken last for a leaderboard is one in reverse
std::recursive_mutex g_mutex;  // (races and saving are both on the game's main thread; the lock costs nothing)
}  // namespace

void Begin(const uint8_t* memory) {
  std::lock_guard lock(g_mutex);
  for (Area& area : g_areas) area.kept.assign(memory + area.address, memory + area.address + area.size);
  g_kept = true;
}

void Restore(PPCContext& ctx, uint8_t* base, const char* when) {
  std::lock_guard lock(g_mutex);
  if (!g_kept) return;
  for (Area& area : g_areas) {
    size_t first = 0;
    const size_t changed = reverse::PutBack({base + area.address, area.size}, area.kept, first);
    if (changed)
      REXLOG_INFO("Extra courses: reverse, {}: {} put back, {} bytes from {:08X} on", when, area.name, changed,
                  area.address + uint32_t(first));
  }
  PPCContext call = ctx;
  __imp__sub_821306C8(call, base);
}

void End(PPCContext& ctx, uint8_t* base) {
  std::lock_guard lock(g_mutex);
  if (!g_kept) return;
  Restore(ctx, base, "the race is over");
  g_kept = false;
  for (Area& area : g_areas) area.kept = {};
}
}  // namespace outrun::extra::records

// sub_820F2960: copies them into the save.
REX_HOOK_RAW(sub_820F2960) {
  outrun::extra::records::Restore(ctx, base, "before saving");
  __imp__sub_820F2960(ctx, base);
}

// The result of a race for its leaderboard, and writing it there (see the head).
REX_HOOK_RAW(sub_8219FED8) {
  outrun::extra::records::g_result_reverse = outrun::extra::RaceReverse();
  __imp__sub_8219FED8(ctx, base);
}
REX_HOOK_RAW(sub_821A00A0) {
  if (outrun::extra::records::g_result_reverse) {
    REXLOG_INFO("Extra courses: reverse: no leaderboard for this result");
    return;
  }
  __imp__sub_821A00A0(ctx, base);
}
