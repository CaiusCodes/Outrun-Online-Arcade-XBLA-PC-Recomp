// log_writer.h: a drive that holds writes back must not hold the threads that log.
#include "log_writer.h"

#include <spdlog/logger.h>
#include <spdlog/sinks/base_sink.h>

#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace {
using Clock = std::chrono::steady_clock;
int failed = 0;
void check(bool ok, const char* what) {
  std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
  failed += !ok;
}
double Ms(Clock::time_point from) { return std::chrono::duration<double, std::milli>(Clock::now() - from).count(); }

// A file on a drive that can be held: while `held`, a write waits.
class Drive final : public spdlog::sinks::base_sink<std::mutex> {
 public:
  std::atomic<bool> held{false}, full{false};
  std::vector<std::string> Lines() {
    std::lock_guard lock(mutex_);
    return lines_;
  }
  std::atomic<int> flushes{0};

 protected:
  void sink_it_(const spdlog::details::log_msg& msg) override {
    while (held) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if (full) throw std::runtime_error("drive full");
    lines_.emplace_back(msg.payload.data(), msg.payload.size());
  }
  void flush_() override { ++flushes; }
  std::vector<std::string> lines_;
};

struct Log {
  std::shared_ptr<Drive> drive = std::make_shared<Drive>();
  std::shared_ptr<outrun::log_writer::Writer> writer;
  std::shared_ptr<spdlog::logger> logger;
  explicit Log(int wait = 2000, size_t max = 20000) {
    writer = std::make_shared<outrun::log_writer::Writer>(drive, wait, max);
    logger = std::make_shared<spdlog::logger>("test", writer);
    logger->set_level(spdlog::level::trace);
    logger->flush_on(spdlog::level::info);
  }
};
}  // namespace

int main() {
  {
    Log log;
    for (int i = 0; i < 500; ++i) log.logger->info("line {}", i);
    log.logger->debug("a line the logger doesn't flush");
    log.logger->flush();  // (this thread's last line was below info: this flush waits)
    const auto lines = log.drive->Lines();
    bool order = lines.size() == 501;
    for (int i = 0; i < 500 && order; ++i) order = lines[i] == "line " + std::to_string(i);
    check(order, "every line, in order, after a flush");
    check(log.drive->flushes > 0, "the file is flushed");
  }
  {
    Log log;
    log.logger->info("before");
    log.logger->flush();
    log.drive->held = true;
    double longest = 0;
    for (int i = 0; i < 200; ++i) {
      const auto t = Clock::now();
      log.logger->info("held {}", i);
      longest = std::max(longest, Ms(t));
    }
    std::printf("longest log call while the drive is held: %.2f ms\n", longest);
    check(longest < 100, "logging goes on while the drive is held");
    log.drive->held = false;
    log.logger->flush();
    check(log.drive->Lines().size() == 201, "what was logged meanwhile is written afterwards");
  }
  {
    Log log(200);
    log.drive->held = true;
    log.logger->info("held");
    auto t = Clock::now();
    log.logger->flush();
    const double first = Ms(t);
    t = Clock::now();
    for (int i = 0; i < 20; ++i) log.logger->flush();  // (rex::FlushLogging flushes each category's logger)
    const double rest = Ms(t);
    std::printf("flush on a held drive: %.0f ms, 20 more: %.0f ms\n", first, rest);
    check(first >= 190 && first < 1500, "a flush waits, but not for ever");
    check(rest < 150, "the next ones don't wait again");
    log.drive->held = false;
    while (log.drive->Lines().empty()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    log.logger->debug("after");
    log.logger->flush();
    check(log.drive->Lines().size() == 2, "a flush waits again once the drive works");
  }
  {
    Log log(2000, 100);
    log.drive->held = true;
    for (int i = 0; i < 1000; ++i) log.logger->info("many {}", i);
    log.drive->held = false;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    log.logger->flush();
    const auto lines = log.drive->Lines();
    bool told = false;
    for (const auto& line : lines) told |= line.find("lines left out here") != std::string::npos;
    check(lines.size() < 1000 && told, "too many waiting lines: left out, and the log says so");
  }
  {
    Log log;
    log.drive->full = true;
    log.logger->info("no room");
    log.logger->flush();
    log.drive->full = false;
    log.logger->info("room again");
    log.logger->flush();
    check(log.drive->Lines().size() == 1, "a full drive loses its lines and nothing else");
  }
  {
    Log log;
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t)
      threads.emplace_back([&] {
        for (int i = 0; i < 500; ++i) log.logger->info("x");
      });
    for (auto& t : threads) t.join();
    log.logger->flush();
    check(log.drive->Lines().size() == 4000, "eight threads at once");
  }
  {
    auto drive = std::make_shared<Drive>();
    {
      spdlog::logger logger("gone", std::make_shared<outrun::log_writer::Writer>(drive));
      for (int i = 0; i < 50; ++i) logger.info("x");
    }
    check(drive->Lines().size() == 50, "a logger that goes away writes what it has");
  }
  if (!failed) std::printf("PASS: log writer\n");
  return failed ? 1 : 0;
}
