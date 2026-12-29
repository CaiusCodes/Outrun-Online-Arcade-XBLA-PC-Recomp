// Controller detection and Kenney's button icons (pad_icons.h), ported from the Breakdown port (its
// sdk/runtime/core/input.cpp PadFamily, src/common/keyboard_pad.cpp PadStyle and PromptsForKeyboard,
// src/game/prompt_icons.cpp kPadIcons, InkOf, SolidOf, DpadNoneOf and DrawKenney, src/game/prompt_canvas.cpp).
//
// Where OutRun shows controller buttons, and how each is swapped (traced 18 Dec 2026):
// - The menus' footer prompts (A Select, B Back / Exit Game, X Color on car select, Y; the pause menu's and the
//   options popups' Accept and Cancel): the front end's 2048x2048 DXT3 atlas, whose 36x36 A, X and Y icons sit
//   in a row at (1288, 1008) and B at (2012, 732). The menu_manager footer widgets (controller_prompts.cpp)
//   draw them from there, so every screen that shows them changes alike. The native renderer already drew key
//   caps over them for keyboard prompts (native_gpu.cpp keyglyphs); it now draws Kenney's icons there too (way
//   B of the brief: the game's texture made again from the icon font, AtlasStyle), and leaves the atlas
//   untouched for the game's own style. The Classic renderer (outrun.toml gpu_native = false) shows the game's
//   own art always.
// - The title screen's PRESS START: a text (id E9F4569D) that pc_menu.cpp swaps for PRESS ANY KEY without a
//   controller; PRESS OPTIONS and PRESS + for PlayStation and Nintendo icons (PressStartText).
// - The port's own overlays, drawn with ImGui (prompt_bar.h Bar::Button): the high-score initials bar
//   (keyboard_prompt.cpp: D-pad, A, B, START), the restart and update boxes (A, B). Kenney's icons are drawn
//   there from the same fonts (DrawIcon); the game's own style keeps the round buttons drawn before.
// - The same atlas also holds a picture of an Xbox 360 controller and one of a PlayStation 3 controller
//   (left from the PS3 version); the game shows neither on PC that we have seen, so they are left alone.
// The race HUD shows no buttons.
#include "pad_icons.h"
#include "kenney_icons.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <SDL3/SDL.h>
#include <imgui.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// ImGui's copy of stb_truetype, its functions static to this file (as native_gpu.cpp's on Linux).
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#endif
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <imstb_truetype.h>
#ifdef __clang__
#pragma clang diagnostic pop
#endif

REXCVAR_DECLARE(std::string, outrun_test_script);  // test_script.h

REXCVAR_DEFINE_INT32(outrun_button_prompts, 0, "OutRun/Controls",
                     "Button prompts: 0 Automatic (the device used last), 1 Keyboard and Mouse, 2 Controller")
    .range(0, 2);
REXCVAR_DEFINE_INT32(outrun_controller_icons, 0, "OutRun/Controls",
                     "Controller icons: 0 Automatic, 1 Xbox 360 (the game's own), 2 Xbox, 3 PlayStation, 4 Nintendo, "
                     "5 Steam Deck")
    .range(0, 5);
REXCVAR_DEFINE_STRING(outrun_test_pad, "", "OutRun/Test",
                      "Test: a pretend controller, by seconds since start: 'ps', or '0:xbox,20:ps,40:keys' (xbox, ps, "
                      "nintendo, deck, other, none; keys = the keyboard used then)");

