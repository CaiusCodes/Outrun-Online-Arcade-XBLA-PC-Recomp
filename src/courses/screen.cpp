#include "screen.h"
#include "files.h"
#include "find.h"
#include "install.h"
#include "texts.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

namespace outrun::courses {
namespace {
namespace fs = std::filesystem;
using Cancel = std::shared_ptr<std::atomic<bool>>;
}  // namespace

// Everything below runs under `mutex`, but for the jobs. A job runs on its own thread and returns what to do with its result,
// which is done under `mutex` too, and only when the player hasn't gone somewhere else since.
struct Screen::Core : std::enable_shared_from_this<Core> {
  struct Item {
    Row row;
    std::function<void()> act;
  };
  using Then = std::function<void()>;
  using Job = std::function<Then(const std::atomic<bool>& cancel)>;

  mutable std::mutex mutex;
  mutable std::condition_variable idle;
  fs::path resources;
  std::vector<fs::path> places;

  View view;
  std::vector<Item> items;
  std::function<void()> back;
  int jobs = 0;          // threads at work
  int page = 0;          // moves on with every page: an older job's result is dropped
  Cancel cancel;         // of the page's job
  Cancel search;         // of the look for copies
  bool looking = false;  // for copies
  std::vector<Copy> copies;
  std::function<void()> on_copies;  // the page that waits for them

  void Start(const Cancel& stop, Job job, std::function<bool()> wanted) {
    ++jobs;
    std::thread([self = shared_from_this(), stop, job = std::move(job), wanted = std::move(wanted)] {
      Then then;
      try {
        then = job(*stop);
      } catch (const std::exception& error) {
        then = [core = self.get(), what = std::string(error.what())] { core->Failed(Say("Couldn't finish"), what); };
      }
      {
        const std::lock_guard lock(self->mutex);
        if (then && wanted()) then();
        --self->jobs;
      }
      self->idle.notify_all();
    }).detach();
  }
  // A job of the page shown now.
  void Run(Job job) {
    cancel = std::make_shared<std::atomic<bool>>(false);
    Start(cancel, std::move(job), [this, now = page] { return page == now; });
  }
  void Show(std::string title, std::string body, std::string note, std::vector<Item> rows, std::string back_text, std::function<void()> go_back, int choice = 0) {
    if (cancel) *cancel = true;
    cancel.reset();
    ++page;
    on_copies = nullptr;
    items = std::move(rows);
    back = std::move(go_back);
    view = {std::move(title), std::move(body), std::move(note), {}, choice, -1, std::move(back_text), false, false};
    for (const auto& item : items) view.rows.push_back(item.row);
    view.choice = std::clamp(choice, 0, std::max(0, int(items.size()) - 1));
  }

  // The texts are Windows Setup's, and as short (ExtraCoursesForm.cs): what a game adds, and more only when it matters.
  static bool First(Part part) { return part == Part::kOutRun2; }
  static const char* Name(Part part) { return First(part) ? "OutRun 2006: Coast 2 Coast" : "OutRun 2"; }
  static std::string Adds(Part part) {
    return Say(First(part) ? "15 OutRun 2 courses, reverse courses and 21 songs" : "4 Scud Race and 3 Daytona courses, 2 songs");
  }
  // Coast 2 Coast's songs from a disc image: no decoder for them but Windows' own (src/extra_music_wma.cpp).
#if defined(_WIN32)
  static std::string NoSongs() { return {}; }
#else
  static std::string NoSongs() { return "\n" + Say("Songs from the .iso play on Windows only."); }
#endif
  // (Done, and in place at the next start: the first page says to restart.)
  static bool Added(const State& s) { return s.waiting == State::Waiting::kAdd || (s.waiting == State::Waiting::kNothing && s.present); }
  static std::string Status(const State& s) {
    return Say(!Added(s) ? "Not added" : s.waiting == State::Waiting::kNothing && s.files < 0 ? "Add again" : "Added");
  }

  static std::string FileName(const fs::path& path) { return Utf8(path.has_filename() ? path.filename() : path); }

