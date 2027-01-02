#pragma once
namespace rex::ui { class ImGuiDrawer; class Window; }
// outrun patch (j, 2027-01-01): the progress panel of Help & Options > Textures > Dump all textures
// (texture_dump_all.h): "Dumping textures 1234 / 4236" with a bar while it runs, in menus and races, and what came of it
// for a few seconds after. It takes no input. Texts in the game's five languages (user_language).
namespace outrun::texture_dump_panel {
void Initialize(rex::ui::ImGuiDrawer* drawer, rex::ui::Window* window);
void Shutdown();
}  // namespace outrun::texture_dump_panel
