// The game's file reader loop, watched (Linux first-start hang, December 2026).
//
// OutRun reads its packed files (.gpz) on one reader thread (0x820FFD80): for each request it reads
// 32 KB at a time into the file object's buffer and calls zlib's inflate (sub_8223D5B8) until the
// requested number of bytes has come out (z_stream.avail_out == 0). It ignores inflate's result, so
// if the stream ends early or the data is bad, inflate never moves again and the thread spins for
// ever while the requester (0x820FFC70) spins waiting for it: the "stuck on the title after Start"
// form seen on the Steam Deck (8 December 2026, boot-r2old-12: both threads at 100 % of a core, the
// reader inside this loop).
//
// outrun_inflate_watch = 1 logs, once per stuck stream, what the stream and its file look like
// after 2000 calls that changed nothing (cheap: a few loads per call, no lock).
#include "generated/default/outrun_init.h"
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xfile.h>

#include <cstdint>
#include <string>

REXCVAR_DEFINE_INT32(outrun_inflate_watch, 1, "OutRun/Diagnostics",
                     "File reader: log a zlib stream that stops moving (1 = log once per stream, 0 = off)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {

struct StreamView {
  uint32_t next_in, avail_in, total_in, next_out, avail_out, total_out, msg, state;
  bool operator==(const StreamView& o) const {
    return next_in == o.next_in && avail_in == o.avail_in && next_out == o.next_out && avail_out == o.avail_out;
  }
};

StreamView Read(uint8_t* base, uint32_t strm) {
  StreamView v{};
  v.next_in = REX_LOAD_U32(strm + 0);
  v.avail_in = REX_LOAD_U32(strm + 4);
  v.total_in = REX_LOAD_U32(strm + 8);
  v.next_out = REX_LOAD_U32(strm + 12);
  v.avail_out = REX_LOAD_U32(strm + 16);
  v.total_out = REX_LOAD_U32(strm + 20);
  v.msg = REX_LOAD_U32(strm + 24);
  v.state = REX_LOAD_U32(strm + 28);
  return v;
}

std::string Hex(uint8_t* base, uint32_t address, uint32_t count) {
  std::string out;
  if (!address) return out;
  for (uint32_t i = 0; i < count; ++i) {
    char b[4];
    snprintf(b, sizeof(b), "%02X", REX_LOAD_U8(address + i));
    out += b;
  }
  return out;
}

thread_local uint32_t t_strm = 0;
thread_local StreamView t_last{};
thread_local uint32_t t_same = 0;

}  // namespace

REX_HOOK_RAW(sub_8223D5B8) {
  if (REXCVAR_GET(outrun_inflate_watch) <= 0) {
    __imp__sub_8223D5B8(ctx, base);
    return;
  }
  const uint32_t strm = ctx.r3.u32;
  const uint32_t caller = uint32_t(ctx.lr);
  __imp__sub_8223D5B8(ctx, base);
  if (!strm) return;
  const int32_t result = ctx.r3.s32;
  const StreamView now = Read(base, strm);
  if (strm == t_strm && now == t_last && now.avail_out != 0) {
    if (++t_same != 2000) return;
    // The reader's file object holds the z_stream at +16 (sub_820FFD80: r31 + 16).
    const uint32_t file = strm - 16;
    const uint32_t handle = REX_LOAD_U32(file + 8);
    std::string path = "?";
    uint64_t size = 0, position = 0;
    if (auto xf = REX_KERNEL_OBJECTS()->LookupObject<rex::system::XFile>(handle)) {
      path = xf->path();
      position = xf->position();
      size = xf->entry() ? xf->entry()->size() : 0;
    }
    const uint32_t mode = now.state ? REX_LOAD_U32(now.state + 0) : 0xFFFFFFFFu;
    std::string msg;
    if (now.msg) {
      for (uint32_t i = 0; i < 64; ++i) {
        const uint8_t c = REX_LOAD_U8(now.msg + i);
        if (!c) break;
        msg += char(c);
      }
    }
    REXLOG_ERROR(
        "File reader stuck: zlib stream {:08X} (caller {:08X}) returns {} with nothing moving for 2000 calls; mode {} "
        "msg '{}'; in {:08X} avail {} total {}; out {:08X} avail {} total {}; file object {:08X}: read so far {}, "
        "handle {:08X} '{}' size {} position {}, packed {}; input {} ...; buffer start {}",
        strm, caller, result, mode, msg, now.next_in, now.avail_in, now.total_in, now.next_out, now.avail_out,
        now.total_out, file, REX_LOAD_U32(file + 0), handle, path, size, position, REX_LOAD_U32(file + 12),
        Hex(base, now.next_in, 16), Hex(base, file + 72, 16));
    return;
  }
  t_strm = strm;
  t_last = now;
  t_same = 0;
}
