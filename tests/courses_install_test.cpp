// Adding and removing the extra courses (src/courses/install.h) in a made-up game folder, with made-up copies: done at once
// and at the next start, cancelled, refused, and cut off before its steps.
//   courses_install_test [work folder]     the checks (the folder is made, and removed again)
#include "courses/install.h"
#include "courses/texts.h"
#include "courses_made_up.h"
#include <cstdio>
#include <set>

using namespace outrun::courses;
using namespace made_up;
namespace {
int g_failed = 0;
#define CHECK(x) ((x) ? void() : (std::printf("FAILED line %d: %s\n", __LINE__, #x), void(++g_failed)))
const std::atomic<bool> kGo{false};
struct CutOff {};  // (no std::exception: nothing in the code may catch it, as nothing survives a power cut)

void Put(const fs::path& path, std::string_view text) { WriteFile(path, Text(text)); }
std::string Get(const fs::path& path) {
  const Bytes data = ReadFile(path);
  return {data.begin(), data.end()};
}
// Every file and folder below `root`, without the lock files.
std::string Snapshot(const fs::path& root) {
  std::map<std::string, std::string> all;
  for (const auto& e : fs::recursive_directory_iterator(root)) {
    std::string name = Utf8(e.path().lexically_relative(root));
    std::replace(name.begin(), name.end(), '\\', '/');
    if (!name.ends_with("lock")) all[name] = e.is_regular_file() ? Sha256(ReadFile(e.path())) : "folder";
  }
  std::string text;
  for (const auto& [name, sha] : all) text += name + " " + sha + "\n";
  return text;
}
std::string Refusal(const std::function<void()>& work) {
  try {
    work();
  } catch (const Refused& refused) {
    return refused.what();
  }
  return "(not refused)";
}

struct Game {
  fs::path root, resources, extra, settings;
  explicit Game(const fs::path& at) : root(at), resources(at / "resources"), extra(resources / "extra"), settings(resources / "pc-settings.toml") {
    Put(resources / "assets" / "default.xex", "game");
    Put(resources / "userdata" / "save.dat", "save");
  }
  Outcome Add(Part part, const fs::path& source, bool now = true) const { return AddCourses(resources, part, source, now, nullptr, kGo); }
  std::string All() const { return Snapshot(root); }
};

void Settings() {
  const std::string text = "# head\nfullscreen = true\r\n extra_c2c_folder  = \"C:\\\\Games #1\"\r\nextra_c2c_folder_x = 1\nextra_or2_image = \"/a b.iso\"";
  CHECK(PlaceIn(text, Part::kOutRun2) == "C:\\Games #1" && PlaceIn(text, Part::kScudAndDaytona) == "/a b.iso" && PlaceIn("x = 1\n", Part::kOutRun2).empty());
  CHECK(WithPlace(text, Part::kOutRun2, {}) == "# head\nfullscreen = true\r\nextra_c2c_folder_x = 1\nextra_or2_image = \"/a b.iso\"");
  CHECK(WithPlace(text, Part::kScudAndDaytona, "/c \u00e9.iso") ==
        "# head\nfullscreen = true\r\n extra_c2c_folder  = \"C:\\\\Games #1\"\r\nextra_c2c_folder_x = 1\nextra_or2_image = \"/c \u00e9.iso\"\n");
  CHECK(PlaceIn(WithPlace("", Part::kOutRun2, "D:\\C2C"), Part::kOutRun2) == "D:\\C2C" && WithPlace("", Part::kOutRun2, {}).empty());
  std::puts("settings lines");
}

void AddAndRemove(const fs::path& root, const fs::path& c2c, const fs::path& c2c2, const fs::path& iso) {
  const Game game(root / "game");
  const std::string empty = game.All(), sources = Snapshot(c2c) + Sha256(ReadFile(iso));
  State state = Look(game.resources, Part::kOutRun2);
  CHECK(state.files == -1 && !state.present && state.place.empty() && state.waiting == State::Waiting::kNothing);
  CHECK(RemoveCourses(game.resources, Part::kOutRun2, true) == Outcome::kDone && game.All() == empty);

  // Refused: nothing changes, and no empty folder stays.
  CHECK(Refusal([&] { game.Add(Part::kOutRun2, root / "none"); }) == "This folder can't be found.");
  CHECK(Refusal([&] { game.Add(Part::kOutRun2, {}); }) == "This folder can't be found.");
  CHECK(Refusal([&] { game.Add(Part::kOutRun2, game.resources / "extra"); }).find("not this game's own folder") != std::string::npos);
  CHECK(Refusal([&] { game.Add(Part::kOutRun2, iso); }).find("This is an OutRun 2 disc image") != std::string::npos);
  CHECK(Refusal([&] { game.Add(Part::kScudAndDaytona, c2c); }) == "This file can't be found.");
  CHECK(game.All() == empty);
  fs::rename(game.resources / "assets/default.xex", root / "xex");
  CHECK(Refusal([&] { game.Add(Part::kOutRun2, c2c); }) == "Import the game before adding extra courses.");
  fs::rename(root / "xex", game.resources / "assets/default.xex");
#if !defined(_WIN32)
  fs::create_directory_symlink(c2c, root / "quote \" here");
  CHECK(Refusal([&] { game.Add(Part::kOutRun2, root / "quote \" here"); }).find("can't be saved") != std::string::npos);
  fs::remove(root / "quote \" here");
#endif
  // Cancelled at any time.
  for (const int percent : {0, 40, 92}) {
    std::atomic<bool> stop{false};
    bool cancelled = false;
    try {
      AddCourses(game.resources, Part::kOutRun2, c2c, true, [&](int p, const std::string&) { if (p >= percent) stop = true; }, stop);
    } catch (const Cancelled&) {
      cancelled = true;
    }
    CHECK(cancelled && game.All() == empty);
  }

  // At once.
  std::vector<int> percents;
  std::string last;
  CHECK(AddCourses(game.resources, Part::kOutRun2, c2c / "", true, [&](int p, const std::string& t) { percents.push_back(p), last = t; }, kGo) == Outcome::kDone);
  CHECK(std::is_sorted(percents.begin(), percents.end()) && percents.back() == 100 && last == "Added");
  state = Look(game.resources, Part::kOutRun2);
  CHECK(state.files == kAll && state.present && state.place == Utf8(c2c) && state.waiting == State::Waiting::kNothing);
  CHECK(Get(game.settings) == WithPlace("# OutRun PC display settings (gpu only once picked in Settings).\n", Part::kOutRun2, Utf8(c2c)));
  const std::string first = game.All();
  CHECK(first.find(".outrun2") == first.npos && first.find("tmp") == first.npos);
  // Another set beside it, then the first one again from another copy.
  Put(game.settings, Get(game.settings) + "outrun_hud = 1\n");
  Put(game.extra / "Stage/OTHER/x.sz", "other set");
  CHECK(game.Add(Part::kScudAndDaytona, iso) == Outcome::kDone && Look(game.resources, Part::kScudAndDaytona).files == 67);
  CHECK(Look(game.resources, Part::kOutRun2).files == kAll);
  Put(game.extra / "Stage/PALM/old.sz", "a file of an older version");
  CHECK(game.Add(Part::kOutRun2, c2c2) == Outcome::kDone && !fs::exists(game.extra / "Stage/PALM/old.sz"));
  CHECK(Look(game.resources, Part::kOutRun2).place == Utf8(c2c2) && ReadFile(game.extra / "Stage/LAKE/oso_cs_LAKE.sz") == ReadFile(c2c2 / "Stage/LAKE/oso_cs_LAKE.sz"));
  const std::string both = game.All();
  // A damaged file: named, and the old courses stay.
  const auto bad = c2c / "Stage/IMPE/coli_CS_IMPE_bin.sz";
  const std::string whole = Get(bad);
  Put(bad, whole.substr(0, whole.size() - 3));
  CHECK(Refusal([&] { game.Add(Part::kOutRun2, c2c); }).starts_with("1 file could not be converted, so nothing was changed. First: Stage/IMPE/coli_CS_IMPE_bin.sz: "));
  Put(bad, whole);
  CHECK(game.All() == both);
  // Damaged courses are noticed, and can be removed.
  fs::remove(game.extra / "Stage/6A/cs_CS_LAKE_smt.sz");
  state = Look(game.resources, Part::kScudAndDaytona);
  CHECK(state.files == -1 && state.present);

  CHECK(RemoveCourses(game.resources, Part::kScudAndDaytona, true) == Outcome::kDone);
  CHECK(!Look(game.resources, Part::kScudAndDaytona).present && Look(game.resources, Part::kOutRun2).files == kAll && !fs::exists(game.extra / "Scripts"));
  CHECK(RemoveCourses(game.resources, Part::kOutRun2, true) == Outcome::kDone);
  CHECK(Get(game.extra / "Stage/OTHER/x.sz") == "other set" && Get(game.settings) == "# OutRun PC display settings (gpu only once picked in Settings).\noutrun_hud = 1\n");
  fs::remove_all(game.extra / "Stage/OTHER");
  CHECK(game.Add(Part::kOutRun2, c2c) == Outcome::kDone && RemoveCourses(game.resources, Part::kOutRun2, true) == Outcome::kDone && !fs::exists(game.extra));
  CHECK(Snapshot(c2c) + Sha256(ReadFile(iso)) == sources && Get(game.resources / "userdata/save.dat") == "save");
  std::puts("added, added again, removed; refused and cancelled imports change nothing");
}

void NextStart(const fs::path& root, const fs::path& c2c, const fs::path& c2c2, const fs::path& iso) {
  const Game game(root / "next");
  const std::string empty = game.All();
  CHECK(AtGameStart(game.resources).empty() && game.All() == empty);
  CHECK(game.Add(Part::kOutRun2, c2c, false) == Outcome::kNextStart && !fs::exists(game.settings) && !fs::exists(game.extra / "Stage"));
  State state = Look(game.resources, Part::kOutRun2);
  CHECK(state.files == -1 && state.waiting == State::Waiting::kAdd && state.place == Utf8(c2c));
  CHECK(RemoveCourses(game.resources, Part::kOutRun2, false) == Outcome::kDone && game.All() == empty);  // (nothing was there yet)
  game.Add(Part::kOutRun2, c2c2, false), game.Add(Part::kOutRun2, c2c, false), game.Add(Part::kScudAndDaytona, iso, false);
  CHECK(AtGameStart(game.resources).size() == 2);
  state = Look(game.resources, Part::kOutRun2);
  CHECK(state.files == kAll && state.waiting == State::Waiting::kNothing && state.place == Utf8(c2c) && Look(game.resources, Part::kScudAndDaytona).files == 67);
  const std::string added = Snapshot(game.extra);  // (without pc-settings.toml: its lines change places)
  CHECK(AtGameStart(game.resources).empty() && Snapshot(game.extra) == added);
#if !defined(_WIN32)
  // (That was a running game: a change waits for its next start.)
  CHECK(RemoveCourses(game.resources, Part::kOutRun2, true) == Outcome::kNextStart && Look(game.resources, Part::kOutRun2).files == kAll);
  // One import at a time.
  FolderLock other;
  CHECK(other.Take(game.extra / ".import-lock", FolderLock::Kind::kAlone));
  CHECK(Refusal([&] { game.Add(Part::kOutRun2, c2c); }) == "Courses are already being added or removed.");
  other.Release();
#endif
  CHECK(RemoveCourses(game.resources, Part::kOutRun2, false) == Outcome::kNextStart && Look(game.resources, Part::kOutRun2).waiting == State::Waiting::kRemove);
  game.Add(Part::kOutRun2, c2c, false);  // (changed one's mind)
  CHECK(Look(game.resources, Part::kOutRun2).waiting == State::Waiting::kAdd);
  // What a cut-off import leaves behind: cleared away.
  Put(game.extra / ".scud-daytona.work/files/Stage/6A/x.sz", "half");
  Put(game.extra / ".scud-daytona.next/files/Stage/6A/x.sz", "no plan yet");
  AtGameStart(game.resources);
  CHECK(Snapshot(game.extra) == added && PlaceIn(Get(game.settings), Part::kOutRun2) == Utf8(c2c));
  std::puts("changes that wait for the next start");
}

// The courses in reverse: copies with and without them, and a game that has the OutRun 2 courses from before there were any.
void InReverse(const fs::path& root, const fs::path& c2c) {
  const Game game(root / "reverse");
  const fs::path none = root / "no-reverse", some = root / "some-reverse";
  MakePcFolder(none, "a", false);
  MakePcFolder(some, "a");
  fs::remove(some / "Stage/NEWY_R/oso_cs_NEWY_R.sz");
  const std::string no = "This copy doesn't have the courses in reverse.", again = "Add your copy again to get the courses in reverse.",
                    not_all = "This copy doesn't have all courses in reverse. Missing or damaged: Stage/NEWY_R/oso_cs_newy_r.sz.";
  const auto add = [&](const fs::path& source, bool now = true) {
    std::string left_out = "x";
    AddCourses(game.resources, Part::kOutRun2, source, now, nullptr, kGo, &left_out);
    return left_out;
  };
  const auto there = [&](const char* name) { return fs::exists(game.extra / name); };
  const auto files = [&] { return Look(game.resources, Part::kOutRun2).files; };
  CHECK(ReverseMissing(game.resources).empty());
  CHECK(add(c2c).empty() && files() == kAll && Look(game.resources, Part::kOutRun2).reverse && ReverseMissing(game.resources).empty());
  CHECK(there("or2-reverse-manifest.txt") && there("original-reverse-manifest.txt") && there("Stage/EAST_R/cs_CS_EAST_R_smt.sz"));
  const Bytes list = ReadFile(game.extra / "or2-manifest.txt");
  const std::string whole = game.All();
  // A copy that has less takes the others away; the normal courses are the same.
  CHECK(add(none) == no && files() == kNormal && !there("or2-reverse-manifest.txt") && !there("original-reverse-manifest.txt") && !there("Stage/PALM_R"));
  CHECK(ReverseMissing(game.resources) == no && ReadFile(game.extra / "or2-manifest.txt") == list);
  CHECK(add(some) == not_all && files() == kNormal + kOr2Reverse && ReverseMissing(game.resources) == not_all && !there("Stage/NEWY_R") && there("Stage/PALM_R"));
  CHECK(add(c2c).empty() && game.All() == whole);
  // Waiting for the next start: nothing to say until then.
  CHECK(add(none, false) == no && ReverseMissing(game.resources).empty() && files() == kAll);
  CHECK(AtGameStart(game.resources).size() == 1 && files() == kNormal && ReverseMissing(game.resources) == no);
  add(c2c, false), AtGameStart(game.resources);
  CHECK(game.All() == whole);
  // An import from before. Everything it had goes on, wherever the copy is now, and the same copy brings them.
  const auto as_before = [&] {
    for (const SetFiles* set : {&kOutRun2Reverse, &kOriginalReverse})
      for (const auto& one : set->Parts()) fs::remove_all(game.extra / one);
  };
  as_before();
  CHECK(files() == kNormal && ReverseMissing(game.resources) == again && ReadFile(game.extra / "or2-manifest.txt") == list);
  fs::rename(c2c, root / "moved");
  CHECK(files() == kNormal && ReverseMissing(game.resources) == again);
  fs::rename(root / "moved", c2c);
  add(FromUtf8(Look(game.resources, Part::kOutRun2).place), false), AtGameStart(game.resources);
  CHECK(game.All() == whole);
  // A lost file in reverse only takes its set out.
  fs::remove(game.extra / "Stage/NEWY_R/oso_cs_newy_r.sz");
  CHECK(files() == kNormal + kOr2Reverse && ReverseMissing(game.resources) == again);
  // Remove, also when only those in reverse are left.
  fs::remove(game.extra / "or2-manifest.txt");
  CHECK(files() == -1 && Look(game.resources, Part::kOutRun2).present && ReverseMissing(game.resources).empty());
  RemoveCourses(game.resources, Part::kOutRun2, false), AtGameStart(game.resources);
  CHECK(!there("Stage") && !Look(game.resources, Part::kOutRun2).present && Get(game.settings).find("extra_c2c") == std::string::npos);
  std::puts("courses in reverse");
}

// Every change, cut off before its steps: the first and the last ones, and some of the many alike between them (a folder after the
// other). The next start finishes it, or the old state is still there; and in between the lists never name courses that are not whole.
void Interrupted(const fs::path& root, const fs::path& c2c, const fs::path& c2c2, const fs::path& none) {
  const Game game(root / "cut");
  Put(game.settings, "outrun_hud = 1\n");
  const fs::path kept = root / "cut-kept";
  const auto copy = [](const fs::path& from, const fs::path& to) { fs::remove_all(to), fs::copy(from, to, fs::copy_options::recursive); };
  // Runs `work` until its step `cut`; false when it has fewer steps.
  int step = 0;
  const auto run = [&step](int cut, const std::function<void()>& work) {
    step = 0;
    bool there = false;
    test::before_step = [&] {
      if (++step == cut) throw CutOff();
    };
    try {
      work();
    } catch (const CutOff&) {
      there = true;
    }
    test::before_step = nullptr;
    return there;
  };
  const auto start = [&] { AtGameStart(game.resources); };
  const auto change = [&](const char* what, const std::function<void()>& work) {
    // The first step makes the change certain: cut off before it, nothing has changed.
    const std::string before = game.All();
    CHECK(run(1, work));
    start();
    CHECK(game.All() == before);
    work();
    copy(game.root, kept);
    run(0, start);
    const int steps = step;
    const std::string after = game.All();
    CHECK(after != before);
    int cuts = 0;
    for (int cut = 1; cut <= steps; ++cut) {
      if (cut > 5 && cut < steps - 4 && cut % 11 != 0) continue;
      copy(kept, game.root);
      CHECK(run(cut, start));
      ++cuts;
      const auto left = Look(game.resources, Part::kOutRun2);
      // (Each set that has its list is whole.)
      for (const SetFiles* set : SetsOf(Part::kOutRun2)) CHECK(CheckInstalled(*set, game.extra) > 0 || !fs::exists(game.extra / set->manifest));
      CHECK(left.files >= kNormal || !fs::exists(game.extra / "or2-manifest.txt"));
      run(1 + cut % 4, start);  // (cut off again a few steps on)
      start();
      CHECK(game.All() == after);
    }
    CHECK(steps >= 50 && cuts > 12 && game.All() == after);
    std::printf("  %s: finished after %d cuts in its %d steps\n", what, cuts, steps);
  };
  change("add", [&] { game.Add(Part::kOutRun2, c2c, false); });
  change("add a copy without reverse", [&] { game.Add(Part::kOutRun2, none, false); });
  change("add again", [&] { game.Add(Part::kOutRun2, c2c2, false); });
  change("remove", [&] { RemoveCourses(game.resources, Part::kOutRun2, false); });
  std::puts("changes cut off before their steps");
}
}  // namespace

int main(int argc, char** argv) {
  const fs::path root = fs::absolute(argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "outrun-courses-install-test").lexically_normal();
  try {
    fs::remove_all(root);
    const fs::path c2c = root / FromUtf8("C2C #1 \u00e9"), c2c2 = root / "second", iso = root / FromUtf8("OutRun 2 #1 \u00e9.iso");
    MakePcFolder(c2c, "a");
    MakePcFolder(c2c2, "b");
    WriteFile(iso, DiscImageOf(DiscFiles("a")));
    Settings();
    AddAndRemove(root, c2c, c2c2, iso);
    NextStart(root, c2c, c2c2, iso);
    InReverse(root, c2c);
    Interrupted(root, c2c, c2c2, root / "no-reverse");
    CHECK(MissingTexts().empty());
    fs::remove_all(root);
  } catch (const std::exception& error) {
    std::printf("FAILED: %s\n", error.what());
    ++g_failed;
  }
  if (g_failed) std::printf("%d checks failed\n", g_failed);
  else std::puts("All checks passed.");
  return g_failed != 0;
}
