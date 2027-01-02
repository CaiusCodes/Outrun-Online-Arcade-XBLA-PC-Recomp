#pragma once
// Extra music: where the files of one folder lie in an original Xbox disc image, so they can be read in place. The disc
// has an XDVDFS file system; setup/portable/Or2XboxImage.cs reads the same one for the courses. Two kinds of image are
// known: the file system alone (a repacked "xiso", from byte 0), and a full copy of the disc, in which it starts at
// 0x18300000. Every place and size is checked against the image.
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace outrun::extra_music {
struct DiscImage {
  uint64_t size = 0;                                                // bytes
  std::function<bool(uint64_t at, uint8_t* to, size_t size)> read;  // false when they can't be read
};
struct DiscFile {
  std::string name;
  uint64_t at = 0, size = 0;  // in the image
};

// The files of `folder` (in the disc's root, in any case) in `files`; those that lie past the image's end are only
// counted, in `outside`. Returns what is wrong, or nothing.
inline std::optional<std::string> ReadDiscFolder(const DiscImage& image, std::string_view folder,
                                                 std::vector<DiscFile>& files, int& outside) {
  constexpr uint64_t kSector = 2048, kLargestFolder = 1 << 20;
  constexpr std::string_view kMagic = "MICROSOFT*XBOX*MEDIA";
  struct Entry : DiscFile { bool folder = false, inside = false; };
  const auto number = [](const uint8_t* b, int bytes) {
    uint32_t value = 0;
    for (int i = 0; i < bytes; ++i) value |= uint32_t(b[i]) << (8 * i);
    return value;
  };

  uint8_t head[kSector] = {};
  std::optional<uint64_t> start;
  for (const uint64_t at : {uint64_t(0), uint64_t(0x18300000)}) {
    if (start || image.size < at + 0x10000 + kSector || !image.read(at + 0x10000, head, kSector)) continue;
    const auto magic = [&](size_t where) { return std::memcmp(head + where, kMagic.data(), kMagic.size()) == 0; };
    if (magic(0) && magic(kSector - kMagic.size())) start = at;
  }
  if (!start) return "it isn't an original Xbox disc image";

  // A folder is a binary tree of { u16 left, u16 right, u32 sector, u32 size, u8 kind, u8 length, name }; left and right
  // count in 4-byte words from the start of the folder, 0 = none.
  const auto read = [&](uint32_t sector, uint32_t size, std::vector<Entry>& entries) {
    const uint64_t at = *start + sector * kSector;
    if (size > kLargestFolder || at > image.size || size > image.size - at) return false;
    std::vector<uint8_t> data(size);
    if (size && !image.read(at, data.data(), size)) return false;
    std::set<uint32_t> seen;
    std::vector<uint32_t> open;
    if (size) open.push_back(0);
    while (!open.empty()) {
      const uint32_t word = open.back();
      open.pop_back();
      if (!seen.insert(word).second) continue;
      const size_t p = size_t(word) * 4;
      if (p + 14 > data.size()) return false;
      const uint32_t left = number(&data[p], 2), right = number(&data[p + 2], 2);
      if (left == 0xFFFF) continue;  // (padding: an empty folder)
      const size_t length = data[p + 13];
      if (p + 14 + length > data.size()) return false;
      Entry entry;
      entry.name.assign(data.begin() + ptrdiff_t(p + 14), data.begin() + ptrdiff_t(p + 14 + length));
      entry.at = *start + number(&data[p + 4], 4) * kSector;
      entry.size = number(&data[p + 8], 4);
      entry.folder = (data[p + 12] & 0x10) != 0;
      entry.inside = entry.at <= image.size && entry.size <= image.size - entry.at;
      entries.push_back(std::move(entry));
      if (left) open.push_back(left);
      if (right) open.push_back(right);
    }
    return true;
  };
  constexpr const char* kDamaged = "it is cut off or damaged";
  std::vector<Entry> root, entries;
  if (!read(number(head + 20, 4), number(head + 24, 4), root)) return kDamaged;
  const auto same = [&](const Entry& e) {
    return e.folder && std::equal(e.name.begin(), e.name.end(), folder.begin(), folder.end(), [](char a, char b) {
      return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
    });
  };
  const auto found = std::find_if(root.begin(), root.end(), same);
  if (found == root.end()) return "it has no folder " + std::string(folder);
  if (!read(uint32_t((found->at - *start) / kSector), uint32_t(found->size), entries)) return kDamaged;
  files.clear();
  outside = 0;
  for (auto& entry : entries) {
    if (entry.folder) continue;
    if (entry.inside) files.push_back(std::move(entry));
    else ++outside;
  }
  return {};
}
}  // namespace outrun::extra_music