  // ---- pages
  void Main(int choice = 0) {
    std::vector<Item> rows;
    bool waits = false;
    for (const Part part : {Part::kOutRun2, Part::kScudAndDaytona}) {
      const State state = courses::Look(resources, part);
      waits |= state.waiting != State::Waiting::kNothing;
      rows.push_back({{Name(part), Status(state)}, [this, part] { OfPart(part); }});
    }
    if (waits) rows.push_back({{Say("Restart now"), ""}, [this] { Leave(true); }});
    Show(Say("Extra courses"), waits ? Say("Restart the game to see the change in the main menu.") : Say(kIntro) + "\n" + Say(kKeep), "", std::move(rows), Say("Close"),
         [this] { Leave(false); }, choice);
  }
  void Leave(bool restart) {
    Show("", "", "", {}, "", [] {});
    view.closed = true;
    view.restart = restart;
  }

  // A game that was added: its copy, Change and Remove. One that wasn't: the copies to choose from.
  void OfPart(Part part) {
    const State state = courses::Look(resources, part);
    if (!Added(state)) return Copies(part);
    const fs::path saved = FromUtf8(state.place);
    std::error_code error;
    const bool file = !saved.empty() && fs::is_regular_file(saved, error), there = file || (!saved.empty() && fs::is_directory(saved, error));
    std::string body = Adds(part);
    bool again = false;
    if (state.waiting != State::Waiting::kNothing) body += "\n" + Say("Restart the game to see the change in the main menu.");
    else if (state.files < 0) body += "\n" + Say("Some course files are missing or have changed. Add them again, or remove them."), again = there;
    else if (!there) body += "\n" + Say("Your copy isn't where it was, so its songs don't play. Use Change to choose it again.");
    else if (const std::string missing = First(part) ? ReverseMissing(resources) : ""; !missing.empty()) body += "\n" + missing, again = missing == Say(text::kAddAgain);
    if (First(part) && file) body += NoSongs();
    std::vector<Item> rows;
    if (again) rows.push_back({{Say("Add again"), ""}, [this, part, saved] { Add(part, saved); }});
    rows.push_back({{Say("Change"), ""}, [this, part] { Copies(part); }});
    rows.push_back({{Say("Remove"), ""}, [this, part] { AskRemove(part); }});
    Show(Name(part), body, there ? FileName(saved) : "", std::move(rows), Say("Back"), [this, part] { Main(First(part) ? 0 : 1); });
  }
  // The copies found, and a way to choose another one. The one chosen is added straight away.
  void Copies(Part part, int choice = 0) {
    std::vector<Item> rows;
    for (const Copy& copy : copies)
      if (copy.part == part) rows.push_back({{Utf8(copy.path.filename()), copy.folder ? Say("PC folder") : "Xbox .iso"}, [this, part, path = copy.path] { Check(part, path, nullptr); }});
    const bool added = Added(courses::Look(resources, part));
    const std::string note = looking ? Say("Looking for your copy") + "..." : rows.empty() ? Say("No copy was found in the usual places. Choose where it is.") : "";
    rows.push_back({{Say(First(part) ? "Choose a folder or file" : "Choose a file"), ""}, [this, part] { Places(part); }});
    Show(Name(part), Adds(part) + (First(part) ? NoSongs() : ""), note, std::move(rows), Say("Back"), [this, part, added] { added ? OfPart(part) : Main(First(part) ? 0 : 1); }, choice);
    if (looking) on_copies = [this, part] {
        // (The copies come before the row that was there. When the player went down to it, it stays the chosen one.)
        const int before = view.choice, count = int(items.size());
        Copies(part);
        if (before > 0) view.choice = int(items.size()) - (count - before);
      };
  }

