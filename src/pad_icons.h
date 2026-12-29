#pragma once
// Controller detection and matching button icons (j's brief, 18 Dec 2026, ported from the Breakdown port):
// which kind of controller the player holds (Xbox, PlayStation, Nintendo, Steam Deck), whether the prompts
// show keys or the controller (the device used last), and Kenney's Input Prompts icons for the prompts.
// Help & Options > Settings (and the pause menu's Settings) has the two settings, Button Prompts and Controller
// Icons (pc_menu.cpp). Where
// the icons go: pad_icons.cpp's first comment.
#include <cstdint>
#include <vector>

struct ImDrawList;
struct ImFontAtlas;

namespace outrun::pad_icons {

// The kind of controller (SDL's gamepad type, the Steam Deck first): Other gets Xbox icons.
enum class Family { None, Xbox, PlayStation, Nintendo, SteamDeck, Other };

// Which icons the controller prompts draw: the game's own (the Xbox 360's), or Kenney's.
enum Style : int { kGameArt = 0, kKeys = 1, kXbox = 2, kPlayStation = 3, kNintendo = 4, kSteamDeck = 5 };

// The buttons a prompt can show, the Xbox names (a Nintendo pad's by place: kA is its bottom button, B).
enum Button : int {
  kA, kB, kX, kY, kStart, kBack, kLB, kRB, kLT, kRT, kLS, kRS,
  kDUp, kDDown, kDLeft, kDRight, kDVertical, kDHorizontal, kLStick, kRStick, kButtons
};

// The poll that follows the controllers and the keyboard (a thread, about 30 times a second).
void Start();
void Stop();

// Help & Options > Button Mapping (bindings_prompt.cpp). Button Prompts: 0 Automatic (the device used last), 1 Keyboard and Mouse,
// 2 Controller. Controller Icons: 0 Automatic (the kind detected; an Xbox pad keeps the game's own),
// 1 Xbox 360 (the game's own), 2 Xbox, 3 PlayStation, 4 Nintendo, 5 Steam Deck. Live (the outrun_button_prompts
// and outrun_controller_icons cvars, saved in pc-settings.toml).
unsigned ButtonPrompts();
unsigned ControllerIcons();
void SetButtonPrompts(unsigned value);
void SetControllerIcons(unsigned value);

// Whether the prompts show keys and the mouse: Button Prompts, or with Automatic the keyboard or mouse used
// more recently than a controller, or no controller plugged in.
bool PromptsForKeyboard();
// A controller is plugged in, or a test pad stands in for one (outrun_test_pad).
bool ControllerPresent();
// The kind of controller used last (or plugged in last); None without one.
Family DetectedFamily();
// The controller icons: kGameArt or kXbox..kSteamDeck (Controller Icons, or the kind detected).
int PadStyle();
// The menus' icon atlas (native_gpu.cpp keyglyphs): kKeys for keyboard prompts, else PadStyle().
int AtlasStyle();
// What the button is called on this style's controller (LB, L1, L; Menu, Options, +), for text.
const char* ButtonName(int style, Button button);
// The title screen's "PRESS START" for a controller of this style; null for the game's own text.
const char* PressStartText(int style);

// Kenney's icon for the button as straight RGBA (size x size, drawn 8x larger and filtered down), in Breakdown's
// look: white (or the face button's colour) on a dark backing over a soft shadow. Empty for kGameArt or kKeys.
std::vector<uint8_t> RenderIcon(int style, Button button, uint32_t size);

// The overlays (prompt_bar.h): Kenney's fonts in the ImGui atlas (from OnConfigureFonts), and the icon drawn
// centred on (x, y) in a cap of radius r. false when there is no icon (kGameArt: the caller draws its own).
void LoadFonts(ImFontAtlas* atlas);
bool DrawIcon(ImDrawList* draw, int style, Button button, float x, float y, float r);

}  // namespace outrun::pad_icons
