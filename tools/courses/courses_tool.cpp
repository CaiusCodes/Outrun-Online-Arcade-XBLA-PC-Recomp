// The extra courses' converter on its own, on any system (docs/LINUX-COURSES.md). Not part of a release.
//   courses_tool --convert outrun2|scud-daytona <copy> <new folder>   only converts, as Windows Setup's --convert-or2 and
//                                                                     --convert-or2-xbox do (tools/courses/compare.md)
//   courses_tool --resources <folder> --add-courses ...               the game program's commands, in that folder
//   courses_tool --unzip <file.sz> <out>, --zip <file> <out.sz>       one file
#include "courses/command.h"
#include "courses/convert.h"
#include "courses/files.h"
#include "courses/zlib.h"
#include <algorithm>
#include <cstdio>

using namespace outrun::courses;
int main(int argc, char** argv) {
  std::vector<std::string> args(argv + (argc > 0), argv + argc);
  try {
    if (args.size() == 4 && args[0] == "--convert" && (args[1] == "outrun2" || args[1] == "scud-daytona")) {
      const Part part = args[1] == "outrun2" ? Part::kOutRun2 : Part::kScudAndDaytona;
      const auto source = FromUtf8(args[2]), output = FromUtf8(args[3]);
      if (std::filesystem::exists(output)) return std::fprintf(stderr, "%s is there already\n", args[3].c_str()), 2;
      if (const std::string problem = CheckSource(part, source); !problem.empty()) return std::fprintf(stderr, "%s\n", problem.c_str()), 1;
      const Converted result = Convert(part, source, output, nullptr, std::atomic<bool>(false));
      for (const auto& error : result.errors) std::fprintf(stderr, "%s: %s\n", error.path.c_str(), error.message.c_str());
      if (result.errors.empty())
        for (const SetFiles* set : SetsOf(part))
          if (std::find(result.without.begin(), result.without.end(), set) == result.without.end()) WriteManifest(*set, output, result.written);
      if (!result.reverse_problem.empty()) std::printf("%s\n", result.reverse_problem.c_str());
      std::printf("%zu files, %zu errors\n", result.written.size(), result.errors.size());
      return result.errors.empty() ? 0 : 1;
    }
    if (args.size() == 3 && (args[0] == "--zip" || args[0] == "--unzip")) {
      const Bytes data = ReadFile(FromUtf8(args[1]));
      WriteFile(std::filesystem::absolute(FromUtf8(args[2])), args[0] == "--zip" ? Zip(data) : Unzip(data));
      return 0;
    }
    if (args.size() > 2 && args[0] == "--resources")
      if (const auto code = RunCommand({args.begin() + 2, args.end()}, std::filesystem::absolute(FromUtf8(args[1])))) return *code;
  } catch (const std::exception& error) {
    return std::fprintf(stderr, "%s\n", error.what()), 1;
  }
  std::fputs("courses_tool --convert outrun2|scud-daytona <copy> <new folder>\n"
             "courses_tool --resources <folder> --add-courses <copy> | --remove-courses outrun2|scud-daytona|all | --list-courses\n"
             "courses_tool --zip|--unzip <file> <out>\n", stderr);
  return 2;
}
