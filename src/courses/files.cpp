#include "files.h"
#include "course_sets.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <system_error>
#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace outrun::courses {
namespace {
template <class Error>
[[noreturn]] void Fail(const std::filesystem::path& path, int error) {
  throw Error(Utf8(path.filename()) + ": " + (error ? std::generic_category().message(error) : std::string("unknown error")));
}
}  // namespace

std::string Utf8(const std::filesystem::path& path) {
  const auto text = path.u8string();
  return {reinterpret_cast<const char*>(text.data()), text.size()};
}
std::filesystem::path FromUtf8(std::string_view text) { return std::filesystem::path(std::u8string(text.begin(), text.end())); }

Bytes ReadFile(const std::filesystem::path& path) {
  errno = 0;
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in) Fail<DiskError>(path, errno);
  const auto size = std::streamoff(in.tellg());
  if (size < 0 || size > std::streamoff(256) << 20) throw Damaged("the file is too large");
  Bytes data(static_cast<size_t>(size));
  in.seekg(0);
  if (size && !in.read(reinterpret_cast<char*>(data.data()), size)) Fail<DiskError>(path, errno);
  return data;
}

void WriteFile(const std::filesystem::path& path, const Bytes& data) {
  std::error_code made;
  std::filesystem::create_directories(path.parent_path(), made);
  if (made) throw WriteError(Utf8(path.parent_path()) + ": " + made.message());
#if defined(_WIN32)
  errno = 0;
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
  out.close();
  if (!out) Fail<WriteError>(path, errno);
#else
  const int file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (file < 0) Fail<WriteError>(path, errno);
  int error = 0;
  for (size_t done = 0; !error && done < data.size();) {
    const ssize_t n = ::write(file, data.data() + done, data.size() - done);
    if (n >= 0) done += size_t(n);
    else if (errno != EINTR) error = errno;
  }
  if (!error && ::fsync(file) && errno != EINVAL) error = errno;
  if (::close(file) && !error) error = errno;
  if (error) Fail<WriteError>(path, error);
#endif
}

void SyncFolder(const std::filesystem::path& folder) {
#if !defined(_WIN32)
  if (const int file = ::open(folder.c_str(), O_RDONLY | O_CLOEXEC); file >= 0) ::fsync(file), ::close(file);
#else
  (void)folder;
#endif
}

std::filesystem::path Child(const std::filesystem::path& folder, std::string_view name) {
  std::error_code error;
  if (auto same = folder / FromUtf8(name); std::filesystem::exists(same, error)) return same;
  for (std::filesystem::directory_iterator i(folder, error), end; !error && i != end; i.increment(error))
    if (SameText(Utf8(i->path().filename()), name)) return i->path();
  return {};
}

bool FolderLock::Take(const std::filesystem::path& file, Kind kind) {
#if !defined(_WIN32)
  if (file_ < 0) file_ = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
  if (file_ < 0) return errno == EROFS || errno == EACCES;  // (nobody can change this folder: the writing says so)
  if (::flock(file_, (kind == Kind::kAlone ? LOCK_EX : LOCK_SH) | LOCK_NB) == 0) return true;
  if (errno != EWOULDBLOCK) return true;  // (a file system without locks)
  Release();
  return false;
#else
  (void)file, (void)kind;
  return true;
#endif
}
void FolderLock::Release() {
#if !defined(_WIN32)
  if (file_ >= 0) ::close(file_);
#endif
  file_ = -1;
}

}  // namespace outrun::courses