  // The folders to start from.
  void Places(Part part, const fs::path& from = {}) {
    std::vector<Item> rows;
    int choice = 0;
    auto all = places;
    if (const auto root = fs::absolute(resources).root_path(); !root.empty()) all.push_back(root);
    for (const auto& place : all) {
      if (place == from) choice = int(rows.size());
      rows.push_back({{Utf8(place), ""}, [this, part, place] { Folder(part, place, {}); }});
    }
    Show(Say(First(part) ? "Choose a folder or file" : "Choose a file"), "", "", std::move(rows), Say("Back"), [this, part] { Copies(part); }, choice);
  }
  // Inside a folder; `from`: the one just left.
  void Folder(Part part, const fs::path& folder, const fs::path& from) {
    Run([this, part, folder, from](const std::atomic<bool>&) -> Then {
      std::string problem;
      auto entries = ListFolder(folder, problem);
      const bool copy = First(part) && LooksLikeCoast2Coast(folder);
      return [this, part, folder, from, copy, problem, entries = std::move(entries)] {
        std::vector<Item> rows;
        int choice = 0;
        if (copy) rows.push_back({{Say("Use this folder"), Say("PC folder")}, [this, part, folder] { Check(part, folder, [this, part, folder] { Folder(part, folder, {}); }); }});
        for (const Entry& entry : entries) {
          if (entry.path == from) choice = int(rows.size());
          if (entry.folder) rows.push_back({{entry.name + "/", ""}, [this, part, path = entry.path] { Folder(part, path, {}); }});
          else rows.push_back({{entry.name, Say("Disc image")}, [this, part, folder, path = entry.path] { Check(part, path, [this, part, folder, path] { Folder(part, folder, path); }); }});
        }
        const bool top = std::find(places.begin(), places.end(), folder) != places.end() || folder == folder.root_path();
        const std::string note = !problem.empty() ? problem : rows.empty() ? Say("No folders or disc images here.") : "";
        Show(Say(First(part) ? "Choose a folder or file" : "Choose a file"), Utf8(folder), note, std::move(rows), Say("Back"),
             [this, part, folder, top] { top ? Places(part, folder) : Folder(part, folder.parent_path(), folder); }, choice);
      };
    });
  }

  // A copy was chosen: looked at, and added when it can be used. `again`: the page to choose another one on.
  void Check(Part wanted, const fs::path& path, std::function<void()> again) {
    if (!again) again = [this, wanted] { Places(wanted); };
    const auto away = [this, wanted] { Copies(wanted); };
    Show(Say("Checking your copy") + "...", FileName(path), "", {}, Say("Cancel"), away);
    Run([this, wanted, path, again, away](const std::atomic<bool>&) -> Then {
      const Part part = PartOf(path).value_or(wanted);  // (an image says itself which game it is)
      const std::string problem = CheckSource(part, path);
      return [this, part, wanted, path, again, away, problem] {
        if (problem.empty()) return Add(part, path);
        std::error_code error;
        Show(Say(fs::is_directory(path, error) ? "Choose another folder" : "Choose another file"), problem, Utf8(path),
             {{{Say(First(wanted) ? "Choose a folder or file" : "Choose a file"), ""}, again}, {{Say("Cancel"), ""}, away}}, Say("Cancel"), away);
      };
    });
  }

  void Add(Part part, const fs::path& path) {
    // Cancel stops the work, and the page stays until it has stopped.
    const auto stop = [this] {
      if (!cancel || *cancel) return;
      *cancel = true;
      view.body = Say("Cancelling");
    };
    Show(Name(part), Say("Adding courses"), FileName(path), {{{Say("Cancel"), ""}, stop}}, Say("Cancel"), stop);
    view.percent = 0;
    Run([this, part, path, now = page](const std::atomic<bool>& stopped) -> Then {
      std::string left_out;
      try {
        const auto outcome = AddCourses(resources, part, path, false, [&](int percent, const std::string&) {
          const std::lock_guard lock(mutex);
          if (page == now && !stopped) view.percent = percent;
        }, stopped, &left_out);
        std::error_code error;
        if (!left_out.empty()) left_out = "\n" + left_out;
        if (First(part) && fs::is_regular_file(path, error)) left_out += NoSongs();
        return [this, part, outcome, left_out] { Done(part, "Added", outcome, left_out); };
      } catch (const Cancelled&) {
        return [this, part] { Failed(Say("Cancelled"), Say("Nothing was changed."), part); };
      } catch (const Refused& problem) {
        return [this, part, what = std::string(problem.what())] { Failed(Say("Couldn't finish"), what, part); };
      }
    });
  }