namespace outrun::pad_icons {
namespace {

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

// The device used last (steady-clock ms) and the controller: its SDL instance id and kind.
std::atomic<int64_t> g_keyboard_ms{0}, g_pad_ms{0};
std::atomic<int> g_family{int(Family::None)};
std::atomic<bool> g_any_pad{false};

// The test pad (outrun_test_pad): from `at` seconds, this kind, or the keyboard.
struct TestStep { double at; Family family; bool keys; };
std::vector<TestStep> g_test;
int64_t g_start_ms = 0;

std::thread g_thread;
std::mutex g_lock;
std::condition_variable g_wake;
bool g_stop = false;

// Breakdown's PadFamily: the Steam Deck's controls first (Valve's 28DE:1205, its name, or Steam Input's virtual
// pad, Valve's too, with SteamDeck=1), keeping a PlayStation or Nintendo pad on a Deck its own kind; then SDL's type.
Family FamilyOf(SDL_JoystickID id) {
  if (!id) return Family::None;
  const SDL_GamepadType type = SDL_GetGamepadTypeForID(id);
  const char* name = SDL_GetGamepadNameForID(id);
  const char* deck = std::getenv("SteamDeck");
  const bool valve = SDL_GetGamepadVendorForID(id) == 0x28DE;
  const bool own_kind = type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5 ||
                        type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO ||
                        type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT ||
                        type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT ||
                        type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR || type == SDL_GAMEPAD_TYPE_GAMECUBE;
  if (!own_kind && ((valve && SDL_GetGamepadProductForID(id) == 0x1205) || (name && std::strstr(name, "Steam Deck")) ||
                    (valve && deck && std::strcmp(deck, "1") == 0)))
    return Family::SteamDeck;
  switch (type) {
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE: return Family::Xbox;
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5: return Family::PlayStation;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
    case SDL_GAMEPAD_TYPE_GAMECUBE: return Family::Nintendo;
    default: return Family::Other;
  }
}

const char* FamilyName(Family f) {
  switch (f) {
    case Family::None: return "none";
    case Family::Xbox: return "Xbox";
    case Family::PlayStation: return "PlayStation";
    case Family::Nintendo: return "Nintendo";
    case Family::SteamDeck: return "Steam Deck";
    default: return "other (Xbox icons)";
  }
}

// A press, a trigger past about a quarter, or a stick pushed well past its rest (12000 of 32767, as Breakdown).
bool PadActive(SDL_Gamepad* pad) {
  for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; ++b)
    if (SDL_GetGamepadButton(pad, SDL_GamepadButton(b))) return true;
  for (SDL_GamepadAxis a : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER})
    if (SDL_GetGamepadAxis(pad, a) > 8000) return true;
  for (SDL_GamepadAxis a : {SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, SDL_GAMEPAD_AXIS_RIGHTX,
                            SDL_GAMEPAD_AXIS_RIGHTY}) {
    const int v = SDL_GetGamepadAxis(pad, a);
    if (v > 12000 || v < -12000) return true;
  }
  return false;
}

#ifdef _WIN32
// Windows: outrun.exe links its own copy of SDL (the SDK's is inside rexruntime.dll and not exported), and
// nothing started that copy's gamepads or windows, so it saw no real controller and no key: the prompts
// stayed the keyboard's with a pad in hand (found 27 Dec 2026: SDL_WasInit(SDL_INIT_GAMEPAD) was 0 here).
// This copy now reads pads itself through XInput and DirectInput only: no raw input (one registration per
// process; it would take the SDK's), no HIDAPI, GameInput or WGI (they would open PlayStation and Switch pads
// a second time and send them set-up reports). Its events are off: Poll updates the pads itself.
bool g_own_sdl = false;
std::vector<SDL_Gamepad*> g_opened;

void StartOwnSdl() {
  SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
  SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
  SDL_SetHint(SDL_HINT_JOYSTICK_GAMEINPUT, "0");
  SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "0");
  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
  g_own_sdl = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
  if (!g_own_sdl) {
    REXLOG_WARN("Controller icons: controllers cannot be read ({}); the prompts follow Button Prompts", SDL_GetError());
    return;
  }
  SDL_SetJoystickEventsEnabled(false);
  SDL_SetGamepadEventsEnabled(false);
}

void StopOwnSdl() {
  for (SDL_Gamepad* pad : g_opened) SDL_CloseGamepad(pad);
  g_opened.clear();
  if (g_own_sdl) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
  g_own_sdl = false;
}

// The pads now connected, opened here (so their buttons can be read); pads gone are closed.
void UpdateOwnSdl() {
  if (!g_own_sdl) return;
  SDL_UpdateGamepads();
  for (auto it = g_opened.begin(); it != g_opened.end();) {
    if (SDL_GamepadConnected(*it)) { ++it; continue; }
    SDL_CloseGamepad(*it);
    it = g_opened.erase(it);
  }
  int count = 0;
  SDL_JoystickID* ids = SDL_GetGamepads(&count);
  for (int i = 0; ids && i < count; ++i)
    if (!SDL_GetGamepadFromID(ids[i]))
      if (SDL_Gamepad* pad = SDL_OpenGamepad(ids[i])) g_opened.push_back(pad);
  SDL_free(ids);
}

