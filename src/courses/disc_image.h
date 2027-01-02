// Reads single files out of an original Xbox disc image of OutRun 2 or OutRun 2006: Coast 2 Coast, in place: nothing is
// unpacked, and the image is only opened for reading. XboxImage in setup/portable/Or2XboxImage.cs, for every system.
//   OutRun 2: default.xbe and two CRI volumes, media\data1.cvm and media\data2.cvm. A volume is an ISO 9660 image behind
//   a short header, with all its files in one folder. Read() takes the bare name.
//   Coast 2 Coast: plain folders. Only Stage\<code> is read; Read() takes "Stage/PALM/<name>".
// Names are looked up in any case. Two kinds of image are known: the file system alone (a repacked "xiso", offset 0), and
// a full copy of the disc, in which it starts at 0x18300000. Every place and size is checked against the file it lies in.
#pragma once
#include "bytes.h"
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace outrun::courses {

// The player chose something else than this wants; what() says so, in the player's language.
struct WrongSource : std::runtime_error {
  using std::runtime_error::runtime_error;
};

class DiscImage {
 public:
  enum class Game { kOutRun2, kCoast2Coast };
  // Throws WrongSource when this isn't an image of the disc wanted, DiskError when it can't be read.
  DiscImage(const std::filesystem::path& path, Game game);

  std::vector<std::string> Names() const;  // as the disc spells them
  bool Has(std::string_view name) const;
  bool Whole(std::string_view name) const;  // its bytes are all in the image
  Bytes Read(std::string_view name) const;  // a whole file; for several threads

 private:
  struct Place {
    int64_t offset = 0, size = 0;  // offset -1: not inside the image
    bool folder = false;
    std::string name;  // as the disc spells it
  };
  using Folder = std::map<std::string, Place>;  // by lower-case name
  Bytes ReadAt(int64_t offset, int64_t count) const;
  bool IsPacked() const;
  bool IsPlayStation() const;
  static Place At(const Place& inside, int64_t sector, int64_t size, bool folder);
  Folder ReadFolder(const Place& disc, int64_t sector, int64_t size) const;
  void ReadStages(const Place& disc, const Place& stages);
  void ReadVolume(const Place& volume);

  mutable std::ifstream file_;
  mutable std::mutex mutex_;
  int64_t size_ = 0;
  Folder files_;
};

}  // namespace outrun::courses
