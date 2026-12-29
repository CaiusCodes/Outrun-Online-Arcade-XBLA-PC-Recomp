// Help & Options > Button Mapping (docs/CONTROLS.md): the box where the player
// picks the keys and controller inputs for each driving action. It is drawn
// like the game's own option popup (update_prompt.cpp, restart_prompt.cpp):
// the white-edged sky-to-deep-blue panel, capsule rows with the orange
// highlight, heavy italic lettering and the footer's key caps or pad buttons.
//
// Rows: the device (Keyboard / Controller), the seven driving actions with two
// places each, Restore Defaults, then Button Prompts and Controller Icons
// (pad_icons.h; moved here from Settings and the pause menu's Settings on
// 29 December 2026 to free rows there): Left/Right or A change them, live, and
// Back saves them in pc-settings.toml (pc_menu.h SavePromptSettings). A (Enter, Space, a click) on a place waits
// for the next key or controller input, which takes that place (and leaves any
// other action it was on); X (Delete) empties a place; B (Esc, Backspace, a
// right click) closes the box and saves input-bindings.toml. Changes apply at
// once. The box's own navigation is fixed, as the menus' is, so no binding can
// lock the player out.
#include "bindings_prompt.h"
#include "input_bindings.h"
#include "keyboard_prompt.h"
#include "menu_pointer.h"
#include "pad_icons.h"
#include "pc_menu.h"
#include "prompt_bar.h"
#include "test_script.h"
#include <rex/cvar.h>
#include <rex/input/input.h>
#include <rex/logging.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/window.h>
#include <imgui.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <vector>
#if defined(_WIN32)
#include <Xinput.h>
#else
#include "win32_compat.h"
#endif

REXCVAR_DECLARE(std::string, outrun_test_script);

