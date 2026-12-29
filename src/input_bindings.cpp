// Button Mapping at run time: see input_bindings.h / input_bindings_core.h.
#include "input_bindings.h"
#include "keyboard_context.h"
#include "menu_pointer.h"
#include "test_script.h"
#include <rex/cvar.h>
#include <rex/input/input.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/ui/keybinds.h>
#include <array>
#include <atomic>
#include <chrono>
#include <fstream>
#include <mutex>
#include <sstream>

REXCVAR_DEFINE_BOOL(outrun_pads_player1, true, "OutRun",
                    "Player 1 is the first connected controller whatever its XInput slot, and in races the other "
                    "controllers drive too (issue #19: a pedal on an x360ce / XOutput pad). Off = player numbers "
                    "follow the XInput slots, as before");

namespace outrun::bindings {
namespace {
std::mutex mutex;
DeviceBindings keyboard, controller;
std::filesystem::path file;
// Quick reads for the input polls: does either device have custom bindings?
std::atomic<bool> keyboardCustom{false}, controllerCustom{false};

// The game's settings block (sub_82192DA0, setting 5: Configuration, a byte).
constexpr uint32_t kConfigByte = 0x82A831A8 + 234;

std::array<std::atomic<bool>, 256> down{};
std::array<std::atomic<int64_t>, 256> pressedAt{};
constexpr int64_t kTapMs = 60;  // a tap shorter than a poll still reaches the game

int64_t Now() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

// The keys outrun.toml (keybind_*) and the keyboard wrapper give a pad input.
std::vector<uint16_t> KeysFor(Pad pad) {
  std::vector<const char*> cvars;
  std::vector<uint16_t> keys;
  switch (pad) {
    case kA: keys.push_back(0x20); cvars = {"keybind_a"}; break;  // Space
    case kB: keys.push_back(0x08); cvars = {"keybind_b"}; break;  // Backspace
    case kX: cvars = {"keybind_x"}; break;
    case kY: cvars = {"keybind_y"}; break;
    case kLB: cvars = {"keybind_left_shoulder"}; break;
    case kRB: cvars = {"keybind_right_shoulder"}; break;
    case kLT: cvars = {"keybind_left_trigger"}; break;
    case kRT: cvars = {"keybind_right_trigger"}; break;
    case kBack: cvars = {"keybind_back"}; break;
    case kLS: cvars = {"keybind_lstick_press"}; break;
    case kRS: cvars = {"keybind_rstick_press"}; break;
    case kDUp: cvars = {"keybind_dpad_up"}; break;
    case kDDown: cvars = {"keybind_dpad_down"}; break;
    case kDLeft: cvars = {"keybind_dpad_left"}; break;
    case kDRight: cvars = {"keybind_dpad_right"}; break;
    // The SDK steers with the D-pad keys too (and the wrapper mirrors them onto the stick).
    case kLSLeft: cvars = {"keybind_lstick_left", "keybind_dpad_left"}; break;
    case kLSRight: cvars = {"keybind_lstick_right", "keybind_dpad_right"}; break;
    case kLSUp: cvars = {"keybind_lstick_up", "keybind_dpad_up"}; break;
    case kLSDown: cvars = {"keybind_lstick_down", "keybind_dpad_down"}; break;
    case kRSLeft: cvars = {"keybind_rstick_left"}; break;
    case kRSRight: cvars = {"keybind_rstick_right"}; break;
    case kRSUp: cvars = {"keybind_rstick_up"}; break;
    case kRSDown: cvars = {"keybind_rstick_down"}; break;
    default: break;
  }
  for (const char* name : cvars)
    for (const auto& one : SplitList(rex::cvar::GetFlagByName(name))) {
      const auto vk = uint16_t(rex::ui::ParseVirtualKey(one));
      if (vk >= 0x08) keys.push_back(vk);  // not the mouse buttons
    }
  return keys;
}
}  // namespace

std::string KeyFileName(uint16_t vk) {
  vk = NormalizeKey(vk);
  std::string name = rex::ui::VirtualKeyToString(rex::ui::VirtualKey(vk));
  if (vk == 0x0D) name = "Return";  // not NumpadEnter
  if (name.empty()) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%02X", vk);
    name = buffer;
  }
  return name;
}

