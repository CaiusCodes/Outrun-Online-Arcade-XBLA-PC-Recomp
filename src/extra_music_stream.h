#pragma once
// Extra music: one playing track. A thread of its own opens and decodes the file, a few seconds ahead of the game; the
// game's thread only takes finished frames.
#include "extra_music_core.h"
#include "extra_music_decoder.h"
#include <functional>
#include <memory>
#include <string>

namespace outrun::extra_music {
class Stream {
 public:
  // Opens the decoder, on the stream's thread; nothing and a reason when it can't.
  using Open = std::function<std::unique_ptr<Decoder>(std::string& error)>;
  // Plays the file's loop until it is destroyed; `only_seconds` > 0: just the file's first seconds, over and over (a
  // preview from a whole track).
  explicit Stream(Open open, int64_t only_seconds = 0);
  // Never waits: the thread sees it within a few hundredths of a second and ends by itself.
  ~Stream();
  Stream(const Stream&) = delete;
  Stream& operator=(const Stream&) = delete;

  size_t Ready() const;                         // frames there now
  size_t Read(int16_t* frames, size_t count);   // stereo at kRate; how many it got
  bool Wrapped() const;                         // the end was reached at least once
  // The file couldn't be opened or gives no more frames; what Ready says is all there will be.
  bool Failed() const;
  std::string Error() const;                    // the reason, once Failed

  static constexpr size_t kAhead = 131072;      // frames: 3 s
 private:
  struct State;
  static void Run(std::shared_ptr<State> state, Open open, int64_t only_seconds);
  std::shared_ptr<State> state_;
};
}  // namespace outrun::extra_music
