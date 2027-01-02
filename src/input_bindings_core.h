#pragma once
// Button Mapping (docs/CONTROLS.md): the player's own keys and controller
// buttons for each driving action, kept apart from the game's eight
// controller configurations (Help & Options > Controls > Configuration A-H).
//
// The game reads one Xbox 360 pad. A binding names an action (Accelerate,
// Gear Up, ...); during a race the bound keys or pad inputs are turned into the
// pad input that the chosen Configuration uses for that action, so the game
// sees exactly what a 360 pad in that Configuration would send. Menus never
// go through this: they keep the D-pad, left stick, A, B and Start, and on the
// keyboard the arrows, Enter, Space, Esc and Backspace, so no binding can take
// away the way through the menus. With no custom binding a device is passed
// through untouched, exactly as before.
//
// This header is plain C++ (no SDK types), for tests/input_bindings_test.cpp.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace outrun::bindings {

enum Action : uint8_t { kSteerLeft, kSteerRight, kAccelerate, kBrake, kGearUp, kGearDown, kChangeView, kActionCount };
inline constexpr const char* kActionNames[kActionCount] = {"Steer Left", "Steer Right", "Accelerate", "Brake",
                                                           "Gear Up",    "Gear Down",   "Change View"};
inline constexpr const char* kActionKeys[kActionCount] = {"steer_left", "steer_right", "accelerate", "brake",
                                                          "gear_up",    "gear_down",   "change_view"};

// Controller inputs, and the pad inputs the game's configurations use.
enum Pad : uint8_t {
  kNoPad, kA, kB, kX, kY, kLB, kRB, kLT, kRT, kBack, kLS, kRS, kDUp, kDDown, kDLeft, kDRight,
  kLSLeft, kLSRight, kLSUp, kLSDown, kRSLeft, kRSRight, kRSUp, kRSDown, kPadCount
};
inline constexpr const char* kPadNames[kPadCount] = {
    "",           "A",           "B",          "X",           "Y",          "LB",          "RB",
    "LT",         "RT",          "Back",       "L3",          "R3",         "D-pad Up",    "D-pad Down",
    "D-pad Left", "D-pad Right", "Left Stick Left", "Left Stick Right", "Left Stick Up", "Left Stick Down",
    "Right Stick Left", "Right Stick Right", "Right Stick Up", "Right Stick Down"};
inline constexpr const char* kPadKeys[kPadCount] = {
    "",       "a",        "b",          "x",           "y",          "lb",         "rb",
    "lt",     "rt",       "back",       "l3",          "r3",         "dpad_up",    "dpad_down",
    "dpad_left", "dpad_right", "lstick_left", "lstick_right", "lstick_up", "lstick_down",
    "rstick_left", "rstick_right", "rstick_up", "rstick_down"};

// XINPUT_GAMEPAD_* bits.
inline constexpr uint16_t kBitDUp = 0x0001, kBitDDown = 0x0002, kBitDLeft = 0x0004, kBitDRight = 0x0008,
                          kBitStart = 0x0010, kBitBack = 0x0020, kBitLS = 0x0040, kBitRS = 0x0080,
                          kBitLB = 0x0100, kBitRB = 0x0200, kBitA = 0x1000, kBitB = 0x2000, kBitX = 0x4000,
                          kBitY = 0x8000;

inline uint16_t PadBit(Pad p) {
  switch (p) {
    case kA: return kBitA;
    case kB: return kBitB;
    case kX: return kBitX;
    case kY: return kBitY;
    case kLB: return kBitLB;
    case kRB: return kBitRB;
    case kBack: return kBitBack;
    case kLS: return kBitLS;
    case kRS: return kBitRS;
    case kDUp: return kBitDUp;
    case kDDown: return kBitDDown;
    case kDLeft: return kBitDLeft;
    case kDRight: return kBitDRight;
    default: return 0;
  }
}

// The game's Configuration A-H (read from its own Controls screen): the pad
// input each action uses. Steering is the left stick in all eight.
inline constexpr Pad kConfigs[8][kActionCount] = {
    // Steer L  Steer R   Accel   Brake    Gear up  Gear down View
    {kLSLeft, kLSRight, kRT,    kLT,     kA,      kB,      kY},  // A
    {kLSLeft, kLSRight, kRT,    kLT,     kRSUp,   kRSDown, kY},  // B
    {kLSLeft, kLSRight, kRT,    kLT,     kRSDown, kRSUp,   kY},  // C
    {kLSLeft, kLSRight, kRSUp,  kRSDown, kRB,     kLB,     kY},  // D
    {kLSLeft, kLSRight, kRT,    kLT,     kB,      kA,      kY},  // E
    {kLSLeft, kLSRight, kA,     kB,      kRB,     kLB,     kY},  // F
    {kLSLeft, kLSRight, kA,     kX,      kRB,     kLB,     kY},  // G
    {kLSLeft, kLSRight, kRT,    kLT,     kA,      kX,      kY},  // H
};

