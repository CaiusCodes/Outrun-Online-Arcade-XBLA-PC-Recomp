#pragma once
// Extra music: where the files of a CRI volume (.cvm) lie in the disc image it is on, so they can be read in place. A
// volume is an ISO 9660 file system behind a header that starts with "CVMH"; OutRun 2's have all files in the root folder.
// Every place and size is checked against the volume. An encrypted one has no readable file system and is refused.
#include "extra_music_disc.h"

namespace outrun::extra_music {
// The files in `volume` in `files`; those that lie past its end are only counted, in `outside`. Returns what is wrong, or
// nothing.
inline std::optional<std::string> ReadCriVolume(const DiscImage& image, const DiscFile& volume, std::vector<DiscFile>& files,
                                                int& outside) {
  constexpr uint64_t kSector = 2048, kLargestFolder = 1 << 20, kLargestHeader = 1 << 18;
  constexpr const char* kDamaged = "it is cut off or damaged";
  const auto number = [](const uint8_t* b) {
    return uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
  };
  if (volume.at > image.size || volume.size > image.size - volume.at) return kDamaged;
  // The file system starts 16 sectors before its description, whose first bytes are 1 and "CD001".
  uint8_t sector[kSector] = {};
  uint64_t at = 0;
  for (bool found = false; !found; at += kSector) {
    if (at > kLargestHeader || at + kSector > volume.size) return "it has no file system that can be read";
    if (!image.read(volume.at + at, sector, kSector)) return kDamaged;
    if (!at && std::memcmp(sector, "CVMH", 4) != 0) return "it isn't a CRI volume";
    found = at >= 16 * kSector && sector[0] == 1 && std::memcmp(sector + 1, "CD001", 5) == 0;
  }
  const uint64_t start = at - 17 * kSector, size = volume.size - start;
  const auto place = [&](uint32_t first, uint32_t bytes) -> std::optional<uint64_t> {
    const uint64_t from = first * kSector;
    if (from > size || bytes > size - from) return {};
    return volume.at + start + from;
  };
  // The root folder: records of { u8 length, u8, u32 sector (and again big-endian), u32 size (again), ..., u8 flags at 25
  // (2: a folder), ..., u8 name length at 32, name ";1" }. None crosses a sector.
  const uint32_t bytes = number(sector + 166);
  const auto folder = place(number(sector + 158), bytes);
  if (!folder || bytes > kLargestFolder) return kDamaged;
  std::vector<uint8_t> data(bytes);
  if (bytes && !image.read(*folder, data.data(), bytes)) return kDamaged;
  files.clear();
  outside = 0;
  for (size_t p = 0; p < data.size();) {
    const size_t record = data[p];
    if (!record) {
      p = (p / kSector + 1) * kSector;
      continue;
    }
    if (record < 34 || record > data.size() - p || 33u + data[p + 32] > record) return kDamaged;
    if (!(data[p + 25] & 2)) {
      DiscFile file;
      file.name.assign(data.begin() + ptrdiff_t(p + 33), data.begin() + ptrdiff_t(p + 33 + data[p + 32]));
      file.name.resize(std::min(file.name.find(';'), file.name.size()));
      file.size = number(&data[p + 10]);
      const auto found = place(number(&data[p + 2]), uint32_t(file.size));
      file.at = found.value_or(0);
      if (found) files.push_back(std::move(file));
      else ++outside;
    }
    p += record;
  }
  return {};
}
}  // namespace outrun::extra_music
