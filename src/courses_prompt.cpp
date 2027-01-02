// The extra courses' screen: adds and removes the OutRun 2, Scud Race and Daytona courses inside the game, with a controller,
// the keyboard or the mouse, so that it also works in the Steam Deck's Game Mode. What the pages say and do is in
// src/courses/screen.cpp; this draws them in the style of the other boxes (restart_prompt.cpp, update_prompt.cpp): the game's
// option popup frame, capsule rows with the orange highlight and the footer's key caps or pad buttons. A long list shows a
// part of its rows and moves with the choice; left and right jump a page. While it shows, the menus get no input
// (pointer::inputHeld), and it is held until the press that closed it is let go.
#include "courses_prompt.h"
#include "courses/screen.h"
#include "courses/texts.h"
#include "keyboard_prompt.h"
#include "menu_footer.h"
#include "menu_pointer.h"
#include "prompt_bar.h"
#include "restart_prompt.h"
#include "test_script.h"
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/window.h>
#include <imgui.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>
// After the SDK's input header: Xinput.h's macros reuse its enum names.
#if defined(_WIN32)
#include <Xinput.h>
#else
#include "win32_compat.h"
#endif

namespace outrun::courses_prompt {
namespace {
using outrun::courses::Say;
using outrun::courses::Screen;
using outrun::prompt_bar::Bar;
std::atomic<bool> pending{false};
std::filesystem::path resources;

constexpr float kPanelW = 900, kRowH = 46, kRowGap = 10, kTitleLine = 36, kBodyLine = 28;
constexpr float kTitleSize = 30, kBodySize = 23, kRowSize = 27, kDetailSize = 21, kSmallest = 18;
constexpr int kMostRows = 7;

// The overlay's font has the letters up to U+00FF: other quotation marks become plain ones.
std::string Drawable(std::string text) {
  for (const char* quote : {"\xE2\x80\x9E", "\xE2\x80\x9C", "\xE2\x80\x9D"})
    for (size_t at; (at = text.find(quote)) != text.npos;) text.replace(at, 3, "\"");
  return text;
}
// Cuts `text` in its middle until `fits`, never inside a letter.
template <class Fits>
std::string Shorten(const std::string& text, const Fits& fits) {
  if (fits(text)) return text;
  const auto start = [&](size_t at) {
    while (at > 0 && at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) --at;
    return at;
  };
  for (size_t keep = text.size() - 1; keep > 4; --keep) {
    const std::string cut = text.substr(0, start(keep / 2)) + "..." + text.substr(start(text.size() - (keep - keep / 2)));
    if (fits(cut)) return cut;
  }
  return "...";
}
// Lines no wider than `width`, broken at spaces and at '\n'; a longer word (a path) is broken anywhere.
std::vector<std::string> Wrap(const Bar& bar, const std::string& text, float width, float size) {
  const auto fits = [&](const std::string& line) { return bar.Text(0, 0, line.c_str(), 0, false, size) <= width; };
  std::vector<std::string> lines;
  std::string line;
  const auto end = [&] { lines.push_back(std::move(line)), line.clear(); };
  for (size_t at = 0; at < text.size();) {
    if (text[at] == '\n') {
      end(), ++at;
      continue;
    }
    const size_t next = std::min(text.find_first_of(" \n", at), text.size());
    const std::string word = text.substr(at, next - at);
    at = next + (next < text.size() && text[next] == ' ');
    if (!line.empty() && fits(line + " " + word)) {
      line += " " + word;
      continue;
    }
    if (!line.empty()) end();
    for (const char c : word) {
      if (!line.empty() && (static_cast<unsigned char>(c) & 0xC0) != 0x80 && word.size() > 24 && !fits(line + c)) end();
      line += c;
    }
  }
  if (!line.empty()) end();
  return lines;
}

class Prompt final : public rex::ui::ImGuiDialog {
 public:
  Prompt(rex::ui::ImGuiDrawer* drawer, rex::ui::Window* window) : ImGuiDialog(drawer), window_(window) {}
  bool WantsContinuousRedraw() const override { return open_ || pending.load(); }

