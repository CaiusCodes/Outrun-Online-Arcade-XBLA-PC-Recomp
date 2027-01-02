// The game's file reader, made safe for two loading threads at once (Linux first-start hang, December 2026).
//
// OutRun reads its files through 8 file objects at 0x8278E7C0 + i * 0x10048 (+0 bytes read from the file,
// +4 its size, +8 handle, +12 packed, +16 a zlib z_stream, +72 a 32 KB read buffer), set up once by
// sub_820FF740, and one reader thread (sub_820FFD80) that serves read requests from 8 slots at 0x8278E700
// (24 bytes each: used, busy, cancel, size, buffer, file object).
// - sub_820FF920 (open: path, mode) takes the first object whose handle is -1, then fills it in.
// - sub_82100058 (submit: buffer, size, file object) takes the first slot whose `used` is 0, then fills it
//   in and posts the slot to the reader thread.
// Neither takes a lock, so two threads that open a file or submit a request at the same moment can be
// given the same object or slot: one file's reads then land in the other's zlib stream, inflate stops
// moving, and as the reader ignores inflate's result it spins for ever while the game waits for it. Two
// threads do load at once: the game starts a loader thread at boot (sub_820F2B70 -> 0x82102AC8 ->
// sub_820EAD38) that loads in the background while the main thread shows the title and, after Start,
// reads the save and the menus. On a fast PC the loader is done long before Start; on a busy Steam Deck
// with an empty shader cache it can still be loading then: "stuck on the title after Start" (8 December,
// boot-r2old-12: the loader thread waiting in sub_820FFC70 for the reader, the reader in its inflate loop).
//
// outrun_reader_one_at_a_time (on): opens and submits run one thread at a time (a host mutex each).
// outrun_reader_fresh_open (on): a file opened in a reused object starts with no input left over from the
// previous file (open resets the zlib state but not next_in/avail_in, and the reader reads more of a file
// only when avail_in is 0, so a file closed before its stream ended would hand its unread bytes to the
// next packed file opened in that object).
// Either way the first 20 of each are logged: two opens or submits at the same moment, an object handed
// out while still open, left-over input at an open.
#include "generated/default/outrun_init.h"
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdint>
#include <mutex>
#include <string>

REXCVAR_DEFINE_BOOL(outrun_reader_one_at_a_time, true, "OutRun",
                    "File reader: one thread at a time opens a file or asks for a read (two loading threads "
                    "could be given the same file object or request slot and leave the game stuck loading)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(outrun_reader_fresh_open, true, "OutRun",
                    "File reader: a file opened in a reused file object starts with no input left over from the "
                    "previous file")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {
constexpr uint32_t kObjects = 0x8278E7C0u, kObjectSize = 0x10048u, kObjectCount = 8;
std::mutex g_open_mutex, g_submit_mutex;
std::atomic<int32_t> g_opening{0}, g_submitting{0};
std::atomic<int32_t> g_open_count[kObjectCount] = {};
std::atomic<uint32_t> g_logged{0};
bool Log() { return g_logged.fetch_add(1, std::memory_order_relaxed) < 20; }
int32_t Index(uint32_t object) {
  if (object < kObjects || (object - kObjects) % kObjectSize) return -1;
  const uint32_t i = (object - kObjects) / kObjectSize;
  return i < kObjectCount ? int32_t(i) : -1;
}
}  // namespace

void OpenTimed(std::chrono::steady_clock::time_point start);  // (test timing, below)

REX_HOOK_RAW(sub_820FF920) {
  const bool serial = REXCVAR_GET(outrun_reader_one_at_a_time);
  std::unique_lock<std::mutex> lock(g_open_mutex, std::defer_lock);
  if (serial) lock.lock();
  if (g_opening.fetch_add(1) > 0 && Log())
    REXLOG_WARN("File reader: two threads opening a file at the same moment");
  const auto open_start = std::chrono::steady_clock::now();
  __imp__sub_820FF920(ctx, base);
  g_opening.fetch_sub(1);
  OpenTimed(open_start);
  const uint32_t object = ctx.r3.u32;  // (0: not opened, or still pending on the game's opener thread)
  const int32_t i = Index(object);
  if (i < 0) return;
  if (g_open_count[i].fetch_add(1) > 0 && Log())
    REXLOG_WARN("File reader: file object {} handed out while still open", i);
  if (const uint32_t left = REX_LOAD_U32(object + 20)) {  // z_stream.avail_in
    const bool fix = REXCVAR_GET(outrun_reader_fresh_open);
    if (Log())
      REXLOG_WARN("File reader: {} bytes of the previous file's input left in file object {} at an open{}", left, i,
                  fix ? "; cleared" : "; kept (outrun_reader_fresh_open off)");
    if (fix) {
      REX_STORE_U32(object + 16, object + 72);  // next_in: the object's read buffer
      REX_STORE_U32(object + 20, 0);            // avail_in
    }
  }
}

