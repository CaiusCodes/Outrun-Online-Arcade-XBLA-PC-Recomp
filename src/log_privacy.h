#pragma once
// Logs without the player's user folder: players attach outrun_NNN.log to public bug reports, and paths such as
// "Game directory: C:\Users\<name>\..." named them. Every line the log file gets (the SDK's too) has the profile
// folder written as %USERPROFILE% (Windows) or ~ (Linux, macOS: $HOME). crash-*.txt is left as it is (its module
// names are file names only).
#include <cctype>
#include <string>
#include <string_view>

namespace outrun::log_privacy {
// `text` with each `profile` folder (case ignored on Windows, either slash) replaced by `as`, where it is a whole
// folder: followed by a slash, a quote, a space, the end or another character a path can't go on with.
inline std::string Redact(std::string_view text, std::string_view profile, std::string_view as, bool windows) {
  while (profile.size() > 1 && (profile.back() == '\\' || profile.back() == '/')) profile.remove_suffix(1);
  if (profile.size() < 3) return std::string(text);
  auto same = [&](char a, char b) {
    if (windows && (a == '\\' || a == '/') && (b == '\\' || b == '/')) return true;
    return windows ? std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)) : a == b;
  };
  std::string out;
  out.reserve(text.size());
  size_t i = 0;
  while (i < text.size()) {
    bool hit = i + profile.size() <= text.size();
    for (size_t j = 0; hit && j < profile.size(); ++j) hit = same(text[i + j], profile[j]);
    if (hit) {
      const size_t end = i + profile.size();
      const char next = end < text.size() ? text[end] : '\0';
      const bool whole = next == '\0' || next == '\\' || next == '/' || next == '"' || next == '\'' || next == ' ' ||
                         next == ')' || next == ']' || next == ',' || next == ';' || next == '\r' || next == '\n';
      if (whole) {
        out += as;
        i = end;
        continue;
      }
    }
    out += text[i++];
  }
  return out;
}

// Sets the log file's formatter to one that does this, and gives the file to a thread of its own (log_writer.h).
// ReXApp::OnPostInitLogging: before the first path is logged, and before other threads log.
void Install();
}  // namespace outrun::log_privacy
