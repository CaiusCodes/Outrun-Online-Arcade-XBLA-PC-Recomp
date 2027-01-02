#pragma once
// The extra courses' screen on Linux and macOS (docs/LINUX-COURSES.md): Help & Options > Extra Courses, where Windows has the
// Setup card. Its pages are src/courses/screen.h.
#include <filesystem>
namespace rex::ui { class ImGuiDrawer; class Window; }
namespace outrun::courses_prompt {
// `resources`: the folder with pc-settings.toml and extra.
void Initialize(rex::ui::ImGuiDrawer* drawer, rex::ui::Window* window, std::filesystem::path resources);
void Show();
void Shutdown();
}  // namespace outrun::courses_prompt
