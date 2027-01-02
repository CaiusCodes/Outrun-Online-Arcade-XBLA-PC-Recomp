#include "course_sets.h"
#include "files.h"
#include "sha256.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <set>

namespace outrun::courses {

char Lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }
std::string Lower(std::string_view text) {
  std::string result(text);
  for (char& c : result) c = Lower(c);
  return result;
}
bool SameText(std::string_view a, std::string_view b) {
  return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) { return Lower(x) == Lower(y); });
}
bool IsStageFile(std::string_view name) {
  if (name.size() < 4 || !SameText(name.substr(name.size() - 3), ".sz")) return false;
  name.remove_suffix(3);
  return std::all_of(name.begin(), name.end(), [](char c) { return (Lower(c) >= 'a' && Lower(c) <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

std::vector<std::string> SetFiles::Parts() const {
  std::vector<std::string> parts;
  for (const auto code : codes) parts.push_back("Stage/" + std::string(code));
  if (!script.empty()) parts.emplace_back(script);
  parts.emplace_back(manifest);
  return parts;
}
bool SetFiles::Owns(std::string_view path) const {
  if (!script.empty() && path == script) return true;
  if (!path.starts_with("Stage/")) return false;
  path.remove_prefix(6);
  const size_t slash = path.find('/');
  return slash != path.npos && std::find(codes.begin(), codes.end(), path.substr(0, slash)) != codes.end() && IsStageFile(path.substr(slash + 1));
}

void WriteManifest(const SetFiles& set, const std::filesystem::path& extra, std::vector<std::string> files) {
  std::sort(files.begin(), files.end());
  std::string text = std::string(set.header) + "\n";
  for (const auto& file : files) {
    if (!set.Owns(file)) continue;
    const Bytes data = ReadFile(extra / FromUtf8(file));
    text += file + "\t" + std::to_string(data.size()) + "\t" + Sha256(data) + "\n";
  }
  WriteFile(extra / FromUtf8(set.manifest), Bytes(text.begin(), text.end()));
}

int CheckInstalled(const SetFiles& set, const std::filesystem::path& extra) {
  std::ifstream manifest(extra / FromUtf8(set.manifest), std::ios::binary);
  std::string line;
  const auto next = [&] {
    if (!std::getline(manifest, line)) return false;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return true;
  };
  if (!next() || line != set.header) return -1;
  int count = 0;
  bool script = set.script.empty();
  std::set<std::string> stages;
  while (next()) {
    if (line.empty()) continue;
    const size_t tab = line.find('\t'), tab2 = tab == line.npos ? tab : line.find('\t', tab + 1);
    uint64_t bytes = 0;
    if (tab2 == line.npos || std::from_chars(line.data() + tab + 1, line.data() + tab2, bytes).ptr != line.data() + tab2) return -1;
    const std::string file = line.substr(0, tab);
    std::error_code error;
    if (!set.Owns(file) || std::filesystem::file_size(extra / FromUtf8(file), error) != bytes || error) return -1;
    if (file == set.script) script = true;
    else stages.insert(file.substr(6, file.find('/', 6) - 6));
    ++count;
  }
  return stages.size() == set.codes.size() && script ? count : -1;
}

}  // namespace outrun::courses
