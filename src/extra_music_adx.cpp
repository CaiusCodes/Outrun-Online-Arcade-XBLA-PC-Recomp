// CRI ADX for the extra music (extra_music_decoder.h): the songs on the original Xbox disc of OutRun 2. Written from the
// public description of the format; no one else's code.
//   Header, big-endian: 0x8000, u16 where the sound starts less 4, u8 encoding (3: one scale a block), u8 bytes a block,
//   u8 bits a sample, u8 channels, u32 sample rate, u32 samples, u16 cutoff (Hz), u8 version, u8 flags (8, 9: encrypted).
//   A loop is { u32 on, u32 first sample, u32 its byte, u32 the sample behind the last, u32 its byte }, at 0x18 in version 3
//   and at 0x24 in version 4, when the header is long enough. "(c)CRI" is right before the sound.
//   The sound: one block a channel in turn, 18 bytes for 32 samples: u16 scale, then 32 signed 4-bit numbers, high one
//   first. Sample = number * (scale + 1) + what the two samples before it predict; the two factors follow from the cutoff
//   and the sample rate, in 1/4096. A scale with the highest bit set is the end.
#include "extra_music_decoder.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>

namespace outrun::extra_music {
namespace {
constexpr int kBlock = 18, kBlockFrames = 32;
constexpr size_t kMark = 1024;  // blocks: how often the state is kept for a jump back (0.7 s of music)

class Adx final : public Decoder {
 public:
  Adx(std::vector<uint8_t> file, int louder) : file_(std::move(file)), louder_(louder) {}
  // What is wrong with the file, or nullptr.
  const char* Open() {
    if (file_.size() < 32 || Number(0, 2) != 0x8000) return "not an ADX file";
    start_ = Number(2, 2) + 4;
    if (start_ < 26 || start_ > file_.size() || std::memcmp(&file_[start_ - 6], "(c)CRI", 6) != 0) return "a damaged header";
    const int encoding = file_[4], version = file_[18];
    channels_ = file_[7];
    rate_ = int(std::min<uint32_t>(Number(8, 4), 1000000));
    length_ = Number(12, 4);
    const int cutoff = int(Number(16, 2));
    if (encoding != 3 || (version != 3 && version != 4)) return "another kind of ADX file";
    if (file_[19]) return "an encrypted file";
    if (file_[5] != kBlock || file_[6] != 4 || channels_ < 1 || channels_ > 2 || rate_ < 8000 || rate_ > 48000 ||
        cutoff * 2 >= rate_)
      return "an unusable format";
    if (!length_) return "no music in it";
    blocks_ = size_t((length_ + kBlockFrames - 1) / kBlockFrames);
    if (blocks_ * size_t(kBlock * channels_) > file_.size() - start_) return "cut short";

    const size_t loop = version == 3 ? 0x18 : 0x24;
    if (loop + 20 <= start_ - 6 && Number(loop, 4))
      comments_ = {"LOOPSTART=" + std::to_string(Number(loop + 4, 4)), "LOOPEND=" + std::to_string(Number(loop + 12, 4))};
    const double root = std::sqrt(2.0), a = root - std::cos(2 * 3.14159265358979323846 * cutoff / rate_), b = root - 1;
    const double c = (a - std::sqrt((a + b) * (a - b))) / b;
    first_ = int(std::lround(c * 2 * 4096));
    second_ = int(std::lround(-c * c * 4096));
    return nullptr;
  }
  int Rate() const override { return rate_; }
  int64_t Length() const override { return length_; }
  std::vector<std::string> Comments() const override { return comments_; }
  size_t Read(int16_t* frames, size_t count) override {
    size_t done = 0;
    while (done < count && at_ < length_) {
      const size_t in_block = size_t(at_ % kBlockFrames);
      if (size_t(at_ / kBlockFrames) == next_ && !Next()) break;
      const size_t some = std::min({count - done, kBlockFrames - in_block, size_t(length_ - at_)});
      for (size_t i = 0; i < some * 2; ++i)
        frames[done * 2 + i] = int16_t(std::clamp(made_[in_block * 2 + i] * louder_, -32768, 32767));
      done += some;
      at_ += int64_t(some);
    }
    return done;
  }
  // A block needs the two samples before it, so this starts at the last place they are known for.
  bool Seek(int64_t frame) override {
    if (frame < 0 || frame > length_) return false;
    const size_t block = size_t(frame / kBlockFrames), mark = std::min(block / kMark, marks_.size());
    before_ = mark ? marks_[mark - 1] : Before{};
    next_ = mark * kMark;
    while (next_ < block || (next_ == block && frame % kBlockFrames))
      if (!Next()) return false;
    at_ = frame;
    return true;
  }

 private:
  using Before = std::array<std::array<int, 2>, 2>;  // per channel: the last sample and the one before it
  uint32_t Number(size_t at, int bytes) const {
    uint32_t value = 0;
    for (int i = 0; i < bytes; ++i) value = value << 8 | file_[at + size_t(i)];
    return value;
  }
  // Decodes block `next_` into made_; false at the end.
  bool Next() {
    if (next_ >= blocks_) return false;
    for (int c = 0; c < channels_; ++c) {
      const uint8_t* block = &file_[start_ + (next_ * size_t(channels_) + size_t(c)) * kBlock];
      if (block[0] & 0x80) return false;
      const int scale = ((block[0] & 0x1F) << 8 | block[1]) + 1;
      auto& [last, older] = before_[size_t(c)];
      for (int i = 0; i < kBlockFrames; ++i) {
        const int bits = i % 2 ? block[2 + i / 2] & 15 : block[2 + i / 2] >> 4;
        const int sample = std::clamp(((bits ^ 8) - 8) * scale + ((first_ * last + second_ * older) >> 12), -32768, 32767);
        older = last;
        last = sample;
        made_[size_t(i * 2 + c)] = sample;
        if (channels_ == 1) made_[size_t(i * 2 + 1)] = sample;
      }
    }
    if (++next_ % kMark == 0 && marks_.size() < next_ / kMark) marks_.push_back(before_);
    return true;
  }

  std::vector<uint8_t> file_;
  std::vector<std::string> comments_;
  size_t start_ = 0, blocks_ = 0;    // the first block's byte; blocks a channel
  int channels_ = 0, rate_ = 0, first_ = 0, second_ = 0;
  const int louder_;
  int64_t length_ = 0, at_ = 0;      // frames; the next one to give
  size_t next_ = 0;                  // the next block to decode
  std::array<int, kBlockFrames * 2> made_{};  // the block before it
  Before before_{};
  std::vector<Before> marks_;        // after kMark blocks, 2 * kMark, ...
};
}  // namespace

std::unique_ptr<Decoder> OpenAdx(std::vector<uint8_t> file, std::string& error, int louder) {
  auto decoder = std::make_unique<Adx>(std::move(file), louder);
  if (const char* problem = decoder->Open()) {
    error = problem;
    return nullptr;
  }
  return decoder;
}
}  // namespace outrun::extra_music
