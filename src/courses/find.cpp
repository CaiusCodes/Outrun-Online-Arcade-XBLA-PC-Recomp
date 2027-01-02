#include "find.h"
#include "disc_image.h"
#include "files.h"
#include "texts.h"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>

namespace outrun::courses {
namespace {
namespace fs = std::filesystem;
bool IsImageName(std::string_view name) {
  const auto ends = [&](std::string_view end) { return name.size() > end.size() && SameText(name.substr(name.size() - end.size()), end); };
  return ends(".iso") || ends(".xiso");
}
bool Hidden(const std::string& name) { return name.empty() || name[0] == '.' || name[0] == '$'; }
// The folders in `folder`.
[[maybe_unused]] std::vector<fs::path> FoldersIn(const fs::path& folder) {
  std::vector<fs::path> folders;
  std::error_code error, kind;
  for (fs::directory_iterator i(folder, fs::directory_options::skip_permission_denied, error), end; !error && i != end; i.increment(error))
    if (i->is_directory(kind) && !Hidden(Utf8(i->path().filename()))) folders.push_back(i->path());
  std::sort(folders.begin(), folders.end());
  return folders;
}
}  // namespace

std::optional<Part> PartOf(const fs::path& path) {
  std::error_code error;
  if (fs::is_directory(path, error)) return LooksLikeCoast2Coast(path) ? std::optional(Part::kOutRun2) : std::nullopt;
  try {
    const DiscImage image(path, DiscImage::Game::kCoast2Coast);
    return Part::kOutRun2;
  } catch (const WrongSource& problem) {
    if (problem.what() == Say(text::kOutRun2Instead)) return Part::kScudAndDaytona;
  } catch (const std::exception&) {
  }
  return {};
}

std::vector<fs::path> UsualPlaces(const fs::path& resources) {
  std::vector<fs::path> places, wanted{resources.parent_path(), resources.parent_path().parent_path()};
#if defined(_WIN32)
  const char* home = nullptr;  // (the game has this search on Linux and macOS only)
#else
  const char* home = std::getenv("HOME");
#endif
  if (home && *home)
    for (const char* name : {"Downloads", "Desktop", "Games", ""}) wanted.push_back(*name ? FromUtf8(home) / name : FromUtf8(home));
#if !defined(_WIN32)
  // Memory cards and drives: /run/media/<name> or /run/media/<user>/<name>, and so on.
  for (const char* top : {"/run/media", "/media", "/mnt", "/Volumes"})
    for (const auto& one : FoldersIn(top)) {
      wanted.push_back(one);
      if (std::string_view(top) != "/Volumes" && std::string_view(top) != "/mnt")
        for (const auto& two : FoldersIn(one)) wanted.push_back(two);
    }
#endif
  std::set<fs::path> seen;
  for (const auto& place : wanted) {
    std::error_code error;
    if (place.empty() || place == place.root_path() || !fs::is_directory(place, error)) continue;
    if (seen.insert(fs::weakly_canonical(place, error)).second) places.push_back(place);
  }
  return places;
}

std::vector<Copy> FindCopies(const std::vector<fs::path>& places, const std::atomic<bool>& cancel, uint64_t smallest) {
  std::vector<Copy> copies;
  std::set<fs::path> found;
  std::map<fs::path, int> seen;  // folders, and how deep they were looked into
  size_t looked = 0;
  // (A library with very many files: the player can still choose the copy by hand.)
  const auto stop = [&] { return cancel || looked > 50000 || copies.size() >= 8; };
  const std::function<void(const fs::path&, int)> look = [&](const fs::path& folder, int deeper) {
    std::error_code error, kind;
    if (stop()) return;
    const auto real = fs::weakly_canonical(folder, error);
    if (const auto before = seen.find(real); before != seen.end() && before->second >= deeper) return;
    seen[real] = deeper;
    if (LooksLikeCoast2Coast(folder)) {
      if (found.insert(real).second) copies.push_back({folder, Part::kOutRun2, true});
      return;
    }
    std::vector<fs::path> folders, images;
    for (fs::directory_iterator i(folder, fs::directory_options::skip_permission_denied, error), end; !error && i != end && !stop(); i.increment(error)) {
      ++looked;
      const std::string name = Utf8(i->path().filename());
      if (Hidden(name)) continue;
      if (i->is_directory(kind)) {
        if (deeper) folders.push_back(i->path());
      } else if (IsImageName(name) && i->is_regular_file(kind) && i->file_size(kind) >= smallest) {
        images.push_back(i->path());
      }
    }
    std::sort(folders.begin(), folders.end());
    std::sort(images.begin(), images.end());
    for (const auto& image : images)
      if (!stop())
        if (const auto part = PartOf(image); part && found.insert(fs::weakly_canonical(image, error)).second) copies.push_back({image, *part, false});
    for (const auto& one : folders) look(one, deeper - 1);
  };
  for (const auto& place : places) look(place, 2);
  return copies;
}

std::vector<Entry> ListFolder(const fs::path& folder, std::string& problem) {
  std::vector<Entry> entries;
  problem.clear();
  std::error_code error, kind;
  for (fs::directory_iterator i(folder, error), end; !error && i != end; i.increment(error)) {
    std::string name = Utf8(i->path().filename());
    if (Hidden(name)) continue;
    if (i->is_directory(kind)) entries.push_back({std::move(name), i->path(), true});
    else if (IsImageName(name)) entries.push_back({std::move(name), i->path(), false});
  }
  if (error) problem = Say("This folder can't be opened. {0}", {error.message()});
  std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
    if (a.folder != b.folder) return a.folder;
    const std::string x = Lower(a.name), y = Lower(b.name);
    return x != y ? x < y : a.name < b.name;
  });
  return entries;
}

}  // namespace outrun::courses
