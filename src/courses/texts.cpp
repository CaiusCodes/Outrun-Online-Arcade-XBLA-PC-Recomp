#include "texts.h"

#include <atomic>
#include <mutex>
#include <set>

namespace outrun::courses {
namespace {
struct Row {
  std::string_view english, german, spanish, french, italian;
};
constexpr Row kTexts[] = {
#include "texts_setup.inc"
#include "texts_own.inc"
};
std::atomic<uint32_t> g_language{1};
std::mutex g_mutex;
std::set<std::string, std::less<>>& Missing() {
  static std::set<std::string, std::less<>> missing;
  return missing;
}
}  // namespace

void SetLanguage(uint32_t id) { g_language = id; }

std::string SayIn(uint32_t language, std::string_view english) {
  for (const Row& row : kTexts) {
    if (row.english != english) continue;
    const std::string_view text = language == 3 ? row.german : language == 4 ? row.french : language == 5 ? row.spanish
                                  : language == 6 ? row.italian : row.english;
    return std::string(text.empty() ? row.english : text);
  }
  const std::lock_guard lock(g_mutex);
  Missing().emplace(english);
  return std::string(english);
}

std::string Say(std::string_view english, std::initializer_list<std::string> values) {
  const std::string pattern = SayIn(g_language, english);
  if (values.size() == 0) return pattern;
  // In one pass, so a file name with "{1}" in it stays as it is.
  std::string text;
  for (size_t i = 0; i < pattern.size(); ++i) {
    const size_t number = i + 2 < pattern.size() && pattern[i] == '{' && pattern[i + 2] == '}' ? size_t(pattern[i + 1] - '0') : values.size();
    if (number < values.size()) text += values.begin()[number], i += 2;
    else text += pattern[i];
  }
  return text;
}

std::vector<std::string_view> AllTexts() {
  std::vector<std::string_view> texts;
  for (const Row& row : kTexts) texts.push_back(row.english);
  return texts;
}
std::vector<std::string> MissingTexts() {
  const std::lock_guard lock(g_mutex);
  return {Missing().begin(), Missing().end()};
}

}  // namespace outrun::courses
