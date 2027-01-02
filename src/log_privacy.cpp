#include "log_privacy.h"
#include "log_writer.h"

#include <rex/logging.h>
#include <spdlog/pattern_formatter.h>
#include <spdlog/sinks/rotating_file_sink.h>

#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace outrun::log_privacy {
namespace {
#if defined(_WIN32)
constexpr bool kWindows = true;
constexpr const char* kVariable = "USERPROFILE";
constexpr const char* kAs = "%USERPROFILE%";
#else
constexpr bool kWindows = false;
constexpr const char* kVariable = "HOME";
constexpr const char* kAs = "~";
#endif

// One folder to hide and what is written in its place.
struct Folder { std::string path, as; bool windows; };

// The SDK's file pattern (rex/logging/types.h LogConfig::file_pattern), then the line without the folders.
class Formatter final : public spdlog::formatter {
 public:
  Formatter(std::string pattern, std::vector<Folder> folders)
      : pattern_(std::move(pattern)), folders_(std::move(folders)), inner_(pattern_) {}
  void format(const spdlog::details::log_msg& msg, spdlog::memory_buf_t& dest) override {
    spdlog::memory_buf_t line;
    inner_.format(msg, line);
    std::string clean(line.data(), line.size());
    for (const Folder& f : folders_) clean = Redact(clean, f.path, f.as, f.windows);
    dest.append(clean.data(), clean.data() + clean.size());
  }
  std::unique_ptr<spdlog::formatter> clone() const override { return std::make_unique<Formatter>(pattern_, folders_); }

 private:
  std::string pattern_;
  std::vector<Folder> folders_;
  spdlog::pattern_formatter inner_;
};
}  // namespace

void Install() {
  std::vector<Folder> folders;
  if (const char* profile = std::getenv(kVariable); profile && std::string_view(profile).size() >= 3)
    folders.push_back({profile, kAs, kWindows});
#if defined(_WIN32)
  // Under Wine/Proton (the Steam Deck) paths come as Z:\home\<name>\...: the Linux home folder, if Wine passed it.
  if (const char* home = std::getenv("HOME"); home && home[0] == '/' && std::string_view(home).size() >= 3) {
    std::string z = std::string("Z:") + home;
    for (char& c : z)
      if (c == '/') c = '\\';
    folders.push_back({z, "~", true});
  }
#endif
  // Every category of the SDK's, made now: a logger made later would write to the file by itself (log_writer.h).
  for (const rex::LogCategoryId id : {rex::log::core(), rex::log::cpu(), rex::log::apu(), rex::log::gpu(),
                                      rex::log::krnl(), rex::log::sys(), rex::log::fs()})
    (void)id;
  const std::string pattern = rex::LogConfig{}.file_pattern;
  spdlog::sink_ptr file, writer;  // (the file sink is shared by every category's logger)
  int loggers = 0;
  for (const rex::LogCategoryEntry& category : rex::GetAllCategories()) {
    if (!category.logger) continue;
    for (spdlog::sink_ptr& sink : category.logger->sinks()) {
      if (!file && std::dynamic_pointer_cast<spdlog::sinks::rotating_file_sink_mt>(sink)) {
        file = sink;
        if (!folders.empty()) file->set_formatter(std::make_unique<Formatter>(pattern, folders));
        writer = std::make_shared<outrun::log_writer::Writer>(file);
      }
      if (file && sink == file) {
        sink = writer;
        ++loggers;
      }
    }
  }
  if (!file) {
    REXLOG_INFO("Log: no log file found");
    return;
  }
  REXLOG_INFO("Log: {}written by its own thread ({} categories)",
              folders.empty() ? std::string() : std::string("the user folder is written as ") + kAs + "; ", loggers);
}
}  // namespace outrun::log_privacy
