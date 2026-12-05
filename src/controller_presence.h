#pragma once
#include <rex/input/sdl/sdl_input_driver.h>
#include <rex/logging.h>
#include "menu_pointer.h"
#include "audio_diagnostics.h"
#include "steam_key_guard.h"
#include <chrono>
namespace rex::input {
class OutrunControllerInput:public InputDriver {
 public:
  OutrunControllerInput():InputDriver(nullptr,0),pad_(nullptr,0){pad_.set_is_active_callback([this]{return is_active();});}
  X_STATUS Setup() override{return pad_.Setup();}
  X_RESULT GetState(uint32_t user,X_INPUT_STATE* state)override{auto result=pad_.GetState(user,state);if(user<4){const auto bit=1u<<user;if(result==X_ERROR_SUCCESS){if(!(connected_.fetch_or(bit)&bit))REXLOG_INFO("Controller {} connected",user+1);if(state)outrun::steam_keys::padPresses.Polled(user,uint16_t(state->gamepad.buttons),state->gamepad.left_trigger,state->gamepad.right_trigger,std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());if(state && outrun::pointer::inputHeld)state->gamepad={};if(state)outrun::diagnostics::Input("controller",user,*state);}else if(connected_.fetch_and(~bit)&bit)REXLOG_INFO("Controller {} disconnected",user+1);outrun::pointer::controllerConnected=connected_.load()!=0;}return result;}
  X_RESULT GetCapabilities(uint32_t u,uint32_t f,X_INPUT_CAPABILITIES* c)override{return pad_.GetCapabilities(u,f,c);}
  X_RESULT SetState(uint32_t u,X_INPUT_VIBRATION* v)override{return pad_.SetState(u,v);}
  X_RESULT GetKeystroke(uint32_t u,uint32_t f,X_INPUT_KEYSTROKE* k)override{return pad_.GetKeystroke(u,f,k);}
  void OnWindowAvailable(ui::Window* w)override{pad_.OnWindowAvailable(w);}
 private:sdl::SDLInputDriver pad_;std::atomic<uint32_t> connected_{0};
};
}
