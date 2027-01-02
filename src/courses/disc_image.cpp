#include "disc_image.h"
#include "course_sets.h"
#include "texts.h"

#include <algorithm>
#include <cerrno>
#include <set>
#include <system_error>

namespace outrun::courses {
using namespace std::string_view_literals;
namespace {
constexpr int64_t kSector = 2048, kMaxFolder = 1 << 20, kMaxFile = 64 << 20;  // (the largest file needed has 4 MB)
constexpr std::string_view kMagic = "MICROSOFT*XBOX*MEDIA";
constexpr const char* kVolumes[] = {"data1.cvm", "data2.cvm"};

WrongSource Not(const char* text) { return WrongSource(Say(text)); }
WrongSource DamagedImage() { return Not("This disc image is damaged: a folder in it can't be read. Make the image again from your disc."); }
bool Is(const Bytes& data, size_t at, std::string_view text) { return at + text.size() <= data.size() && std::equal(text.begin(), text.end(), data.begin() + ptrdiff_t(at)); }
}  // namespace

DiscImage::DiscImage(const std::filesystem::path& path, Game game) : file_(path, std::ios::binary | std::ios::ate) {
  if (!file_) throw DiskError(std::generic_category().message(errno));
  size_ = int64_t(std::streamoff(file_.tellg()));
  const bool c2c = game == Game::kCoast2Coast;
  int64_t start = -1;
  Bytes head;
  for (const int64_t at : {int64_t(0), int64_t(0x18300000)}) {
    if (start >= 0 || at + 0x10000 + kSector > size_) continue;
    head = ReadAt(at + 0x10000, kSector);
    if (Is(head, 0, kMagic) && Is(head, kSector - kMagic.size(), kMagic)) start = at;
  }
  if (start < 0)
    throw Not(IsPacked()        ? text::kPacked
              : IsPlayStation() ? (c2c ? text::kPlayStationC2c : text::kPlayStationOutRun2)
              : c2c             ? text::kNotAC2cImage
                                : text::kNotAnImage);
  const Place disc{start, size_ - start, false, {}};
  const Folder root = ReadFolder(disc, Le32(&head[20]), Le32(&head[24]));
  const auto find = [](const Folder& folder, std::string_view name) {
    const auto found = folder.find(Lower(name));
    return found == folder.end() ? nullptr : &found->second;
  };
  const Place *stages = find(root, "Stage"), *media = find(root, "media"), *exe = find(root, "default.xbe");
  const bool is_c2c = stages && stages->folder;
  const auto read_media = [&] { return ReadFolder(disc, (media->offset - start) / kSector, media->size); };
  if (c2c && is_c2c) {
    ReadStages(disc, *stages);
    return;
  }
  if (is_c2c) throw Not(text::kC2cInstead);
  if (c2c) throw Not(media && media->folder && media->offset >= 0 && find(read_media(), kVolumes[0]) ? text::kOutRun2Instead : text::kNotC2c);
  if (!media || !media->folder || !exe || exe->folder) throw Not(text::kNotOutRun2);
  files_["default.xbe"] = *exe;
  if (media->offset < 0) throw Not(text::kCutOff);
  const Folder folder = read_media();
  for (const char* name : kVolumes) {
    const Place* volume = find(folder, name);
    if (!volume || volume->folder) throw Not(text::kNotOutRun2);
    if (volume->offset < 0) throw Not(text::kCutOff);
    ReadVolume(*volume);
  }
}

std::vector<std::string> DiscImage::Names() const {
  std::vector<std::string> names;
  for (const auto& [key, place] : files_) names.push_back(place.name);
  return names;
}
bool DiscImage::Has(std::string_view name) const { return files_.contains(Lower(name)); }
bool DiscImage::Whole(std::string_view name) const { return files_.at(Lower(name)).offset >= 0; }

Bytes DiscImage::Read(std::string_view name) const {
  const auto found = files_.find(Lower(name));
  if (found == files_.end()) throw Damaged("not in the disc image");
  if (found->second.offset < 0) throw Not(text::kCutOff);
  if (found->second.size > kMaxFile) throw Damaged("the file is too large");
  return ReadAt(found->second.offset, found->second.size);
}

// Files players pick by mistake, for a better answer than "not an Xbox disc image". Archives and compressed disc images by
// their first bytes (CISO: Xbox and PSP, CCIM: Xbox).
bool DiscImage::IsPacked() const {
  if (size_ < 8) return false;
  const Bytes first = ReadAt(0, 8);
  for (const std::string_view magic : {"PK\x03\x04", "7z\xBC\xAF\x27\x1C", "Rar!", "CISO", "ZISO", "CCIM", "MComprHD"})
    if (std::equal(magic.begin(), magic.end(), first.begin(), [](char a, uint8_t b) { return uint8_t(a) == b; })) return true;
  return false;
}
// A PlayStation 2 or PSP disc is ISO 9660: its descriptor names the system, or its root folder has SYSTEM.CNF or PSP_GAME.
// The descriptor is also looked for in a CD image with whole sectors of 2352 bytes (.bin).
bool DiscImage::IsPlayStation() const {
  const auto text = [](const Bytes& data, size_t at, size_t count) { return std::string(data.begin() + ptrdiff_t(at), data.begin() + ptrdiff_t(at + count)); };
  for (const int64_t at : {16 * kSector, int64_t(16 * 2352 + 16), int64_t(16 * 2352 + 24)}) {
    if (at + kSector > size_) continue;
    Bytes data = ReadAt(at, kSector);
    if (data[0] != 1 || !Is(data, 1, "CD001")) continue;
    std::string system = text(data, 8, 32);
    system.erase(system.find_last_not_of(" \0"sv) + 1);
    if (system == "PLAYSTATION" || system == "PSP GAME") return true;
    const int64_t folder = int64_t(Le32(&data[158])) * kSector, size = std::min<int64_t>(Le32(&data[166]), 65536);
    if (at != 16 * kSector || folder + size > size_) continue;
    data = ReadAt(folder, size);
    for (size_t p = 0; p + 34 <= data.size();) {
      const size_t length = data[p], name = data[p + 32];
      if (length == 0) {  // (a record never crosses a sector)
        p = (p / size_t(kSector) + 1) * size_t(kSector);
        continue;
      }
      if (p + 33 + name > data.size()) break;
      std::string file = text(data, p + 33, name);
      file = file.substr(0, file.find(';'));
      if (file == "SYSTEM.CNF" || file == "PSP_GAME") return true;
      p += length;
    }
  }
  return false;
}

Bytes DiscImage::ReadAt(int64_t offset, int64_t count) const {
  Bytes data(static_cast<size_t>(count));
  const std::lock_guard lock(mutex_);
  file_.clear();
  file_.seekg(std::streamoff(offset));
  if (count && !file_.read(reinterpret_cast<char*>(data.data()), std::streamsize(count))) throw DiskError(Say("The disc image can't be read to its end."));
  return data;
}

// `size` bytes from `sector` of the file system in `inside`.
DiscImage::Place DiscImage::At(const Place& inside, int64_t sector, int64_t size, bool folder) {
  const bool outside = sector * kSector > inside.size || size > inside.size - sector * kSector;
  return {outside ? -1 : inside.offset + sector * kSector, size, folder, {}};
}

// An XDVDFS folder is a binary tree of { u16 left, u16 right, u32 sector, u32 size, u8 attributes, u8 length, name }; left
// and right count in 4-byte words from the start of the folder, 0 = none.
DiscImage::Folder DiscImage::ReadFolder(const Place& disc, int64_t sector, int64_t size) const {
  Folder result;
  if (size == 0) return result;
  if (size > kMaxFolder) throw DamagedImage();
  const Place place = At(disc, sector, size, true);
  if (place.offset < 0) throw Not(text::kCutOff);
  const Bytes data = ReadAt(place.offset, size);
  std::vector<size_t> open{0};
  std::set<size_t> seen;
  while (!open.empty()) {
    const size_t p = open.back() * 4;
    open.pop_back();
    if (!seen.insert(p).second) continue;
    if (p + 14 > data.size()) throw DamagedImage();
    const uint16_t left = Le16(&data[p]), right = Le16(&data[p + 2]);
    const size_t length = data[p + 13];
    if (left == 0xFFFF) continue;  // (padding: an empty folder)
    if (p + 14 + length > data.size()) throw DamagedImage();
    Place entry = At(disc, Le32(&data[p + 4]), Le32(&data[p + 8]), data[p + 12] & 0x10);
    entry.name.assign(data.begin() + ptrdiff_t(p + 14), data.begin() + ptrdiff_t(p + 14 + length));
    result[Lower(entry.name)] = std::move(entry);
    if (left) open.push_back(left);
    if (right) open.push_back(right);
  }
  return result;
}

// Adds the files of the folders in Coast 2 Coast's Stage folder.
void DiscImage::ReadStages(const Place& disc, const Place& stages) {
  const auto read = [&](const Place& folder) {
    if (folder.offset < 0) throw Not(text::kCutOff);
    return ReadFolder(disc, (folder.offset - disc.offset) / kSector, folder.size);
  };
  for (const auto& [key, stage] : read(stages)) {
    if (!stage.folder) continue;
    for (auto& [name, file] : read(stage)) {
      if (file.folder) continue;
      Place entry = file;
      entry.name = "Stage/" + stage.name + "/" + file.name;
      files_[Lower(entry.name)] = std::move(entry);
    }
  }
}

// Adds the files of a CRI volume. The ISO 9660 image in it starts where its volume descriptor (sector 16) says.
void DiscImage::ReadVolume(const Place& volume) {
  int64_t descriptor = -1;
  Bytes data;
  for (int64_t at = 0; descriptor < 0 && at < 0x40000 && at + kSector <= volume.size; at += kSector) {
    data = ReadAt(volume.offset + at, kSector);
    if (data[0] == 1 && Is(data, 1, "CD001")) descriptor = at;
  }
  // (Other games have volumes of these names too; an encrypted one has no readable descriptor.)
  if (descriptor < 16 * kSector) throw Not(text::kNotOutRun2);
  const int64_t start = descriptor - 16 * kSector;
  const Place iso{volume.offset + start, volume.size - start, false, {}};
  const int64_t size = Le32(&data[156 + 10]);
  if (size > kMaxFolder) throw DamagedImage();
  const Place folder = At(iso, Le32(&data[156 + 2]), size, true);
  if (folder.offset < 0) throw Not(text::kCutOff);
  data = ReadAt(folder.offset, size);
  for (size_t p = 0; p < data.size();) {
    const size_t record = data[p];
    if (record == 0) {  // (records don't cross a sector)
      p = (p / size_t(kSector) + 1) * size_t(kSector);
      continue;
    }
    if (record < 34 || p + record > data.size() || size_t(33) + data[p + 32] > record) throw DamagedImage();
    if (!(data[p + 25] & 2)) {
      Place file = At(iso, Le32(&data[p + 2]), Le32(&data[p + 10]), false);
      file.name.assign(data.begin() + ptrdiff_t(p + 33), data.begin() + ptrdiff_t(p + 33 + data[p + 32]));
      file.name.resize(std::min(file.name.find(';'), file.name.size()));
      files_.try_emplace(Lower(file.name), std::move(file));
    }
    p += record;
  }
}

}  // namespace outrun::courses
