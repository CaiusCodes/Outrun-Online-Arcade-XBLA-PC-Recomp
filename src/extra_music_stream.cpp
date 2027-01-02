#include "extra_music_stream.h"
#include <chrono>
#include <exception>
#include <system_error>
#include <thread>
#include <utility>

namespace outrun::extra_music {
// Shared by the game's side and the thread, so neither has to wait for the other to end.
struct Stream::State {
  Ring ring{kAhead};
  std::atomic<bool> stop{false}, wrapped{false}, failed{false};
  std::string error;  // written before `failed`
  void Fail(std::string why) {
    error = std::move(why);
    failed.store(true, std::memory_order_release);
  }
};

Stream::Stream(Open open, int64_t only_seconds) : state_(std::make_shared<State>()) {
  try {
    std::thread(Run, state_, std::move(open), only_seconds).detach();
  } catch (const std::system_error&) {
    state_->Fail("no thread");
  }
}
Stream::~Stream() { state_->stop.store(true, std::memory_order_release); }
size_t Stream::Ready() const { return state_->ring.Used(); }
size_t Stream::Read(int16_t* frames, size_t count) { return state_->ring.Read(frames, count); }
bool Stream::Wrapped() const { return state_->wrapped.load(std::memory_order_acquire); }
bool Stream::Failed() const { return state_->failed.load(std::memory_order_acquire); }
std::string Stream::Error() const { return Failed() ? state_->error : std::string(); }

void Stream::Run(std::shared_ptr<State> state, Open open, int64_t only_seconds) try {
  std::string error;
  const auto decoder = open(error);
  if (!decoder) return state->Fail(std::move(error));
  const int64_t length = decoder->Length();
  Loop loop = LoopOf(decoder->Comments(), length);
  if (only_seconds > 0) loop = {0, std::min(length, only_seconds * decoder->Rate())};
  Resampler resampler(decoder->Rate());
  constexpr size_t kBlock = 4096;
  const size_t most = resampler.MostFrom(kBlock);
  std::vector<int16_t> in(kBlock * 2), out;
  out.reserve(most * 2);
  int64_t at = 0;
  bool any = false;  // frames since the last jump back: a file that gives none would spin here
  while (!state->stop.load(std::memory_order_acquire)) {
    if (state->ring.Free() < most) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      continue;
    }
    const size_t wanted = size_t(std::min<int64_t>(kBlock, loop.end - at));
    const size_t got = wanted ? std::min(decoder->Read(in.data(), wanted), wanted) : 0;
    if (got) {
      out.clear();
      resampler.Add(in.data(), got, out);
      state->ring.Write(out.data(), out.size() / 2);
      at += int64_t(got);
      any = true;
    }
    if (got && at < loop.end) continue;
    // The end (or the file ended early: it loops from there).
    if (!any) return state->Fail("no sound in the file");
    if (!decoder->Seek(loop.start)) return state->Fail("the file can't be rewound");
    at = loop.start;
    any = false;
    state->wrapped.store(true, std::memory_order_release);
  }
} catch (const std::exception& e) {
  state->Fail(e.what());
}
}  // namespace outrun::extra_music
