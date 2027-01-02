// Button Mapping rules (src/input_bindings_core.h): defaults per Configuration,
// conflicts, the file format and the pad state the game is given.
#include "../src/input_bindings_core.h"
#include <cstdio>
#include <map>
#include <string>

using namespace outrun::bindings;

static int failures = 0;
#define CHECK(x)                                                   \
  do {                                                             \
    if (!(x)) {                                                    \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);     \
      ++failures;                                                  \
    }                                                              \
  } while (0)

static const std::map<std::string, uint16_t> kNames = {
    {"W", 'W'}, {"S", 'S'}, {"A", 'A'}, {"D", 'D'}, {"Q", 'Q'}, {"E", 'E'}, {"Up", 0x26}, {"Left", 0x25},
    {"Right", 0x27}, {"Space", 0x20}, {"Backspace", 0x08}, {"Shift", 0x10}, {"Escape", 0x1B}, {"Return", 0x0D}};
static uint16_t Parse(const std::string& n) {
  auto it = kNames.find(n);
  return it == kNames.end() ? 0 : it->second;
}
static std::string Name(uint16_t vk) {
  for (const auto& [n, v] : kNames)
    if (v == vk) return n;
  return "";
}

int main() {
  // Every Configuration's defaults put each action on a distinct input, steering on the left stick.
  for (int c = 0; c < 8; ++c) {
    const auto d = DefaultPad(c);
    CHECK(!d.custom);
    CHECK(d.slots[kSteerLeft][0] == kLSLeft && d.slots[kSteerRight][0] == kLSRight);
    for (int a = 0; a < kActionCount; ++a)
      for (int b = 0; b < a; ++b) CHECK(d.slots[a][0] != d.slots[b][0]);
  }
  CHECK(DefaultPad(0).slots[kAccelerate][0] == kRT && DefaultPad(0).slots[kGearUp][0] == kA);
  CHECK(DefaultPad(3).slots[kAccelerate][0] == kRSUp && DefaultPad(3).slots[kBrake][0] == kRSDown);
  CHECK(DefaultPad(99).slots[kGearDown][0] == kX);  // clamped to H

  // Keyboard defaults from the keys each pad input has (Config A), skipping reserved keys.
  auto keysFor = [](Pad p) -> std::vector<uint16_t> {
    switch (p) {
      case kRT: return {'W'};
      case kLT: return {'S'};
      case kA: return {0x20, 0x20};  // a duplicate is kept once
      case kB: return {0x08};
      case kY: return {'E'};
      case kLSLeft: return {'A', 0x25, 'Z'};  // a third key does not fit
      case kLSRight: return {'D', 0x27};
      case kRSUp: return {0x0D};  // reserved: never a default
      default: return {};
    }
  };
  auto k = DefaultKeyboard(0, keysFor);
  CHECK(k.slots[kAccelerate][0] == 'W' && k.slots[kAccelerate][1] == 0);
  CHECK(k.slots[kGearUp][0] == 0x20 && k.slots[kGearUp][1] == 0);
  CHECK(k.slots[kSteerLeft][0] == 'A' && k.slots[kSteerLeft][1] == 0x25);
  CHECK(DefaultKeyboard(1, keysFor).slots[kGearUp][0] == 0);  // Config B: right stick up, Enter is reserved

  // Assigning an input used elsewhere moves it; a lone binding stays first.
  auto d = DefaultPad(0);
  CHECK(Assign(d, kBrake, 0, kA) == kGearUp);
  CHECK(d.custom && d.slots[kBrake][0] == kA && d.slots[kGearUp][0] == 0);
  CHECK(Assign(d, kBrake, 1, kA) == -1);  // the same action's other place: moves within it
  CHECK(d.slots[kBrake][0] == kA && d.slots[kBrake][1] == 0);
  Assign(d, kGearUp, 1, kX);
  CHECK(d.slots[kGearUp][0] == kX && d.slots[kGearUp][1] == 0);
  Clear(d, kGearUp, 0);
  CHECK(d.slots[kGearUp][0] == 0 && !Bound(d, kX));

  // Synthesize: Configuration A's inputs; triggers stay analogue; Start passes.
  std::array<float, kActionCount> amount{};
  amount[kAccelerate] = 0.5f;
  amount[kGearUp] = 1;
  amount[kSteerLeft] = 1;
  auto s = Synthesize(amount, 0, kBitStart);
  CHECK(s.rt == 128 && s.lt == 0 && (s.buttons & kBitA) && (s.buttons & kBitStart) && s.lx == -32767);
  // Configuration D: accelerate is the right stick up, gear up RB.
  s = Synthesize(amount, 3, 0);
  CHECK(s.ry == 16384 && s.rt == 0 && (s.buttons & kBitRB) && !(s.buttons & kBitA));
  // A light press of a button target does not count as a press.
  amount = {};
  amount[kGearDown] = 0.3f;
  CHECK(Synthesize(amount, 0, 0).buttons == 0);
  // Both steering directions cancel out.
  amount = {};
  amount[kSteerLeft] = amount[kSteerRight] = 1;
  CHECK(Synthesize(amount, 0, 0).lx == 0);

  // PadAmounts: X bound to accelerate drives RT in Configuration A; RT itself does nothing.
  auto pad = DefaultPad(0);
  Assign(pad, kAccelerate, 0, kX);
  PadState in;
  in.buttons = kBitX;
  in.rt = 255;
  auto out = Synthesize(PadAmounts(pad, in), 0, 0);
  CHECK(out.rt == 255);
  in.buttons = 0;
  out = Synthesize(PadAmounts(pad, in), 0, 0);
  CHECK(out.rt == 0);
  // The left stick keeps its exact deflection through the mapping.
  in = {};
  in.lx = -20000;
  out = Synthesize(PadAmounts(pad, in), 0, 0);
  CHECK(out.lx >= -20001 && out.lx <= -19999);

  // File round trip; unknown lines, reserved keys and duplicates are dropped.
  DeviceBindings kb = DefaultKeyboard(0, keysFor), cp = DefaultPad(2);
  Assign(kb, kBrake, 1, 0x10);
  Assign(cp, kChangeView, 1, kBack);
  const std::string text = FormatFile(kb, cp, Name);
  DeviceBindings kb2, cp2;
  ParseFile(text, kb2, cp2, Parse);
  CHECK(kb2 == kb && cp2 == cp);
  DeviceBindings kb3, cp3;
  ParseFile("keyboard_custom = true\r\nkeyboard_accelerate = \"Escape, W, W, Q, E\"\nkeyboard_brake = \"W\"\n"
            "nonsense = 1\ncontroller_custom = yes\ncontroller_brake = \"lt, rt\"\n# comment\n",
            kb3, cp3, Parse);
  CHECK(kb3.custom && kb3.slots[kAccelerate][0] == 'W' && kb3.slots[kAccelerate][1] == 'Q');
  CHECK(kb3.slots[kBrake][0] == 0);  // W was Accelerate's first
  CHECK(!cp3.custom && cp3.slots[kBrake][0] == kLT && cp3.slots[kBrake][1] == kRT);
  // Not custom: only the flags are written.
  const std::string plain = FormatFile(DeviceBindings{}, DeviceBindings{}, Name);
  CHECK(plain.find("keyboard_custom = false") != std::string::npos && plain.find("accelerate") == std::string::npos);

  // Issue #19: a lone pad on XInput slot 2 is player 1; the empty slots follow the connected ones.
  CHECK(PadSlot(0b0001, 0) == 0 && PadSlot(0b0001, 1) == 1);
  CHECK(PadSlot(0b0010, 0) == 1 && PadSlot(0b0010, 1) == 0 && PadSlot(0b0010, 2) == 2);
  CHECK(PadSlot(0b0100, 0) == 2 && PadSlot(0b0100, 1) == 0 && PadSlot(0b0100, 3) == 3);
  CHECK(PadSlot(0b0110, 0) == 1 && PadSlot(0b0110, 1) == 2 && PadSlot(0b0110, 2) == 0);
  CHECK(PadSlot(0b1111, 3) == 3 && PadSlot(0, 2) == 2 && PadSlot(0b0001, 7) == 7);
  for (uint32_t mask = 0; mask < 16; ++mask) {  // every slot read by exactly one player
    uint32_t seen = 0;
    for (uint32_t p = 0; p < 4; ++p) seen |= 1u << PadSlot(mask, p);
    CHECK(seen == 0xF);
    for (int lead = -1; lead < 4; ++lead) {  // also with the title's Start pad as player 1
      uint32_t led = 0;
      for (uint32_t p = 0; p < 4; ++p) led |= 1u << PadSlot(mask, p, lead);
      CHECK(led == 0xF);
      if (lead >= 0 && (mask >> lead & 1)) CHECK(PadSlot(mask, 0, lead) == uint32_t(lead));
      else CHECK(PadSlot(mask, 0, lead) == PadSlot(mask, 0));
    }
  }
  // The third of three pads pressed Start on the title: it is player 1, the first two follow.
  CHECK(PadSlot(0b0111, 0, 2) == 2 && PadSlot(0b0111, 1, 2) == 0 && PadSlot(0b0111, 2, 2) == 1 &&
        PadSlot(0b0111, 3, 2) == 3);
  CHECK(PadSlot(0b0011, 0, 2) == 0);  // a lead pad that is gone counts for nothing
  // A trigger or pedal that stops at 250-254 counts as fully pressed (the game tests for 255).
  CHECK(FullTrigger(249) == 249 && FullTrigger(250) == 255 && FullTrigger(254) == 255 && FullTrigger(255) == 255);
  {
    std::array<float, kActionCount> amount{};
    amount[kAccelerate] = 0.985f;  // a stick held nearly to its edge
    CHECK(Synthesize(amount, 0, 0).rt == 255);
    amount[kAccelerate] = 0.5f;
    CHECK(Synthesize(amount, 0, 0).rt == 128);
  }
  // The other pads fold into player 1: the second pad's pedal (RT) counts, buttons add up.
  PadState p1, p2;
  p1.buttons = kBitA; p1.lt = 10; p1.lx = -3000;
  p2.buttons = kBitStart; p2.rt = 200; p2.lx = 1000; p2.ry = -32768;
  FoldPad(p1, p2);
  CHECK(p1.buttons == (kBitA | kBitStart) && p1.rt == 200 && p1.lt == 10 && p1.lx == -3000 && p1.ry == -32768);

  if (failures) return 1;
  std::printf("input bindings: all checks passed\n");
  return 0;
}