 private:
  rex::ui::Window* window_;
  std::unique_ptr<Screen> screen_;
  bool open_ = false, closing_ = false, leaving_ = false, waitRelease_ = true;
  int first_ = 0;  // the row at the top of the list
  WORD previous_ = 0;
  ImVec2 lastMouse_{-1, -1};
  std::chrono::steady_clock::time_point heldSince_{}, lastRepeat_{};

  void Open(const ImGuiIO& io) {
    open_ = true;
    closing_ = leaving_ = false;
    waitRelease_ = true;  // the press that chose the card
    first_ = 0;
    previous_ = 0;
    lastMouse_ = io.MousePos;
    outrun::courses::SetLanguage(uint32_t(std::atoi(rex::cvar::GetFlagByName("user_language").c_str())));
    std::vector<std::filesystem::path> places;  // (none: the usual ones)
#if defined(_WIN32)
    // Test builds: there are no usual places on Windows, so the folders to look in are named ("a;b").
    if (const wchar_t* named = _wgetenv(L"OUTRUN_COURSES_PLACES"))
      for (std::wstring rest = named; !rest.empty();) {
        const size_t end = std::min(rest.find(L';'), rest.size());
        if (end) places.emplace_back(rest.substr(0, end));
        rest.erase(0, end + 1);
      }
#endif
    screen_ = std::make_unique<Screen>(resources, std::move(places));
    outrun::pointer::inputHeld = true;
    outrun::pointer::Clear();
  }
  // The keys and buttons of this frame, done on the screen.
  void Input(const ImGuiIO& io, WORD buttons, int page) {
    const auto now = std::chrono::steady_clock::now();
    if (!buttons) waitRelease_ = false;
    WORD pressed = waitRelease_ ? 0 : WORD(buttons & ~previous_);
    constexpr WORD kRepeating = XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT;
    if (pressed & kRepeating) heldSince_ = lastRepeat_ = now;
    else if (!waitRelease_ && (buttons & kRepeating) && now - heldSince_ > std::chrono::milliseconds(400) &&
             now - lastRepeat_ > std::chrono::milliseconds(110)) {
      pressed |= buttons & kRepeating;
      lastRepeat_ = now;
    }
    previous_ = buttons;
    const auto key = [](ImGuiKey k, bool repeat = false) { return ImGui::IsKeyPressed(k, repeat); };
    if ((pressed & XINPUT_GAMEPAD_DPAD_UP) || key(ImGuiKey_UpArrow, true)) screen_->Move(-1);
    if ((pressed & XINPUT_GAMEPAD_DPAD_DOWN) || key(ImGuiKey_DownArrow, true)) screen_->Move(1);
    if ((pressed & XINPUT_GAMEPAD_DPAD_LEFT) || key(ImGuiKey_LeftArrow, true) || key(ImGuiKey_PageUp, true)) screen_->Move(-page);
    if ((pressed & XINPUT_GAMEPAD_DPAD_RIGHT) || key(ImGuiKey_RightArrow, true) || key(ImGuiKey_PageDown, true)) screen_->Move(page);
    if (io.MouseWheel != 0) screen_->Move(io.MouseWheel > 0 ? -1 : 1);
    if ((pressed & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START)) || key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter) || key(ImGuiKey_Space)) screen_->Accept();
    else if ((pressed & XINPUT_GAMEPAD_B) || key(ImGuiKey_Escape) || key(ImGuiKey_Backspace) || ImGui::IsMouseClicked(1)) screen_->Back();
  }
  void Close(bool restart) {
    REXLOG_INFO("Extra courses: closed{}", restart ? ", restart" : "");
    closing_ = true;
    screen_.reset();
    // (When the game can't be started again, this box goes and the menus stay: the change waits for the next start.)
    leaving_ = restart && outrun::restart_prompt::RestartNow();
  }

