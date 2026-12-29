#pragma once
// Button Mapping at run time (input_bindings_core.h has the rules; the box is
// bindings_prompt.cpp; docs/CONTROLS.md). Saved to input-bindings.toml beside
// pc-settings.toml.
#include "input_bindings_core.h"
#include <filesystem>
#include <string>

namespace rex::input { struct X_INPUT_STATE; }

namespace outrun::bindings {
// Reads input-bindings.toml from `folder` (missing file: defaults).
void Load(const std::filesystem::path& folder);
// Writes the current bindings; false (with the reason) when that fails.
bool Save(std::string& error);
// The stored bindings (custom = false: the defaults are in use).
DeviceBindings Keyboard();
DeviceBindings Controller();
// What the box shows: the stored bindings, or the defaults for `config`.
DeviceBindings ShownKeyboard(int config);
DeviceBindings ShownController(int config);
// Replaces both devices' bindings; they apply from the next input poll.
void Set(const DeviceBindings& keyboard, const DeviceBindings& controller);

// The game's Controls > Configuration (0-7 = A-H), read from its settings.
int GameConfig();

// Key names: the SDK's (outrun.toml keybind_* names) in the file, friendlier
// ones on screen.
std::string KeyFileName(uint16_t vk);
std::string KeyLabel(uint16_t vk);
uint16_t ParseKey(const std::string& name);

// The keyboard wrapper's key events (keyboard_input.h), for custom keys in races.
void KeyDown(uint16_t vk);
void KeyUp(uint16_t vk);
void ClearKeys();
// Is a key held (or a short tap still being held for the game's next poll)?
bool KeyHeld(uint16_t vk);

// True during a race: the player's car is being drawn, no menu reads input and
// it is not the title screen. (Some menus, such as Help & Options' cards, read
// the pad without the menu-input native, so menu polling alone is not enough.)
bool RaceActive();
// The same test without RaceActive's logging, for other threads (the steering wheel's forces).
bool RaceNow();
// The player car drawer ran (vehicle_detail.cpp), every drawn frame of a race.
void NoteCarDrawn();
// Race input with custom bindings, in place: `controller` turns a pad state's
// bound inputs into the Configuration's (Start stays); `keys` replaces a
// keyboard state's actions with the bound keys' (its Start stays). Returns
// false (state untouched) when that device has no custom bindings or no race
// is under way.
bool ApplyController(rex::input::X_INPUT_STATE* state);
bool ApplyKeyboard(rex::input::X_INPUT_STATE* state, uint16_t startBits);

// Issue #19 (input_bindings_core.h PadSlot/FoldPad): player 1 is the first connected pad, and in races it
// also gets the other pads' input. outrun_pads_player1 (on by default; off = the SDK's XInput numbering).
bool PadsPlayerOne();
void FoldInto(rex::input::X_INPUT_STATE& into, const rex::input::X_INPUT_STATE& from);

// The Button Mapping box's controller reader: every input of pad `user` as the
// game's SDL driver reads it, before any binding (controller_presence.h sets it).
using PadReader = bool (*)(unsigned user, rex::input::X_INPUT_STATE* state);
void SetPadReader(PadReader reader);
// Pad `user` (0-3): the background tests' scripted pad for user 0 when one is
// set, else the reader's. False when no pad is there.
bool ReadPad(unsigned user, rex::input::X_INPUT_STATE* state);
}  // namespace outrun::bindings
