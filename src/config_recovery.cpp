// outrun.toml that the SDK's TOML reader refused as a whole (config_recovery.h).
#include "config_recovery.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <toml++/toml.hpp>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <process.h>
#define OUTRUN_GETPID _getpid
#else
#include <unistd.h>
#define OUTRUN_GETPID getpid
#endif

namespace outrun::config_recovery {
namespace {
std::string Trim(const std::string& text) {
  const size_t start = text.find_first_not_of(" \t\r\n");
  if (start == std::string::npos) return {};
  return text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
}
}  // namespace

void Check(const std::filesystem::path& path) {
  std::error_code error;
  if (path.empty() || !std::filesystem::is_regular_file(path, error)) return;
  try {
    (void)toml::parse_file(path.string());
    return;  // read as a whole: the SDK loaded it as it is
  } catch (const toml::parse_error& failure) {
    REXLOG_ERROR("outrun.toml could not be read as a whole (line {}: {}): the game would start on its built-in "
                 "defaults; loading it line by line instead",
                 failure.source().begin.line, std::string(failure.description()));
  }
  std::ifstream file(path, std::ios::binary);
  std::vector<std::string> lines;
  for (std::string line; std::getline(file, line);) lines.push_back(line);
  // Each line on its own: a line TOML can't read is left out; of a repeated key the last line counts (a line added
  // at the end to change a setting), the earlier ones are left out. [table] headers are kept.
  std::vector<bool> keep(lines.size(), false);
  std::map<std::string, size_t> last;
  std::string table;
  std::vector<std::string> keys(lines.size());
  for (size_t i = 0; i < lines.size(); ++i) {
    const std::string bare = Trim(lines[i]);
    if (bare.empty() || bare[0] == '#') { keep[i] = true; continue; }
    try {
      (void)toml::parse(bare);
    } catch (const toml::parse_error& failure) {
      REXLOG_WARN("outrun.toml line {} ({}): {}; left out", i + 1, bare, std::string(failure.description()));
      continue;
    }
    keep[i] = true;
    if (bare[0] == '[') { table = bare; continue; }
    keys[i] = table + Trim(bare.substr(0, bare.find('=')));
    if (const auto seen = last.find(keys[i]); seen != last.end()) {
      REXLOG_WARN("outrun.toml line {} ({}): repeated by line {}, whose value is used", seen->second + 1,
                  Trim(lines[seen->second]), i + 1);
      keep[seen->second] = false;
    }
    last[keys[i]] = i;
  }
  const auto temp = std::filesystem::temp_directory_path(error) /
                    ("outrun-config-" + std::to_string(OUTRUN_GETPID()) + ".toml");
  if (error) return;
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    for (size_t i = 0; i < lines.size(); ++i)
      if (keep[i]) out << lines[i] << '\n';
  }
  try {
    (void)toml::parse_file(temp.string());
    rex::cvar::LoadConfig(temp);  // as the SDK loads outrun.toml (cvars not registered yet wait for their module)
    REXLOG_INFO("outrun.toml loaded line by line ({} of {} lines kept); fix or remove the lines named above",
                std::count(keep.begin(), keep.end(), true), lines.size());
  } catch (const toml::parse_error& failure) {
    REXLOG_ERROR("outrun.toml could not be loaded line by line either (line {}: {}); built-in defaults are used",
                 failure.source().begin.line, std::string(failure.description()));
  }
  std::filesystem::remove(temp, error);
}
}  // namespace outrun::config_recovery