namespace outrun::bindings_prompt {
namespace {
using outrun::prompt_bar::Bar;
namespace b = outrun::bindings;

std::atomic<bool> pending{false};

// ImGui's keys as virtual-key codes (the SDK's, as outrun.toml's keybind_* use).
struct KeyCode { ImGuiKey key; uint16_t vk; };
std::vector<KeyCode> KeyTable() {
  std::vector<KeyCode> table;
  for (int i = 0; i < 26; ++i) table.push_back({ImGuiKey(ImGuiKey_A + i), uint16_t('A' + i)});
  for (int i = 0; i < 10; ++i) table.push_back({ImGuiKey(ImGuiKey_0 + i), uint16_t('0' + i)});
  for (int i = 0; i < 12; ++i) table.push_back({ImGuiKey(ImGuiKey_F1 + i), uint16_t(0x70 + i)});
  for (int i = 0; i < 10; ++i) table.push_back({ImGuiKey(ImGuiKey_Keypad0 + i), uint16_t(0x60 + i)});
  const KeyCode rest[] = {
      {ImGuiKey_LeftArrow, 0x25},    {ImGuiKey_UpArrow, 0x26},       {ImGuiKey_RightArrow, 0x27},
      {ImGuiKey_DownArrow, 0x28},    {ImGuiKey_Space, 0x20},         {ImGuiKey_Tab, 0x09},
      {ImGuiKey_Backspace, 0x08},    {ImGuiKey_Delete, 0x2E},        {ImGuiKey_Insert, 0x2D},
      {ImGuiKey_Home, 0x24},         {ImGuiKey_End, 0x23},           {ImGuiKey_PageUp, 0x21},
      {ImGuiKey_PageDown, 0x22},     {ImGuiKey_LeftShift, 0x10},     {ImGuiKey_RightShift, 0x10},
      {ImGuiKey_LeftCtrl, 0x11},     {ImGuiKey_RightCtrl, 0x11},     {ImGuiKey_LeftAlt, 0x12},
      {ImGuiKey_RightAlt, 0x12},     {ImGuiKey_Apostrophe, 0xDE},    {ImGuiKey_Comma, 0xBC},
      {ImGuiKey_Minus, 0xBD},        {ImGuiKey_Period, 0xBE},        {ImGuiKey_Slash, 0xBF},
      {ImGuiKey_Semicolon, 0xBA},    {ImGuiKey_Equal, 0xBB},         {ImGuiKey_LeftBracket, 0xDB},
      {ImGuiKey_Backslash, 0xDC},    {ImGuiKey_RightBracket, 0xDD},  {ImGuiKey_GraveAccent, 0xC0},
      {ImGuiKey_CapsLock, 0x14},     {ImGuiKey_KeypadDecimal, 0x6E}, {ImGuiKey_KeypadDivide, 0x6F},
      {ImGuiKey_KeypadMultiply, 0x6A}, {ImGuiKey_KeypadSubtract, 0x6D}, {ImGuiKey_KeypadAdd, 0x6B},
      {ImGuiKey_Enter, 0x0D},        {ImGuiKey_KeypadEnter, 0x0D},   {ImGuiKey_Escape, 0x1B},
  };
  table.insert(table.end(), std::begin(rest), std::end(rest));
  return table;
}

// The controller input being pressed hardest across all pads (for capture),
// or 0; `idle` says whether every pad is at rest.
uint16_t PadPressed(bool& idle, bool& start) {
  idle = true;
  start = false;
  uint16_t best = 0;
  float bestValue = 0;
  for (unsigned user = 0; user < 4; ++user) {
    rex::input::X_INPUT_STATE x{};
    if (!b::ReadPad(user, &x)) continue;
    b::PadState s;
    s.buttons = uint16_t(x.gamepad.buttons);
    s.lt = x.gamepad.left_trigger;
    s.rt = x.gamepad.right_trigger;
    s.lx = int16_t(x.gamepad.thumb_lx);
    s.ly = int16_t(x.gamepad.thumb_ly);
    s.rx = int16_t(x.gamepad.thumb_rx);
    s.ry = int16_t(x.gamepad.thumb_ry);
    if (s.buttons & b::kBitStart) start = true;
    for (int p = 1; p < b::kPadCount; ++p) {
      const float v = b::PadValue(s, b::Pad(p));
      const bool analog = p == b::kLT || p == b::kRT || p >= b::kLSLeft;
      if (v > (analog ? 0.3f : 0.5f)) idle = false;
      const float needed = analog ? 0.7f : 0.5f;
      if (v >= needed && v > bestValue) {
        bestValue = v;
        best = uint16_t(p);
      }
    }
    if (s.buttons & ~uint16_t(b::kBitStart) & 0xF3FF) idle = false;
  }
  return best;
}

constexpr float kPanelW = 1000, kRowH = 40, kRowGap = 6, kSectionGap = 10;
constexpr int kDeviceRow = 0, kFirstAction = 1, kRestoreRow = kFirstAction + b::kActionCount;
constexpr int kPromptsRow = kRestoreRow + 1, kIconsRow = kPromptsRow + 1;
constexpr int kRows = kIconsRow + 1;
const char* const kPromptNames[] = {"Automatic", "Keyboard and Mouse", "Controller"};
const char* const kIconNames[] = {"Automatic", "Xbox 360", "Xbox", "PlayStation", "Nintendo", "Steam Deck"};

class Box final : public rex::ui::ImGuiDialog {
 public:
  Box(rex::ui::ImGuiDrawer* drawer, rex::ui::Window* window)
      : ImGuiDialog(drawer), window_(window), keys_(KeyTable()) {}
  bool WantsContinuousRedraw() const override { return open_ || pending.load(); }

 private:
  rex::ui::Window* window_;
  std::vector<KeyCode> keys_;
  bool open_ = false, closing_ = false, waitRelease_ = true, changed_ = false;
  unsigned prompts_ = 0, icons_ = 0;  // Button Prompts, Controller Icons (pad_icons.h)
  bool promptsChanged_ = false;
  int device_ = 0;  // 0 keyboard, 1 controller
  int row_ = kFirstAction + b::kAccelerate, slot_ = 0;
  b::DeviceBindings keyboard_, controller_;
  int config_ = 0;
  // Capture: waiting for an input for (row_, slot_).
  bool capturing_ = false, captureArmed_ = false;
  std::chrono::steady_clock::time_point captureSince_{};
  std::string note_;
  bool noteWarn_ = false;
  WORD previous_ = 0;
  ImVec2 lastMouse_{-1, -1};
  std::chrono::steady_clock::time_point heldSince_{}, lastRepeat_{};

  b::DeviceBindings& Device() { return device_ ? controller_ : keyboard_; }
  std::string InputName(uint16_t v) const {
    if (!v) return "-";
    return device_ ? std::string(v < b::kPadCount ? b::kPadNames[v] : "?") : b::KeyLabel(v);
  }

