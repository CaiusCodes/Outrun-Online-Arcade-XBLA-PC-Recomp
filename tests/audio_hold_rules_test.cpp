// Callout hold and keep-confirm decisions (src/audio_hold_rules.h).
#include "audio_hold_rules.h"
#include <iostream>
using namespace outrun::audio;
int main() {
  // Callout: outside the wait states nothing is held and the timer resets.
  CalloutHold h;
  if (CalloutHoldBefore(h, 5, 100, 1000, true)) return 1;
  if (h.since_ms != 0) return 2;
  // State 8 with loads ready: held, timer not started until 62/20 is seen.
  if (!CalloutHoldBefore(h, 8, 200, 1000, true)) return 3;
  if (h.since_ms != 0) return 4;
  CalloutHoldAfter(h, 62, 200);
  if (h.since_ms != 200) return 5;
  // State 62: held until hold_ms has passed since 62 was first seen.
  if (!CalloutHoldBefore(h, 62, 700, 1000, true)) return 6;
  if (!CalloutHoldBefore(h, 62, 1199, 1000, true)) return 7;
  if (CalloutHoldBefore(h, 62, 1200, 1000, true)) return 8;
  if (CalloutHoldBefore(h, 20, 1300, 1000, true)) return 9;  // same wait, not restarted
  // Loads not ready yet: the game waits by itself, nothing to hold.
  CalloutHold g;
  if (CalloutHoldBefore(g, 62, 50, 1000, false)) return 10;
  if (g.since_ms != 50) return 11;
  // 0 = off.
  CalloutHold off;
  if (CalloutHoldBefore(off, 62, 10, 0, true)) return 12;
  // Leaving the wait resets; a new pick holds again.
  if (CalloutHoldBefore(h, 3, 1400, 1000, true) || h.since_ms != 0) return 13;
  if (!CalloutHoldBefore(h, 62, 5000, 1000, true) || h.since_ms != 5000) return 14;

  // Keep confirm: only a stop from the mode init, within 600 ms of the start.
  static_assert(KeepConfirmSkipStop(true, 1000, 1599, true));
  static_assert(!KeepConfirmSkipStop(true, 1000, 1600, true));
  static_assert(!KeepConfirmSkipStop(true, 1000, 1100, false));
  static_assert(!KeepConfirmSkipStop(false, 1000, 1100, true));
  static_assert(!KeepConfirmSkipStop(true, 0, 100, true));     // never started
  static_assert(!KeepConfirmSkipStop(true, 2000, 1000, true));  // clock went back
  // Voice starts: first property call since creation or the last Stop.
  VoiceStarts s;
  if (!s.OnProperty(0x40001000, 500) || s.StartedMs(0x40001000) != 500) return 15;
  if (s.OnProperty(0x40001000, 900) || s.StartedMs(0x40001000) != 500) return 16;  // fades keep the start
  if (s.StartedMs(0x40002000) != 0) return 17;
  s.OnStopped(0x40001000);
  if (s.StartedMs(0x40001000) != 0 || !s.OnProperty(0x40001000, 2000) || s.StartedMs(0x40001000) != 2000) return 18;
  std::cout << "PASS: callout hold states 8/62/20, hold time, not-ready, off, reset; keep-confirm window, caller and voice starts\n";
  return 0;
}
