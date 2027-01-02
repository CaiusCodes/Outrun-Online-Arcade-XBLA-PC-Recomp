#pragma once
// The log file written by a thread of its own. The SDK's logger writes and flushes every line on the thread that logs
// it, the game's main thread included. While another program fills the drive's write queue (a large copy), Windows
// holds every write back: races stood still for up to 16 s in one log line (2 Jan 2027, docs/PLAYER_LOG.md).
//
// Writer stands in for the file sink: log() only puts the line in a queue, the thread hands it to the real sink and
// flushes after each batch. The logger flushes after every line from info up: that one doesn't wait. A flush asked for
// by itself (rex::FlushLogging, before the game ends or after a crash) does, at most kFlushWaitMs.
#include <spdlog/common.h>
#include <spdlog/details/log_msg_buffer.h>
#include <spdlog/sinks/sink.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace outrun::log_writer {
inline constexpr size_t kMaxLines = 20000;  // waiting lines; what comes after them is counted, not kept
inline constexpr int kFlushWaitMs = 2000;

class Writer final : public spdlog::sinks::sink {
 public:
  explicit Writer(std::shared_ptr<spdlog::sinks::sink> file, int flush_wait_ms = kFlushWaitMs, size_t max_lines = kMaxLines)
      : shared_(std::make_shared<Shared>()), wait_ms_(flush_wait_ms), max_(max_lines) {
    shared_->file = std::move(file);
    std::thread([s = shared_] { Run(*s); }).detach();  // (the game ends with _Exit: nothing to join)
  }
  ~Writer() override {
    Drain();
    {
      std::lock_guard lock(shared_->mutex);
      shared_->stop = true;
    }
    shared_->wake.notify_one();
  }

  void log(const spdlog::details::log_msg& msg) override {
    {
      std::lock_guard lock(shared_->mutex);
      if (shared_->lines.size() >= max_) {
        ++shared_->lost;
      } else {
        shared_->lines.emplace_back(msg);
        shared_->queued.fetch_add(1, std::memory_order_release);
      }
    }
    shared_->wake.notify_one();
    JustLogged() = msg.level >= spdlog::level::info;  // (rex::LogConfig::flush_level: the logger's own flush comes next)
  }
  void flush() override {
    if (std::exchange(JustLogged(), false)) return;
    Drain();
  }
  void set_pattern(const std::string& pattern) override { shared_->file->set_pattern(pattern); }
  void set_formatter(std::unique_ptr<spdlog::formatter> formatter) override {
    shared_->file->set_formatter(std::move(formatter));
  }

 private:
  struct Shared {
    std::shared_ptr<spdlog::sinks::sink> file;
    std::mutex mutex;
    std::condition_variable wake;
    std::vector<spdlog::details::log_msg_buffer> lines;  // under mutex, as are the next two
    size_t lost = 0;
    bool stop = false;
    std::atomic<uint64_t> queued{0}, written{0};
    std::atomic<bool> stuck{false};  // a flush gave up; until the thread gets on, others don't wait again
  };

  static bool& JustLogged() {
    thread_local bool just = false;
    return just;
  }

  // Until every line queued so far is in the file. No lock: it also runs in a crashed game.
  void Drain() {
    const uint64_t want = shared_->queued.load(std::memory_order_acquire);
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(wait_ms_);
    while (shared_->written.load(std::memory_order_acquire) < want && !shared_->stuck.load()) {
      if (std::chrono::steady_clock::now() >= end) {
        shared_->stuck = true;
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }

  static void Run(Shared& s) {
#if defined(_WIN32)
    SetThreadDescription(GetCurrentThread(), L"Log writer");
#endif
    std::vector<spdlog::details::log_msg_buffer> batch;
    for (;;) {
      size_t lost = 0;
      {
        std::unique_lock lock(s.mutex);
        s.wake.wait(lock, [&] { return s.stop || !s.lines.empty(); });
        if (s.lines.empty()) return;
        batch.swap(s.lines);
        lost = std::exchange(s.lost, 0);
      }
      try {
        for (const auto& line : batch) s.file->log(line);
        if (lost) {
          const std::string text = "Log: " + std::to_string(lost) + " lines left out here (the drive didn't keep up)";
          s.file->log(spdlog::details::log_msg("core", spdlog::level::warn, text));
        }
        s.file->flush();
      } catch (...) {  // a full drive: those lines are gone, the game goes on (as with the logger's own writes)
      }
      s.written.fetch_add(batch.size(), std::memory_order_release);
      s.stuck = false;
      batch.clear();
    }
  }

  std::shared_ptr<Shared> shared_;
  const int wait_ms_;
  const size_t max_;
};
}  // namespace outrun::log_writer