  void Open() {
    open_ = true;
    closing_ = capturing_ = changed_ = promptsChanged_ = false;
    prompts_ = outrun::pad_icons::ButtonPrompts();
    icons_ = outrun::pad_icons::ControllerIcons();
    waitRelease_ = true;  // the press that chose the card
    previous_ = 0;
    config_ = b::GameConfig();
    keyboard_ = b::ShownKeyboard(config_);
    controller_ = b::ShownController(config_);
    device_ = outrun::pointer::controllerConnected.load() ? 1 : 0;
    row_ = kFirstAction + b::kAccelerate;
    slot_ = 0;
    note_.clear();
    outrun::pointer::inputHeld = true;
    outrun::pointer::Clear();
    REXLOG_INFO("Button Mapping: opened (Configuration {}, keyboard {}, controller {})", char('A' + config_),
                keyboard_.custom ? "custom" : "default", controller_.custom ? "custom" : "default");
  }

  void Close() {
    if (promptsChanged_) {
      std::string error;
      if (!outrun::pc_menu::SavePromptSettings(prompts_, icons_, error)) {
        REXLOG_ERROR("Button Mapping: could not save Button Prompts / Controller Icons: {}", error);
        if (note_.rfind("Could not save", 0) != 0) {
          note_ = "Could not save Button Prompts and Controller Icons (" + error + "). They stay until the game closes.";
          noteWarn_ = true;
          waitRelease_ = true;
          promptsChanged_ = false;  // Back again closes
          return;
        }
      }
      promptsChanged_ = false;
    }
    if (changed_) {
      b::Set(keyboard_, controller_);
      std::string error;
      if (!b::Save(error)) {
        REXLOG_ERROR("Button Mapping: could not save: {}", error);
        if (note_.rfind("Could not save", 0) != 0) {  // say so once; Back again closes
          note_ = "Could not save the bindings (" + error + "). They stay in use until the game closes.";
          noteWarn_ = true;
          waitRelease_ = true;
          return;
        }
      }
    }
    REXLOG_INFO("Button Mapping: closed{}", changed_ ? " (saved)" : "");
    closing_ = true;
  }

  void Apply() {
    changed_ = true;
    b::Set(keyboard_, controller_);  // live: the next race poll uses them
  }

  void StartCapture() {
    capturing_ = true;
    captureArmed_ = false;
    captureSince_ = std::chrono::steady_clock::now();
    note_ = device_ ? "Press a button, trigger or stick direction for " : "Press a key for ";
    note_ += b::kActionNames[row_ - kFirstAction];
    note_ += device_ ? ". Start cancels." : ". Esc cancels.";
    noteWarn_ = false;
  }

  void Take(uint16_t input) {
    const int action = row_ - kFirstAction;
    auto& d = Device();
    if (!d.custom) d.custom = true;
    const uint16_t before = d.slots[action][slot_];
    const int taken = b::Assign(d, action, slot_, input);
    // Assign keeps a lone binding first: follow it.
    if (!d.slots[action][slot_] || d.slots[action][slot_] != input) slot_ = d.slots[action][0] == input ? 0 : 1;
    const std::string name = InputName(input);
    if (taken >= 0) {
      note_ = name + " was moved from " + b::kActionNames[taken] + ".";
      noteWarn_ = true;
    } else {
      note_ = std::string(b::kActionNames[action]) + ": " + name + ".";
      noteWarn_ = false;
    }
    REXLOG_INFO("Button Mapping: {} {} place {} = {} (was {}){}", device_ ? "controller" : "keyboard",
                b::kActionNames[action], slot_ + 1, name, InputName(before),
                taken >= 0 ? std::string(" taken from ") + b::kActionNames[taken] : std::string());
    capturing_ = false;
    waitRelease_ = true;
    Apply();
  }

  // Button Prompts / Controller Icons: one step (wrapping), live.
  void StepChoice(int step) {
    const bool prompts = row_ == kPromptsRow;
    unsigned& value = prompts ? prompts_ : icons_;
    const int count = prompts ? 3 : 6;
    value = unsigned((int(value) + step + count) % count);
    if (prompts) outrun::pad_icons::SetButtonPrompts(value);
    else outrun::pad_icons::SetControllerIcons(value);
    promptsChanged_ = true;
    note_.clear();
    REXLOG_INFO("Button Mapping: {} = {}", prompts ? "Button Prompts" : "Controller Icons",
                prompts ? kPromptNames[value] : kIconNames[value]);
  }

