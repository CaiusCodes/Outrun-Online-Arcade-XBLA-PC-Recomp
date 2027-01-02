#include "command.h"
#include "files.h"
#include "find.h"
#include "install.h"
#include "texts.h"

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace outrun::courses {
namespace {
std::atomic<bool> g_cancel{false};
static_assert(std::atomic<bool>::is_always_lock_free);  // (set in a signal handler)
extern "C" void CancelOnSignal(int) { g_cancel = true; }

bool Terminal() {
#if defined(_WIN32)
  return _isatty(_fileno(stdout)) != 0;
#else
  return isatty(STDOUT_FILENO) != 0;
#endif
}
std::string OneLine(std::string text) {
  std::replace(text.begin(), text.end(), '\n', ' ');
  return text;
}

struct Output {
  bool lines, terminal = Terminal();
  int shown = -1;
  void Progress(int percent, const std::string& text) {
    if (lines) std::printf("progress %d %s\n", percent, OneLine(text).c_str());
    else if (terminal) std::printf("\r\x1b[K%3d %%  %s", percent, OneLine(text).c_str());
    else if (percent / 10 != shown / 10 || shown < 0) std::printf("%3d %%  %s\n", percent, OneLine(text).c_str());
    shown = percent;
    std::fflush(stdout);
  }
  int End(int code, const std::string& text) {
    if (!lines && terminal && shown >= 0) std::printf("\r\x1b[K");
    if (lines) std::printf("%s %s\n", code ? "error" : "done", OneLine(text).c_str());
    else std::fprintf(code ? stderr : stdout, "%s\n", text.c_str());
    std::fflush(stdout);
    return code;
  }
};
const char* Name(Part part) { return part == Part::kOutRun2 ? "Coast 2 Coast" : "OutRun 2"; }
std::string Result(Part part, const char* text, Outcome outcome) {
  return Name(part) + (": " + Say(text)) + "." + (outcome == Outcome::kNextStart ? "\n" + Say("Restart the game to see the change in the main menu.") : "");
}
std::string Status(const std::filesystem::path& resources, Part part) {
  const State state = Look(resources, part);
  const bool first = part == Part::kOutRun2;
  std::string text = Name(part) + (": " + Say(state.files >= 0 ? "Added" : "Not added"));
  if (!state.place.empty()) text += "\n  " + state.place;
  if (state.files < 0 && state.present) text += "\n  " + Say("Some course files are missing or have changed. Add them again, or remove them.");
  if (const std::string missing = first ? ReverseMissing(resources) : ""; !missing.empty()) text += "\n  " + missing;
  if (state.waiting != State::Waiting::kNothing) text += "\n  " + Say("Restart the game to see the change in the main menu.");
  return text;
}
}  // namespace

unsigned SavedLanguage(const std::filesystem::path& resources) {
  for (const char* name : {"pc-settings.toml", "outrun.toml"}) {
    std::ifstream file(resources / name);
    for (std::string line; std::getline(file, line);) {
      line.erase(std::remove_if(line.begin(), line.end(), [](char c) { return c == ' ' || c == '\t' || c == '\r'; }), line.end());
      constexpr std::string_view key = "user_language=";
      if (line.starts_with(key)) return unsigned(std::atoi(line.c_str() + key.size()));
    }
  }
  return 1;
}

std::optional<int> RunCommand(const std::vector<std::string>& args, const std::filesystem::path& resources) {
  std::string command, value;
  bool lines = false, valued = false;
  for (size_t i = 0; i < args.size(); ++i) {
    if (args[i] == "--courses-progress") lines = true;
    for (const std::string name : {"--add-courses", "--remove-courses", "--list-courses"}) {
      if (args[i] != name && !args[i].starts_with(name + "=")) continue;
      command = name;
      valued = args[i] != name;
      if (valued) value = args[i].substr(name.size() + 1);
      else if (name != "--list-courses" && i + 1 < args.size() && !args[i + 1].starts_with("--")) value = args[++i], valued = true;
      break;
    }
  }
  if (command.empty()) return {};
  SetLanguage(SavedLanguage(resources));
  Output out{lines};
  std::signal(SIGINT, CancelOnSignal);
  std::signal(SIGTERM, CancelOnSignal);
  try {
    if (command == "--list-courses") {
      std::printf("%s\n%s\n", Status(resources, Part::kOutRun2).c_str(), Status(resources, Part::kScudAndDaytona).c_str());
      return 0;
    }
    if (command == "--remove-courses") {
      const bool first = value == "outrun2" || value == "all", second = value == "scud-daytona" || value == "all";
      if (!first && !second) return out.End(2, "--remove-courses outrun2|scud-daytona|all");
      std::string text;
      if (first) text = Result(Part::kOutRun2, "Removed", RemoveCourses(resources, Part::kOutRun2, true));
      if (second) text += (text.empty() ? "" : "\n") + Result(Part::kScudAndDaytona, "Removed", RemoveCourses(resources, Part::kScudAndDaytona, true));
      return out.End(0, text);
    }
    if (value.empty()) return out.End(2, "--add-courses <folder or disc image>");
    // An image says itself which courses it has; for anything else the check for Coast 2 Coast has the text to show.
    const auto source = FromUtf8(value);
    std::error_code error;
    if (!std::filesystem::exists(source, error)) return out.End(1, Say("This file can't be found.") + "\n" + value);
    const Part part = PartOf(source).value_or(Part::kOutRun2);
    std::string left_out;
    const Outcome outcome = AddCourses(resources, part, source, true, [&](int percent, const std::string& text) { out.Progress(percent, text); }, g_cancel, &left_out);
    if (!left_out.empty()) left_out = "\n" + left_out;
    return out.End(0, Result(part, "Added", outcome) + left_out);
  } catch (const Cancelled&) {
    return out.End(130, Say("Cancelled") + ". " + Say("Nothing was changed."));
  } catch (const Refused& problem) {
    return out.End(1, problem.what());
  } catch (const std::exception& problem) {
    return out.End(1, Say("Couldn't finish") + ": " + problem.what());
  }
}

}  // namespace outrun::courses
