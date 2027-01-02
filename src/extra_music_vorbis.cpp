// OGG Vorbis for the extra music (extra_music_decoder.h) with stb_vorbis (Sean Barrett, public domain or MIT):
// third_party/stb/stb_vorbis.c. CMakeLists.txt defines OUTRUN_HAS_STB_VORBIS when that file is there; without it this
// build has no OGG decoder and offers no extra music.
#include "extra_music_decoder.h"

#if defined(OUTRUN_HAS_STB_VORBIS)
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#define STB_VORBIS_HEADER_ONLY
#include "../third_party/stb/stb_vorbis.c"
#undef STB_VORBIS_HEADER_ONLY
#include "extra_music_ogg.h"
#include <climits>
#include <utility>

namespace outrun::extra_music {
namespace {
class StbVorbis final : public Decoder {
 public:
  StbVorbis(std::vector<uint8_t> file, int& error) : file_(std::move(file)) {
    vorbis_ = stb_vorbis_open_memory(file_.data(), int(file_.size()), &error, nullptr);
    if (vorbis_) length_ = stb_vorbis_stream_length_in_samples(vorbis_);
  }
  ~StbVorbis() override { if (vorbis_) stb_vorbis_close(vorbis_); }
  StbVorbis(const StbVorbis&) = delete;
  StbVorbis& operator=(const StbVorbis&) = delete;
  bool Open() const { return vorbis_ != nullptr; }
  int Rate() const override { return int(stb_vorbis_get_info(vorbis_).sample_rate); }
  int64_t Length() const override { return length_; }
  std::vector<std::string> Comments() const override {
    const auto list = stb_vorbis_get_comment(vorbis_);
    std::vector<std::string> comments;
    for (int i = 0; i < list.comment_list_length; ++i)
      if (list.comment_list[i]) comments.emplace_back(list.comment_list[i]);
    return comments;
  }
  size_t Read(int16_t* frames, size_t count) override {  // (two channels asked for: it mixes mono and surround to them)
    const int got = stb_vorbis_get_samples_short_interleaved(vorbis_, 2, frames, int(count * 2));
    return got > 0 ? size_t(got) : 0;
  }
  bool Seek(int64_t frame) override {
    return frame == 0 ? stb_vorbis_seek_start(vorbis_) != 0 : stb_vorbis_seek(vorbis_, unsigned(frame)) != 0;
  }

 private:
  std::vector<uint8_t> file_;
  stb_vorbis* vorbis_ = nullptr;
  int64_t length_ = 0;
};
}  // namespace

bool CanDecodeVorbis() { return true; }
std::unique_ptr<Decoder> OpenVorbis(std::vector<uint8_t> file, std::string& error) {
  if (file.empty() || file.size() > size_t(INT_MAX)) {
    error = "empty or too large";
    return nullptr;
  }
  if (auto problem = OggProblem(file)) {
    error = std::move(*problem);
    return nullptr;
  }
  int code = 0;
  auto decoder = std::make_unique<StbVorbis>(std::move(file), code);
  if (!decoder->Open()) {
    error = "not a readable OGG Vorbis file (code " + std::to_string(code) + ")";
    return nullptr;
  }
  if (decoder->Rate() < 8000 || decoder->Rate() > 192000 || decoder->Length() <= 0) {
    error = "unusable sample rate or length";
    return nullptr;
  }
  return decoder;
}
}  // namespace outrun::extra_music
// The code itself comes last: it defines short macros (L, C, R).
#include "../third_party/stb/stb_vorbis.c"

#else
namespace outrun::extra_music {
bool CanDecodeVorbis() { return false; }
std::unique_ptr<Decoder> OpenVorbis(std::vector<uint8_t>, std::string& error) {
  error = "this build has no OGG decoder";
  return nullptr;
}
}  // namespace outrun::extra_music
#endif