inline constexpr int kSlots = 2;
using Slots = std::array<uint16_t, kSlots>;  // 0 = empty
// One device's bindings: keyboard (virtual-key codes) or controller (Pad).
// custom = false: the device is passed through as before, and the shown
// bindings are the defaults for the current Configuration.
struct DeviceBindings {
  bool custom = false;
  std::array<Slots, kActionCount> slots{};
  bool operator==(const DeviceBindings&) const = default;
};

// The keyboard's three modifier keys arrive as one code each (SDL folds left
// and right together); keep the bindings in the same form.
inline uint16_t NormalizeKey(uint16_t vk) {
  if (vk == 0xA0 || vk == 0xA1) return 0x10;
  if (vk == 0xA2 || vk == 0xA3) return 0x11;
  if (vk == 0xA4 || vk == 0xA5) return 0x12;
  return vk;
}
// Keys that keep their own job everywhere: Esc and Enter pause the race (and
// are Back / Select in menus), F8 marks the player log, the Windows keys.
inline bool ReservedKey(uint16_t vk) {
  return vk == 0x1B || vk == 0x0D || vk == 0x77 || vk == 0x5B || vk == 0x5C || vk == 0 || vk > 0xFE;
}

// Puts `input` in action `action`'s slot `slot`, taking it out of wherever
// else it was. Returns the other action it was taken from, or -1.
inline int Assign(DeviceBindings& d, int action, int slot, uint16_t input) {
  int taken = -1;
  for (int a = 0; a < kActionCount; ++a)
    for (int s = 0; s < kSlots; ++s)
      if (d.slots[a][s] == input && !(a == action && s == slot)) {
        d.slots[a][s] = 0;
        if (a != action) taken = a;
      }
  d.slots[action][slot] = input;
  // Keep a lone binding in the first slot.
  for (auto& slots : d.slots)
    if (!slots[0] && slots[1]) std::swap(slots[0], slots[1]);
  d.custom = true;
  return taken;
}
inline void Clear(DeviceBindings& d, int action, int slot) {
  d.slots[action][slot] = 0;
  auto& slots = d.slots[action];
  if (!slots[0] && slots[1]) std::swap(slots[0], slots[1]);
  d.custom = true;
}

// The controller's default bindings for a Configuration: each action on the
// input the game itself uses for it, steering on the left stick.
inline DeviceBindings DefaultPad(int config) {
  DeviceBindings d;
  config = std::clamp(config, 0, 7);
  for (int a = 0; a < kActionCount; ++a) d.slots[a][0] = kConfigs[config][a];
  return d;
}

// The keyboard's defaults: the keys that today produce each action's pad
// input. keysFor(pad) lists the keys bound to that pad input (outrun.toml's
// keybind_* and the wrapper's Space = A, Backspace = B).
template <class KeysFor>
DeviceBindings DefaultKeyboard(int config, KeysFor keysFor) {
  DeviceBindings d;
  config = std::clamp(config, 0, 7);
  for (int a = 0; a < kActionCount; ++a) {
    int slot = 0;
    for (uint16_t key : keysFor(kConfigs[config][a])) {
      key = NormalizeKey(key);
      if (!key || ReservedKey(key) || slot >= kSlots) continue;
      if (std::find(d.slots[a].begin(), d.slots[a].end(), key) != d.slots[a].end()) continue;
      d.slots[a][slot++] = key;
    }
  }
  return d;
}

// A pad state, as XINPUT's.
struct PadState {
  uint16_t buttons = 0;
  uint8_t lt = 0, rt = 0;
  int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};

