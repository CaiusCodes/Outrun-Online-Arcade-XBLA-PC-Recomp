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
#include <cstdint>
#include <mutex>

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

REX_HOOK_RAW(sub_820FF920) {
  const bool serial = REXCVAR_GET(outrun_reader_one_at_a_time);
  std::unique_lock<std::mutex> lock(g_open_mutex, std::defer_lock);
  if (serial) lock.lock();
  if (g_opening.fetch_add(1) > 0 && Log())
    REXLOG_WARN("File reader: two threads opening a file at the same moment");
  __imp__sub_820FF920(ctx, base);
  g_opening.fetch_sub(1);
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
  __imp__sub_82100058(ctx, base);
  g_submitting.fetch_sub(1);
}
