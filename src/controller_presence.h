#pragma once
#include <rex/input/sdl/sdl_input_driver.h>
#include <rex/logging.h>
#include "menu_pointer.h"
#include "audio_diagnostics.h"
#include "steam_key_guard.h"
#include "keyboard_prompt.h"
#include "input_bindings.h"
#include "wheel_input.h"
#include <atomic>
#include <array>
#include <chrono>
#include <mutex>
namespace rex::input {
class OutrunControllerInput:public InputDriver {
 public:
  OutrunControllerInput():InputDriver(nullptr,0),pad_(nullptr,0){pad_.set_is_active_callback([this]{return overlayRead_||is_active();});}
  ~OutrunControllerInput()override{OutrunControllerInput* self=this;if(instance_.compare_exchange_strong(self,nullptr)){outrun::keyboard_prompt::SetPadSource(nullptr);outrun::bindings::SetPadReader(nullptr);}}
  X_STATUS Setup() override{const X_STATUS status=pad_.Setup();if(status==0){instance_=this;outrun::keyboard_prompt::SetPadSource(&Read);outrun::bindings::SetPadReader(&ReadFull);}return status;}
  // A connected steering wheel (wheel_input.h, Setup option) is player 1: the controllers move up one slot.
  X_RESULT GetState(uint32_t user,X_INPUT_STATE* state)override{const bool wheel=outrun::wheel::Present();const uint32_t slot=Slot(wheel,user);auto result=wheel&&user==0?WheelState(state):pad_.GetState(slot,state);if(!(wheel&&user==0)&&result==X_ERROR_SUCCESS&&state&&slot<4)Remember(slot,*state);if(user==0&&!wheel&&result==X_ERROR_SUCCESS&&state)FoldOthers(slot,state);if(user<4){const auto bit=1u<<user;if(result==X_ERROR_SUCCESS){if(!(connected_.fetch_or(bit)&bit))REXLOG_INFO("Controller {} connected",user+1);if(state)outrun::steam_keys::padPresses.Polled(user,uint16_t(state->gamepad.buttons),state->gamepad.left_trigger,state->gamepad.right_trigger,std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());if(state)outrun::bindings::ApplyController(state);/* Button Mapping, races only */if(state && outrun::pointer::inputHeld)state->gamepad={};if(state)outrun::diagnostics::Input("controller",user,*state);}else if(connected_.fetch_and(~bit)&bit)REXLOG_INFO("Controller {} disconnected",user+1);outrun::pointer::controllerConnected=connected_.load()!=0;}return result;}
  X_RESULT GetCapabilities(uint32_t u,uint32_t f,X_INPUT_CAPABILITIES* c)override{const bool wheel=outrun::wheel::Present();if(wheel&&u==0){if(!c)return X_ERROR_BAD_ARGUMENTS;*c={};c->type=XINPUT_DEVTYPE_GAMEPAD;c->sub_type=1;c->gamepad.buttons=0xF3FF;c->gamepad.left_trigger=c->gamepad.right_trigger=255;c->gamepad.thumb_lx=c->gamepad.thumb_ly=c->gamepad.thumb_rx=c->gamepad.thumb_ry=int16_t(0xFFC0);c->vibration.left_motor_speed=c->vibration.right_motor_speed=255;return X_ERROR_SUCCESS;}return pad_.GetCapabilities(Slot(wheel,u),f,c);}
  // Player 1's rumble plays on the wheel (during races, wheel_input.cpp).
  X_RESULT SetState(uint32_t u,X_INPUT_VIBRATION* v)override{const bool wheel=outrun::wheel::Present();if(wheel&&u==0){if(!v)return X_ERROR_BAD_ARGUMENTS;outrun::wheel::Rumble(uint16_t(v->left_motor_speed),uint16_t(v->right_motor_speed));return X_ERROR_SUCCESS;}return pad_.SetState(Slot(wheel,u),v);}
  // (The game itself never asks for keystrokes; the controllers keep their player numbers. The wheel gives none.)
  X_RESULT GetKeystroke(uint32_t u,uint32_t f,X_INPUT_KEYSTROKE* k)override{if(!outrun::wheel::Present())return pad_.GetKeystroke(u,f,k);if(u==0)return X_ERROR_EMPTY;if(u!=0xFF&&u>=4)return X_ERROR_BAD_ARGUMENTS;const auto r=pad_.GetKeystroke(u==0xFF?0xFF:u-1,f,k);if(r!=X_ERROR_SUCCESS||!k)return r;if(k->user_index>=3)return X_ERROR_EMPTY;k->user_index=uint8_t(k->user_index+1);return r;}
  void OnWindowAvailable(ui::Window* w)override{pad_.OnWindowAvailable(w);}
  // The overlays' pad (keyboard_prompt::PadButtons): the SDL state as the game
  // sees it, without this driver's logging, held-input blanking or Steam key
  // tracking, so a press there is not also counted as one for the game.
  static bool Read(unsigned user,unsigned short* buttons,short* lx,short* ly){X_INPUT_STATE state{};if(OverlayState(user,&state)!=X_ERROR_SUCCESS)return false;*buttons=uint16_t(state.gamepad.buttons);*lx=int16_t(state.gamepad.thumb_lx);*ly=int16_t(state.gamepad.thumb_ly);return true;}
 // Button Mapping's capture: every input, as read (no bindings, no blanking).
  static bool ReadFull(unsigned user,X_INPUT_STATE* state){return state&&OverlayState(user,state)==X_ERROR_SUCCESS;}
 private:
  // While any ImGui popup is open the SDK holds the game's input: the SDL
  // driver reports every pad as untouched (and stops pumping its events).
  // Multiplayer Options is such a popup and reads its own pad presses, so the
  // overlays' reads (UI thread) are let through; the game's reads, on its own
  // threads, still see the pads untouched.
  static X_RESULT OverlayState(unsigned user,X_INPUT_STATE* state){auto* self=instance_.load();if(!self)return X_ERROR_DEVICE_NOT_CONNECTED;overlayRead_=true;const bool wheel=outrun::wheel::Present();const X_RESULT result=wheel&&user==0?self->WheelState(state):self->pad_.GetState(self->Slot(wheel,user),state);overlayRead_=false;return result;}
  // The SDL slot of game player `user` (one lower while a wheel is player 1). Issue #19: the SDK numbers an
  // XInput pad by its XInput slot, so a lone x360ce / XOutput pad (ViGEmBus, often slot 2 or later) was player
  // 2 and a race started with the keyboard or mouse ignored its pedal; player 1 is now the first connected pad
  // (input_bindings_core.h PadSlot; outrun_pads_player1 = false keeps the XInput numbering).
  uint32_t Slot(bool wheel,uint32_t user){const uint32_t p=wheel&&user>0&&user<4?user-1:user;return outrun::bindings::PadsPlayerOne()?outrun::bindings::PadSlot(Connected(),p):p;}
  // The connected SDL slots (bit i = slot i), looked up at most every 200 ms; nothing to do while no pad is open.
  uint32_t Connected(){if(rex::input::sdl::ConnectedGamepadCount()<=0){mask_=0;return 0;}const int64_t now=NowMs();if(now-maskAt_.load()<200)return mask_.load();maskAt_=now;uint32_t m=0;for(uint32_t i=0;i<4;++i){X_INPUT_CAPABILITIES c{};if(pad_.GetCapabilities(i,0,&c)==X_ERROR_SUCCESS)m|=1u<<i;}mask_=m;return m;}
  // Each slot's last state as read for the game, so folding it into player 1 does not take the SDK's "changed"
  // mark (the packet number) from that slot's own player.
  void Remember(uint32_t slot,const X_INPUT_STATE& s){std::lock_guard lock(lastLock_);last_[slot]=s;lastAt_[slot]=NowMs();}
  // In a race the other pads also drive player 1 (OutRun has one local player): a pedal on a second virtual pad
  // works when the race was started from the keyboard, the mouse or the first pad.
  void FoldOthers(uint32_t own,X_INPUT_STATE* state){
    if(!outrun::bindings::PadsPlayerOne()||!outrun::bindings::RaceNow())return;
    const uint32_t m=Connected()&~(1u<<own);if(!m)return;
    const int64_t now=NowMs();
    for(uint32_t i=0;i<4;++i){
      if(!(m>>i&1))continue;
      X_INPUT_STATE other{};bool have=false;
      {std::lock_guard lock(lastLock_);if(now-lastAt_[i]<100){other=last_[i];have=true;}}
      // Not read by the game lately (its player is not polled): read it here.
      if(!have)have=pad_.GetState(i,&other)==X_ERROR_SUCCESS;
      if(have)outrun::bindings::FoldInto(*state,other);
    }
  }
  static int64_t NowMs(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
  // The wheel as player 1's pad; untouched while the game's input is held, as the SDL driver does.
  X_RESULT WheelState(X_INPUT_STATE* state){outrun::wheel::Pad p;if(!outrun::wheel::Read(&p))return X_ERROR_DEVICE_NOT_CONNECTED;if(!state)return X_ERROR_SUCCESS;*state={};state->packet_number=p.packet;if(overlayRead_||is_active()){state->gamepad.buttons=p.buttons;state->gamepad.left_trigger=p.lt;state->gamepad.right_trigger=p.rt;state->gamepad.thumb_lx=p.lx;}return X_ERROR_SUCCESS;}
  inline static thread_local bool overlayRead_=false;
  inline static std::atomic<OutrunControllerInput*> instance_{nullptr};sdl::SDLInputDriver pad_;std::atomic<uint32_t> connected_{0};std::atomic<uint32_t> mask_{0};std::atomic<int64_t> maskAt_{-1000};std::mutex lastLock_;std::array<X_INPUT_STATE,4> last_{};std::array<int64_t,4> lastAt_{-1000,-1000,-1000,-1000};
};
}
