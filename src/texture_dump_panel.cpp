// outrun patch (j, 2027-01-01): Dump all textures' progress panel (texture_dump_panel.h).
#include "texture_dump_panel.h"
#include "texture_dump_all.h"
#include "texture_dump_texts.h"
#include "menu_pointer.h"
#include "prompt_bar.h"
#include <rex/cvar.h>
#include <rex/ui/imgui_dialog.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

namespace outrun::texture_dump_panel {
namespace {
using outrun::prompt_bar::Bar;
using outrun::texture_dump_all::State;
namespace texts = outrun::texture_dump_texts;

constexpr double kResultSeconds = 6;  // how long the result stays
constexpr float kPanelW = 620, kPanelH = 92;

uint32_t Language() {
  static const auto language = uint32_t(std::atoi(rex::cvar::GetFlagByName("user_language").c_str()));
  return language;
}
std::string Fill(const texts::Translated& text, uint64_t n, uint64_t t = 0, uint64_t mb = 0) {
  std::string s(text.In(Language()));
  const auto put = [&](const char* key, uint64_t v) {
    if (const auto at = s.find(key); at != std::string::npos) s.replace(at, std::strlen(key), std::to_string(v));
  };
  put("{n}", n), put("{t}", t), put("{mb}", mb);
  return s;
}

class Panel final : public rex::ui::ImGuiDialog {
 public:
  explicit Panel(rex::ui::ImGuiDrawer* drawer) : ImGuiDialog(drawer) {}
  bool WantsContinuousRedraw() const override { return Showing(texture_dump_all::Get()); }

 private:
  static bool Showing(const texture_dump_all::Progress& p) {
    if (p.state == State::Counting || p.state == State::Dumping) return true;
    return p.state != State::Idle && p.since < kResultSeconds;
  }

  void OnDraw(ImGuiIO& io) override {
    const auto p = texture_dump_all::Get();
    if (!Showing(p)) return;
    const float gameW = outrun::pointer::fourByThree ? 960.f : 1280.f;
    const float scale = outrun::pointer::OverlayScale(io.DisplaySize.x, io.DisplaySize.y);
    if (scale <= 0) return;
    const ImVec2 origin((io.DisplaySize.x - gameW * scale) * .5f, (io.DisplaySize.y - 720 * scale) * .5f);
    auto at = [&](float x, float y) { return ImVec2(std::floor(origin.x + x * scale), std::floor(origin.y + y * scale)); };
    // Above the menus' footer and below the race's lap and time read-outs.
    const float x0 = (gameW - kPanelW) / 2, y0 = 540, x1 = x0 + kPanelW, y1 = y0 + kPanelH;
    const bool running = p.state == State::Counting || p.state == State::Dumping;
    std::string title, note;
    int percent = -1;
    switch (p.state) {
      case State::Counting: title = Fill(texts::kCounting, 0), percent = 0; break;
      case State::Dumping:
        title = Fill(texts::kDumping, p.checked, p.total);
        percent = p.total ? int(uint64_t(p.checked) * 100 / p.total) : 0;
        break;
      case State::Done: title = Fill(texts::kDone, p.written); break;
      case State::Cancelled: title = Fill(texts::kCancelled, p.written); break;
      case State::NoSpace: title = Fill(texts::kNoSpace, 0, 0, p.need_mb); break;
      case State::DiskFull: title = Fill(texts::kDiskFull, p.written); break;
      case State::NoFiles: title = Fill(texts::kNoFiles, 0); break;
      default: return;
    }
    if (running) note = std::string(texts::kCancelHint.In(Language()));
    // fade out at the end of the result's time
    const float alpha = running ? 1.f : float(std::clamp((kResultSeconds - p.since) / 0.5, 0.0, 1.0));
    const auto a = [&](int v) { return int(v * alpha); };

    ImDrawList* draw = ImGui::GetForegroundDrawList();
    const Bar bar(draw, scale);
    const float h = running ? kPanelH : 56;
    draw->AddRectFilled(at(x0 - 5, y0 - 5), at(x1 + 5, y0 + h + 5), IM_COL32(250, 252, 255, a(255)), 3 * scale);
    draw->AddRectFilledMultiColor(at(x0, y0), at(x1, y0 + h), IM_COL32(88, 196, 250, a(255)), IM_COL32(88, 196, 250, a(255)),
                                  IM_COL32(24, 92, 210, a(255)), IM_COL32(24, 92, 210, a(255)));
    for (float y = y0 + 3; y < y0 + h; y += 6) draw->AddLine(at(x0, y), at(x1, y), IM_COL32(255, 255, 255, a(16)), std::max(1.f, scale));
    const auto centred = [&](const std::string& text, float y, float size, ImU32 colour) {
      const float w = bar.Text(0, 0, text.c_str(), 0, false, size);
      bar.Text(std::floor(origin.x + (x0 + kPanelW / 2) * scale - w / 2), origin.y + y * scale, text.c_str(), colour, true, size);
    };
    centred(title, y0 + 22, 26, IM_COL32(255, 255, 255, a(255)));
    if (percent >= 0) {
      const float left = x0 + 40, right = x1 - 40, top = y0 + 44;
      const float done = left + (right - left) * float(std::clamp(percent, 0, 100)) / 100;
      draw->AddRectFilled(at(left - 3, top - 3), at(right + 3, top + 15), IM_COL32(8, 24, 80, 255), 9 * scale);
      if (done > left + 6) draw->AddRectFilled(at(left, top), at(done, top + 12), IM_COL32(255, 150, 20, 255), 6 * scale);
    }
    if (!note.empty()) centred(note, y0 + 76, 19, IM_COL32(222, 238, 255, 255));
    (void)y1;
  }
};
std::unique_ptr<Panel> panel;
}  // namespace

void Initialize(rex::ui::ImGuiDrawer* drawer, rex::ui::Window*) {
  if (drawer) panel = std::make_unique<Panel>(drawer);
}
void Shutdown() {
  texture_dump_all::Shutdown();
  panel.reset();
}
}  // namespace outrun::texture_dump_panel
