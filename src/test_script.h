#pragma once
// Test driver for background renderer checks: a scripted controller on the
// keyboard slot, read inside the game, so a test copy can reach a race in a
// small unfocused window with no input sent to the desktop. Off unless
// outrun_test_script is set (never in a release config).
//
// Script: comma-separated "<seconds>:<button>" taps (150 ms),
// "<seconds>+:<button>" holds from then on and "<from>-<to>:<button>" holds
// between two times, timed from the first poll.
// Buttons: start a b x y up down left right rt lt lb rb back dleft dright lsleft
// lsright rsup rsdown rsleft rsright, and key=<name> (a keyboard key, SDK name). "<seconds>:@<x>/<y>" moves
// the menu pointer once to that point of the 1280x720 canvas, as a mouse
// hover there would (menu_pointer.cpp), without touching the desktop cursor;
// the overlays see it as the mouse (pointer::testCursor). "<seconds>:!<x>/<y>"
// clicks there. "<seconds>:mark" makes one player-log bug mark, as F8 does
// (player_log.cpp), so a background run can test it without focus.
// "<seconds>:rdc" captures the next frame with RenderDoc when it is attached
// (gpu_native_rdc_capture); "<seconds>:trace" traces the next frame into the
// log (gpu_native_trace_frame = -1; native renderer only).
//
// outrun_test_route (e.g. "RLRL") picks the forks: from 40 game seconds into
// stage k the pad nudges to that side (0.9 s in every 4.5, so the car drifts
// over without scraping the wall at the split), timed from the stage's
// checkpoint, which the countdown hold (gpu_native_test_timer) sees as the
// time going up.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <rex/cvar.h>
#include <rex/input/input.h>
#include <rex/ui/keybinds.h>
#include <array>
#include "menu_pointer.h"

REXCVAR_DECLARE(std::string, outrun_test_script);
REXCVAR_DECLARE(std::string, outrun_test_input_file);
REXCVAR_DECLARE(std::string, outrun_test_route);
REXCVAR_DECLARE(bool, outrun_test_script_steps);
// The game's 60 Hz steps since boot (native_gpu.cpp): with outrun_test_script_steps the script's
// times are game time (steps / 60), so a run's inputs land on the same steps every time.
extern std::atomic<uint64_t> g_game_steps;

// From the countdown hold (native_gpu.cpp): checkpoints passed (-1 until the
// countdown is found) and game seconds since the last one (or since it was found).
extern std::atomic<int> g_test_checkpoints;
extern std::atomic<double> g_test_stage_seconds;

namespace outrun::test_script {
inline std::atomic<bool> markRequested{false};  // (read by player_log.cpp)
// Keys held by the script's "key=<name>" steps (SDK key names, as outrun.toml's
// keybind_*): input_bindings.cpp counts them as pressed, so Button Mapping's
// race keys and key capture can be tested without sending keys to the desktop.
inline std::array<std::atomic<bool>, 256> testKeys{};
// "freeze=<name>": hold the game on its current frame and shoot it once per outrun_test_freeze_ai value
// (native_gpu.cpp, at Swap: the script stops while the game takes no steps). Set name, then the flag.
inline std::string freezeName;
inline std::atomic<bool> freezeRequested{false};
struct Step {
  double at;
  double until;  // end of the press; infinite for "+" holds
  std::string button;
};

inline std::vector<Step> Parse(const std::string& text) {
  std::vector<Step> steps;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t end = text.find(',', pos);
    if (end == std::string::npos) end = text.size();
    const std::string item = text.substr(pos, end - pos);
    const size_t colon = item.find(':');
    if (colon != std::string::npos) {
      std::string when = item.substr(0, colon);
      const double at = std::atof(when.c_str());
      double until = at + 0.15;
      const size_t dash = when.find('-', 1);
      if (!when.empty() && when.back() == '+') until = 1e30;
      else if (dash != std::string::npos) until = std::atof(when.c_str() + dash + 1);
      steps.push_back({at, until, item.substr(colon + 1)});
    }
    pos = end + 1;
  }
  return steps;
}