std::string KeyLabel(uint16_t vk) {
  const std::string name = KeyFileName(vk);
  static const std::pair<const char*, const char*> kFriendly[] = {
      {"Control", "Ctrl"},      {"PageUp", "Page Up"},  {"PageDown", "Page Down"}, {"CapsLock", "Caps Lock"},
      {"LBracket", "["},        {"RBracket", "]"},      {"Backtick", "`"},         {"Minus", "-"},
      {"Plus", "="},            {"Comma", ","},         {"Period", "."},           {"Semicolon", ";"},
      {"Slash", "/"},           {"Backslash", "\\"},    {"Quote", "'"},            {"NumpadPlus", "Num +"},
      {"NumpadMinus", "Num -"}, {"NumpadStar", "Num *"}, {"NumpadSlash", "Num /"}, {"Return", "Enter"},
      {"NumLock", "Num Lock"},  {"ScrollLock", "Scroll Lock"}, {"PrintScreen", "Print Screen"}};
  for (const auto& [from, to] : kFriendly)
    if (name == from) return to;
  if (name.rfind("Numpad", 0) == 0) return "Num " + name.substr(6);
  return name;
}

uint16_t ParseKey(const std::string& name) {
  if (name.rfind("0x", 0) == 0) return uint16_t(std::strtoul(name.c_str(), nullptr, 16));
  return uint16_t(rex::ui::ParseVirtualKey(name));
}

void Load(const std::filesystem::path& folder) {
  std::lock_guard lock(mutex);
  file = folder / "input-bindings.toml";
  keyboard = {};
  controller = {};
  std::ifstream in(file, std::ios::binary);
  if (in) {
    std::stringstream text;
    text << in.rdbuf();
    const std::string contents = text.str().substr(0, 16384);
    ParseFile(contents, keyboard, controller, [](const std::string& name) { return ParseKey(name); });
    REXLOG_INFO("Button Mapping: loaded {} (keyboard {}, controller {})", file.string(),
                keyboard.custom ? "custom" : "default", controller.custom ? "custom" : "default");
  }
  keyboardCustom = keyboard.custom;
  controllerCustom = controller.custom;
}

bool Save(std::string& error) {
  std::string text;
  std::filesystem::path target;
  {
    std::lock_guard lock(mutex);
    target = file;
    text = FormatFile(keyboard, controller, [](uint16_t vk) { return KeyFileName(vk); });
  }
  if (target.empty()) {
    error = "no settings folder";
    return false;
  }
  auto temp = target;
  temp += ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out || !(out << text) || !out.flush()) {
      error = "could not write " + temp.string();
      return false;
    }
  }
  std::error_code ec;
  std::filesystem::rename(temp, target, ec);
  if (ec) {
    std::filesystem::remove(temp, ec);
    error = "could not replace " + target.string();
    return false;
  }
  REXLOG_INFO("Button Mapping: saved {}", target.string());
  return true;
}

DeviceBindings Keyboard() {
  std::lock_guard lock(mutex);
  return keyboard;
}
DeviceBindings Controller() {
  std::lock_guard lock(mutex);
  return controller;
}
DeviceBindings ShownKeyboard(int config) {
  auto d = Keyboard();
  return d.custom ? d : DefaultKeyboard(config, KeysFor);
}
DeviceBindings ShownController(int config) {
  auto d = Controller();
  return d.custom ? d : DefaultPad(config);
}
void Set(const DeviceBindings& k, const DeviceBindings& c) {
  std::lock_guard lock(mutex);
  keyboard = k;
  controller = c;
  keyboardCustom = k.custom;
  controllerCustom = c.custom;
}

int GameConfig() {
  auto* state = rex::system::kernel_state();
  if (!state || !state->emulator() || !state->emulator()->memory()) return 0;
  const auto* byte = state->emulator()->memory()->TranslateVirtual(kConfigByte);
  const int value = byte ? int(int8_t(*byte)) : 0;
  return value >= 0 && value < 8 ? value : 0;
}
namespace {
// Background tests, "config=<A-H>" (test_script.h): the game's Configuration set as its Controls screen does.
[[maybe_unused]] const bool configHook = (outrun::test_script::configHandler = [](int config) {
  auto* state = rex::system::kernel_state();
  if (!state || !state->emulator() || !state->emulator()->memory()) return;
  if (auto* byte = state->emulator()->memory()->TranslateVirtual(kConfigByte)) *byte = uint8_t(config);
  REXLOG_INFO("Test script: Configuration {}", char('A' + config));
}, true);
}  // namespace

