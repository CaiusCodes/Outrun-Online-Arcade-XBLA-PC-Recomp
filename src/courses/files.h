// Reading and writing whole files, and folders whose names may be spelled in any case (Linux tells "Stage" and "stage"
// apart, the player's copies come from systems that don't). No SDK, no Windows-only calls.
#pragma once
#include "bytes.h"
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace outrun::courses {

std::string Utf8(const std::filesystem::path& path);
std::filesystem::path FromUtf8(std::string_view text);

// Whole files; DiskError (writing: WriteError), with the system's reason, when that isn't possible. A written file is on the disk when WriteFile
// returns (its folder is made when it isn't there).
Bytes ReadFile(const std::filesystem::path& path);
void WriteFile(const std::filesystem::path& path, const Bytes& data);
// Makes earlier renames in `folder` last through a power cut, where the system can do that.
void SyncFolder(const std::filesystem::path& folder);

// `folder`'s entry `name`, spelled in any case ("Stage", "STAGE"), or an empty path.
std::filesystem::path Child(const std::filesystem::path& folder, std::string_view name);

// A lock held while a folder is changed, so that two programs never do it at once. It goes with the process, also when that
// is killed. (Windows has its own, in Setup; there this one is always given.)
class FolderLock {
 public:
  enum class Kind { kShared, kAlone };
  FolderLock() = default;
  FolderLock(const FolderLock&) = delete;
  FolderLock& operator=(const FolderLock&) = delete;
  ~FolderLock() { Release(); }
  // Without waiting. True when it is held; `file` is made when it isn't there.
  bool Take(const std::filesystem::path& file, Kind kind);
  void Release();

 private:
  int file_ = -1;
};

}  // namespace outrun::courses