// Issue #19 (controller_presence.h). The SDK gives an XInput pad its XInput slot as the player number, so a
// lone x360ce / XOutput pad (ViGEmBus, often on slot 2 or later) was the game's player 2, and a race started
// with the keyboard or mouse never read its triggers. Game pad `p` (0-3) reads the p-th connected SDL slot
// (bit i of `connected` = slot i); past the connected ones, the empty slots in order (read as not connected).
// `lead` (0-3), while connected, is player 1 and the others follow in slot order: the pad that pressed Start
// on the title (the game shows "You are not signed in to a gamer profile" to any other player's Start).
inline uint32_t PadSlot(uint32_t connected, uint32_t p, int lead = -1) {
  if (p >= 4) return p;
  const bool led = lead >= 0 && lead < 4 && (connected >> lead & 1);
  if (led && p == 0) return uint32_t(lead);
  uint32_t n = led ? 1 : 0;
  for (uint32_t i = 0; i < 4; ++i)
    if (!(led && int(i) == lead) && (connected >> i & 1) && n++ == p) return i;
  for (uint32_t i = 0; i < 4; ++i)
    if (!(connected >> i & 1) && n++ == p) return i;
  return p;
}
// The game checks for a full 255 in some full-press tests (the backfire with the pedal floored), and some
// triggers, pedals on x360ce / XOutput pads and analog sticks stop at 250-254: from 250 a trigger counts as 255.
constexpr uint8_t kFullTrigger = 250;
inline uint8_t FullTrigger(uint8_t v) { return v >= kFullTrigger ? 255 : v; }
// In a race player 1 also gets the other pads' input (OutRun has one local player): a pedal on a second
// virtual pad drives too. Buttons add up, triggers and sticks take the larger.
inline void FoldPad(PadState& into, const PadState& from) {
  auto stick = [](int16_t a, int16_t b) { return std::abs(int(a)) >= std::abs(int(b)) ? a : b; };
  into.buttons |= from.buttons;
  into.lt = std::max(into.lt, from.lt);
  into.rt = std::max(into.rt, from.rt);
  into.lx = stick(into.lx, from.lx);
  into.ly = stick(into.ly, from.ly);
  into.rx = stick(into.rx, from.rx);
  into.ry = stick(into.ry, from.ry);
}

// How far a controller input is pressed, 0..1 (sticks: that direction only).
inline float PadValue(const PadState& s, Pad p) {
  auto dir = [](int v, int sign) { return std::clamp(float(v * sign) / 32767.f, 0.f, 1.f); };
  switch (p) {
    case kLT: return s.lt / 255.f;
    case kRT: return s.rt / 255.f;
    case kLSLeft: return dir(s.lx, -1);
    case kLSRight: return dir(s.lx, 1);
    case kLSUp: return dir(s.ly, 1);
    case kLSDown: return dir(s.ly, -1);
    case kRSLeft: return dir(s.rx, -1);
    case kRSRight: return dir(s.rx, 1);
    case kRSUp: return dir(s.ry, 1);
    case kRSDown: return dir(s.ry, -1);
    default: return (s.buttons & PadBit(p)) ? 1.f : 0.f;
  }
}

// The pad state the game sees for these action amounts in a Configuration.
// pass: buttons kept as they are (Start, so the race can always be paused).
inline PadState Synthesize(const std::array<float, kActionCount>& amount, int config, uint16_t pass) {
  PadState out;
  out.buttons = pass;
  config = std::clamp(config, 0, 7);
  float lx = 0, ly = 0, rx = 0, ry = 0;
  for (int a = 0; a < kActionCount; ++a) {
    const float v = std::clamp(amount[a], 0.f, 1.f);
    if (v <= 0) continue;
    const Pad target = a == kSteerLeft ? kLSLeft : a == kSteerRight ? kLSRight : kConfigs[config][a];
    switch (target) {
      case kLT: out.lt = std::max<uint8_t>(out.lt, FullTrigger(uint8_t(std::lround(v * 255)))); break;
      case kRT: out.rt = std::max<uint8_t>(out.rt, FullTrigger(uint8_t(std::lround(v * 255)))); break;
      case kLSLeft: lx -= v; break;
      case kLSRight: lx += v; break;
      case kLSUp: ly += v; break;
      case kLSDown: ly -= v; break;
      case kRSLeft: rx -= v; break;
      case kRSRight: rx += v; break;
      case kRSUp: ry += v; break;
      case kRSDown: ry -= v; break;
      default:
        if (v >= 0.4f) out.buttons |= PadBit(target);
        break;
    }
  }
  auto axis = [](float v) { return int16_t(std::lround(std::clamp(v, -1.f, 1.f) * 32767)); };
  out.lx = axis(lx);
  out.ly = axis(ly);
  out.rx = axis(rx);
  out.ry = axis(ry);
  return out;
}