  void Activate() {
    if (row_ == kPromptsRow || row_ == kIconsRow) {
      StepChoice(1);
      return;
    }
    if (row_ == kDeviceRow) {
      device_ ^= 1;
      note_.clear();
      return;
    }
    if (row_ == kRestoreRow) {
      if (device_) {
        controller_ = b::DefaultPad(config_);
      } else {  // the keyboard's defaults are outrun.toml's keys: input_bindings works them out
        b::Set(b::DeviceBindings{}, controller_);
        keyboard_ = b::ShownKeyboard(config_);
      }
      note_ = std::string(device_ ? "Controller" : "Keyboard") + " bindings restored to the defaults.";
      noteWarn_ = false;
      REXLOG_INFO("Button Mapping: {} restored to defaults", device_ ? "controller" : "keyboard");
      Apply();
      return;
    }
    StartCapture();
  }

  void ClearPlace() {
    if (row_ < kFirstAction || row_ >= kRestoreRow) return;
    auto& d = Device();
    const int action = row_ - kFirstAction;
    if (!d.slots[action][slot_]) return;
    REXLOG_INFO("Button Mapping: {} {} place {} cleared ({})", device_ ? "controller" : "keyboard",
                b::kActionNames[action], slot_ + 1, InputName(d.slots[action][slot_]));
    b::Clear(d, action, slot_);
    slot_ = 0;
    if (!d.slots[action][0]) {
      note_ = std::string(b::kActionNames[action]) + " has no " + (device_ ? "controller input" : "key") + " now.";
      noteWarn_ = true;
    } else {
      note_.clear();
    }
    Apply();
  }

  void Move(int rows, int slots) {
    row_ = std::clamp(row_ + rows, 0, kRows - 1);
    if (row_ == kPromptsRow || row_ == kIconsRow) {
      if (slots) StepChoice(slots);
      return;
    }
    if (row_ == kDeviceRow) {
      if (slots) device_ ^= 1, note_.clear();
      return;
    }
    if (row_ >= kFirstAction && row_ < kRestoreRow) slot_ = std::clamp(slot_ + slots, 0, b::kSlots - 1);
  }

  void Capture(const ImGuiIO&) {
    const auto now = std::chrono::steady_clock::now();
    if (now - captureSince_ > std::chrono::seconds(8)) {
      capturing_ = false;
      note_ = "No input came: nothing changed.";
      noteWarn_ = false;
      waitRelease_ = true;
      return;
    }
    if (!device_) {
      bool any = false;
      for (const auto& k : keys_) any = any || ImGui::IsKeyDown(k.key);
      for (int vk = 0; vk < 256; ++vk) any = any || outrun::test_script::testKeys[vk].load();
      bool padIdle, padStart;
      PadPressed(padIdle, padStart);
      if (!captureArmed_) {
        captureArmed_ = !any && padIdle && !ImGui::IsMouseDown(0);
        return;
      }
      if (padStart || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsMouseClicked(1)) {
        capturing_ = false;
        note_ = "Cancelled: nothing changed.";
        noteWarn_ = false;
        waitRelease_ = true;
        return;
      }
      uint16_t pressed = 0;
      for (const auto& k : keys_)
        if (ImGui::IsKeyPressed(k.key, false)) pressed = k.vk;
      for (int vk = 0; vk < 256 && !pressed; ++vk)
        if (outrun::test_script::testKeys[vk].load()) pressed = uint16_t(vk);
      if (!pressed) return;
      pressed = b::NormalizeKey(pressed);
      if (b::ReservedKey(pressed)) {
        note_ = b::KeyLabel(pressed) + " keeps its own job (pause). Press another key, or Esc.";
        noteWarn_ = true;
        return;
      }
      Take(pressed);
      return;
    }
    bool idle, start;
    const uint16_t pad = PadPressed(idle, start);
    bool keyDown = false;
    for (const auto& k : keys_) keyDown = keyDown || ImGui::IsKeyDown(k.key);
    if (!captureArmed_) {
      captureArmed_ = idle && !start && !keyDown && !ImGui::IsMouseDown(0);
      return;
    }
    if (start || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsMouseClicked(1)) {
      capturing_ = false;
      note_ = "Cancelled: nothing changed.";
      noteWarn_ = false;
      waitRelease_ = true;
      return;
    }
    if (pad) Take(pad);
  }

