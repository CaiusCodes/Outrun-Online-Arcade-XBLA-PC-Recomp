#pragma once
#include <array>
#include <filesystem>
#include <string>
namespace rex { class Runtime; namespace ui { class Window; } }
namespace outrun::pc_menu {
void InitializePrototype(rex::Runtime* runtime, rex::ui::Window* window);
void LoadPrototypeSettings(const std::filesystem::path& configPath);
void ShutdownPrototype();
// The committed PC settings (pc_settings_store.h order) and whether the PC
// menu is on, for the player log.
std::array<unsigned, 30> CurrentSettings();
bool PrototypeActive();
// Button Prompts and Controller Icons (pad_icons.h), set in the Button Mapping box (bindings_prompt.cpp): saved
// in pc-settings.toml with the committed settings. False, with the reason, when the file can't be written or the
// PC menu is off (then the values stay live until the game closes).
bool SavePromptSettings(unsigned prompts, unsigned icons, std::string& error);
}
