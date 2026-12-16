#include "ui_font.h"
#include <rex/logging.h>
#include <imgui.h>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace outrun::ui_font {
namespace {
ImFont* display = nullptr;
}
void Load(ImFontAtlas* atlas) {
  if (!atlas) return;
  static const ImWchar ranges[] = {0x0020, 0x00FF, 0};
#if defined(_WIN32)
  const char* windows = std::getenv("WINDIR");
  const std::filesystem::path fonts = std::filesystem::path(windows ? windows : "C:\\Windows") / "Fonts";
  for (const char* name : {"seguibli.ttf", "segoeuiz.ttf", "arialbi.ttf"}) {
    const auto path = fonts / name;
#else
  // Linux: a bold italic sans from the usual font packages (SteamOS has Noto
  // and DejaVu; Liberation Sans is Arial's metrics).
#if defined(__APPLE__)
  // macOS: Arial Bold Italic ships with the system (Supplemental fonts).
  const std::filesystem::path fonts = "/System/Library/Fonts";
  for (const char* name : {"Supplemental/Arial Bold Italic.ttf", "Supplemental/Trebuchet MS Bold Italic.ttf",
                           "Supplemental/Verdana Bold Italic.ttf"}) {
#else
  const std::filesystem::path fonts = "/usr/share/fonts";
  for (const char* name : {"noto/NotoSans-BoldItalic.ttf", "TTF/NotoSans-BoldItalic.ttf",
                           "truetype/noto/NotoSans-BoldItalic.ttf", "liberation/LiberationSans-BoldItalic.ttf",
                           "TTF/LiberationSans-BoldItalic.ttf", "truetype/liberation/LiberationSans-BoldItalic.ttf",
                           "TTF/DejaVuSans-BoldOblique.ttf", "truetype/dejavu/DejaVuSans-BoldOblique.ttf"}) {
#endif
    const auto path = fonts / name;
#endif
    std::error_code error;
    if (!std::filesystem::exists(path, error)) continue;
    ImFontConfig config;
    config.OversampleH = config.OversampleV = 2;
    // Baked large and drawn smaller: the overlay atlas is filtered linearly.
    display = atlas->AddFontFromFileTTF(path.string().c_str(), 48.0f, &config, ranges);
    if (display) {
      REXLOG_INFO("Overlay display font: {}", name);
      return;
    }
  }
  REXLOG_WARN("No heavy italic Windows font found; overlays use the default font");
}
ImFont* Display() { return display; }
}  // namespace outrun::ui_font
