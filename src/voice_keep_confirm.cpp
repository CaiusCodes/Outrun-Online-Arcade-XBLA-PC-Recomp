// Single Player confirm sound (outrun_keep_confirm).
//
// Adapted from darkuni/outrun-arcade-recomp src/voice_hooks.cpp, MIT licence:
//   Copyright (c) 2026 darkuni
//   Permission is hereby granted, free of charge, to any person obtaining a copy
//   of this software and associated documentation files (the "Software"), to deal
//   in the Software without restriction, including without limitation the rights
//   to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
//   copies of the Software, and to permit persons to whom the Software is
//   furnished to do so, subject to the following conditions:
//   The above copyright notice and this permission notice shall be included in all
//   copies or substantial portions of the Software.
//   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
//   IMPLIED. Full text: packaging/licenses/LICENSE-darkuni-outrun-arcade-recomp.txt.
//
// Picking Single Player plays the confirm sound; 16 frames later the game-mode
// task's init stops every voice and cut it off. On a 360 it plays out. The
// game's voice Stop wrapper sub_82475728 skips a stop for a voice started less
// than 600 ms ago when the mode init (0x82100460) is on the guest call stack;
// the voice ends on its own and is released as usual. A voice's start is its
// first property call (sub_82475578, hooked in audio_voice_properties.cpp)
// since it was created or last stopped (audio_hold_rules.h).
#include "generated/default/outrun_init.h"
#include "audio_hold_rules.h"
#include <rex/hook.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <chrono>
#include <mutex>

REXCVAR_DEFINE_BOOL(outrun_keep_confirm, true, "OutRun",
                    "Let the Single Player confirm sound finish instead of being cut by the game-mode "
                    "setup, as on the Xbox 360")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(outrun_voice_trace, false, "OutRun",
                    "Diagnostic: log voice starts and stops around the Single Player confirm sound")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {
std::mutex g_mutex;
outrun::audio::VoiceStarts g_starts;

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

bool StackAddress(uint32_t a) { return a >= 0x40000000u && a < 0xFFFF0000u && (a & 3) == 0; }

// Whether `want` is the link register or among the first `depth` saved return
// addresses of the guest stack (back chain at [sp], saved LR at chain - 8).
bool CalledFrom(PPCContext& ctx, uint8_t* base, uint32_t want, int depth) {
  if (uint32_t(ctx.lr) == want) return true;
  const uint32_t sp0 = ctx.r1.u32;
  uint32_t sp = sp0;
  for (int i = 0; i < depth && StackAddress(sp); ++i) {
    const uint32_t next = REX_LOAD_U32(sp);
    if (!StackAddress(next) || next <= sp || next - sp > 0x10000 || next - sp0 > 0x80000) break;
    const uint32_t ret = REX_LOAD_U32(next - 8);
    if (ret == want) return true;
    if (ret < 0x82000000u || ret >= 0x82B20000u) break;
    sp = next;
  }
  return false;
}
}  // namespace

namespace outrun::audio {
void RecordVoiceProperty(uint32_t voice) {
  bool started;
  {
    std::lock_guard lock(g_mutex);
    started = g_starts.OnProperty(voice, NowMs());
  }
  if (started && REXCVAR_GET(outrun_voice_trace)) REXLOG_INFO("[keep_confirm] start voice={:08X}", voice);
}
}  // namespace outrun::audio

REX_HOOK_RAW(sub_82475728) {
  const uint32_t voice = ctx.r3.u32;
  const bool enabled = REXCVAR_GET(outrun_keep_confirm);
  const bool trace = REXCVAR_GET(outrun_voice_trace);
  int64_t started = 0;
  {
    std::lock_guard lock(g_mutex);
    started = g_starts.StartedMs(voice);
  }
  const int64_t now = NowMs();
  const bool from_init = (enabled || trace) &&
                         CalledFrom(ctx, base, outrun::audio::kModeInitStopCaller, 8);
  const bool skip = outrun::audio::KeepConfirmSkipStop(enabled, started, now, from_init);
  if (trace)
    REXLOG_INFO("[keep_confirm] stop voice={:08X} lr={:08X} age={} mode_init={}{}", voice, uint32_t(ctx.lr),
                started ? now - started : -1, from_init, skip ? " SKIPPED (keep confirm)" : "");
  if (!skip) __imp__sub_82475728(ctx, base);
  else ctx.r3.u64 = 0;  // S_OK; the voice plays out and is released normally
  // Either way the next sound on this voice is a new start.
  std::lock_guard lock(g_mutex);
  g_starts.OnStopped(voice);
}