  void OnDraw(ImGuiIO& io) override {
    if (!open_) {
      if (!pending.exchange(false)) return;
      Open();
    }
    const WORD buttons = WORD(outrun::keyboard_prompt::PadButtons(window_ && window_->HasFocus()));
    if (closing_) {
      const bool down = ImGui::IsKeyDown(ImGuiKey_Enter) || ImGui::IsKeyDown(ImGuiKey_KeypadEnter) ||
                        ImGui::IsKeyDown(ImGuiKey_Space) || ImGui::IsKeyDown(ImGuiKey_Escape) ||
                        ImGui::IsKeyDown(ImGuiKey_Backspace) || ImGui::IsMouseDown(0) || ImGui::IsMouseDown(1);
      if (!buttons && !down) {
        open_ = false;
        outrun::pointer::Clear();
        outrun::pointer::inputHeld = false;
      }
      return;
    }
    // The defaults follow the game's Configuration (Controls), which may change between openings.
    if (!capturing_) {
      const int config = b::GameConfig();
      if (config != config_) {
        config_ = config;
        if (!keyboard_.custom) keyboard_ = b::ShownKeyboard(config_);
        if (!controller_.custom) controller_ = b::DefaultPad(config_);
      }
    }

    const auto now = std::chrono::steady_clock::now();
    if (capturing_) {
      Capture(io);
      previous_ = buttons;
    } else {
      if (!buttons) waitRelease_ = false;
      WORD pressed = waitRelease_ ? 0 : WORD(buttons & ~previous_);
      constexpr WORD kRepeating =
          XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT;
      if (pressed & kRepeating) heldSince_ = lastRepeat_ = now;
      else if (!waitRelease_ && (buttons & kRepeating) && now - heldSince_ > std::chrono::milliseconds(400) &&
               now - lastRepeat_ > std::chrono::milliseconds(150)) {
        pressed |= buttons & kRepeating;
        lastRepeat_ = now;
      }
      previous_ = buttons;
      if (pressed & XINPUT_GAMEPAD_DPAD_UP) Move(-1, 0);
      if (pressed & XINPUT_GAMEPAD_DPAD_DOWN) Move(1, 0);
      if (pressed & XINPUT_GAMEPAD_DPAD_LEFT) Move(0, -1);
      if (pressed & XINPUT_GAMEPAD_DPAD_RIGHT) Move(0, 1);
      if (pressed & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) device_ ^= 1, note_.clear();
      if (pressed & XINPUT_GAMEPAD_A) Activate();
      else if (pressed & XINPUT_GAMEPAD_X) ClearPlace();
      else if (pressed & XINPUT_GAMEPAD_B) Close();
      // Keyboard, as in the menus: arrows, Enter/Space change, Delete clears, Esc/Backspace back.
      if (!capturing_ && !closing_) {
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) Move(-1, 0);
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) Move(1, 0);
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) Move(0, -1);
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) Move(0, 1);
        if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) device_ ^= 1, note_.clear();
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
            ImGui::IsKeyPressed(ImGuiKey_Space, false))
          Activate();
        else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false))
          ClearPlace();
        else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false))
          Close();
      }
    }
    if (closing_) return;

    // Game picture coordinates, letterboxed like the other overlays.
    const float gameW = outrun::pointer::fourByThree ? 960.f : 1280.f;
    const float scale = outrun::pointer::OverlayScale(io.DisplaySize.x, io.DisplaySize.y);
    if (scale <= 0) return;
    const ImVec2 origin((io.DisplaySize.x - gameW * scale) * .5f, (io.DisplaySize.y - 720 * scale) * .5f);
    auto at = [&](float x, float y) { return ImVec2(std::floor(origin.x + x * scale), std::floor(origin.y + y * scale)); };
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    const Bar bar(draw, scale);
    const float panelW = std::min(kPanelW, gameW - 30);
    const float titleH = 56, noteH = 60, footerH = 54;
    const float panelH = titleH + kRows * (kRowH + kRowGap) - kRowGap + kSectionGap + noteH + footerH;
    const float x0 = (gameW - panelW) / 2, y0 = std::floor((720 - panelH) / 2), x1 = x0 + panelW, y1 = y0 + panelH;
    auto rowTop = [&](int row) {  // a gap sets Button Prompts and Controller Icons apart from the bindings
      return y0 + titleH + row * (kRowH + kRowGap) + (row >= kPromptsRow ? kSectionGap : 0);
    };
    // Places: two boxes on the right of each action row.
    const float slotW = std::min(250.f, (panelW - 330) / 2), slotGap = 14;
    auto slotX = [&](int slot) { return x1 - 30 - (b::kSlots - slot) * slotW - (b::kSlots - 1 - slot) * slotGap; };

    // Mouse: moving over a row (or place) selects it, a click changes it; right click is Back.
    float mx = (io.MousePos.x - origin.x) / scale, my = (io.MousePos.y - origin.y) / scale;
    if (const auto test = outrun::pointer::testCursor.load(); test.x >= 0) {  // background tests
      mx = test.x - (gameW < 1280 ? 160 : 0);
      my = test.y;
    }
    int underRow = -1, underSlot = -1, underTab = -1;
    for (int row = 0; row < kRows; ++row)
      if (mx >= x0 + 20 && mx <= x1 - 20 && my >= rowTop(row) && my <= rowTop(row) + kRowH) underRow = row;
    if (underRow >= kFirstAction && underRow < kRestoreRow)
      for (int s = 0; s < b::kSlots; ++s)
        if (mx >= slotX(s) && mx <= slotX(s) + slotW) underSlot = s;
    if (underRow == kDeviceRow) underTab = mx < (x0 + x1) / 2 ? 0 : 1;
    const bool moved = io.MousePos.x != lastMouse_.x || io.MousePos.y != lastMouse_.y;
    lastMouse_ = io.MousePos;
    if (!capturing_) {
      if (underRow >= 0 && moved) {
        row_ = underRow;
        if (underSlot >= 0) slot_ = underSlot;
      }
      if (underRow >= 0 && ImGui::IsMouseClicked(0)) {
        row_ = underRow;
        if (underTab >= 0) {
          device_ = underTab;
          note_.clear();
        } else if (underRow == kPromptsRow || underRow == kIconsRow) {
          StepChoice(mx < x1 - 30 - 170 ? -1 : 1);  // the value's left arrow half steps back
        } else if (underRow >= kFirstAction && underRow < kRestoreRow && underSlot < 0) {
          // a click on the action's name: its first empty place, else the first
          slot_ = !Device().slots[row_ - kFirstAction][0] ? 0 : !Device().slots[row_ - kFirstAction][1] ? 1 : 0;
          Activate();
        } else {
          if (underSlot >= 0) slot_ = underSlot;
          Activate();
        }
      } else if (ImGui::IsMouseClicked(1)) {
        Close();
        if (closing_) return;
      }
      if (underRow >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    draw->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 8, 24, 120));
    draw->AddRectFilled(at(x0 - 7, y0 - 7), at(x1 + 7, y1 + 7), IM_COL32(250, 252, 255, 255), 3 * scale);
    draw->AddRectFilledMultiColor(at(x0, y0), at(x1, y1), IM_COL32(88, 196, 250, 255), IM_COL32(88, 196, 250, 255),
                                  IM_COL32(24, 92, 210, 255), IM_COL32(24, 92, 210, 255));
    for (float y = y0 + 3; y < y1; y += 6)
      draw->AddLine(at(x0, y), at(x1, y), IM_COL32(255, 255, 255, 16), std::max(1.f, scale));
    const ImU32 white = IM_COL32(255, 255, 255, 255), soft = IM_COL32(222, 238, 255, 255),
                warn = IM_COL32(255, 214, 90, 255), dim = IM_COL32(170, 196, 235, 255);
    {
      const char* title = "Button Mapping";
      bar.Text(origin.x + (x0 + 32) * scale, origin.y + (y0 + titleH / 2) * scale, title, white, true, 34);
      const auto& d = device_ ? controller_ : keyboard_;
      std::string state = d.custom ? "Custom" : std::string("Default, Configuration ") + char('A' + config_);
      if (!device_ && !d.custom) state = "Default (outrun.toml keys)";
      const float w = bar.Text(0, 0, state.c_str(), soft, false, 24);
      bar.Text(origin.x + (x1 - 32) * scale - w, origin.y + (y0 + titleH / 2) * scale, state.c_str(), soft, true, 24);
    }
    auto capsule = [&](float left, float top, float right, float bottom, bool lit, bool soft2) {
      const float r = (bottom - top) / 2 * scale;
      draw->AddRectFilled(at(left - 3, top - 3), at(right + 3, bottom + 3), IM_COL32(8, 24, 80, 255), r + 3 * scale);
      draw->AddRectFilled(at(left, top), at(right, bottom),
                          lit ? IM_COL32(255, 122, 0, 255) : soft2 ? IM_COL32(16, 54, 150, 255) : IM_COL32(22, 70, 190, 255), r);
      draw->AddRectFilled(at(left + 2, top + 2), at(right - 2, top + (bottom - top) / 2),
                          lit ? IM_COL32(255, 196, 40, 200) : IM_COL32(70, 150, 245, soft2 ? 110 : 170), r,
                          ImDrawFlags_RoundCornersTop);
    };
    for (int row = 0; row < kRows; ++row) {
      const float top = rowTop(row), bottom = top + kRowH, mid = origin.y + (top + kRowH / 2) * scale;
      if (row == kDeviceRow) {
        // Two tabs; the chosen device is lit, and orange when the row is chosen.
        const float half = (x1 - x0 - 40) / 2;
        for (int t = 0; t < 2; ++t) {
          const float l = x0 + 20 + t * (half + 10), r = l + half - 10;
          const bool chosen = t == device_;
          capsule(l, top, r, bottom, chosen && row_ == kDeviceRow, !chosen);
          const char* name = t ? "Controller" : "Keyboard";
          const float w = bar.Text(0, 0, name, white, false, 28);
          bar.Text(origin.x + ((l + r) / 2) * scale - w / 2, mid, name, chosen ? white : dim, true, 28);
        }
        continue;
      }
      if (row == kRestoreRow) {
        capsule(x0 + 20, top, x1 - 20, bottom, row_ == row, false);
        bar.Text(origin.x + (x0 + 44) * scale, mid, "Restore Defaults", white, true, 28);
        continue;
      }
      if (row == kPromptsRow || row == kIconsRow) {
        // As the game's option rows: the name on the left, the value between arrows on the right.
        const bool lit = row_ == row;
        capsule(x0 + 20, top, x1 - 20, bottom, lit, false);
        bar.Text(origin.x + (x0 + 44) * scale, mid, row == kPromptsRow ? "Button Prompts" : "Controller Icons", white,
                 true, 28);
        const char* value = row == kPromptsRow ? kPromptNames[prompts_] : kIconNames[icons_];
        const float centre = x1 - 30 - 170, half = 150, ah = 9;
        const float w = bar.Text(0, 0, value, white, false, 26);
        bar.Text(origin.x + centre * scale - w / 2, mid, value, white, true, 26);
        const ImU32 arrow = lit ? white : IM_COL32(150, 200, 255, 255);
        const float cy = top + kRowH / 2;
        draw->AddTriangleFilled(at(centre - half, cy), at(centre - half + ah * 1.4f, cy - ah),
                                at(centre - half + ah * 1.4f, cy + ah), arrow);
        draw->AddTriangleFilled(at(centre + half, cy), at(centre + half - ah * 1.4f, cy + ah),
                                at(centre + half - ah * 1.4f, cy - ah), arrow);
        continue;
      }
      const int action = row - kFirstAction;
      const bool rowLit = row_ == row;
      capsule(x0 + 20, top, x1 - 20, bottom, false, !rowLit);
      bar.Text(origin.x + (x0 + 44) * scale, mid, b::kActionNames[action], rowLit ? white : soft, true, 28);
      const auto& d = device_ ? controller_ : keyboard_;
      for (int s = 0; s < b::kSlots; ++s) {
        const float l = slotX(s), r = l + slotW;
        const bool lit = rowLit && s == slot_;
        capsule(l, top + 5, r, bottom - 5, lit, !lit);
        std::string text = InputName(d.slots[action][s]);
        if (lit && capturing_) {
          const bool blink = (std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() / 400) % 2;
          text = blink ? "..." : "";
        }
        const float size = bar.Text(0, 0, text.c_str(), white, false, 24) > (slotW - 24) * scale ? 19.f : 24.f;
        const float w = bar.Text(0, 0, text.c_str(), white, false, size);
        bar.Text(origin.x + ((l + r) / 2) * scale - w / 2, mid, text.c_str(), d.slots[action][s] || lit ? white : dim,
                 true, size);
      }
    }
    // The note: what just happened, or what the player can rely on.
    {
      std::string line1 = note_, line2;
      if (line1.empty() && row_ == kPromptsRow) {
        line1 = "The buttons the menus and races show. Automatic follows the device used last.";
      } else if (line1.empty() && row_ == kIconsRow) {
        line1 = "The controller pictures in those prompts. Automatic follows the controller plugged in.";
      } else if (line1.empty()) {
        if (device_) {
          line1 = "Start pauses. Menus always use the D-pad, left stick, A and B.";
          line2 = controller_.custom ? "Each action goes to the game as Configuration " + std::string(1, char('A' + config_)) + " expects."
                                     : "The defaults follow Help & Options > Controls > Configuration.";
        } else {
          line1 = "Esc and Enter pause. Menus always use the arrows, Enter, Space, Esc and Backspace.";
          line2 = "Each place holds one key; a key used elsewhere moves here.";
        }
      }
      const float ny = rowTop(kRows) - kRowGap + 22;
      for (const auto* line : {&line1, &line2}) {
        if (line->empty()) continue;
        const ImU32 colour = line == &line1 && !note_.empty() && noteWarn_ ? warn : soft;
        const float size = bar.Text(0, 0, line->c_str(), colour, false, 22) > (panelW - 60) * scale ? 18.f : 22.f;
        const float w = bar.Text(0, 0, line->c_str(), colour, false, size);
        bar.Text(origin.x + ((x0 + x1) / 2) * scale - w / 2, origin.y + (line == &line1 ? ny : ny + 26) * scale,
                 line->c_str(), colour, true, size);
      }
    }
    // Footer, as the game's: Back on the left, Clear and Change on the right.
    const bool pad = outrun::pointer::controllerConnected.load() || !REXCVAR_GET(outrun_test_script).empty();
    const float fy = origin.y + (y1 - 30) * scale;
    float x = origin.x + (x0 + 22) * scale;
    if (capturing_) {
      x += (pad ? bar.Button(x, fy, 'S', true) : bar.Key(x, fy, "Esc", true)) + bar.Gap();
      bar.Text(x, fy, "Cancel", white, true, 28);
      return;
    }
    x += (pad ? bar.Button(x, fy, 'B', true) : bar.Key(x, fy, "Esc", true)) + bar.Gap();
    bar.Text(x, fy, "Back", white, true, 28);
    const char* select = row_ == kDeviceRow ? "Switch" : row_ == kRestoreRow ? "Restore" : "Change";
    const float selectW = bar.Text(0, 0, select, white, false, 28);
    const float capW = pad ? bar.Button(0, 0, 'A', false) : bar.Key(0, 0, "Enter", false);
    float right = origin.x + (x1 - 22) * scale - capW;
    if (pad) bar.Button(right, fy, 'A', true);
    else bar.Key(right, fy, "Enter", true);
    right -= bar.Gap() + selectW;
    bar.Text(right, fy, select, white, true, 28);
    if (row_ >= kFirstAction && row_ < kRestoreRow) {
      const float clearW = bar.Text(0, 0, "Clear", white, false, 28);
      const float xW = pad ? bar.Button(0, 0, 'X', false) : bar.Key(0, 0, "Del", false);
      right -= bar.Spacing() + xW;
      if (pad) bar.Button(right, fy, 'X', true);
      else bar.Key(right, fy, "Del", true);
      bar.Text(right - bar.Gap() - clearW, fy, "Clear", white, true, 28);
    }
  }
};
std::unique_ptr<Box> box;
void (*previousOpen)(const std::string&) = nullptr;
}  // namespace

void Initialize(rex::ui::ImGuiDrawer* drawer, rex::ui::Window* window) {
  if (drawer) box = std::make_unique<Box>(drawer, window);
  // Test scripts: "open=bindings" opens this box as the card does.
  previousOpen = outrun::test_script::openHandler;
  outrun::test_script::openHandler = [](const std::string& name) {
    if (name == "bindings") Show();
    else if (previousOpen) previousOpen(name);
  };
}

void Show() {
  if (!box || pending.load()) return;
  pending = true;
}

void Shutdown() {
  box.reset();
  outrun::pointer::inputHeld = false;
}
}  // namespace outrun::bindings_prompt