// A key (not a modifier, function key, Print Screen or lock key) or a mouse button, with the game's window in front.
bool KeyboardActive() {
  const HWND front = GetForegroundWindow();
  DWORD process = 0;
  if (!front || !GetWindowThreadProcessId(front, &process) || process != GetCurrentProcessId()) return false;
  for (int vk = 0x01; vk <= 0xFE; ++vk) {
    if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || (vk >= VK_LSHIFT && vk <= VK_RMENU) || vk == VK_LWIN ||
        vk == VK_RWIN || vk == VK_APPS || (vk >= VK_F1 && vk <= VK_F24) || vk == VK_SNAPSHOT || vk == VK_CAPITAL ||
        vk == VK_NUMLOCK || vk == VK_SCROLL || vk == 0x07 || (vk >= 0x0A && vk <= 0x0B) || vk == 0xFF)
      continue;
    if (GetAsyncKeyState(vk) & 0x8000) return true;
  }
  return false;
}
#else
// A key (not a modifier, function key or Print Screen) or a mouse button, in the game's window.
bool KeyboardActive() {
  if (!SDL_GetKeyboardFocus()) return false;
  int count = 0;
  const bool* keys = SDL_GetKeyboardState(&count);
  for (int k = 4; keys && k < count && k < SDL_SCANCODE_LCTRL; ++k) {
    if ((k >= SDL_SCANCODE_F1 && k <= SDL_SCANCODE_PRINTSCREEN) || (k >= SDL_SCANCODE_F13 && k <= SDL_SCANCODE_F24))
      continue;
    if (keys[k]) return true;
  }
  return SDL_GetMouseFocus() && SDL_GetMouseState(nullptr, nullptr) != 0;
}
#endif

void Poll(SDL_JoystickID& current, std::vector<SDL_JoystickID>& known) {
  const int64_t now = NowMs();
  if (!g_test.empty()) {
    const double t = (now - g_start_ms) / 1000.0;
    const TestStep* step = &g_test.front();
    for (const auto& s : g_test)
      if (t >= s.at) step = &s;
    g_any_pad = step->family != Family::None || step->keys;
    if (step->keys) {
      g_keyboard_ms = now;
    } else {
      g_family = int(step->family);
      if (step->family != Family::None) g_pad_ms = now;
    }
    return;
  }
  bool pad_used = false;
  int count = 0;
#ifdef _WIN32
  UpdateOwnSdl();
#endif
  SDL_LockJoysticks();
  SDL_JoystickID* ids = SDL_GetGamepads(&count);
  std::vector<SDL_JoystickID> now_known(ids, ids + (ids ? count : 0));
  for (SDL_JoystickID id : now_known) {
    // A controller plugged in now: its icons straight away.
    if (std::find(known.begin(), known.end(), id) == known.end()) current = id;
    if (SDL_Gamepad* pad = SDL_GetGamepadFromID(id); pad && PadActive(pad)) {
      current = id;
      pad_used = true;
    }
  }
  if (std::find(now_known.begin(), now_known.end(), current) == now_known.end())
    current = now_known.empty() ? 0 : now_known.front();
  const Family family = FamilyOf(current);
  SDL_UnlockJoysticks();
  if (ids) SDL_free(ids);
  if (family != Family(g_family.load())) REXLOG_INFO("Controller icons: {} controller", FamilyName(family));
  known = std::move(now_known);
  g_family = int(family);
  g_any_pad = !known.empty();
  if (pad_used) g_pad_ms = now;
  // Steam Input can send keys and clicks for a controller's buttons: not while one was just pressed.
  else if (KeyboardActive() && now - g_pad_ms.load() > 150) g_keyboard_ms = now;
}

void ParseTest() {
  const std::string text = REXCVAR_GET(outrun_test_pad);
  g_test.clear();
  size_t at = 0;
  while (at < text.size()) {
    size_t end = text.find(',', at);
    if (end == std::string::npos) end = text.size();
    std::string item = text.substr(at, end - at);
    at = end + 1;
    double when = 0;
    if (const size_t colon = item.find(':'); colon != std::string::npos) {
      when = std::atof(item.substr(0, colon).c_str());
      item = item.substr(colon + 1);
    }
    TestStep step{when, Family::None, false};
    if (item == "xbox") step.family = Family::Xbox;
    else if (item == "ps") step.family = Family::PlayStation;
    else if (item == "nintendo") step.family = Family::Nintendo;
    else if (item == "deck") step.family = Family::SteamDeck;
    else if (item == "other") step.family = Family::Other;
    else if (item == "keys") step.keys = true;
    else if (item != "none") continue;
    g_test.push_back(step);
  }
  if (!g_test.empty()) REXLOG_INFO("Controller icons: test pad '{}'", text);
}

// Kenney's icon for each button by style (2 Xbox, 3 PlayStation, 4 Nintendo by place: SDL's bottom button, A's,
// is labelled B; 5 Steam Deck), in Button order. The d-pad's ways are outline icons, which fill the way meant.
constexpr kenney::Set kSets[6] = {kenney::kXbox, kenney::kXbox, kenney::kXbox, kenney::kPlayStation, kenney::kSwitch,
                                  kenney::kDeck};
