#pragma once
// Decision rules for two sounds the PC port cut off (callout_hold.cpp,
// voice_keep_confirm.cpp), kept free of guest memory so they can be tested.
//
// Adapted from darkuni/outrun-arcade-recomp src/callout_hold.cpp and
// src/voice_hooks.cpp, MIT licence:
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
#include <cstdint>
#include <unordered_map>

namespace outrun::audio {

// Song-title callout. After the radio pick the front end (state word
// 0x828934A0) waits in state 62 for its 75 loads, then falls through state 20
// into the stop of every menu voice; state 8 can fall into 62 the same way.
// On a 360 the loads take over a second, here almost none, so the callout was
// cut mid-word. The wait is kept until it has lasted at least hold_ms.
struct CalloutHold {
  uint32_t last_state = 0xFFFFFFFFu;
  int64_t since_ms = 0;  // first time state 62 or 20 was seen, 0 = not yet
};

constexpr bool CalloutWaitState(uint32_t state) { return state == 8 || state == 62 || state == 20; }

// Before the front-end call: whether to make one ready load read "not ready"
// for the length of this call. entry_ready: the load table's first status
// word is 3 (ready), so the game would leave the wait now.
inline bool CalloutHoldBefore(CalloutHold& h, uint32_t state, int64_t now_ms, int32_t hold_ms,
                              bool entry_ready) {
  h.last_state = state;
  if (!CalloutWaitState(state)) h.since_ms = 0;
  if ((state == 62 || state == 20) && h.since_ms == 0) h.since_ms = now_ms;
  return CalloutWaitState(state) && hold_ms > 0 && entry_ready &&
         (h.since_ms == 0 || now_ms - h.since_ms < hold_ms);
}

// After the call: a call that started in state 8 may have moved on to 62/20.
inline void CalloutHoldAfter(CalloutHold& h, uint32_t state_after, int64_t now_ms) {
  if ((state_after == 62 || state_after == 20) && h.since_ms == 0) h.since_ms = now_ms;
}

// Single Player confirm sound. 16 frames after the pick the game-mode task's
// init (return address 0x82100460 on the guest stack) stops every voice; on a
// 360 the confirm sound plays out. A Stop from that path is skipped for a
// voice started less than window_ms ago. Started = the voice's first property
// call (sub_82475578) since it was created or last stopped. (darkuni keys this
// on r5 == 1 at that call, but r5 is not an argument of the wrapper; in this
// build it holds 2 for the confirm sound, measured 28 November 2026.)
constexpr uint32_t kModeInitStopCaller = 0x82100460;
constexpr int64_t kKeepConfirmWindowMs = 600;

constexpr bool KeepConfirmSkipStop(bool enabled, int64_t started_ms, int64_t now_ms, bool from_mode_init,
                                   int64_t window_ms = kKeepConfirmWindowMs) {
  return enabled && started_ms != 0 && now_ms >= started_ms && now_ms - started_ms < window_ms &&
         from_mode_init;
}

// voice -> start time (ms); callers lock.
class VoiceStarts {
 public:
  // A property call on the voice: the first since creation or the last Stop
  // is its start. Returns true when it was recorded as a start.
  bool OnProperty(uint32_t voice, int64_t now_ms) { return started_.try_emplace(voice, now_ms).second; }
  void OnStopped(uint32_t voice) { started_.erase(voice); }
  int64_t StartedMs(uint32_t voice) const {
    const auto it = started_.find(voice);
    return it == started_.end() ? 0 : it->second;
  }

 private:
  std::unordered_map<uint32_t, int64_t> started_;
};

// Called by the sub_82475578 hook in audio_voice_properties.cpp
// (implemented in voice_keep_confirm.cpp).
void RecordVoiceProperty(uint32_t voice);

}  // namespace outrun::audio