// Test screenshot of the presenter's output, "shot=<name>": set by
// test_capture.cpp (the game only, so the unit tests need not link it).
inline void (*shotHandler)(const std::string& name) = nullptr;
// "open=<box>" (open=updates: Help & Options > Check for Updates' box), for the
// update tests: set by update_prompt.cpp.
inline void (*openHandler)(const std::string& name) = nullptr;
// "name=<text>" types <text> into the open Multiplayer Options name box and
// presses Accept (the pad cannot type): set by multiplayer_options.cpp.
inline void (*nameHandler)(const std::string& text) = nullptr;
// "menu=<row>=<value>": a Graphics/Display/Textures card row changed as the
// menu previews it (live settings, window size, image filter): set by pc_menu.cpp.
inline void (*menuHandler)(size_t row, uint32_t value) = nullptr;
// "vpad=<n>": n SDL virtual gamepads plugged in (0 pulls them all; plug/pull tests): set by player_log.cpp.
inline void (*vpadHandler)(int count) = nullptr;
// "config=<A-H>": the game's Controls > Configuration set (issue #19 tests): set by input_bindings.cpp.
inline void (*configHandler)(int config) = nullptr;

// outrun_test_driver: drives the race by itself (test_driver.cpp), after the script's own presses.
inline void (*driveHandler)(rex::input::X_INPUT_STATE& state) = nullptr;

// outrun_test_input_file: new lines appended to the file become steps timed
// from when they are read (checked every 100 ms), for scripts driven live
// over SSH. Returns the steps added since the last call.
inline void ReadLiveFile(const std::string& path, double now, std::vector<Step>& steps, std::vector<bool>& moved) {
  static std::chrono::steady_clock::time_point last{};
  static long offset = 0;
  static std::string partial;
  const auto t = std::chrono::steady_clock::now();
  if (t - last < std::chrono::milliseconds(100)) return;
  last = t;
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return;
  if (std::fseek(f, 0, SEEK_END) == 0 && std::ftell(f) < offset) offset = 0;  // truncated: start again
  std::fseek(f, offset, SEEK_SET);
  char buffer[4096];
  size_t n;
  while ((n = std::fread(buffer, 1, sizeof(buffer), f)) > 0) {
    offset += long(n);
    partial.append(buffer, n);
  }
  std::fclose(f);
  size_t eol;
  while ((eol = partial.find('\n')) != std::string::npos) {
    std::string line = partial.substr(0, eol);
    partial.erase(0, eol + 1);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.empty()) continue;
    for (Step s : Parse(line)) {
      s.at += now;
      if (s.until < 1e29) s.until += now;
      steps.push_back(s);
      moved.push_back(false);
    }
  }
}