constexpr const char* kIcons[6][kButtons] = {
    {},
    {},
    {"xbox_button_a", "xbox_button_b", "xbox_button_x", "xbox_button_y", "xbox_button_menu", "xbox_button_view",
     "xbox_lb", "xbox_rb", "xbox_lt", "xbox_rt", "xbox_ls", "xbox_rs", "xbox_dpad_up_outline",
     "xbox_dpad_down_outline", "xbox_dpad_left_outline", "xbox_dpad_right_outline", "xbox_dpad_vertical_outline",
     "xbox_dpad_horizontal_outline", "xbox_stick_l", "xbox_stick_r"},
    {"playstation_button_cross_outline", "playstation_button_circle_outline", "playstation_button_square_outline",
     "playstation_button_triangle_outline", "playstation5_button_options", "playstation5_button_create",
     "playstation_trigger_l1", "playstation_trigger_r1", "playstation_trigger_l2", "playstation_trigger_r2",
     "playstation_button_l3", "playstation_button_r3", "playstation_dpad_up_outline", "playstation_dpad_down_outline",
     "playstation_dpad_left_outline", "playstation_dpad_right_outline", "playstation_dpad_vertical_outline",
     "playstation_dpad_horizontal_outline", "playstation_stick_l", "playstation_stick_r"},
    {"switch_button_b", "switch_button_a", "switch_button_y", "switch_button_x", "switch_button_plus",
     "switch_button_minus", "switch_button_l", "switch_button_r", "switch_button_zl", "switch_button_zr",
     "switch_stick_l_press", "switch_stick_r_press", "switch_dpad_up_outline", "switch_dpad_down_outline",
     "switch_dpad_left_outline", "switch_dpad_right_outline", "switch_dpad_vertical_outline",
     "switch_dpad_horizontal_outline", "switch_stick_l", "switch_stick_r"},
    {"steamdeck_button_a", "steamdeck_button_b", "steamdeck_button_x", "steamdeck_button_y",
     "steamdeck_button_options", "steamdeck_button_view", "steamdeck_button_l1", "steamdeck_button_r1",
     "steamdeck_button_l2", "steamdeck_button_r2", "steamdeck_stick_l_press", "steamdeck_stick_r_press",
     "steamdeck_dpad_up_outline", "steamdeck_dpad_down_outline", "steamdeck_dpad_left_outline",
     "steamdeck_dpad_right_outline", "steamdeck_dpad_vertical_outline", "steamdeck_dpad_horizontal_outline",
     "steamdeck_stick_l", "steamdeck_stick_r"},
};

// What each button is called by style (0 the game's own: the Xbox 360's; Breakdown's kPadNames).
constexpr const char* kNames[6][kButtons] = {
    {"A", "B", "X", "Y", "START", "BACK", "LB", "RB", "LT", "RT", "LS click", "RS click", "D-pad up", "D-pad down",
     "D-pad left", "D-pad right", "D-pad", "D-pad", "Left stick", "Right stick"},
    {},
    {"A", "B", "X", "Y", "Menu", "View", "LB", "RB", "LT", "RT", "LS click", "RS click", "D-pad up", "D-pad down",
     "D-pad left", "D-pad right", "D-pad", "D-pad", "Left stick", "Right stick"},
    {"Cross", "Circle", "Square", "Triangle", "Options", "Create", "L1", "R1", "L2", "R2", "L3", "R3", "D-pad up",
     "D-pad down", "D-pad left", "D-pad right", "D-pad", "D-pad", "Left stick", "Right stick"},
    {"B", "A", "Y", "X", "+", "-", "L", "R", "ZL", "ZR", "LS click", "RS click", "D-pad up", "D-pad down",
     "D-pad left", "D-pad right", "D-pad", "D-pad", "Left stick", "Right stick"},
    {"A", "B", "X", "Y", "Menu", "View", "L1", "R1", "L2", "R2", "L3", "R3", "D-pad up", "D-pad down", "D-pad left",
     "D-pad right", "D-pad", "D-pad", "Left stick", "Right stick"},
};

bool KenneyStyle(int style) { return style >= kXbox && style <= kSteamDeck; }
const char* IconName(int style, Button b) { return KenneyStyle(style) && b >= 0 && b < kButtons ? kIcons[style][b] : nullptr; }

