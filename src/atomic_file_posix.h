// OutRun - the settings files' staged write on Linux: a new staging file
// beside the target (O_EXCL), written and fsync'ed, then renamed over the
// target (or linked, when it must not replace an existing file). The Windows
// build keeps its CreateFileW / MoveFileExW code (pc_settings_store.cpp,
// multiplayer_settings.cpp).
#pragma once
#if !defined(_WIN32)
#include <fcntl.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <system_error>

namespace outrun::files {

inline void WriteStaged(const std::filesystem::path& path, const std::string& bytes, bool replace,
                        const char* action) {
  static std::atomic<unsigned> sequence{};
  std::filesystem::path staging;
  int fd = -1;
  for (unsigned attempt = 0; attempt < 32 && fd < 0; ++attempt) {
    staging = path;
    staging += ".tmp-" + std::to_string(getpid()) + "-" + std::to_string(sequence++);
    fd = ::open(staging.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (fd < 0 && errno != EEXIST) throw std::system_error(errno, std::generic_category(), action);
  }
  if (fd < 0) throw std::runtime_error(std::string(action) + ": cannot create a staging file");
  int error = 0;
  size_t done = 0;
  while (done < bytes.size()) {
    const ssize_t n = ::write(fd, bytes.data() + done, bytes.size() - done);
    if (n < 0) {
      if (errno == EINTR) continue;
      error = errno;
      break;
    }
    done += size_t(n);
  }
  if (!error && ::fsync(fd)) error = errno;
  if (::close(fd) && !error) error = errno;
  if (!error) {
    if (replace) {
      if (::rename(staging.c_str(), path.c_str())) error = errno;
    } else if (::link(staging.c_str(), path.c_str())) {
      error = errno;  // EEXIST when another first launch won
    }
  }
  if (!replace || error) ::unlink(staging.c_str());
  if (error) throw std::system_error(error, std::generic_category(), action);
}

}  // namespace outrun::files
#endif