  void OnDraw(ImGuiIO& io) override {
    if (!open_) {
      if (!pending.exchange(false)) return;
      Open(io);
    }
    const WORD buttons = WORD(outrun::keyboard_prompt::PadButtons(window_ && window_->HasFocus()));
    if (closing_) {
      const bool down = ImGui::IsKeyDown(ImGuiKey_Enter) || ImGui::IsKeyDown(ImGuiKey_KeypadEnter) || ImGui::IsKeyDown(ImGuiKey_Space) ||
                        ImGui::IsKeyDown(ImGuiKey_Escape) || ImGui::IsKeyDown(ImGuiKey_Backspace) || ImGui::IsMouseDown(0) || ImGui::IsMouseDown(1);
      if (!leaving_ && !buttons && !down) {
        open_ = false;
        outrun::pointer::Clear();
        outrun::pointer::inputHeld = false;
      }
      return;
    }
    Input(io, buttons, kMostRows - 1);
    Screen::View view = screen_->Look();
    if (view.closed) return Close(view.restart);

    // Game picture coordinates, letterboxed like the other overlays.
    const float gameW = outrun::pointer::fourByThree ? 960.f : 1280.f;
    const float scale = outrun::pointer::OverlayScale(io.DisplaySize.x, io.DisplaySize.y);
    if (scale <= 0) return;
    const ImVec2 origin((io.DisplaySize.x - gameW * scale) * .5f, (io.DisplaySize.y - 720 * scale) * .5f);
    const auto at = [&](float x, float y) { return ImVec2(std::floor(origin.x + x * scale), std::floor(origin.y + y * scale)); };
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    const Bar bar(draw, scale);
    const float panelW = std::min(kPanelW, gameW - 40), textW = (panelW - 60) * scale;
    const auto title = Wrap(bar, Drawable(view.title), textW, kTitleSize), body = Wrap(bar, Drawable(view.body), textW, kBodySize),
               note = Wrap(bar, Drawable(view.note), textW, kBodySize);
    const int count = int(view.rows.size()), shown = std::min(count, kMostRows);
    first_ = count ? std::clamp(first_, std::max(0, view.choice - shown + 1), std::min(view.choice, count - shown)) : 0;
    const float barH = view.percent >= 0 ? 34.f : 0.f;
    const float textH = 24 + kTitleLine * float(title.size()) + (body.empty() ? 0 : 8 + kBodyLine * float(body.size())) +
                        (note.empty() ? 0 : 8 + kBodyLine * float(note.size())) + barH;
    const float panelH = textH + (shown ? 14 + float(shown) * (kRowH + kRowGap) - kRowGap : 0) + 70;
    const float x0 = (gameW - panelW) / 2, y0 = std::floor((720 - panelH) / 2), x1 = x0 + panelW, y1 = y0 + panelH;
    const auto rowTop = [&](int row) { return y0 + textH + 14 + float(row) * (kRowH + kRowGap); };

    // The footer: back on the left, select on the right. Its prompts can be clicked too.
    const bool pad = !outrun::pad_icons::PromptsForKeyboard();
    const std::string backText = Drawable(view.back), selectText = count ? Drawable(Say("Select")) : "";
    const float backCap = pad ? bar.Button(0, 0, 'B', false) : bar.Key(0, 0, "Esc", false), selectCap = pad ? bar.Button(0, 0, 'A', false) : bar.Key(0, 0, "Enter", false);
    const float backW = bar.Text(0, 0, backText.c_str(), 0, false, 28), selectW = bar.Text(0, 0, selectText.c_str(), 0, false, 28);
    const float footerTop = y1 - 46, footerBottom = y1 - 14;
    const float footerX[2][2] = {{x0 + 14, x0 + 34 + (backCap + bar.Gap() + backW) / scale}, {x1 - 34 - (selectCap + bar.Gap() + selectW) / scale, x1 - 14}};
    const bool footer[2] = {!backText.empty(), count > 0};

    // Mouse: moving over a row selects it, a click takes it.
    float mx = (io.MousePos.x - origin.x) / scale, my = (io.MousePos.y - origin.y) / scale;
    if (const auto test = outrun::pointer::testCursor.load(); test.x >= 0) {  // background tests
      mx = test.x - (gameW < 1280 ? 160 : 0);
      my = test.y;
    }
    int under = -1, footerUnder = -1;
    for (int row = 0; row < shown; ++row)
      if (mx >= x0 + 20 && mx <= x1 - 20 && my >= rowTop(row) && my <= rowTop(row) + kRowH) under = first_ + row;
    for (int i = 0; i < 2; ++i)
      if (footer[i] && mx >= footerX[i][0] && mx <= footerX[i][1] && my >= footerTop && my <= footerBottom) footerUnder = i;
    if (under >= 0 && (io.MousePos.x != lastMouse_.x || io.MousePos.y != lastMouse_.y || ImGui::IsMouseClicked(0))) screen_->Choose(view.choice = under);
    lastMouse_ = io.MousePos;
    if (ImGui::IsMouseClicked(0) && (under >= 0 || footerUnder >= 0)) {
      if (footerUnder == 0) screen_->Back();
      else screen_->Accept();
    }
    if (under >= 0 || footerUnder >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    draw->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 8, 24, 120));
    // Frame and panel: white edge, sky-blue to deep blue, fine stripes.
    draw->AddRectFilled(at(x0 - 7, y0 - 7), at(x1 + 7, y1 + 7), IM_COL32(250, 252, 255, 255), 3 * scale);
    draw->AddRectFilledMultiColor(at(x0, y0), at(x1, y1), IM_COL32(88, 196, 250, 255), IM_COL32(88, 196, 250, 255), IM_COL32(24, 92, 210, 255),
                                  IM_COL32(24, 92, 210, 255));
    for (float y = y0 + 3; y < y1; y += 6) draw->AddLine(at(x0, y), at(x1, y), IM_COL32(255, 255, 255, 16), std::max(1.f, scale));
    const ImU32 white = IM_COL32(255, 255, 255, 255), soft = IM_COL32(222, 238, 255, 255);
    float y = y0 + 24;
    const auto lines = [&](const std::vector<std::string>& text, float height, float size, ImU32 colour) {
      for (const auto& line : text) {
        const float w = bar.Text(0, 0, line.c_str(), 0, false, size);
        bar.Text(std::floor(origin.x + (x0 + panelW / 2) * scale - w / 2), origin.y + (y + height / 2) * scale, line.c_str(), colour, true, size);
        y += height;
      }
    };
    lines(title, kTitleLine, kTitleSize, white);
    if (!body.empty()) y += 8, lines(body, kBodyLine, kBodySize, soft);
    if (!note.empty()) y += 8, lines(note, kBodyLine, kBodySize, white);
    if (view.percent >= 0) {  // the bar: how far the work is
      const float left = x0 + 60, right = x1 - 60, top = y + 12, done = left + (right - left) * float(std::clamp(view.percent, 0, 100)) / 100;
      draw->AddRectFilled(at(left - 3, top - 3), at(right + 3, top + 17), IM_COL32(8, 24, 80, 255), 10 * scale);
      if (done > left + 6) draw->AddRectFilled(at(left, top), at(done, top + 14), IM_COL32(255, 150, 20, 255), 7 * scale);
    }
    // Rows: capsules with a dark edge and a lighter upper half; orange when chosen.
    for (int row = 0; row < shown; ++row) {
      const float top = rowTop(row), bottom = top + kRowH;
      const bool lit = first_ + row == view.choice;
      const float r = 20 * scale;
      draw->AddRectFilled(at(x0 + 17, top - 3), at(x1 - 17, bottom + 3), IM_COL32(8, 24, 80, 255), r + 3 * scale);
      draw->AddRectFilled(at(x0 + 20, top), at(x1 - 20, bottom), lit ? IM_COL32(255, 122, 0, 255) : IM_COL32(22, 70, 190, 255), r);
      draw->AddRectFilled(at(x0 + 22, top + 2), at(x1 - 22, top + kRowH / 2), lit ? IM_COL32(255, 196, 40, 200) : IM_COL32(70, 150, 245, 170), r,
                          ImDrawFlags_RoundCornersTop);
      const auto& item = view.rows[size_t(first_ + row)];
      const std::string detail = Drawable(item.detail);
      const float detailW = detail.empty() ? 0 : bar.Text(0, 0, detail.c_str(), 0, false, kDetailSize) + 20 * scale;
      const float room = (panelW - 88) * scale - detailW, middle = origin.y + (top + kRowH / 2) * scale;
      std::string text = Drawable(item.text);
      float size = kRowSize;
      const auto fits = [&](const std::string& t) { return bar.Text(0, 0, t.c_str(), 0, false, size) <= room; };
      while (size > kSmallest && !fits(text)) size -= 1;
      text = Shorten(text, fits);
      bar.Text(origin.x + (x0 + 44) * scale, middle, text.c_str(), white, true, size);
      if (!detail.empty()) bar.Text(origin.x + (x1 - 44) * scale - detailW + 20 * scale, middle, detail.c_str(), soft, true, kDetailSize);
    }
    // More rows above or below: small arrows at the list's ends.
    const auto arrow = [&](float ax, float ay, float height) {
      draw->AddTriangleFilled(at(ax - 8, ay), at(ax + 8, ay), at(ax, ay + height), white);
    };
    if (first_ > 0) arrow(x1 - 30, rowTop(0) - 5, -8);
    if (first_ + shown < count) arrow(x1 - 30, rowTop(shown - 1) + kRowH + 5, 8);
    // The footer prompt under the mouse: the rows' orange capsule, behind it.
    if (outrun::pointer::kFooterHighlight && footerUnder >= 0) {
      const ImVec2 a = at(footerX[footerUnder][0], footerTop), b = at(footerX[footerUnder][1], footerBottom);
      const float round = (b.y - a.y) * .5f;
      draw->AddRectFilled(ImVec2(a.x - 2 * scale, a.y - 2 * scale), ImVec2(b.x + 2 * scale, b.y + 2 * scale), IM_COL32(8, 24, 80, 255), round + 2 * scale);
      draw->AddRectFilled(a, b, IM_COL32(255, 122, 0, 255), round);
      draw->AddRectFilled(ImVec2(a.x + scale, a.y + scale), ImVec2(b.x - scale, (a.y + b.y) * .5f), IM_COL32(255, 196, 40, 220), round, ImDrawFlags_RoundCornersTop);
    }
    const float fy = origin.y + (y1 - 30) * scale;
    if (footer[0]) {
      const float x = origin.x + (x0 + 22) * scale;
      if (pad) bar.Button(x, fy, 'B', true);
      else bar.Key(x, fy, "Esc", true);
      bar.Text(x + backCap + bar.Gap(), fy, backText.c_str(), white, true, 28);
    }
    if (footer[1]) {
      const float x = origin.x + (x1 - 22) * scale - selectCap;
      if (pad) bar.Button(x, fy, 'A', true);
      else bar.Key(x, fy, "Enter", true);
      bar.Text(x - bar.Gap() - selectW, fy, selectText.c_str(), white, true, 28);
    }
  }
};
std::unique_ptr<Prompt> prompt;
void (*previousOpen)(const std::string&) = nullptr;
}  // namespace

void Initialize(rex::ui::ImGuiDrawer* drawer, rex::ui::Window* window, std::filesystem::path folder) {
  resources = std::move(folder);
  if (drawer) prompt = std::make_unique<Prompt>(drawer, window);
  // Test scripts: "open=courses" opens this box as the card does.
  previousOpen = outrun::test_script::openHandler;
  outrun::test_script::openHandler = [](const std::string& name) {
    if (name == "courses") Show();
    else if (previousOpen) previousOpen(name);
  };
}

void Show() {
  if (!prompt || pending.load()) return;
  REXLOG_INFO("Extra courses: opened");
  pending = true;
}

void Shutdown() {
  prompt.reset();
  outrun::pointer::inputHeld = false;
}
}  // namespace outrun::courses_prompt
