#include "install.h"
#include "disc_image.h"
#include "files.h"
#include "texts.h"

#include <algorithm>
#include <chrono>
#include <thread>

namespace outrun::courses {
namespace {
namespace fs = std::filesystem;
constexpr char kPlan[] = "OutRun extra courses plan v1";
constexpr char kNewSettings[] = "# OutRun PC display settings (gpu only once picked in Settings).\n";  // (pc_settings_store.cpp's)

std::string_view Key(Part part) { return part == Part::kOutRun2 ? "extra_c2c_folder" : "extra_or2_image"; }
std::string Name(Part part) { return part == Part::kOutRun2 ? ".outrun2" : ".scud-daytona"; }
constexpr Part kParts[] = {Part::kOutRun2, Part::kScudAndDaytona};

// The folders and files of a part below extra, each set's manifest last.
std::vector<std::string> PartsOf(Part part) {
  std::vector<std::string> all;
  for (const SetFiles* set : SetsOf(part))
    for (auto& one : set->Parts()) all.push_back(std::move(one));
  return all;
}
bool There(const fs::path& path) {
  std::error_code error;
  return fs::exists(fs::symlink_status(path, error));
}
void Step() {
  if (test::before_step) test::before_step();
}
void Move(const fs::path& from, const fs::path& to) {
  Step();
  std::error_code error;
  fs::create_directories(to.parent_path(), error);
  if (!error) fs::rename(from, to, error);
  if (error) throw WriteError(Utf8(to.filename()) + ": " + error.message());
}
void Delete(const fs::path& path) {
  std::error_code error;
  fs::remove_all(path, error);  // (what can't be deleted now is deleted the next time)
}

struct Plan {
  bool add = false;
  std::string place;
  std::vector<std::string> without;  // parts the copy doesn't have: what is there of them goes
};
std::optional<Plan> ReadPlan(const fs::path& next) {
  std::error_code error;
  if (!fs::exists(next / "plan", error)) return {};
  try {
    const Bytes data = ReadFile(next / "plan");
    const std::string text(data.begin(), data.end());
    const std::string add = std::string(kPlan) + "\nadd\n", remove = std::string(kPlan) + "\nremove\n";
    if (text == remove) return Plan{};
    if (text.starts_with(add) && text.ends_with("\n") && text.size() > add.size()) {
      // The place, then a line for each part the copy doesn't have.
      Plan plan{true, {}, {}};
      for (size_t at = add.size(), end; at < text.size(); at = end + 1) {
        end = text.find('\n', at);
        (at == add.size() ? plan.place : plan.without.emplace_back()) = text.substr(at, end - at);
      }
      return plan;
    }
  } catch (const std::exception&) {
  }
  return {};
}
// Takes a change that waits back: first its plan, so that no half of it is ever used.
void Forget(const fs::path& next) {
  std::error_code error;
  if (fs::remove(next / "plan", error)) SyncFolder(next);
  if (error && There(next / "plan")) throw WriteError("plan: " + error.message());
  Delete(next);
}
// `work` becomes the change that waits, in place of an earlier one.
void Publish(const fs::path& work, const fs::path& next, const Plan& plan) {
  Forget(next);
  std::error_code error;
  fs::create_directories(work, error);
  if (!error) fs::rename(work, next, error);
  if (error) throw WriteError(Utf8(next.filename()) + ": " + error.message());
  std::string text = std::string(kPlan) + (plan.add ? "\nadd\n" + plan.place + "\n" : "\nremove\n");
  for (const auto& one : plan.without) text += one + "\n";
  WriteFile(next / "plan.new", Bytes(text.begin(), text.end()));
  SyncFolder(next);
  SyncFolder(next.parent_path());
  Move(next / "plan.new", next / "plan");
  SyncFolder(next);
}

std::string ReadSettings(const fs::path& resources) {
  std::error_code error;
  if (!fs::exists(resources / "pc-settings.toml", error)) return kNewSettings;
  const Bytes data = ReadFile(resources / "pc-settings.toml");
  return {data.begin(), data.end()};
}

// extra, Stage and Scripts when they are empty (but for the lock files). Under the locks.
void DropEmpty(const fs::path& extra) {
  std::error_code error;
  fs::remove(extra / "Stage", error);  // (only when empty)
  fs::remove(extra / "Scripts", error);
  for (fs::directory_iterator i(extra, error), end; !error && i != end; i.increment(error))
    if (const auto name = i->path().filename(); name != ".lock" && name != ".import-lock") return;
  for (const char* name : {".lock", ".import-lock", ""}) fs::remove(extra / name, error);  // (at last the folder, if still empty)
}

// Does what waits in `next`. Every step may have been done already.
void Apply(const fs::path& resources, Part part) {
  const fs::path extra = resources / "extra", next = extra / (Name(part) + ".next");
  const auto plan = ReadPlan(next);
  if (!plan) return;
  const auto parts = PartsOf(part);
  // The lists go first: without them the game doesn't offer the courses, whatever else is there.
  for (const bool lists : {true, false})
    for (const auto& one : parts) {
      if (one.ends_with("-manifest.txt") != lists) continue;
      // (Its new files not there any more: this part is done, and what is in place are the new ones.)
      const bool goes = !plan->add || There(next / "files" / one) || std::find(plan->without.begin(), plan->without.end(), one) != plan->without.end();
      if (goes && There(extra / one)) {
        Delete(next / "old" / one);
        Move(extra / one, next / "old" / one);
      }
    }
  if (plan->add)
    for (const auto& one : parts)  // (each list after its files)
      if (There(next / "files" / one)) Move(next / "files" / one, extra / one);
  for (const auto& folder : {extra / "Stage", extra / "Scripts", extra}) SyncFolder(folder);

  const std::string settings = ReadSettings(resources), wanted = WithPlace(settings, part, plan->add ? std::optional(plan->place) : std::nullopt);
  if (wanted != settings) {
    const auto staged = resources / ("pc-settings.toml.tmp" + Name(part));
    WriteFile(staged, Bytes(wanted.begin(), wanted.end()));
    Move(staged, resources / "pc-settings.toml");
    SyncFolder(resources);
  }
  Step();
  Forget(next);
}

// A lock that another program may still have for a moment.
bool TakeSoon(FolderLock& lock, const fs::path& file, FolderLock::Kind kind) {
  for (int i = 0; i < 20; ++i) {
    if (lock.Take(file, kind)) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  return false;
}

// Applies what waits, when no game runs here.
Outcome Finish(const fs::path& resources, Part part, bool now) {
  FolderLock game;
  if (!now || !game.Take(resources / "extra" / ".lock", FolderLock::Kind::kAlone)) return Outcome::kNextStart;
  try {
    Apply(resources, part);
  } catch (const DiskError&) {
    return Outcome::kNextStart;  // (it goes on there)
  }
  DropEmpty(resources / "extra");
  return Outcome::kDone;
}

// `path` is `folder` or below it.
bool Inside(const fs::path& path, const fs::path& folder) {
  std::error_code error;
  const auto inner = fs::weakly_canonical(path, error), outer = fs::weakly_canonical(folder, error);
  const auto [i, o] = std::mismatch(inner.begin(), inner.end(), outer.begin(), outer.end());
  return o == outer.end();
}
// `source` as it is saved: whole, with no "/" at its end.
fs::path Whole(const fs::path& source) {
  std::error_code error;
  auto path = fs::absolute(source, error).lexically_normal();
  if (!path.has_filename() && path.has_relative_path()) path = path.parent_path();
  return path;
}
void CheckPlace(const std::string& place, bool file) {
  if (place.size() > 1024)
    throw Refused(Say(file ? "This file's path is too long. Move the disc image to a shorter path."
                           : "This folder's path is too long. Move Coast 2 Coast to a shorter path."));
#if !defined(_WIN32)
  if (place.find('\\') != place.npos)
    throw Refused(Say("This path can't be saved: it has a \" or \\ in it. Rename the folder or file."));
#endif
  for (const unsigned char c : place)
    if (c < 0x20 || c == '"' || c == 0x7F) throw Refused(Say("This path can't be saved: it has a \" or \\ in it. Rename the folder or file."));
}
// The lock every change is made under.
void TakeImportLock(FolderLock& lock, const fs::path& extra) {
  std::error_code error;
  fs::create_directories(extra, error);
  if (error) throw Refused(Say("This game's folder can't be written to. {0}", {error.message()}));
  if (!lock.Take(extra / ".import-lock", FolderLock::Kind::kAlone)) throw Refused(Say("Courses are already being added or removed."));
}
}  // namespace

std::string PlaceIn(const std::string& settings, Part part) {
  const std::string_view key = Key(part);
  for (size_t at = 0; at < settings.size();) {
    const size_t end = std::min(settings.find('\n', at), settings.size());
    std::string_view line = std::string_view(settings).substr(at, end - at);
    at = end + 1;
    const auto trim = [](std::string_view s) {
      const size_t first = s.find_first_not_of(" \t\r");
      return first == s.npos ? std::string_view() : s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
    };
    const size_t equals = line.find('=');
    if (equals == line.npos || trim(line.substr(0, equals)) != key) continue;
    const std::string_view value = trim(line.substr(equals + 1));
    if (value.size() < 2 || value.front() != '"') return {};
    std::string place;
    for (size_t i = 1; i < value.size() && value[i] != '"'; ++i) place += value[i] == '\\' && i + 1 < value.size() ? value[++i] : value[i];
    return place;
  }
  return {};
}
std::string WithPlace(const std::string& settings, Part part, const std::optional<std::string>& place) {
  const std::string_view key = Key(part);
  std::string text;
  for (size_t at = 0; at < settings.size();) {
    const size_t end = std::min(settings.find('\n', at), settings.size() - 1) + 1;
    const std::string_view line = std::string_view(settings).substr(at, end - at);
    at = end;
    const size_t first = std::min(line.find_first_not_of(" \t"), line.size());
    if (line.substr(first).starts_with(key)) {
      const std::string_view rest = line.substr(first + key.size());
      if (const size_t next = rest.find_first_not_of(" \t"); next != rest.npos && rest[next] == '=') continue;
    }
    text += line;
  }
  if (!place) return text;
  if (!text.empty() && text.back() != '\n') text += '\n';
  text += std::string(key) + " = \"";
  for (const char c : *place) text += c == '\\' ? std::string("\\\\") : std::string(1, c);
  return text + "\"\n";
}

State Look(const fs::path& resources, Part part) {
  State state;
  const fs::path extra = resources / "extra";
  const auto parts = PartsOf(part);
  state.present = std::any_of(parts.begin(), parts.end(), [&](const std::string& one) { return There(extra / one); });
  if (state.present) {
    state.files = 0;
    for (const SetFiles* set : SetsOf(part)) {
      const int files = CheckInstalled(*set, extra);
      if (files < 0 && (set == &kOutRun2Reverse || set == &kOriginalReverse)) {
        state.reverse = false;
        continue;
      }
      state.files = files < 0 || state.files < 0 ? -1 : state.files + files;
    }
  }
  try {
    state.place = PlaceIn(ReadSettings(resources), part);
  } catch (const std::exception&) {
  }
  if (const auto plan = ReadPlan(extra / (Name(part) + ".next"))) {
    state.waiting = plan->add ? State::Waiting::kAdd : State::Waiting::kRemove;
    if (plan->add) state.place = plan->place;
  }
  return state;
}

std::string ReverseMissing(const fs::path& resources) {
  const State state = Look(resources, Part::kOutRun2);
  if (state.files < 0 || state.reverse || state.waiting != State::Waiting::kNothing) return {};
  const fs::path copy = FromUtf8(state.place);
  std::error_code error;
  if (!state.place.empty() && fs::exists(copy, error) && CheckSource(Part::kOutRun2, copy).empty())
    if (const auto problem = ReverseIn(copy).problem; !problem.empty()) return problem;
  return Say(text::kAddAgain);
}

Outcome AddCourses(const fs::path& resources, Part part, const fs::path& given, bool now, const Progress& progress, const std::atomic<bool>& cancel, std::string* left_out) {
  if (Child(resources / "assets", "default.xex").empty()) throw Refused(Say("Import the game before adding extra courses."));
  const fs::path source = given.empty() ? given : Whole(given);
  std::error_code error;
  const bool file = fs::is_regular_file(source, error);
  if (part == Part::kOutRun2 && Inside(source, resources))
    throw Refused(Say("Choose your own copy of Coast 2 Coast, not this game's own folder."));
  if (const std::string problem = CheckSource(part, source); !problem.empty()) throw Refused(problem);
  CheckPlace(Utf8(source), file);

  const fs::path extra = resources / "extra", work = extra / (Name(part) + ".work"), next = extra / (Name(part) + ".next");
  FolderLock lock;
  TakeImportLock(lock, extra);
  struct Tidy {
    const fs::path &work, &extra;
    ~Tidy() { Delete(work), DropEmpty(extra); }
  } tidy{work, extra};
  Delete(work);
  // (The converted files and some more.)
  const int needed = SizeMb(part, part == Part::kOutRun2 ? ReverseIn(source).sets : 0) * 5 / 4;
  if (const auto space = fs::space(extra, error); !error && space.available / 1048576 < uint64_t(needed))
    throw Refused(Say("There isn't enough free space for this: {0} MB are needed, {1} MB are free.",
                      {std::to_string(needed), std::to_string(space.available / 1048576)}));
  const auto say = [&](int percent, const std::string& text) {
    if (progress) progress(percent, text);
  };
  try {
    const fs::path files = work / "files";
    const Converted result = Convert(part, source, files, [&](int percent, const std::string& name) {
      if (percent < 100) say(percent * 90 / 100, Say("Converting {0}", {name}));
    }, cancel);
    if (!result.errors.empty())
      throw Refused(Say(result.errors.size() == 1 ? "{0} file could not be converted, so nothing was changed. First: {1}"
                                                  : "{0} files could not be converted, so nothing was changed. First: {1}",
                        {std::to_string(result.errors.size()), result.errors[0].path + ": " + result.errors[0].message}));
    say(92, Say("Writing the course list"));
    Plan plan{true, Utf8(source), {}};
    for (const SetFiles* set : SetsOf(part)) {
      if (std::find(result.without.begin(), result.without.end(), set) != result.without.end()) {
        for (auto& one : set->Parts()) plan.without.push_back(std::move(one));
        continue;
      }
      WriteManifest(*set, files, result.written);
      for (const auto& one : set->Parts())
        if (fs::is_directory(files / one, error)) SyncFolder(files / one);
    }
    for (const auto& folder : {files / "Stage", files / "Scripts", files}) SyncFolder(folder);
    if (cancel) throw Cancelled();
    say(95, Say("Finishing"));
    Publish(work, next, plan);
    if (left_out) *left_out = result.reverse_problem;
  } catch (const WrongSource& problem) {
    throw Refused(problem.what());
  } catch (const WriteError& problem) {
    throw Refused(Say("This game's folder can't be written to. {0}", {problem.what()}));
  } catch (const DiskError& problem) {
    throw Refused(Say("This file can't be read. {0}", {problem.what()}));
  }
  const Outcome outcome = Finish(resources, part, now);
  say(100, Say("Added"));
  return outcome;
}

Outcome RemoveCourses(const fs::path& resources, Part part, bool now) {
  const fs::path extra = resources / "extra", next = extra / (Name(part) + ".next");
  std::error_code error;
  if (!fs::exists(extra, error) && Look(resources, part).place.empty()) return Outcome::kDone;
  FolderLock lock;
  TakeImportLock(lock, extra);
  try {
    Forget(next);  // (courses that were to be added at the next start)
    const State state = Look(resources, part);
    if (!state.present && state.place.empty()) {
      DropEmpty(extra);
      return Outcome::kDone;
    }
    Delete(extra / (Name(part) + ".work"));
    Publish(extra / (Name(part) + ".work"), next, {});
  } catch (const DiskError& problem) {
    throw Refused(Say("This game's folder can't be written to. {0}", {problem.what()}));
  }
  return Finish(resources, part, now);
}

std::vector<std::string> AtGameStart(const fs::path& resources) {
  static FolderLock running;
  running.Release();  // (the tests start more than once in one program)
  std::vector<std::string> log;
  const fs::path extra = resources / "extra";
  std::error_code error;
  if (!fs::is_directory(extra, error)) return log;
  try {
    const auto waits = [&] {
      return std::any_of(std::begin(kParts), std::end(kParts), [&](Part part) { return There(extra / (Name(part) + ".next")); });
    };
    if (waits()) {
      FolderLock alone, import;
      if (!TakeSoon(alone, extra / ".lock", FolderLock::Kind::kAlone))  // (a game that was just closed can take a moment to end)
        log.push_back("Extra courses: another copy of this game is running; the change waits for a later start");
      else if (!import.Take(extra / ".import-lock", FolderLock::Kind::kAlone)) log.push_back("Extra courses: courses are being added right now");
      else
        for (const Part part : kParts) {
          const fs::path next = extra / (Name(part) + ".next");
          if (!There(next)) continue;
          const auto plan = ReadPlan(next);
          try {
            if (plan) Apply(resources, part);
            else Forget(next);
            const std::string what = Name(part).substr(1);
            log.push_back("Extra courses: " + what + (!plan ? ": an import that was cut off cleared away" : plan->add ? " added" : " removed"));
          } catch (const std::exception& problem) {
            log.push_back(std::string("Extra courses: the change couldn't be finished: ") + problem.what());
          }
        }
    }
    for (const Part part : kParts)
      if (const fs::path work = extra / (Name(part) + ".work"); There(work))
        if (FolderLock import; import.Take(extra / ".import-lock", FolderLock::Kind::kAlone)) Delete(work);
    FolderLock alone;
    if (alone.Take(extra / ".lock", FolderLock::Kind::kAlone)) DropEmpty(extra);
    alone.Release();
    if (fs::is_directory(extra, error)) TakeSoon(running, extra / ".lock", FolderLock::Kind::kShared);
  } catch (const std::exception& problem) {
    log.push_back(std::string("Extra courses: ") + problem.what());
  }
  return log;
}

}  // namespace outrun::courses
