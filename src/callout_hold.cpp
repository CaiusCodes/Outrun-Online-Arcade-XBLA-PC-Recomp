// Song-title callout after the radio pick (outrun_callout_hold_ms).
//
// Adapted from darkuni/outrun-arcade-recomp src/callout_hold.cpp, MIT licence:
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
// The front end's state machine sub_82152968 (state word 0x828934A0) waits in
// state 62 until all 75 entries of the load table at 0x8280FC8C (stride 44,
// status 3 = ready) are done, then falls through state 20 into the stop of
// every menu voice, which cut the "SPLASH WAVE"-style callout. While the wait
// is shorter than outrun_callout_hold_ms, entry 0 reads "not ready" (2) for the
// length of the call only, so the game waits a few more frames as it would
// for a slow load. Rules in audio_hold_rules.h.
#include "generated/default/outrun_init.h"
#include "audio_hold_rules.h"
#include <rex/hook.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <chrono>

REXCVAR_DEFINE_INT32(outrun_callout_hold_ms, 1000, "OutRun",
                     "Minimum wait after the song pick before the front end stops the menu sounds, so "
                     "the song-title callout plays out as on the Xbox 360 (0 = off)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(outrun_callout_trace, false, "OutRun",
                    "Diagnostic: log front-end state changes and the song-title callout hold")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {
constexpr uint32_t kStateWord = 0x828934A0;
constexpr uint32_t kLoadEntry0 = 0x8280FC8C;  // status word of load table entry 0
constexpr uint32_t kReady = 3, kNotReady = 2;
outrun::audio::CalloutHold g_hold;  // (front-end thread only)
bool g_holding = false;

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
}  // namespace

REX_HOOK_RAW(sub_82152968) {
  const uint32_t state = REX_LOAD_U32(kStateWord);
  const int64_t now = NowMs();
  const bool trace = REXCVAR_GET(outrun_callout_trace);
  if (trace && state != g_hold.last_state) REXLOG_INFO("[callout_hold] front-end state {}", state);
  const int32_t hold_ms = REXCVAR_GET(outrun_callout_hold_ms);
  const bool hold = outrun::audio::CalloutHoldBefore(g_hold, state, now, hold_ms,
                                                     REX_LOAD_U32(kLoadEntry0) == kReady);
  if (hold) {
    REX_STORE_U32(kLoadEntry0, kNotReady);
    if (trace && !g_holding) REXLOG_INFO("[callout_hold] holding in state {} (loads ready)", state);
  } else if (g_holding && trace) {
    REXLOG_INFO("[callout_hold] released in state {} after {} ms", state,
                g_hold.since_ms ? now - g_hold.since_ms : 0);
  }
  g_holding = hold;
  __imp__sub_82152968(ctx, base);
  if (hold && REX_LOAD_U32(kLoadEntry0) == kNotReady) REX_STORE_U32(kLoadEntry0, kReady);
  outrun::audio::CalloutHoldAfter(g_hold, REX_LOAD_U32(kStateWord), now);
}