// An outline icon's filled twin, the same shape whole (the d-pad's plain cross), drawn dark under it as its
// backing; empty for an icon that is filled itself.
std::string SolidOf(const std::string& name) {
  constexpr const char kOutline[] = "_outline";
  if (name.size() < 8 || name.compare(name.size() - 8, 8, kOutline) != 0) return {};
  if (const size_t d = name.find("_dpad_"); d != std::string::npos) return name.substr(0, d) + "_dpad";
  return name.substr(0, name.size() - 8);
}
// The d-pad's outline-only cross under a direction's outline icon ("xbox_dpad_up_outline" -> "xbox_dpad_none").
std::string DpadNoneOf(const std::string& name) {
  const size_t d = name.find("_dpad_");
  if (d == std::string::npos || SolidOf(name).empty()) return {};
  return name.substr(0, d) + "_dpad_none";
}

struct Rgba { float r = 0, g = 0, b = 0, a = 1; };
constexpr Rgba Grey(int v, float a = 1) { return {v / 255.0f, v / 255.0f, v / 255.0f, a}; }
constexpr Rgba Rgb(int r, int g, int b) { return {r / 255.0f, g / 255.0f, b / 255.0f, 1}; }

// Breakdown's look: how much of a cap's width (2R) an icon fills; white on a dark backing that fills the cut-out
// letters, so it reads on any picture, over a soft shadow.
constexpr float kIconFill = 0.94f;
constexpr Rgba kIconInk = Grey(250), kIconBack = Grey(22, 0.94f), kIconShade = Grey(0, 0.7f);
constexpr Rgba kDpadInk = Rgb(0xE7, 0x32, 0x46);  // Kenney's red for the d-pad's direction
// Kenney's colours: an Xbox face button in its own colour (the letter cut out); PlayStation's as Kenney's coloured
// outline icons, the ring and symbol in colour on a dark button; white for the rest.
Rgba InkOf(const char* name) {
  static const struct { const char* name; Rgba ink; } kColours[] = {
      {"xbox_button_a", Rgb(0x7D, 0xB7, 0x00)},
      {"xbox_button_b", Rgb(0xEF, 0x4E, 0x29)},
      {"xbox_button_x", Rgb(0x00, 0x9F, 0xEB)},
      {"xbox_button_y", Rgb(0xFE, 0xB5, 0x04)},
      {"playstation_button_cross_outline", Rgb(0x7C, 0x66, 0xE8)},
      {"playstation_button_circle_outline", Rgb(0xFF, 0x66, 0x66)},
      {"playstation_button_square_outline", Rgb(0xFF, 0x69, 0xF8)},
      {"playstation_button_triangle_outline", Rgb(0x40, 0xE2, 0xA0)},
  };
  for (const auto& c : kColours)
    if (std::strcmp(name, c.name) == 0) return c.ink;
  return kIconInk;
}

// Breakdown's DrawKenney, on anything that can draw a glyph fitted to a box and a rounded rectangle.
template <typename Glyph, typename Rect>
bool DrawKenney(kenney::Set set, const char* name, float aspect, float x, float y, float R, Glyph glyph, Rect rect) {
  const uint32_t code = name ? kenney::Code(set, name) : 0;
  if (!code) return false;
  const float side = 2 * R * kIconFill, w = aspect >= 1 ? side : side * aspect, h = aspect >= 1 ? side / aspect : side;
  const float off = std::max(1.0f, R * 0.07f);
  const uint32_t solid = kenney::Code(set, SolidOf(name).c_str());
  glyph(solid ? solid : code, x + off, y + off, w, h, kIconShade);
  {
    const float x0 = x - w / 2 + w * 0.12f, y0 = y - h / 2 + h * 0.12f, x1 = x - w / 2 + w * 0.88f,
                y1 = y - h / 2 + h * 0.88f;
    rect(x0, y0, x1, y1, std::min(x1 - x0, y1 - y0) * 0.25f, kIconBack);
  }
  // A d-pad direction as Kenney's coloured d-pad draws it: the cross white, the direction red.
  if (const uint32_t none = solid ? kenney::Code(set, DpadNoneOf(name).c_str()) : 0) {
    glyph(solid, x, y, w, h, kIconInk);
    glyph(code, x, y, w, h, kDpadInk);
    glyph(none, x, y, w, h, kIconInk);
    return true;
  }
  if (solid) glyph(solid, x, y, w, h, kIconBack);
  glyph(code, x, y, w, h, InkOf(name));
  return true;
}

