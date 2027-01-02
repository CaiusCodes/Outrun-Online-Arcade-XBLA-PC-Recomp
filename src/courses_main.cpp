// The entry point on Linux and macOS: the course commands (src/courses/command.h), which work without a display, before the
// SDK's own main (windowed_app_main_sdl.cpp, built with main renamed; CMakeLists.txt). Not in the Windows build.
#include "courses/command.h"
#include "posix_platform.h"

int outrun_sdk_main(int argc, char* argv[]);

int main(int argc, char* argv[]) {
  const std::vector<std::string> args(argv + (argc > 0), argv + argc);
  if (const auto code = outrun::courses::RunCommand(args, outrun::posix::ExePath().parent_path())) return *code;
  return outrun_sdk_main(argc, argv);
}
