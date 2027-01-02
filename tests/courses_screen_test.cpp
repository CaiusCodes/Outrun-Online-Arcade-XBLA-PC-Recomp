// The in-game screen of the extra courses without its drawing (src/courses/screen.h), the search for copies and the course
// commands, with made-up copies in a made-up home folder.
//   courses_screen_test [work folder]     the checks (the folder is made, and removed again)
#include "courses/command.h"
#include "courses/find.h"
#include "courses/install.h"
#include "courses/screen.h"
#include "courses/texts.h"
#include "courses_made_up.h"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>

using namespace outrun::courses;
using namespace made_up;
namespace {
int g_failed = 0;
#define CHECK(x) ((x) ? void() : (std::printf("FAILED line %d: %s\n", __LINE__, #x), void(++g_failed)))

struct Player {
  Screen screen;
  Player(const fs::path& resources, const std::vector<fs::path>& places) : screen(resources, places, 0) {}
  Screen::View See() const {
    screen.Wait();
    return screen.Look();
  }
  // The row that is `text`, or starts with it, or -1.
  int Row(std::string_view text) const {
    const auto view = See();
    for (size_t i = 0; i < view.rows.size(); ++i)
      if (view.rows[i].text == text) return int(i);
    for (size_t i = 0; i < view.rows.size(); ++i)
      if (view.rows[i].text.starts_with(text)) return int(i);
    return -1;
  }
  bool Take(std::string_view text) {
    const int row = Row(text);
    if (row < 0) {
      std::printf("  no row \"%s\" on \"%s\"\n", std::string(text).c_str(), See().title.c_str());
      return false;
    }
    screen.Choose(row), screen.Accept();
    return true;
  }
  std::string Title() const { return See().title; }
};

void Find(const fs::path& home, const fs::path& c2c, const fs::path& c2c_iso, const fs::path& iso) {
  const std::atomic<bool> go{false};
  CHECK(PartOf(c2c) == Part::kOutRun2 && PartOf(c2c_iso) == Part::kOutRun2 && PartOf(iso) == Part::kScudAndDaytona);
  CHECK(!PartOf(home) && !PartOf(home / "Downloads/other.iso") && !PartOf(home / "none"));
  // The same folder from two places, once; hidden ones and small files not at all.
  auto copies = FindCopies({home, home / "Downloads", home / "Downloads/.."}, go, 0);
  CHECK(copies.size() == 3);
  copies = FindCopies({home}, go, uint64_t(1) << 40);
  CHECK(copies.size() == 1 && copies[0].path == c2c && copies[0].folder);
  const std::atomic<bool> stop{true};
  CHECK(FindCopies({home}, stop, 0).empty());
  std::string problem;
  const auto entries = ListFolder(home / "Downloads", problem);
  CHECK(problem.empty() && entries.size() == 5 && entries[0].folder && entries[1].folder && !entries[2].folder && entries[0].name == "a folder");
  CHECK(ListFolder(home / "none", problem).empty() && problem.starts_with("This folder can't be opened. "));
  std::puts("search and folder list");
}

void Pages(const fs::path& root, const fs::path& home, const fs::path& c2c, const fs::path& iso) {
  const fs::path resources = root / "game/resources";
  WriteFile(resources / "assets/default.xex", Text("game"));
  const std::string kC2c = "OutRun 2006: Coast 2 Coast", kAdds = "15 OutRun 2 courses, reverse courses and 21 songs", kAddsScud = "4 Scud Race and 3 Daytona courses, 2 songs";
  const std::string kRestart = "Restart the game to see the change in the main menu.";
#if defined(_WIN32)
  const std::string kNoSongs;  // (Coast 2 Coast's songs from a disc image)
#else
  const std::string kNoSongs = "\nSongs from the .iso play on Windows only.";
#endif
  // (the two games' rows: "Added", "Not added" or "Add again")
  const auto states = [](const Player& player) { return player.See().rows[0].detail + ", " + player.See().rows[1].detail; };
  {
    Player player(resources, {home / "Downloads", home});
    auto view = player.See();
    CHECK(view.title == "Extra courses" && view.rows.size() == 2 && view.rows[0].text == kC2c && view.rows[1].text == "OutRun 2" && states(player) == "Not added, Not added" && view.back == "Close" && view.note.empty() && !view.closed);
    CHECK(view.body == "Optional. Add courses from your own copy of either game.\nSongs play from your copy, so keep it where it is.\nPlayStation 2 and PSP versions aren't supported.");
    player.screen.Move(5);
    CHECK(player.See().choice == 1);
    player.screen.Move(-9);
    CHECK(player.See().choice == 0);

    // The copies found come first.
    CHECK(player.Take(kC2c));
    view = player.See();
    CHECK(view.title == kC2c && view.rows.size() == 3 && view.rows.back().text == "Choose a folder or file" && view.body == kAdds + kNoSongs && view.note.empty());
    CHECK(view.rows[0].text == Utf8(c2c.filename()) && view.rows[0].detail == "PC folder" && view.rows[1].detail == "Xbox .iso");

    // By hand: from the places into folders and back up again; a wrong file; the copy's folder, which is added straight away.
    CHECK(player.Take("Choose a folder or file"));
    CHECK(player.See().rows.size() == 3 && player.Take(Utf8(home)));  // (Downloads, home, and the whole disk)
    CHECK(player.See().body == Utf8(home) && player.See().note.empty() && player.Take("Downloads/"));
    CHECK(player.Take("a folder/") && player.See().note == "No folders or disc images here.");
    player.screen.Back();
    view = player.See();
    CHECK(view.body == Utf8(home / "Downloads") && view.rows[size_t(view.choice)].text == "a folder/");
    CHECK(player.Take("other.iso"));
    view = player.See();
    CHECK(view.title == "Choose another file" && view.body.starts_with("This isn't an Xbox disc image.") && view.rows.size() == 2);
    player.screen.Accept();
    view = player.See();
    CHECK(view.body == Utf8(home / "Downloads") && view.rows[size_t(view.choice)].text == "other.iso");
    player.screen.Back();
    CHECK(player.See().rows.size() == 3 && player.Title() == "Choose a folder or file");  // (Downloads is one of the places)
    CHECK(player.Take(Utf8(home / "Downloads")) && player.Take(Utf8(c2c.filename())));
    view = player.See();
    CHECK(view.rows[0].text == "Use this folder" && view.choice == 0);
    player.screen.Accept();
    view = player.See();
    CHECK(view.title == kC2c && view.body == "Added. " + kRestart && view.rows.size() == 2 && view.rows[0].text == "Restart now" && view.back == "Later");
    CHECK(Look(resources, Part::kOutRun2).waiting == State::Waiting::kAdd && !fs::exists(resources / "extra/Stage"));
    // Later: its page has the copy, Change and Remove. An image chosen on the wrong page adds the game it is.
    CHECK(player.Take("Later") && player.See().rows.size() == 3 && player.See().body == kRestart && states(player) == "Added, Not added");
    CHECK(player.Take(kC2c));
    view = player.See();
    CHECK(view.rows.size() == 2 && view.rows[0].text == "Change" && view.rows[1].text == "Remove" && view.note == Utf8(c2c.filename()) && view.body == kAdds + "\n" + kRestart);
    CHECK(player.Take("Change") && player.Take("Choose a folder or file") && player.Take(Utf8(home)) && player.Take(Utf8(iso.filename())));
    CHECK(player.Title() == "OutRun 2" && player.See().body == "Added. " + kRestart && player.Take("Later") && states(player) == "Added, Added");
    CHECK(player.Take("Restart now") && player.See().closed && player.See().restart);
  }
  CHECK(AtGameStart(resources).size() == 2 && Look(resources, Part::kOutRun2).files == kAll && Look(resources, Part::kScudAndDaytona).files == 67);
  {
    Player player(resources, {home});
    CHECK(player.See().rows.size() == 2 && states(player) == "Added, Added");
    CHECK(player.Take(kC2c) && player.See().body == kAdds && player.See().rows.size() == 2);
    player.screen.Back();
    CHECK(player.Take("OutRun 2") && player.See().body == kAddsScud && player.See().note == Utf8(iso.filename()) && player.Take("Remove") && player.See().choice == 1);
    CHECK(player.See().body == "Remove the OutRun 2 courses and songs from this game? Your own copy isn't touched.");
    CHECK(player.Take("Cancel") && player.Take("Remove") && player.Take("Remove"));
    CHECK(player.Title() == "OutRun 2" && player.See().body == "Removed. " + kRestart && player.Take("Later") && player.Row("Restart now") == 2 && states(player) == "Added, Not added");
    // A cancelled import: the page stays until the work has stopped, and nothing has changed.
    CHECK(player.Take(kC2c) && player.Take("Change"));
    player.screen.Accept();  // (the copy's look)
    for (int i = 0; i < 2000 && player.screen.Look().percent < 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(player.screen.Look().body == "Adding courses" && player.screen.Look().title == kC2c);
    player.screen.Back();
    const auto view = player.See();
    CHECK(view.title == "Cancelled" && view.body == "Nothing was changed." && Look(resources, Part::kOutRun2).waiting == State::Waiting::kNothing);
    player.screen.Back(), player.screen.Back(), player.screen.Back();
    CHECK(player.See().closed && !player.See().restart);
  }
  {  // A converted file is gone: Add again. Then the copy itself has moved.
    const fs::path file = resources / "extra/Stage/PALM", away = resources / "extra/away", moved = c2c.parent_path() / "moved";
    fs::rename(file, away);
    {
      Player player(resources, {home / "Downloads/a folder"});
      CHECK(states(player) == "Add again, Not added" && player.Take(kC2c));
      const auto view = player.See();
      CHECK(view.body == kAdds + "\nSome course files are missing or have changed. Add them again, or remove them." && view.rows.size() == 3 && view.rows[0].text == "Add again" && view.choice == 0);
    }
    fs::rename(away, file);
    fs::rename(c2c, moved);
    {
      Player player(resources, {home / "Downloads/a folder"});
      CHECK(states(player) == "Added, Not added" && player.Take(kC2c));
      const auto view = player.See();
      CHECK(view.body == kAdds + "\nYour copy isn't where it was, so its songs don't play. Use Change to choose it again." && view.rows.size() == 2 && view.note.empty());
      CHECK(player.Take("Change") && player.See().rows.size() == 1 && player.See().note.starts_with("No copy was found"));
      player.screen.Back();
      CHECK(player.Row("Remove") == 1);
    }
    fs::rename(moved, c2c);
  }
  {  // From the disc image, on Linux: no songs, before and after. And a PlayStation 2 disc.
    const fs::path other = root / "other game/resources", ps2 = home / "Downloads/ps2.iso";
    WriteFile(other / "assets/default.xex", Text("game"));
    WriteFile(ps2, OtherDisc("PLAYSTATION", {{"SYSTEM.CNF;1", Text("x")}}));
    Player player(other, {home});
    CHECK(player.Take(kC2c) && player.Take("Choose a folder or file") && player.Take(Utf8(home)) && player.Take("Downloads/") && player.Take("ps2.iso"));
    CHECK(player.Title() == "Choose another file" && player.See().body == text::kPlayStationC2c && player.Take("Cancel"));
    CHECK(player.Take("c2c.ISO") && player.See().body == "Added. " + kRestart + kNoSongs);
    AtGameStart(other);
    Player again(other, {home});
    CHECK(states(again) == "Added, Not added" && again.Take(kC2c) && again.See().body == kAdds + kNoSongs && again.See().note == "c2c.ISO");
    fs::remove(ps2);
  }
  {  // A copy without the courses in reverse, and the game's own copy added again without looking for it.
    const fs::path other = root / "reverse/resources", none = root / "elsewhere/no reverse", whole = root / "elsewhere/whole";
    WriteFile(other / "assets/default.xex", Text("game"));
    MakePcFolder(none, "b", false);
    MakePcFolder(whole, "b");
    const std::string no = "\nThis copy doesn't have the courses in reverse.", again = "\nAdd your copy again to get the courses in reverse.";
    {
      Player player(other, {root / "elsewhere"});
      CHECK(player.Take(kC2c) && player.Row("whole") >= 0 && player.Take("no reverse") && player.See().body == "Added. " + kRestart + no);
    }
    AtGameStart(other);
    {
      Player player(other, {home / "Downloads/a folder"});  // (nothing to find there)
      CHECK(player.Take(kC2c) && player.See().body == kAdds + no);
      const auto view = player.See();
      CHECK(view.rows.size() == 2 && view.rows[0].text == "Change" && view.rows[1].text == "Remove" && view.note == "no reverse");
    }
    // An import from before the courses in reverse: says so, and adds its copy again at a press.
    CHECK(AddCourses(other, Part::kOutRun2, whole, false, nullptr, std::atomic<bool>(false)) == Outcome::kNextStart);
    AtGameStart(other);
    for (const SetFiles* set : {&kOutRun2Reverse, &kOriginalReverse})
      for (const auto& one : set->Parts()) fs::remove_all(other / "extra" / one);
    {
      Player player(other, {root / "elsewhere"});
      CHECK(player.Take(kC2c) && player.See().body == kAdds + again && player.See().note == "whole");
      const auto view = player.See();
      CHECK(view.rows.size() == 3 && view.rows[0].text == "Add again" && view.choice == 0);
      CHECK(player.Take("Add again") && player.See().body == "Added. " + kRestart);
    }
    AtGameStart(other);
    CHECK(Look(other, Part::kOutRun2).files == kAll && Look(other, Part::kOutRun2).reverse);
  }
  {  // Left while it works: the thread ends on its own.
    Player player(resources, {home});
    CHECK(player.Take(kC2c) && player.Take("Change") && player.Take(Utf8(c2c.filename())));
  }
  std::puts("pages");
}

void Commands(const fs::path& root, const fs::path& c2c, const fs::path& iso) {
  const fs::path resources = root / "command/resources";
  WriteFile(resources / "assets/default.xex", Text("game"));
  const auto run = [&](std::vector<std::string> args) {
    args.push_back("--courses-progress");
    return RunCommand(args, resources);
  };
  std::puts("commands:");
  CHECK(!RunCommand({"--fullscreen=true", "add-courses"}, resources) && !RunCommand({}, resources));
  CHECK(run({"--add-courses"}) == 2 && run({"--add-courses", "--fullscreen=true"}) == 2 && run({"--remove-courses", "all of them"}) == 2);
  CHECK(run({"--add-courses", Utf8(root / "none")}) == 1 && run({"--add-courses", Utf8(root)}) == 1);
  WriteFile(root / "cut.iso", First(ReadFile(iso), 200000));
  CHECK(run({"--add-courses", Utf8(root / "cut.iso")}) == 1);
  WriteFile(resources / "outrun.toml", Text("fullscreen = true\nuser_language = 3 # German\n"));
  CHECK(SavedLanguage(resources) == 3 && run({"--add-courses=" + Utf8(c2c)}) == 0 && Look(resources, Part::kOutRun2).files == kAll);
  WriteFile(resources / "outrun.toml", Text("fullscreen = true\n"));
  CHECK(SavedLanguage(resources) == 1 && run({"--fullscreen=true", "--add-courses", Utf8(iso)}) == 0 && Look(resources, Part::kScudAndDaytona).files == 67);
  MakePcFolder(root / "no reverse", "a", false);
  CHECK(run({"--add-courses", Utf8(root / "no reverse")}) == 0 && Look(resources, Part::kOutRun2).files == kNormal && run({"--list-courses"}) == 0);
  CHECK(run({"--add-courses", Utf8(c2c)}) == 0);
  CHECK(run({"--list-courses"}) == 0 && run({"--remove-courses", "scud-daytona"}) == 0 && Look(resources, Part::kOutRun2).files == kAll);
  CHECK(run({"--remove-courses=all"}) == 0 && !fs::exists(resources / "extra"));
}
}  // namespace

int main(int argc, char** argv) {
  const fs::path root = fs::absolute(argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "outrun-courses-screen-test").lexically_normal();
  try {
    fs::remove_all(root);
    const fs::path home = root / "home", c2c = home / "Downloads" / FromUtf8("C2C #1 \u00e9"), c2c_iso = home / "Downloads/c2c.ISO", iso = home / "OutRun 2.iso";
    MakePcFolder(c2c, "a");
    WriteFile(c2c_iso, C2cImage(C2cFiles("a")));
    WriteFile(iso, DiscImageOf(DiscFiles("a")));
    WriteFile(home / "Downloads/other.iso", Pattern(200000, 5));
    WriteFile(home / "Downloads/readme.txt", Text("x"));
    WriteFile(home / "Downloads/.hidden/x.iso", ReadFile(iso));
    fs::create_directories(home / "Downloads/a folder");
    WriteFile(home / "Downloads/z.xiso", Text("small"));
    Find(home, c2c, c2c_iso, iso);
    Pages(root, home, c2c, iso);
    Commands(root, c2c, iso);
    CHECK(MissingTexts().empty());
    for (const auto& text : MissingTexts()) std::printf("  no translation: %s\n", text.c_str());
    fs::remove_all(root);
  } catch (const std::exception& error) {
    std::printf("FAILED: %s\n", error.what());
    ++g_failed;
  }
  if (g_failed) std::printf("%d checks failed\n", g_failed);
  else std::puts("All checks passed.");
  return g_failed != 0;
}