// ---- The atlas icons: a canvas of premultiplied RGBA floats (Breakdown's prompt_canvas, what this needs of it).
struct Canvas {
  int w, h;
  std::vector<float> px;
  Canvas(int width, int height) : w(width), h(height), px(size_t(width) * height * 4, 0.0f) {}
  void Blend(int x, int y, const Rgba& c, float cov) {
    if (x < 0 || y < 0 || x >= w || y >= h || cov <= 0) return;
    const float a = c.a * std::min(cov, 1.0f);
    float* p = &px[(size_t(y) * w + x) * 4];
    p[0] = c.r * a + p[0] * (1 - a);
    p[1] = c.g * a + p[1] * (1 - a);
    p[2] = c.b * a + p[2] * (1 - a);
    p[3] = a + p[3] * (1 - a);
  }
};

const stbtt_fontinfo* MemoryFace(kenney::Set set) {
  static std::once_flag once;
  static stbtt_fontinfo faces[kenney::kSets];
  static bool ok[kenney::kSets] = {};
  std::call_once(once, [] {
    for (int s = 0; s < kenney::kSets; ++s) {
      const unsigned char* ttf = kenney::FontOf(kenney::Set(s)).ttf;
      ok[s] = ttf && stbtt_InitFont(&faces[s], ttf, stbtt_GetFontOffsetForIndex(ttf, 0));
    }
  });
  return ok[set] ? &faces[set] : nullptr;
}

bool GlyphBox(const stbtt_fontinfo* f, uint32_t code, int& x0, int& y0, int& x1, int& y1) {
  const int g = f ? stbtt_FindGlyphIndex(f, int(code)) : 0;
  return g && stbtt_GetGlyphBox(f, g, &x0, &y0, &x1, &y1) && x1 > x0 && y1 > y0;
}

float Aspect(kenney::Set set, const char* name) {
  int x0, y0, x1, y1;
  const uint32_t code = name ? kenney::Code(set, name) : 0;
  return code && GlyphBox(MemoryFace(set), code, x0, y0, x1, y1) ? float(x1 - x0) / float(y1 - y0) : 1.0f;
}

// One glyph scaled so its ink fills w x h centred on (cx, cy) as far as its shape allows.
void CanvasGlyph(Canvas& c, kenney::Set set, uint32_t code, float cx, float cy, float w, float h, Rgba col) {
  const stbtt_fontinfo* f = MemoryFace(set);
  int ux0, uy0, ux1, uy1;
  if (!GlyphBox(f, code, ux0, uy0, ux1, uy1)) return;
  const float scale = std::min(w / float(ux1 - ux0), h / float(uy1 - uy0));
  const float ox = cx - (ux0 + ux1) * scale / 2, oy = cy + (uy0 + uy1) * scale / 2;
  const float sx = ox - std::floor(ox), sy = oy - std::floor(oy);
  const int g = stbtt_FindGlyphIndex(f, int(code));
  int x0, y0, x1, y1;
  stbtt_GetGlyphBitmapBoxSubpixel(f, g, scale, scale, sx, sy, &x0, &y0, &x1, &y1);
  const int bw = x1 - x0, bh = y1 - y0;
  if (bw <= 0 || bh <= 0) return;
  std::vector<unsigned char> bmp(size_t(bw) * bh, 0);
  stbtt_MakeGlyphBitmapSubpixel(f, bmp.data(), bw, bh, bw, scale, scale, sx, sy, g);
  const int bx = int(std::floor(ox)) + x0, by = int(std::floor(oy)) + y0;
  for (int y = 0; y < bh; ++y)
    for (int x = 0; x < bw; ++x)
      if (const unsigned char v = bmp[size_t(y) * bw + x]) c.Blend(bx + x, by + y, col, v / 255.0f);
}

void CanvasRoundRect(Canvas& c, float x0, float y0, float x1, float y1, float round, Rgba col) {
  round = std::min({round, (x1 - x0) / 2, (y1 - y0) / 2});
  const float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hx = (x1 - x0) / 2 - round, hy = (y1 - y0) / 2 - round;
  for (int y = std::max(0, int(y0) - 1); y <= std::min(c.h - 1, int(y1) + 1); ++y)
    for (int x = std::max(0, int(x0) - 1); x <= std::min(c.w - 1, int(x1) + 1); ++x) {
      const float qx = std::abs(x + 0.5f - cx) - hx, qy = std::abs(y + 0.5f - cy) - hy;
      const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
      const float d = std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - round;
      c.Blend(x, y, col, std::clamp(0.5f - d, 0.0f, 1.0f));
    }
}

// ---- The overlays: Kenney's fonts in the ImGui atlas.
ImFont* g_fonts[kenney::kSets] = {};
std::vector<ImWchar> g_ranges[kenney::kSets];