void KeyDown(uint16_t vk) {
  vk = NormalizeKey(vk);
  if (vk >= down.size()) return;
  if (!down[vk].exchange(true)) pressedAt[vk] = Now();
}
void KeyUp(uint16_t vk) {
  vk = NormalizeKey(vk);
  if (vk < down.size()) down[vk] = false;
}
void ClearKeys() {
  for (auto& d : down) d = false;
  for (auto& p : pressedAt) p = 0;
}
bool KeyHeld(uint16_t vk) {
  vk = NormalizeKey(vk);
  if (vk >= down.size()) return false;
  return down[vk].load() || outrun::test_script::testKeys[vk].load() || (pressedAt[vk].load() && Now() - pressedAt[vk].load() < kTapMs);
}

namespace {
std::atomic<int64_t> carDrawnAt{0};
std::atomic<bool> raceWas{false};
}  // namespace
void NoteCarDrawn() { carDrawnAt.store(Now(), std::memory_order_relaxed); }
bool RaceNow() {
  return Now() - carDrawnAt.load(std::memory_order_relaxed) < 250 && !outrun::keyboard::menuActive.load() &&
         !outrun::pointer::titleActive.load();
}
bool RaceActive() {
  const bool race = Now() - carDrawnAt.load(std::memory_order_relaxed) < 250 && !outrun::keyboard::menuActive.load() &&
                    !outrun::pointer::titleActive.load();
  if (race != raceWas.exchange(race) && (keyboardCustom.load() || controllerCustom.load()))
    REXLOG_INFO("Button Mapping: race input {} (Configuration {})", race ? "mapped (race)" : "as is (menu)",
                char('A' + GameConfig()));
  return race;
}

namespace {
PadState FromX(const rex::input::X_INPUT_STATE& s) {
  PadState p;
  p.buttons = uint16_t(s.gamepad.buttons);
  p.lt = s.gamepad.left_trigger;
  p.rt = s.gamepad.right_trigger;
  p.lx = int16_t(s.gamepad.thumb_lx);
  p.ly = int16_t(s.gamepad.thumb_ly);
  p.rx = int16_t(s.gamepad.thumb_rx);
  p.ry = int16_t(s.gamepad.thumb_ry);
  return p;
}
void ToX(const PadState& p, rex::input::X_INPUT_STATE& s) {
  s.gamepad.buttons = p.buttons;
  s.gamepad.left_trigger = p.lt;
  s.gamepad.right_trigger = p.rt;
  s.gamepad.thumb_lx = p.lx;
  s.gamepad.thumb_ly = p.ly;
  s.gamepad.thumb_rx = p.rx;
  s.gamepad.thumb_ry = p.ry;
}
}  // namespace

bool ApplyController(rex::input::X_INPUT_STATE* state) {
  if (!state || !controllerCustom.load() || !RaceActive()) return false;
  const DeviceBindings d = Controller();
  const PadState in = FromX(*state);
  // Start always pauses; Back keeps its own job unless it drives an action.
  uint16_t pass = in.buttons & kBitStart;
  if (!Bound(d, kBack)) pass |= in.buttons & kBitBack;
  ToX(Synthesize(PadAmounts(d, in), GameConfig(), pass), *state);
  return true;
}

bool PadsPlayerOne() { return REXCVAR_GET(outrun_pads_player1); }
void FoldInto(rex::input::X_INPUT_STATE& into, const rex::input::X_INPUT_STATE& from) {
  PadState p = FromX(into);
  FoldPad(p, FromX(from));
  ToX(p, into);
}

bool ApplyKeyboard(rex::input::X_INPUT_STATE* state, uint16_t startBits) {
  if (!state || !keyboardCustom.load() || !RaceActive()) return false;
  const DeviceBindings d = Keyboard();
  std::array<float, kActionCount> amount{};
  for (int a = 0; a < kActionCount; ++a)
    for (uint16_t key : d.slots[a])
      if (key && KeyHeld(key)) amount[a] = 1;
  ToX(Synthesize(amount, GameConfig(), startBits & (kBitStart | kBitBack)), *state);
  return true;
}
namespace {
std::atomic<PadReader> padReader{nullptr};
}
void SetPadReader(PadReader reader) { padReader = reader; }
bool ReadPad(unsigned user, rex::input::X_INPUT_STATE* state) {
  if (user == 0 && outrun::test_script::Read(state)) return true;
  const PadReader reader = padReader.load();
  return reader && reader(user, state);
}
}  // namespace outrun::bindings
