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
#include <condition_variable>
#include <thread>
namespace rex::input {
class OutrunControllerInput:public InputDriver {
 public:
  OutrunControllerInput():InputDriver(nullptr,0),pad_(nullptr,0){pad_.set_is_active_callback([this]{return overlayRead_||is_active();});}
  ~OutrunControllerInput()override{{std::lock_guard l(rumble_.m);rumble_.stop=true;}rumble_.cv.notify_all();if(rumble_.t.joinable())rumble_.t.join();{std::lock_guard l(reads_.m);reads_.stop=true;}reads_.ask.notify_all();reads_.done.notify_all();if(reads_.t.joinable())reads_.t.join();OutrunControllerInput* self=this;if(instance_.compare_exchange_strong(self,nullptr)){outrun::keyboard_prompt::SetPadSource(nullptr);outrun::bindings::SetPadReader(nullptr);}}
  X_STATUS Setup() override{const X_STATUS status=pad_.Setup();if(status==0){instance_=this;outrun::keyboard_prompt::SetPadSource(&Read);outrun::bindings::SetPadReader(&ReadFull);}return status;}
  // A connected steering wheel (wheel_input.h, Setup option) is player 1: the controllers move up one slot.
  // A controller call that waited (the SDK opens/closes a pad, or SDL's worker holds its joystick lock while it looks
  // for devices): logged with its time, at most once a second.
  template<class F>X_RESULT Timed(const char* what,uint32_t slot,F f){const auto t0=std::chrono::steady_clock::now();const X_RESULT r=f();const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();if(ms>8.0){static std::atomic<int64_t> last{-2000};const int64_t now=NowMs();if(now-last.exchange(now)>=1000)REXLOG_WARN("Input: controller {} (slot {}) waited {:.0f} ms",what,slot,ms);}return r;}
  X_RESULT GetState(uint32_t user,X_INPUT_STATE* state)override{const bool wheel=outrun::wheel::Present();const uint32_t slot=Slot(wheel,user);auto result=wheel&&user==0?WheelState(state):Timed("read",slot,[&]{return CachedRead(slot,state);});if(!(wheel&&user==0)&&result==X_ERROR_SUCCESS&&state&&slot<4)Remember(slot,*state);if(user==0&&!wheel&&result==X_ERROR_SUCCESS&&state)FoldOthers(slot,state);if(!wheel&&result==X_ERROR_SUCCESS&&state)TitleLead(user,slot,state);if(result==X_ERROR_SUCCESS&&state){state->gamepad.left_trigger=outrun::bindings::FullTrigger(state->gamepad.left_trigger);state->gamepad.right_trigger=outrun::bindings::FullTrigger(state->gamepad.right_trigger);}if(user<4){const auto bit=1u<<user;if(result==X_ERROR_SUCCESS){if(!(connected_.fetch_or(bit)&bit))NoteConnected(user,slot);if(state)outrun::steam_keys::padPresses.Polled(user,uint16_t(state->gamepad.buttons),state->gamepad.left_trigger,state->gamepad.right_trigger,std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());if(state)outrun::bindings::ApplyController(state);/* Button Mapping, races only */if(state && outrun::pointer::inputHeld)state->gamepad={};if(state)outrun::diagnostics::Input("controller",user,*state);}else if(connected_.fetch_and(~bit)&bit)NoteDisconnected(user,slot,connected_.load()==0);outrun::pointer::controllerConnected=connected_.load()!=0;}return result;}
  X_RESULT GetCapabilities(uint32_t u,uint32_t f,X_INPUT_CAPABILITIES* c)override{const bool wheel=outrun::wheel::Present();if(wheel&&u==0){if(!c)return X_ERROR_BAD_ARGUMENTS;*c={};c->type=XINPUT_DEVTYPE_GAMEPAD;c->sub_type=1;c->gamepad.buttons=0xF3FF;c->gamepad.left_trigger=c->gamepad.right_trigger=255;c->gamepad.thumb_lx=c->gamepad.thumb_ly=c->gamepad.thumb_rx=c->gamepad.thumb_ry=int16_t(0xFFC0);c->vibration.left_motor_speed=c->vibration.right_motor_speed=255;return X_ERROR_SUCCESS;}const uint32_t s=Slot(wheel,u);return Timed("capabilities",s,[&]{return pad_.GetCapabilities(s,f,c);});}
  // Player 1's rumble plays on the wheel (during races, wheel_input.cpp).
  X_RESULT SetState(uint32_t u,X_INPUT_VIBRATION* v)override{const bool wheel=outrun::wheel::Present();if(wheel&&u==0){if(!v)return X_ERROR_BAD_ARGUMENTS;outrun::wheel::Rumble(uint16_t(v->left_motor_speed),uint16_t(v->right_motor_speed));return X_ERROR_SUCCESS;}if(!v)return X_ERROR_BAD_ARGUMENTS;const uint32_t s=Slot(wheel,u);if(s>=4)return pad_.SetState(s,v);return QueueRumble(s,*v);}
  // (The game itself never asks for keystrokes; the controllers keep their player numbers. The wheel gives none.)
  X_RESULT GetKeystroke(uint32_t u,uint32_t f,X_INPUT_KEYSTROKE* k)override{if(!outrun::wheel::Present())return Timed("keystroke",u,[&]{return pad_.GetKeystroke(u,f,k);});if(u==0)return X_ERROR_EMPTY;if(u!=0xFF&&u>=4)return X_ERROR_BAD_ARGUMENTS;const auto r=pad_.GetKeystroke(u==0xFF?0xFF:u-1,f,k);if(r!=X_ERROR_SUCCESS||!k)return r;if(k->user_index>=3)return X_ERROR_EMPTY;k->user_index=uint8_t(k->user_index+1);return r;}
  void OnWindowAvailable(ui::Window* w)override{pad_.OnWindowAvailable(w);}
  // The overlays' pad (keyboard_prompt::PadButtons): the SDL state as the game
  // sees it, without this driver's logging, held-input blanking or Steam key
  // tracking, so a press there is not also counted as one for the game.
  static bool Read(unsigned user,unsigned short* buttons,short* lx,short* ly){X_INPUT_STATE state{};if(OverlayState(user,&state)!=X_ERROR_SUCCESS)return false;*buttons=uint16_t(state.gamepad.buttons);*lx=int16_t(state.gamepad.thumb_lx);*ly=int16_t(state.gamepad.thumb_ly);return true;}
 // Button Mapping's capture: every input, as read (no bindings, no blanking).
  static bool ReadFull(unsigned user,X_INPUT_STATE* state){return state&&OverlayState(user,state)==X_ERROR_SUCCESS;}
 private:
  // Rumble goes to the SDK from a thread of its own. After a pad comes or goes, SDL's joystick worker looks for devices
  // several times over a few seconds, holding SDL's joystick lock 110-160 ms each time; the SDK's rumble call
  // (SDL_RumbleGamepad) waits for that lock, and the game asks for rumble every frame, so each scan stalled a race
  // frame by as long (pad pulled or plugged mid-race: 115-180 ms hitches). The game now only leaves the latest rumble
  // per slot here and gets that slot's last result back (one frame old); the thread passes it on as the SDK did.
  struct RumbleQueue{std::mutex m;std::condition_variable cv;std::array<X_INPUT_VIBRATION,4> want{};uint32_t dirty=0;bool stop=false;std::array<std::atomic<X_RESULT>,4> result{};std::thread t;};
  X_RESULT QueueRumble(uint32_t s,const X_INPUT_VIBRATION& v){
    {std::lock_guard l(rumble_.m);if(rumble_.stop)return X_ERROR_DEVICE_NOT_CONNECTED;rumble_.want[s]=v;rumble_.dirty|=1u<<s;
     if(!rumble_.t.joinable()){for(auto& r:rumble_.result)r=X_ERROR_DEVICE_NOT_CONNECTED;rumble_.t=std::thread([this]{RumbleLoop();});}}
    rumble_.cv.notify_one();return rumble_.result[s].load();}
  void RumbleLoop(){
    for(;;){std::unique_lock l(rumble_.m);rumble_.cv.wait(l,[this]{return rumble_.dirty!=0||rumble_.stop;});if(rumble_.stop)return;
      const uint32_t d=rumble_.dirty;rumble_.dirty=0;auto w=rumble_.want;l.unlock();
      for(uint32_t s=0;s<4;++s)if(d>>s&1)rumble_.result[s]=Timed("rumble",s,[&]{return pad_.SetState(s,&w[s]);});}}
  RumbleQueue rumble_;
  // The game's controller reads go through a reader thread for the same reason: the SDK opens or closes a pad that
  // came or went inside its read (SDL_OpenGamepad / SDL_CloseGamepad wait for SDL's joystick lock), and holds its
  // controller lock meanwhile. The thread reads all four slots when asked; the game waits for that (normally well under
  // a millisecond; reads within 1 ms share one), but while the thread is caught in such a wait the game takes the last
  // states read (at most one wait of 3 ms), so a pad coming or going costs no race frame.
  struct ReadCache{std::mutex m;std::condition_variable ask,done;uint64_t asked=0,served=0;bool busy=false,stop=false;std::chrono::steady_clock::time_point busySince{},servedAt{};std::array<X_RESULT,4> res{};std::array<X_INPUT_STATE,4> st{};std::thread t;};
  X_RESULT CachedRead(uint32_t s,X_INPUT_STATE* out){
    if(s>=4)return out?pad_.GetState(s,out):X_ERROR_BAD_ARGUMENTS;
    std::unique_lock l(reads_.m);if(reads_.stop)return X_ERROR_DEVICE_NOT_CONNECTED;
    if(!reads_.t.joinable()){for(auto& r:reads_.res)r=X_ERROR_DEVICE_NOT_CONNECTED;reads_.t=std::thread([this]{ReadLoop();});}
    const auto now=std::chrono::steady_clock::now();
    const bool fresh=reads_.served>0&&!reads_.busy&&reads_.asked==reads_.served&&now-reads_.servedAt<std::chrono::milliseconds(1);
    const bool stuck=reads_.busy&&now-reads_.busySince>std::chrono::milliseconds(2);
    if(!fresh&&!stuck){const uint64_t want=++reads_.asked;reads_.ask.notify_one();reads_.done.wait_for(l,std::chrono::milliseconds(3),[&]{return reads_.served>=want||reads_.stop;});}
    if(out)*out=reads_.st[s];return reads_.res[s];}
  uint32_t CachedMask(){CachedRead(0,nullptr);std::lock_guard l(reads_.m);uint32_t m=0;for(uint32_t i=0;i<4;++i)if(reads_.res[i]==X_ERROR_SUCCESS)m|=1u<<i;return m;}
  void ReadLoop(){
    for(;;){std::unique_lock l(reads_.m);reads_.ask.wait(l,[this]{return reads_.asked>reads_.served||reads_.stop;});if(reads_.stop)return;
      const uint64_t target=reads_.asked;reads_.busy=true;reads_.busySince=std::chrono::steady_clock::now();l.unlock();
      std::array<X_RESULT,4> r{};std::array<X_INPUT_STATE,4> st{};
      Timed("read (reader thread)",0,[&]{for(uint32_t i=0;i<4;++i)r[i]=pad_.GetState(i,&st[i]);return X_RESULT(0);});
      l.lock();reads_.res=r;reads_.st=st;reads_.served=target;reads_.busy=false;reads_.servedAt=std::chrono::steady_clock::now();l.unlock();reads_.done.notify_all();}}
  ReadCache reads_;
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
  uint32_t Slot(bool wheel,uint32_t user){const uint32_t p=wheel&&user>0&&user<4?user-1:user;return outrun::bindings::PadsPlayerOne()?outrun::bindings::PadSlot(Connected(),p,wheel?-1:lead_.load()):p;}
  // The title takes Start (or A) from any pad, but only player 1 is signed in: another player's press opened
  // "You are not signed in to a gamer profile ... Press A to continue" and that player then had no saves
  // (3rd of 3 pads, found 28 Dec 2026, 0.9.4 too). The pad that presses Start or A on the title becomes player 1
  // (PadSlot's lead) until it is unplugged; its press is held back from its old player number, and the next poll
  // of player 1 reads it from the new pad.
  void TitleLead(uint32_t user,uint32_t slot,X_INPUT_STATE* state){
    if(user==0||user>=4||!outrun::bindings::PadsPlayerOne()||!outrun::pointer::titleActive.load())return;
    const uint16_t b=uint16_t(state->gamepad.buttons);if(!(b&0x1010u))return;
    const int before=int(Slot(false,0));lead_=int(slot);
    REXLOG_INFO("Title: the controller read as player {} pressed {}: it is player 1 now (pad slot {}, was slot {})",user+1,(b&0x0010u)?"Start":"A",slot,before);
    state->gamepad.buttons=uint16_t(b&~0x1010u);
  }
  // The connected SDL slots (bit i = slot i), looked up at most every 200 ms; nothing to do while no pad is open.
  uint32_t Connected(){if(rex::input::sdl::ConnectedGamepadCount()<=0){mask_=0;return 0;}const int64_t now=NowMs();if(now-maskAt_.load()<200)return mask_.load();maskAt_=now;const uint32_t m=CachedMask();mask_=m;return m;}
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
      if(!have)have=CachedRead(i,&other)==X_ERROR_SUCCESS;
      if(have)outrun::bindings::FoldInto(*state,other);
    }
  }
  // Issue #19: the reporter's virtual pad dropped out, even mid-race. Each disconnect says how long the pad was
  // there and what it was holding (a pad that vanishes with a trigger or button held points at its helper app
  // or driver, not a loose cable); a reconnect says how long it was gone. With no pad left, Escape/Enter and
  // menu clicks are ignored for a moment (steam_key_guard.h).
  void NoteConnected(uint32_t user,uint32_t slot){
    const int64_t now=NowMs();const int64_t lost=lostAt_[user].exchange(0);connectedAt_[user]=now;
    if(lost)REXLOG_INFO("Controller {} connected (pad slot {}), back after {:.1f} s",user+1,slot,(now-lost)/1000.0);
    else REXLOG_INFO("Controller {} connected",user+1);
  }
  void NoteDisconnected(uint32_t user,uint32_t slot,bool none){
    const int64_t now=NowMs();lostAt_[user]=now;
    X_INPUT_STATE s{};int64_t at=0;
    if(slot<4){std::lock_guard lock(lastLock_);s=last_[slot];at=lastAt_[slot];}
    const uint16_t b=uint16_t(s.gamepad.buttons);const unsigned rt=s.gamepad.right_trigger,lt=s.gamepad.left_trigger;
    const bool held=b||rt>=64||lt>=64;
    REXLOG_INFO("Controller {} disconnected (pad slot {}) after {:.1f} s; last read {} ms before: buttons {:04X}, RT {}, LT {} - {}",
                user+1,slot,connectedAt_[user]?(now-connectedAt_[user])/1000.0:0.0,at?now-at:-1,b,rt,lt,
                held?"it went with input held: its helper app or driver dropped it":"unplugged, switched off or its driver dropped it");
    if(none){outrun::steam_keys::NoteAllPadsLost(now);REXLOG_INFO("No controller left: Escape, Enter and menu clicks in the next {} s are ignored (a helper app's keys)",outrun::steam_keys::kLostGraceMs/1000);}
  }
  static int64_t NowMs(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
  // The wheel as player 1's pad; untouched while the game's input is held, as the SDL driver does.
  X_RESULT WheelState(X_INPUT_STATE* state){outrun::wheel::Pad p;if(!outrun::wheel::Read(&p))return X_ERROR_DEVICE_NOT_CONNECTED;if(!state)return X_ERROR_SUCCESS;*state={};state->packet_number=p.packet;if(overlayRead_||is_active()){state->gamepad.buttons=p.buttons;state->gamepad.left_trigger=p.lt;state->gamepad.right_trigger=p.rt;state->gamepad.thumb_lx=p.lx;}return X_ERROR_SUCCESS;}
  inline static thread_local bool overlayRead_=false;
  inline static std::atomic<OutrunControllerInput*> instance_{nullptr};sdl::SDLInputDriver pad_;std::atomic<uint32_t> connected_{0};std::atomic<uint32_t> mask_{0};std::atomic<int64_t> maskAt_{-1000};std::atomic<int> lead_{-1};std::array<std::atomic<int64_t>,4> lostAt_{};std::array<std::atomic<int64_t>,4> connectedAt_{};std::mutex lastLock_;std::array<X_INPUT_STATE,4> last_{};std::array<int64_t,4> lastAt_{-1000,-1000,-1000,-1000};
};
}