std::string Utf8(uint32_t cp) {
  std::string s;
  if (cp < 0x80) {
    s += char(cp);
  } else if (cp < 0x800) {
    s += char(0xC0 | (cp >> 6));
    s += char(0x80 | (cp & 0x3F));
  } else {
    s += char(0xE0 | (cp >> 12));
    s += char(0x80 | ((cp >> 6) & 0x3F));
    s += char(0x80 | (cp & 0x3F));
  }
  return s;
}

ImU32 Col(Rgba c) {
  return IM_COL32(int(c.r * 255 + 0.5f), int(c.g * 255 + 0.5f), int(c.b * 255 + 0.5f), int(c.a * 255 + 0.5f));
}

}  // namespace

void Start() {
  ParseTest();
  g_start_ms = NowMs();
  std::lock_guard lock(g_lock);
  if (g_thread.joinable()) return;
  g_stop = false;
  g_thread = std::thread([] {
    SDL_JoystickID current = 0;
    std::vector<SDL_JoystickID> known;
#ifdef _WIN32
    if (g_test.empty()) StartOwnSdl();  // (this thread alone uses outrun.exe's copy of SDL)
#endif
    std::unique_lock lock(g_lock);
    while (!g_stop) {
      lock.unlock();
      Poll(current, known);
      lock.lock();
      g_wake.wait_for(lock, std::chrono::milliseconds(33), [] { return g_stop; });
    }
#ifdef _WIN32
    lock.unlock();
    StopOwnSdl();
#endif
  });
}

void Stop() {
  std::thread thread;
  {
    std::lock_guard lock(g_lock);
    g_stop = true;
    thread = std::move(g_thread);
  }
  g_wake.notify_all();
  if (thread.joinable()) thread.join();
}

unsigned ButtonPrompts() { return unsigned(std::clamp(REXCVAR_GET(outrun_button_prompts), 0, 2)); }
unsigned ControllerIcons() { return unsigned(std::clamp(REXCVAR_GET(outrun_controller_icons), 0, 5)); }
void SetButtonPrompts(unsigned value) {
  rex::cvar::SetFlagByName("outrun_button_prompts", std::to_string(std::min(value, 2u)));
}
void SetControllerIcons(unsigned value) {
  rex::cvar::SetFlagByName("outrun_controller_icons", std::to_string(std::min(value, 5u)));
}

bool PromptsForKeyboard() {
  const unsigned mode = ButtonPrompts();
  if (mode == 1) return true;
  if (mode == 2) return false;
  // Background test runs (a scripted pad, no real one): the controller's prompts, as before.
  if (!g_any_pad.load()) return g_test.empty() && REXCVAR_GET(outrun_test_script).empty();
  return g_keyboard_ms.load() > g_pad_ms.load();
}

bool ControllerPresent() { return g_any_pad.load() || !g_test.empty(); }

Family DetectedFamily() { return Family(g_family.load()); }

int PadStyle() {
  const unsigned icons = ControllerIcons();
  if (icons == 1) return kGameArt;
  if (icons >= 2) return int(icons);
  switch (DetectedFamily()) {
    case Family::PlayStation: return kPlayStation;
    case Family::Nintendo: return kNintendo;
    case Family::SteamDeck: return kSteamDeck;
    default: return kGameArt;  // an Xbox pad (or another kind) keeps the game's own Xbox 360 icons
  }
}

int AtlasStyle() { return PromptsForKeyboard() ? kKeys : PadStyle(); }

const char* ButtonName(int style, Button button) {
  if (button < 0 || button >= kButtons) return "";
  const int row = KenneyStyle(style) ? style : 0;
  return kNames[row][button];
}

const char* PressStartText(int style) {
  return style == kPlayStation ? "PRESS OPTIONS" : style == kNintendo ? "PRESS +" : nullptr;
}

