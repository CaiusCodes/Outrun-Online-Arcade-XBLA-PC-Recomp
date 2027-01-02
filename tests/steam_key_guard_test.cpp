// Steam desktop keys (steam_key_guard.h): with a pad connected, a reserved key that comes with a pad press
// is dropped; a real keyboard's key still acts after kAfterMs.
#include <iostream>
#include <rex/input/input.h>
#include "keyboard_context.h"

int main() {
  using namespace rex::input;
  namespace sk=outrun::steam_keys;
  // Steam's desktop keys: with a pad connected, a reserved key that comes with a pad press is dropped.
  sk::enabled=true;sk::padPresses.Clear();
  struct { uint16_t buttons=0; uint8_t left_trigger=0, right_trigger=0; } pad;
  sk::padPresses.Polled(0,pad.buttons,pad.left_trigger,pad.right_trigger,900);
  outrun::keyboard::ContextKeys steam;
  pad.buttons=X_INPUT_GAMEPAD_B;sk::padPresses.Polled(0,pad.buttons,pad.left_trigger,pad.right_trigger,1000);
  steam.Down(0x1B,false,1010,true);
  if(steam.Read(1030) || steam.Read(1071))return 30;              // B's Escape: held, then dropped.
  steam.Down(0x1B,false,1200,true);if(steam.Read(1300))return 31;  // its key repeat stays ignored
  steam.Up(0x1B);pad.buttons=0;sk::padPresses.Polled(0,pad.buttons,pad.left_trigger,pad.right_trigger,1300);
  steam.Down(0x1B,false,2000,true);                                // a real keyboard's Escape
  if(steam.Read(2059) || steam.Read(2061)!=X_INPUT_GAMEPAD_START || steam.Read(2500)!=X_INPUT_GAMEPAD_START)return 32;
  steam.Up(0x1B);if(steam.Read(2600))return 33;
  steam.Down(0x0D,false,3000,true);                                // key first, pad press seen 40 ms later
  pad.buttons=X_INPUT_GAMEPAD_A;sk::padPresses.Polled(0,pad.buttons,pad.left_trigger,pad.right_trigger,3040);
  if(steam.Read(3061))return 34;
  steam.Up(0x0D);pad.buttons=0;sk::padPresses.Polled(0,pad.buttons,pad.left_trigger,pad.right_trigger,3100);
  pad.right_trigger=255;sk::padPresses.Polled(0,pad.buttons,pad.left_trigger,pad.right_trigger,4000);          // trigger pulled
  steam.Down(0x20,true,4010,true);if(steam.Read(4100))return 35;
  steam.Up(0x20);
  steam.Down(0x1B,false,5000,true);steam.Up(0x1B);                 // a quick real tap still gives a pulse
  if(steam.Read(5061)!=X_INPUT_GAMEPAD_START)return 36;
  steam.Down(0x1B,false,6000);if(steam.Read(6000)!=X_INPUT_GAMEPAD_START)return 37; // unguarded: at once
  steam.Up(0x1B);
  if(sk::dropped.load()!=3)return 41;
  // Issue #19: the last pad dropped out at 10000; a helper's Escape 1.5 s later is dropped, one 3 s later acts.
  steam.Up(0x1B);steam.Read(9000);
  sk::NoteAllPadsLost(10000);
  if(!sk::AfterPadLoss(11500) || sk::AfterPadLoss(13000) || sk::AfterPadLoss(9999))return 42;
  steam.Down(0x1B,false,11500,true);if(steam.Read(11600))return 43;steam.Up(0x1B);
  steam.Down(0x1B,false,13100,true);if(steam.Read(13161)!=X_INPUT_GAMEPAD_START)return 44;steam.Up(0x1B);
  if(sk::droppedAfterLoss.load()!=1 || sk::dropped.load()!=3)return 45;
  sk::enabled=false;if(sk::Drop(11500,"Escape"))return 46;          // guard off: never dropped
  sk::enabled=true;
  std::cout<<"PASS: Steam desktop keys sent with a pad press are dropped; real keys still act\n";
  return 0;
}
