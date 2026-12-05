#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include "button_pulse.h"
#include "steam_key_guard.h"

namespace outrun::keyboard {
inline std::atomic<bool> menuActive{false};
// Written on the guest scheduler thread; host key events read only menuActive.
// Script instances remain allocated while dormant, so their hashes alone do
// not establish that a menu is open. Use actual native menu-input polling.
inline bool menuPolled=false;
inline void MenuInputPolled() { menuPolled=true; }
class ContextKeys {
 public:
  static int Index(uint16_t key) {
    switch(key) { case 0x1B:return 0; case 0x08:return 1;
      case 0x0D:return 2; case 0x20:return 3; default:return -1; }
  }
  // guarded: a pad is connected and Steam may be sending this key for a pad button (steam_key_guard.h);
  // the press waits kAfterMs and is dropped if a pad press came with it.
  void Down(uint16_t key, bool menu, int64_t now, bool guarded = false) {
    const auto index = Index(key);
    // down_ (not held_): a dropped press stays down, so its key repeats are ignored too.
    if (index < 0 || down_[index].load()) return;
    // Latch until release: opening Pause while holding Esc must not turn the
    // same press into B and immediately close it. Enter still starts the title.
    const uint16_t button = index == 0 ? (menu ? 0x2000 : 0x0010) :
        index == 1 ? 0x2000 : index == 2 ? (menu ? 0x1000 : 0x0010) : 0x1000;
    buttons_[index].store(button);
    down_[index].store(true);
    if (guarded) { pendingAt_[index].store(now); return; }
    held_[index].store(true);
    pulse_.Press(button, now);
  }
  void Up(uint16_t key) {
    const auto i=Index(key);
    if(i>=0){held_[i].store(false);down_[i].store(false);}
  }
  uint16_t Read(int64_t now) {
    for(size_t i=0;i<pendingAt_.size();++i) {
      int64_t at=pendingAt_[i].load();
      if(!at || now<at+steam_keys::kAfterMs)continue;
      if(!pendingAt_[i].compare_exchange_strong(at,0))continue;
      if(steam_keys::padPresses.Coincides(at)) {
        steam_keys::NoteDropped(i==0?"Escape":i==1?"Backspace":i==2?"Enter":"Space");
        continue;
      }
      pulse_.Press(buttons_[i].load(),now);
      if(down_[i].load())held_[i].store(true);
    }
    uint16_t result=pulse_.Read(now);
    for(size_t i=0;i<held_.size();++i)if(held_[i].load())result|=buttons_[i].load();
    return result;
  }
  void Clear() {
    for(auto& held:held_)held.store(false);
    for(auto& down:down_)down.store(false);
    for(auto& at:pendingAt_)at.store(0);
    pulse_.Clear();
  }
 private:
  std::array<std::atomic<bool>,4> held_{};
  std::array<std::atomic<uint16_t>,4> buttons_{};
  std::array<std::atomic<bool>,4> down_{};
  std::array<std::atomic<int64_t>,4> pendingAt_{};
  ButtonPulse pulse_;
};
}