std::vector<uint8_t> RenderIcon(int style, Button button, uint32_t size) {
  const char* name = IconName(style, button);
  if (!name || !size) return {};
  constexpr int kSuper = 8;  // drawn 8x larger, then each 8x8 block averaged
  const int big = int(size) * kSuper;
  Canvas c(big, big);
  const kenney::Set set = kSets[style];
  const bool drawn = DrawKenney(
      set, name, Aspect(set, name), big / 2.0f, big / 2.0f, big / 2.0f / 1.07f,
      [&](uint32_t code, float x, float y, float w, float h, Rgba col) { CanvasGlyph(c, set, code, x, y, w, h, col); },
      [&](float x0, float y0, float x1, float y1, float round, Rgba col) {
        CanvasRoundRect(c, x0, y0, x1, y1, round, col);
      });
  if (!drawn) return {};
  std::vector<uint8_t> rgba(size_t(size) * size * 4);
  for (uint32_t y = 0; y < size; ++y)
    for (uint32_t x = 0; x < size; ++x) {
      float sum[4] = {};
      for (int sy = 0; sy < kSuper; ++sy)
        for (int sx = 0; sx < kSuper; ++sx) {
          const float* p = &c.px[((size_t(y) * kSuper + sy) * big + size_t(x) * kSuper + sx) * 4];
          for (int k = 0; k < 4; ++k) sum[k] += p[k];
        }
      uint8_t* o = &rgba[(size_t(y) * size + x) * 4];
      const float a = sum[3] / (kSuper * kSuper);
      if (a <= 1e-4f) {  // the edge's colour, so soft rims do not lighten when filtered
        o[0] = o[1] = o[2] = 10;
        o[3] = 0;
        continue;
      }
      for (int k = 0; k < 3; ++k) o[k] = uint8_t(std::clamp(sum[k] / sum[3], 0.0f, 1.0f) * 255 + 0.5f);
      o[3] = uint8_t(std::clamp(a, 0.0f, 1.0f) * 255 + 0.5f);
    }
  return rgba;
}

void LoadFonts(ImFontAtlas* atlas) {
  if (!atlas) return;
  // Each set's code points the prompts use: the icons, their filled twins and the d-pad's outline-only cross.
  std::vector<uint32_t> codes[kenney::kSets];
  for (int style = kXbox; style <= kSteamDeck; ++style)
    for (const char* name : kIcons[style]) {
      const kenney::Set set = kSets[style];
      for (const std::string& n : {std::string(name), SolidOf(name), DpadNoneOf(name)})
        if (const uint32_t c = kenney::Code(set, n.c_str())) codes[set].push_back(c);
    }
  for (int s = 0; s < kenney::kSets; ++s) {
    if (codes[s].empty()) continue;
    std::sort(codes[s].begin(), codes[s].end());
    codes[s].erase(std::unique(codes[s].begin(), codes[s].end()), codes[s].end());
    g_ranges[s].clear();
    for (uint32_t c : codes[s]) g_ranges[s].insert(g_ranges[s].end(), {ImWchar(c), ImWchar(c)});
    g_ranges[s].push_back(0);
    const kenney::Font& font = kenney::FontOf(kenney::Set(s));
    ImFontConfig config;
    config.FontDataOwnedByAtlas = false;  // built into the executable
    config.OversampleH = config.OversampleV = 2;
    std::snprintf(config.Name, sizeof(config.Name), "Kenney %d", s);
    // Baked large and drawn smaller, as ui_font's face.
    g_fonts[s] = atlas->AddFontFromMemoryTTF(const_cast<unsigned char*>(font.ttf), int(font.size), 64.0f, &config,
                                             g_ranges[s].data());
  }
  REXLOG_INFO("Controller icons: Kenney's Input Prompts fonts loaded for the overlays");
}

bool DrawIcon(ImDrawList* draw, int style, Button button, float x, float y, float r) {
  const char* name = IconName(style, button);
  if (!draw || !name) return false;
  const kenney::Set set = kSets[style];
  ImFont* font = g_fonts[set];
  if (!font) return false;
  ImFontBaked* baked = font->GetFontBaked(font->LegacySize);
  if (!baked) return false;
  const ImFontGlyph* main = baked->FindGlyphNoFallback(ImWchar(kenney::Code(set, name)));
  if (!main || main->X1 <= main->X0 || main->Y1 <= main->Y0) return false;
  const float aspect = (main->X1 - main->X0) / (main->Y1 - main->Y0);
  return DrawKenney(
      set, name, aspect, x, y, r,
      [&](uint32_t code, float cx, float cy, float w, float h, Rgba col) {
        const ImFontGlyph* g = baked->FindGlyphNoFallback(ImWchar(code));
        if (!g || g->X1 <= g->X0 || g->Y1 <= g->Y0) return;
        const float k = std::min(w / (g->X1 - g->X0), h / (g->Y1 - g->Y0));
        const ImVec2 at(cx - (g->X0 + g->X1) / 2 * k, cy - (g->Y0 + g->Y1) / 2 * k);
        draw->AddText(font, baked->Size * k, at, Col(col), Utf8(code).c_str());
      },
      [&](float x0, float y0, float x1, float y1, float round, Rgba col) {
        draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), Col(col), round);
      });
}

}  // namespace outrun::pad_icons
