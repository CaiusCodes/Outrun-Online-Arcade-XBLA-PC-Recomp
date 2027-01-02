#include "pc_menu_patch.h"
#include "multiplayer_menu_patch.h"
#include "frontend_patch.h"
#include "extra_menu.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <vector>

// OUTRUN_PROBE_COURSE_SETS: the main menu's extra course sets, as digits ("1", "123"; tools/Test-ExtraMenuPatch.py).
std::vector<int> CourseSets() {
  std::vector<int> sets;
  if (const char* value = std::getenv("OUTRUN_PROBE_COURSE_SETS"))
    for (; *value; ++value) sets.push_back(*value-'0');
  return sets;
}

bool Modes(const char* word) {
  const char* value = std::getenv("OUTRUN_PROBE_MODES");
  return std::strstr(value ? value : "limit", word) != nullptr;
}

int main(int argc, char** argv) {
  if (argc != 3 && argc != 4) { std::cerr << "pc_menu_patch_probe <original-options-script> <new-output> [preserve-saves]\n"; return 2; }
  try {
    if (std::filesystem::exists(argv[2])) throw std::runtime_error("Output already exists");
    std::ifstream in(argv[1], std::ios::binary);
    if (!in) throw std::runtime_error("Input could not be opened");
    const std::vector<uint8_t> original{std::istreambuf_iterator<char>(in), {}};
    const auto patched = original.size()==outrun::extra_menu::kModeSelectSize ?
        // OUTRUN_PROBE_MODES: "limit", "direction", "limit direction" (tools/Test-ModeSelectPatch.py)
        outrun::extra_menu::ChangeModeSelect(original, Modes("limit"), Modes("direction")) :
        original.size()==outrun::extra_menu::kCarSettingSize ? outrun::extra_menu::AddDirection(original) :
        original.size()==outrun::frontend::kMainMenuSize ?
        outrun::extra_menu::AddCourseSets(outrun::frontend::BuildMainMenuScript(original), CourseSets(), std::getenv("OUTRUN_PROBE_SEND") != nullptr) :
        original.size()==outrun::frontend::kPauseSize ?
        outrun::frontend::BuildPauseScript(original) : original.size()==outrun::frontend::kLeaderboardSize ?
        outrun::frontend::BuildLeaderboardScript(original) : original.size()==outrun::frontend::kAutoloadSize ?
        outrun::frontend::BuildAutoloadScript(original,argc==3) : original.size()==outrun::multiplayer::kLobbySize ?
        outrun::multiplayer::BuildLobbyScript(original) : original.size()==outrun::multiplayer::kScriptSize ?
        outrun::multiplayer::BuildMenuScript(original) :
        // OUTRUN_PROBE_PACKS: the Textures card's pack folder count (tools/Test-PcMenuPatch.py --packs)
        outrun::pc_menu::BuildOptionsScript(original, std::getenv("OUTRUN_PROBE_PACKS") ?
                                            unsigned(std::atoi(std::getenv("OUTRUN_PROBE_PACKS"))) : 0).bytes;
    std::ofstream out(argv[2], std::ios::binary);
    out.write(reinterpret_cast<const char*>(patched.data()), patched.size());
    out.close();
    if (!out) throw std::runtime_error("Output write failed");
    std::cout << "Patched private copy: " << original.size() << " -> " << patched.size() << " bytes\n";
  } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
