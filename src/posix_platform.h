// OutRun Online Arcade PC - the few process and timing calls that differ
// between Linux and macOS (the Windows build does not use this header).
#pragma once
#if !defined(_WIN32)
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#if defined(__APPLE__)
#include <crt_externs.h>
#include <mach-o/dyld.h>
#endif

namespace outrun::posix {

// The running executable's full path.
inline std::filesystem::path ExePath() {
#if defined(__APPLE__)
  char buffer[PATH_MAX] = {};
  uint32_t size = sizeof(buffer);
  if (_NSGetExecutablePath(buffer, &size) != 0) return {};
  char resolved[PATH_MAX] = {};
  if (!realpath(buffer, resolved)) return std::filesystem::path(buffer);
  return std::filesystem::path(resolved);
#else
  std::error_code ec;
  return std::filesystem::read_symlink("/proc/self/exe", ec);
#endif
}

// The process's arguments, argv[0] included.
inline std::vector<std::string> CommandLine() {
  std::vector<std::string> args;
#if defined(__APPLE__)
  const int argc = *_NSGetArgc();
  char** argv = *_NSGetArgv();
  for (int i = 0; i < argc; ++i) args.emplace_back(argv[i] ? argv[i] : "");
#else
  std::ifstream in("/proc/self/cmdline", std::ios::binary);
  std::string arg;
  while (std::getline(in, arg, char(0))) args.push_back(arg);
#endif
  return args;
}

// Sleeps for the relative time ts on the monotonic clock, resuming after signals.
inline void SleepMonotonic(timespec ts) {
#if defined(__APPLE__)
  while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
  }
#else
  while (clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, &ts) == EINTR) {
  }
#endif
}

// A spin-wait hint (PAUSE on x86-64, YIELD on ARM64).
inline void CpuRelax() {
#if defined(__x86_64__)
  __builtin_ia32_pause();
#elif defined(__aarch64__)
  __builtin_arm_yield();
#endif
}

}  // namespace outrun::posix
#endif
