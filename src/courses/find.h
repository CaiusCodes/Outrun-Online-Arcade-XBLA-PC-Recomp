// Looking for the player's copies, and the folders the in-game screen shows (docs/LINUX-COURSES.md).
#pragma once
#include "convert.h"
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace outrun::courses {

struct Copy {
  std::filesystem::path path;
  Part part;
  bool folder;  // the PC version's folder, not a disc image
};
// What `path` is a copy for: a PC folder of Coast 2 Coast, or an image of one of the two discs. A quick look: CheckSource
// tells whether it is whole.
std::optional<Part> PartOf(const std::filesystem::path& path);

// Folders to look in and to start from: this game's folder and the one it is in, the player's own folders, and drives and
// memory cards. Only those that are there, each once.
std::vector<std::filesystem::path> UsualPlaces(const std::filesystem::path& resources);
// The copies in `places` and two folders deep in them. Disc images smaller than `smallest` are not looked at.
std::vector<Copy> FindCopies(const std::vector<std::filesystem::path>& places, const std::atomic<bool>& cancel,
                             uint64_t smallest = uint64_t(50) << 20);

struct Entry {
  std::string name;
  std::filesystem::path path;
  bool folder;
};
// The folders and disc images in `folder`, folders first, by name; hidden ones left out. `problem`: why it can't be read.
std::vector<Entry> ListFolder(const std::filesystem::path& folder, std::string& problem);

}  // namespace outrun::courses