  void AskRemove(Part part) {
    const auto away = [this, part] { OfPart(part); };
    Show(Name(part), Say("Remove the {0} courses and songs from this game? Your own copy isn't touched.", {First(part) ? "Coast 2 Coast" : "OutRun 2"}), "",
         {{{Say("Remove"), ""}, [this, part] { Remove(part); }}, {{Say("Cancel"), ""}, away}}, Say("Cancel"), away, 1);
  }
  void Remove(Part part) {
    Show(Name(part), Say("Removing courses"), "", {}, "", [] {});
    Run([this, part](const std::atomic<bool>&) -> Then {
      try {
        const auto outcome = RemoveCourses(resources, part, false);
        return [this, part, outcome] { Done(part, "Removed", outcome); };
      } catch (const Refused& problem) {
        return [this, part, what = std::string(problem.what())] { Failed(Say("Couldn't finish"), what, part); };
      }
    });
  }

  // `more`: what the copy doesn't have.
  void Done(Part part, const char* what, Outcome outcome, const std::string& more = {}) {
    const auto later = [this, part] { Main(First(part) ? 0 : 1); };
    if (outcome == Outcome::kDone) return Show(Name(part), Say(what) + "." + more, "", {{{Say("Back"), ""}, later}}, Say("Back"), later);
    Show(Name(part), Say(what) + ". " + Say("Restart the game to see the change in the main menu.") + more, "", {{{Say("Restart now"), ""}, [this] { Leave(true); }}, {{Say("Later"), ""}, later}},
         Say("Later"), later);
  }
  void Failed(const std::string& title, const std::string& what, std::optional<Part> part = {}) {
    const auto away = [this, part] { part ? OfPart(*part) : Main(); };
    Show(title, what, "", {{{Say("Back"), ""}, away}}, Say("Back"), away);
  }

  static constexpr const char* kIntro = "Optional. Add courses from your own copy of either game.";
  static constexpr const char* kKeep = "Songs play from your copy, so keep it where it is.\nPlayStation 2 and PSP versions aren't supported.";
};

Screen::Screen(fs::path resources, std::vector<fs::path> places, uint64_t smallest_image) : core_(std::make_shared<Core>()) {
  Core& core = *core_;
  const std::lock_guard lock(core.mutex);
  core.resources = std::move(resources);
  core.looking = true;
  core.Main();
  core.search = std::make_shared<std::atomic<bool>>(false);
  // (`core` lives as long as this thread: Start.)
  core.Start(core.search, [&core, places = std::move(places), smallest_image](const std::atomic<bool>& stop) -> Core::Then {
    std::vector<Copy> copies;
    try {
      const auto where = places.empty() ? UsualPlaces(core.resources) : places;
      {
        const std::lock_guard lock(core.mutex);
        core.places = where;
      }
      copies = FindCopies(where, stop, smallest_image);
    } catch (const std::exception&) {  // (then the player chooses it)
    }
    // (The PC version first: its songs play on every system.)
    std::stable_partition(copies.begin(), copies.end(), [](const Copy& copy) { return copy.folder; });
    return [&core, copies = std::move(copies)] {
      core.copies = copies;
      core.looking = false;
      if (const auto shown = std::move(core.on_copies)) shown();
    };
  }, [] { return true; });
}
Screen::~Screen() {
  const std::lock_guard lock(core_->mutex);
  *core_->search = true;
  core_->Leave(false);  // (stops the work of the page; its thread keeps what it needs)
}
Screen::View Screen::Look() const {
  const std::lock_guard lock(core_->mutex);
  return core_->view;
}
void Screen::Choose(int row) {
  const std::lock_guard lock(core_->mutex);
  core_->view.choice = std::clamp(row, 0, std::max(0, int(core_->items.size()) - 1));
}
void Screen::Move(int rows) {
  const std::lock_guard lock(core_->mutex);
  core_->view.choice = std::clamp(core_->view.choice + rows, 0, std::max(0, int(core_->items.size()) - 1));
}
void Screen::Accept() {
  const std::lock_guard lock(core_->mutex);
  if (core_->items.empty()) return;
  const auto act = core_->items[size_t(core_->view.choice)].act;  // (a copy: it may change the rows)
  act();
}
void Screen::Back() {
  const std::lock_guard lock(core_->mutex);
  if (const auto back = core_->back) back();
}
void Screen::Wait() const {
  std::unique_lock lock(core_->mutex);
  core_->idle.wait(lock, [&] { return core_->jobs == 0; });
}

}  // namespace outrun::courses