REX_HOOK_RAW(sub_820FFC28) {
  const int32_t i = Index(ctx.r3.u32);
  __imp__sub_820FFC28(ctx, base);
  if (i >= 0 && g_open_count[i].load() > 0) g_open_count[i].fetch_sub(1);
}

REX_HOOK_RAW(sub_82100058) {
  const bool serial = REXCVAR_GET(outrun_reader_one_at_a_time);
  std::unique_lock<std::mutex> lock(g_submit_mutex, std::defer_lock);
  if (serial) lock.lock();
  if (g_submitting.fetch_add(1) > 0 && Log())
    REXLOG_WARN("File reader: two threads asking for a read at the same moment");
  const uint32_t caller = uint32_t(ctx.lr), buffer = ctx.r3.u32, size = ctx.r4.u32;
  __imp__sub_82100058(ctx, base);
  g_submitting.fetch_sub(1);
  // All 8 request slots taken (or no buffer): the game gets 0x80000000 and its read never happens (the sync
  // reader sub_820FFC70 then returns as if done). Not seen so far; logged once per caller if it ever is.
  // (C2C PC's loader has a list race that reports unstarted reads as done; this game's slots set busy before
  // the read is posted and the waiter spins on it, so it has no such window.)
  if (ctx.r3.u32 == 0x80000000u) {
    static std::mutex refused_mutex;
    static uint32_t refused[16] = {};
    std::lock_guard<std::mutex> refused_lock(refused_mutex);
    bool seen = false;
    for (uint32_t& c : refused) {
      if (c == caller) { seen = true; break; }
      if (!c) { c = caller; break; }
    }
    if (!seen)
      REXLOG_WARN("File reader: a read of {} bytes was refused (buffer {:08X}, all request slots busy or no "
                  "buffer; caller {:08X}); the game goes on without it", size, buffer, caller);
  }
}

// Stage streaming on slow PCs (GitHub issue #5, December 2026).
//
// While a race runs, the game streams the next stage in with sub_8210A330: it runs one processing step
// of the current file after another (sub_8210B018, 8210ACC0, 8210B4B0, 8210AA50) for as long as
// sub_821225B8 (milliseconds since the frame began, from QueryPerformanceCounter) is under a 16.6 ms
// budget (the float at 0x8209C42C), and always at least one step. On the Xbox 360 the frame's own work
// leaves most of that budget to streaming. On a PC whose frame already takes longer (a 4-core Celeron
// at 25-40 fps), every frame got one small step: stage 2's 14 MB course file took 23 s instead of 0.2 s,
// the car reached the checkpoint before it was in, and the game drew no course (road and scenery gone,
// only cars and sky, then Game Over).
//
// outrun_stream_min_ms (5): streaming may run at least this long each frame however much of the frame
// is used already (the budget check reads 0 ms until then). Frames under budget are unchanged.
REXCVAR_DEFINE_DOUBLE(outrun_stream_min_ms, 5.0, "OutRun",
                      "Stage streaming: time each frame may spend loading the next stage however long the "
                      "frame took already (slow PCs reached the checkpoint before the next course was in: no "
                      "road); 0 = the game's own rule");
// Test (checkpoint stutter, December 2026): where each frame's streaming time goes.
//   outrun_stream_log_ms: log every streaming call (one a frame) that took longer than this, with its steps
//   and its longest one; outrun_test_stream_slow: stretch every streaming step this many times by spinning
//   after it (the same work on a slower CPU), for runs here that act like the reporter's Celeron.
REXCVAR_DEFINE_DOUBLE(outrun_stream_log_ms, 0.0, "OutRun/Diagnostics",
                      "Stage streaming test: log each frame's streaming that took longer than this (ms), with its "
                      "steps and the longest one (0 = off)");
REXCVAR_DEFINE_DOUBLE(outrun_test_stream_slow, 1.0, "OutRun/Diagnostics",
                      "Stage streaming test: make every streaming step this many times as long (a slower CPU); "
                      "1 = off");