// Action amounts from a controller with custom bindings.
inline std::array<float, kActionCount> PadAmounts(const DeviceBindings& d, const PadState& s) {
  std::array<float, kActionCount> amount{};
  for (int a = 0; a < kActionCount; ++a)
    for (uint16_t input : d.slots[a])
      if (input > kNoPad && input < kPadCount) amount[a] = std::max(amount[a], PadValue(s, Pad(input)));
  return amount;
}
// Is this controller input bound to any action?
inline bool Bound(const DeviceBindings& d, uint16_t input) {
  for (const auto& slots : d.slots)
    for (uint16_t v : slots)
      if (v == input) return true;
  return false;
}

// Text form, for input-bindings.toml: "W, Up" / "rt".
inline std::string Trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
  return std::string(s);
}
inline std::vector<std::string> SplitList(std::string_view s) {
  std::vector<std::string> out;
  size_t start = 0;
  while (start <= s.size()) {
    const size_t comma = s.find(',', start);
    std::string one = Trim(s.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start));
    if (!one.empty()) out.push_back(one);
    if (comma == std::string_view::npos) break;
    start = comma + 1;
  }
  return out;
}
inline uint16_t ParsePad(std::string_view name) {
  for (int p = 1; p < kPadCount; ++p)
    if (name == kPadKeys[p]) return uint16_t(p);
  return 0;
}

// input-bindings.toml: lines `name = value`; strings in double quotes.
// Unknown names and bad values are ignored (the defaults stay).
template <class ParseKey>
void ParseFile(std::string_view text, DeviceBindings& keyboard, DeviceBindings& pad, ParseKey parseKey) {
  size_t pos = 0;
  while (pos < text.size()) {
    size_t eol = text.find('\n', pos);
    if (eol == std::string_view::npos) eol = text.size();
    std::string line = Trim(text.substr(pos, eol - pos));
    pos = eol + 1;
    if (line.empty() || line[0] == '#' || line[0] == '[') continue;
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string name = Trim(std::string_view(line).substr(0, eq));
    std::string value = Trim(std::string_view(line).substr(eq + 1));
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
    if (name == "keyboard_custom") { keyboard.custom = value == "true"; continue; }
    if (name == "controller_custom") { pad.custom = value == "true"; continue; }
    for (int a = 0; a < kActionCount; ++a) {
      const bool key = name == std::string("keyboard_") + kActionKeys[a];
      const bool button = name == std::string("controller_") + kActionKeys[a];
      if (!key && !button) continue;
      Slots slots{};
      int n = 0;
      for (const auto& one : SplitList(value)) {
        uint16_t input = key ? NormalizeKey(parseKey(one)) : ParsePad(one);
        if (!input || (key && ReservedKey(input)) || n >= kSlots) continue;
        if (std::find(slots.begin(), slots.end(), input) != slots.end()) continue;
        slots[n++] = input;
      }
      (key ? keyboard : pad).slots[a] = slots;
    }
  }
  // An input given to two actions keeps the first.
  for (DeviceBindings* d : {&keyboard, &pad})
    for (int a = 0; a < kActionCount; ++a)
      for (int s = 0; s < kSlots; ++s)
        for (int b = 0; b < a; ++b)
          if (d->slots[a][s] && std::find(d->slots[b].begin(), d->slots[b].end(), d->slots[a][s]) != d->slots[b].end())
            d->slots[a][s] = 0;
}

template <class KeyName>
std::string FormatFile(const DeviceBindings& keyboard, const DeviceBindings& pad, KeyName keyName) {
  std::string out =
      "# OutRun Online Arcade PC: Help & Options > Button Mapping.\n"
      "# Each driving action's keys and controller inputs (two at most). Menus always\n"
      "# keep the arrows, Enter, Space, Esc and Backspace, and the pad's D-pad, left stick,\n"
      "# A, B and Start. \"custom = false\" (or deleting this file) restores the defaults.\n";
  auto device = [&](const char* prefix, const DeviceBindings& d, bool key) {
    out += std::string(prefix) + "custom = " + (d.custom ? "true" : "false") + "\n";
    if (!d.custom) return;
    for (int a = 0; a < kActionCount; ++a) {
      std::string list;
      for (uint16_t v : d.slots[a]) {
        if (!v) continue;
        const std::string name = key ? keyName(v) : std::string(v < kPadCount ? kPadKeys[v] : "");
        if (name.empty()) continue;
        if (!list.empty()) list += ", ";
        list += name;
      }
      out += std::string(prefix) + kActionKeys[a] + " = \"" + list + "\"\n";
    }
  };
  device("keyboard_", keyboard, true);
  device("controller_", pad, false);
  return out;
}
}  // namespace outrun::bindings
