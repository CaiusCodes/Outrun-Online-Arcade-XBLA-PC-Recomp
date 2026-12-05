#pragma once
#include <array>
#include <atomic>
#include <cstdint>

// Steam's controller layouts can send keys and mouse clicks for pad buttons while the game also reads the
// pad itself. The Deck's Desktop Configuration does so whenever the game was not started by Steam: B =
// Escape, A = Enter, Y = Space, RT/LT = left/right click. Our keyboard aliases (Escape/Enter = Start in a
// race) then paused the race on B. Such a key or click arrives together with a pad press; a real keyboard's
// does not. While a pad is connected the wrapper holds the reserved keys and menu clicks for kAfterMs and
// drops them if a pad press came within kBeforeMs before or kAfterMs after them.
namespace outrun::steam_keys {
inline std::atomic<bool> enabled{true};  // Linux and Windows (Steam has these layouts on both).
constexpr int64_t kBeforeMs = 100;  // A pad press is seen at the game's next poll (up to 2 frames late).
constexpr int64_t kAfterMs = 60;

class PadPresses {
 public:
  // Called with each successful pad poll; records the time of new presses (a button going down, or a
  // trigger passing a quarter or nearly full pull, where Steam's trigger click fires).
  void Polled(uint32_t user, uint16_t buttons, uint8_t lt, uint8_t rt, int64_t now) {
    if (user >= 4) return;
    auto& old = last_[user];
    const uint16_t pressed = buttons & ~old.buttons;
    const bool trigger = Crossed(old.lt, lt) || Crossed(old.rt, rt);
    old = {buttons, lt, rt};
    if (pressed || trigger) Record(now);
  }
  // A pad press within [time - kBeforeMs, time + kAfterMs].
  bool Coincides(int64_t time) const {
    for (const auto& press : presses_) {
      const int64_t t = press.load();
      if (t >= time - kBeforeMs && t <= time + kAfterMs) return true;
    }
    return false;
  }
  void Clear() { for (auto& press : presses_) press.store(kNever); last_ = {}; }

 private:
  static constexpr int64_t kNever = INT64_MIN / 4;
  static bool Crossed(uint8_t before, uint8_t now) {
    return (before < 64 && now >= 64) || (before < 240 && now >= 240);
  }
  void Record(int64_t now) { presses_[next_.fetch_add(1) % presses_.size()].store(now); }
  struct State { uint16_t buttons = 0; uint8_t lt = 0, rt = 0; };
  std::array<State, 4> last_{};
  std::array<std::atomic<int64_t>, 8> presses_{kNever, kNever, kNever, kNever, kNever, kNever, kNever, kNever};
  std::atomic<uint32_t> next_{0};
};
inline PadPresses padPresses;
inline bool Active(bool padConnected) { return enabled.load() && padConnected; }
// Dropped keys and clicks, logged from the game thread (keyboard_context.cpp).
inline std::atomic<uint32_t> dropped{0};
inline std::atomic<const char*> lastDropped{""};
inline void NoteDropped(const char* what) { lastDropped.store(what); dropped.fetch_add(1); }
}  // namespace outrun::steam_keys