// Fills `state` from the script; false when no script is set.
inline bool Read(rex::input::X_INPUT_STATE* state) {
  static const std::string text = REXCVAR_GET(outrun_test_script);
  static const std::string live = REXCVAR_GET(outrun_test_input_file);
  if ((text.empty() && live.empty()) || !state) return false;
  static std::vector<Step> steps = Parse(text);
  static std::vector<bool> moved(steps.size());
  static const auto start = std::chrono::steady_clock::now();
  static uint32_t packet = 0;
  static const bool by_steps = REXCVAR_GET(outrun_test_script_steps);
  static const uint64_t step0 = g_game_steps.load(std::memory_order_relaxed);
  const double now = by_steps ? double(g_game_steps.load(std::memory_order_relaxed) - step0) / 60.0
                              : std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  if (!live.empty()) ReadLiveFile(live, now, steps, moved);
  *state = {};
  state->packet_number = ++packet;
  uint16_t buttons = 0;
  std::array<bool, 256> keys{};
  for (size_t i = 0; i < steps.size(); ++i) {
    const Step& s = steps[i];
    if (s.button.rfind("shot=", 0) == 0) {
      if (!moved[i] && now >= s.at) { moved[i] = true; if (shotHandler) shotHandler(s.button.substr(5)); }
      continue;
    }
    if (s.button.rfind("hover=", 0) == 0) {  // hover=XxY: the mouse moved to canvas point X,Y (1280x720)
      if (!moved[i] && now >= s.at) {
        moved[i] = true;
        float x = 0, y = 0;
        if (std::sscanf(s.button.c_str() + 6, "%fx%f", &x, &y) == 2) outrun::pointer::Move(x, y);
      }
      continue;
    }
    if (s.button.rfind("open=", 0) == 0) {
      if (!moved[i] && now >= s.at) { moved[i] = true; if (openHandler) openHandler(s.button.substr(5)); }
      continue;
    }
    if (s.button.rfind("name=", 0) == 0) {
      if (!moved[i] && now >= s.at) { moved[i] = true; if (nameHandler) nameHandler(s.button.substr(5)); }
      continue;
    }
    if (s.button.rfind("menu=", 0) == 0) {  // menu=row=value, mid-run
      if (!moved[i] && now >= s.at) {
        moved[i] = true;
        const size_t eq = s.button.find('=', 5);
        if (eq != std::string::npos && menuHandler)
          menuHandler(size_t(std::atoi(s.button.c_str() + 5)), uint32_t(std::atoi(s.button.c_str() + eq + 1)));
      }
      continue;
    }
    if (s.button.rfind("vpad=", 0) == 0) {  // vpad=n, mid-run
      if (!moved[i] && now >= s.at) { moved[i] = true; if (vpadHandler) vpadHandler(std::atoi(s.button.c_str() + 5)); }
      continue;
    }
    if (s.button.rfind("config=", 0) == 0) {  // config=F, mid-run
      if (!moved[i] && now >= s.at) {
        moved[i] = true;
        const int c = s.button.size() > 7 ? (s.button[7] | 0x20) - 'a' : -1;
        if (c >= 0 && c < 8 && configHandler) configHandler(c);
      }
      continue;
    }
    if (s.button.rfind("cvar=", 0) == 0) {  // cvar=name=value, mid-run
      if (!moved[i] && now >= s.at) {
        moved[i] = true;
        const size_t eq = s.button.find('=', 5);
        if (eq != std::string::npos) rex::cvar::SetFlagByName(s.button.substr(5, eq - 5), s.button.substr(eq + 1));
      }
      continue;
    }
    if (s.button.rfind("freeze=", 0) == 0) {
      if (!moved[i] && now >= s.at) {
        moved[i] = true;
        if (!freezeRequested.load()) { freezeName = s.button.substr(7); freezeRequested = true; }
      }
      continue;
    }
    if (s.button == "mark") {
      if (!moved[i] && now >= s.at) { moved[i] = true; markRequested = true; }
      continue;
    }
    if (s.button == "rdc" || s.button == "trace") {  // one RenderDoc capture / a frame trace into the log, next frame
      if (!moved[i] && now >= s.at) {
        moved[i] = true;
        if (s.button == "rdc") rex::cvar::SetFlagByName("gpu_native_rdc_capture", "true");
        else rex::cvar::SetFlagByName("gpu_native_trace_frame", "-1");
      }
      continue;
    }
    if (!s.button.empty() && (s.button[0] == '@' || s.button[0] == '!')) {
      if (!moved[i] && now >= s.at) {
        moved[i] = true;
        const size_t slash = s.button.find('/');
        if (slash != std::string::npos) {
          const float x = float(std::atof(s.button.c_str() + 1)), y = float(std::atof(s.button.c_str() + slash + 1));
          if (s.button[0] == '!') outrun::pointer::Push({x, y, false});
          else outrun::pointer::Move(x, y);
          outrun::pointer::testCursor = {x, y};
        }
      }
      continue;
    }
    if (now < s.at || now > s.until) continue;
    const std::string& b = s.button;
    if (b.rfind("key=", 0) == 0) {
      const auto vk = unsigned(rex::ui::ParseVirtualKey(b.substr(4)));
      if (vk && vk < keys.size()) keys[vk] = true;
      continue;
    }
    if (b == "start") buttons |= rex::input::X_INPUT_GAMEPAD_START;
    else if (b == "a") buttons |= rex::input::X_INPUT_GAMEPAD_A;
    else if (b == "b") buttons |= rex::input::X_INPUT_GAMEPAD_B;
    else if (b == "x") buttons |= rex::input::X_INPUT_GAMEPAD_X;
    else if (b == "y") buttons |= rex::input::X_INPUT_GAMEPAD_Y;
    else if (b == "up") { buttons |= rex::input::X_INPUT_GAMEPAD_DPAD_UP; state->gamepad.thumb_ly = 32767; }
    else if (b == "down") { buttons |= rex::input::X_INPUT_GAMEPAD_DPAD_DOWN; state->gamepad.thumb_ly = -32767; }
    else if (b == "left") { buttons |= rex::input::X_INPUT_GAMEPAD_DPAD_LEFT; state->gamepad.thumb_lx = -32767; }
    else if (b == "right") { buttons |= rex::input::X_INPUT_GAMEPAD_DPAD_RIGHT; state->gamepad.thumb_lx = 32767; }
    else if (b == "rt") state->gamepad.right_trigger = 255;
    else if (b == "lt") state->gamepad.left_trigger = 255;
    // The D-pad or a stick alone, the shoulders and Back (Button Mapping tests).
    else if (b == "lb") buttons |= rex::input::X_INPUT_GAMEPAD_LEFT_SHOULDER;
    else if (b == "rb") buttons |= rex::input::X_INPUT_GAMEPAD_RIGHT_SHOULDER;
    else if (b == "back") buttons |= rex::input::X_INPUT_GAMEPAD_BACK;
    else if (b == "dleft") buttons |= rex::input::X_INPUT_GAMEPAD_DPAD_LEFT;
    else if (b == "dright") buttons |= rex::input::X_INPUT_GAMEPAD_DPAD_RIGHT;
    else if (b == "lsleft") state->gamepad.thumb_lx = -32767;
    else if (b == "lsright") state->gamepad.thumb_lx = 32767;
    else if (b == "rsup") state->gamepad.thumb_ry = 32767;
    else if (b == "rsdown") state->gamepad.thumb_ry = -32767;
    else if (b == "rsleft") state->gamepad.thumb_rx = -32767;
    else if (b == "rsright") state->gamepad.thumb_rx = 32767;
  }
  for (size_t k = 0; k < keys.size(); ++k) testKeys[k].store(keys[k], std::memory_order_relaxed);
  // Forks: nudge to the route's side through the second half of each stage.
  static const std::string route = REXCVAR_GET(outrun_test_route);
  const int cp = g_test_checkpoints.load(std::memory_order_relaxed);
  const double stage_s = g_test_stage_seconds.load(std::memory_order_relaxed);
  if (cp >= 0 && size_t(cp) < route.size() && stage_s >= 40.0 && std::fmod(stage_s, 4.5) < 0.9) {
    if (route[cp] == 'L' || route[cp] == 'l') {
      buttons |= rex::input::X_INPUT_GAMEPAD_DPAD_LEFT;
      state->gamepad.thumb_lx = -32767;
    } else if (route[cp] == 'R' || route[cp] == 'r') {
      buttons |= rex::input::X_INPUT_GAMEPAD_DPAD_RIGHT;
      state->gamepad.thumb_lx = 32767;
    }
  }
  state->gamepad.buttons = buttons;
  if (driveHandler) driveHandler(*state);
  return true;
}
}  // namespace outrun::test_script