namespace {
using StreamClock = std::chrono::steady_clock;
thread_local bool t_streaming = false, t_in_step = false;
thread_local StreamClock::time_point t_stream_start;
std::atomic<bool> g_stream_logged{false};
// Per streaming call (test timing).
thread_local uint32_t t_steps = 0;
thread_local double t_longest_ms = 0, t_spun_ms = 0;
thread_local const char* t_longest = "";
thread_local uint32_t t_step_counts[8] = {};
std::atomic<uint64_t> g_stream_us{0};  // streaming time since the last TakeStreamMs (the thread that calls Swap)
double MsSince(StreamClock::time_point t0) {
  return std::chrono::duration<double, std::milli>(StreamClock::now() - t0).count();
}
template <typename Base>
std::string GuestString(Base base, uint32_t address) {
  std::string s;
  if (address < 0x80000000u) return s;
  for (uint32_t i = 0; i < 160; ++i) {
    const char c = char(REX_LOAD_U8(address + i));
    if (!c) break;
    s.push_back(c);
  }
  return s;
}
void StepDone(const char* name, uint32_t kind, StreamClock::time_point t0) {
  double ms = MsSince(t0);
  const double slow = REXCVAR_GET(outrun_test_stream_slow);
  if (slow > 1.0) {
    const auto spin_until = StreamClock::now() + std::chrono::duration<double, std::milli>(ms * (slow - 1.0));
    while (StreamClock::now() < spin_until) {
    }
    t_spun_ms += ms * (slow - 1.0);
    ms *= slow;
  }
  ++t_steps;
  if (kind < 8) ++t_step_counts[kind];
  if (ms > t_longest_ms) {
    t_longest_ms = ms;
    t_longest = name;
  }
}
}  // namespace

REX_HOOK_RAW(sub_8210A330) {
  const double log_ms = REXCVAR_GET(outrun_stream_log_ms);
  const uint32_t path = ctx.r3.u32;
  t_streaming = true;
  t_stream_start = StreamClock::now();
  t_steps = 0;
  t_longest_ms = t_spun_ms = 0;
  t_longest = "";
  std::memset(t_step_counts, 0, sizeof(t_step_counts));
  const std::string name = log_ms > 0 ? GuestString(base, path) : std::string();
  __imp__sub_8210A330(ctx, base);
  t_streaming = false;
  const double total = MsSince(t_stream_start);
  g_stream_us.fetch_add(uint64_t(total * 1000.0), std::memory_order_relaxed);
  if (log_ms <= 0) return;
  if (total < log_ms && t_longest_ms < log_ms) return;
  REXLOG_INFO("Stage streaming {}: {:.1f} ms this frame ({:.1f} spun), {} steps (a {} b {} c {} d {} e {}), "
              "longest {:.1f} ms ({})", name, total, t_spun_ms, t_steps, t_step_counts[0], t_step_counts[1],
              t_step_counts[2], t_step_counts[3], t_step_counts[4], t_longest_ms, t_longest);
}

// (Test) a file open that took longer than outrun_stream_log_ms: the opener waits for it.
void OpenTimed(std::chrono::steady_clock::time_point start) {
  const double log_ms = REXCVAR_GET(outrun_stream_log_ms);
  if (log_ms <= 0) return;
  const double ms = MsSince(start);
  if (ms >= log_ms) REXLOG_INFO("File reader: an open took {:.1f} ms{}", ms, t_streaming ? " (stage streaming)" : "");
}

namespace outrun {
// Streaming time (ms) on the thread that calls Swap (where streaming runs) since the last call (the renderer's long-frame log line).
double TakeStreamMs() { return double(g_stream_us.exchange(0, std::memory_order_relaxed)) / 1000.0; }
}  // namespace outrun

// The steps (test timing only; nothing changes with outrun_stream_log_ms 0 and outrun_test_stream_slow 1).
#define OUTRUN_STREAM_STEP(addr, kind, label)       \
  REX_HOOK_RAW(sub_##addr) {                         \
    if (!t_streaming || t_in_step) {                 \
      __imp__sub_##addr(ctx, base);                  \
      return;                                        \
    }                                                \
    t_in_step = true;                                \
    const auto t0 = StreamClock::now();              \
    __imp__sub_##addr(ctx, base);                    \
    t_in_step = false;                               \
    StepDone(label, kind, t0);                       \
  }
OUTRUN_STREAM_STEP(8210B018, 0, "a 8210B018")
OUTRUN_STREAM_STEP(8210ACC0, 1, "b 8210ACC0")
OUTRUN_STREAM_STEP(8210B4B0, 2, "c 8210B4B0")
OUTRUN_STREAM_STEP(8210AA50, 3, "d 8210AA50")
OUTRUN_STREAM_STEP(8210AB18, 4, "e 8210AB18")
#undef OUTRUN_STREAM_STEP

REX_HOOK_RAW(sub_821225B8) {
  __imp__sub_821225B8(ctx, base);
  if (!t_streaming) return;
  const double min_ms = REXCVAR_GET(outrun_stream_min_ms);
  if (min_ms <= 0 || ctx.f1.f64 <= 0) return;
  const double own =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_stream_start).count();
  if (own >= min_ms) return;
  uint32_t bits = REX_LOAD_U32(0x8209C42C);
  float budget;
  std::memcpy(&budget, &bits, 4);
  if (ctx.f1.f64 >= budget && !g_stream_logged.exchange(true))
    REXLOG_INFO("Stage streaming: frame already {:.1f} ms in (budget {:.1f} ms); loading goes on for up to "
                "{:.1f} ms a frame (outrun_stream_min_ms)", ctx.f1.f64, budget, min_ms);
  ctx.f1.f64 = 0.0;
}
