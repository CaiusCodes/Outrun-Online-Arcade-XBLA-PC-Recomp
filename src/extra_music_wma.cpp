// Windows Media Audio for the extra music (extra_music_decoder.h), with the decoder Windows itself has: "WMAudio Decoder
// DMO" in wmadmod.dll. It is asked for through COM, so the game needs no new file and starts without it too; then, and on
// other systems, there is no music from a disc image. (OUTRUN_NO_WMA: a test build without it.)
#include "extra_music_decoder.h"

#if defined(_WIN32) && !defined(OUTRUN_NO_WMA)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "extra_music_asf.h"
#include <algorithm>
#include <cstring>
#include <utility>
#include <windows.h>
#include <mediaobj.h>
#include <mmreg.h>
#include <wmcodecdsp.h>
#include <wrl/client.h>

namespace outrun::extra_music {
namespace {
using Microsoft::WRL::ComPtr;

// COM on this thread, for as long as it is needed. (A thread that has it in the other mode keeps that: both will do.)
struct Com {
  const HRESULT started = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  Com() = default;
  ~Com() { if (SUCCEEDED(started)) CoUninitialize(); }
  Com(const Com&) = delete;
  Com& operator=(const Com&) = delete;
};

DMO_MEDIA_TYPE MediaType(WAVEFORMATEX* wave, size_t size) {
  // (A kind of sound is the format's number at the front of the id for any sound.)
  constexpr GUID kAudio = {0x73647561, 0, 0x10, {0x80, 0, 0, 0xAA, 0, 0x38, 0x9B, 0x71}};
  constexpr GUID kWaveFormat = {0x05589F81, 0xC356, 0x11CE, {0xBF, 0x01, 0, 0xAA, 0, 0x55, 0x59, 0x5A}};
  DMO_MEDIA_TYPE type{};
  type.majortype = type.subtype = kAudio;
  type.subtype.Data1 = wave->wFormatTag;
  type.bFixedSizeSamples = TRUE;
  type.lSampleSize = wave->nBlockAlign;
  type.formattype = kWaveFormat;
  type.cbFormat = ULONG(size);
  type.pbFormat = reinterpret_cast<BYTE*>(wave);
  return type;
}
// Windows' decoder, ready for blocks of this format, or nothing.
ComPtr<IMediaObject> Create(const AsfAudio& audio) {
  ComPtr<IMediaObject> decoder;
  if (FAILED(CoCreateInstance(__uuidof(CWMADecMediaObject), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&decoder))))
    return nullptr;
  std::vector<uint8_t> format(sizeof(WAVEFORMATEX) + audio.extra.size());
  const WAVEFORMATEX in{WAVE_FORMAT_WMAUDIO2, WORD(audio.channels), DWORD(audio.rate), DWORD(audio.bits_a_second / 8),
                        WORD(audio.block), 16, WORD(audio.extra.size())};
  std::memcpy(format.data(), &in, sizeof(in));
  std::copy(audio.extra.begin(), audio.extra.end(), format.begin() + sizeof(in));
  const WORD frame = WORD(audio.channels * 2);
  WAVEFORMATEX out{WAVE_FORMAT_PCM, in.nChannels, in.nSamplesPerSec, in.nSamplesPerSec * frame, frame, 16, 0};
  const auto from = MediaType(reinterpret_cast<WAVEFORMATEX*>(format.data()), format.size());
  const auto to = MediaType(&out, sizeof(out));
  if (FAILED(decoder->SetInputType(0, &from, 0)) || FAILED(decoder->SetOutputType(0, &to, 0))) return nullptr;
  return decoder;
}

// Bytes for the decoder or from it. It may keep one for a while, so they count their users.
class Buffer final : public IMediaBuffer {
 public:
  explicit Buffer(size_t size) : bytes_(size) {}
  Buffer(const uint8_t* bytes, size_t size) : bytes_(bytes, bytes + size), used_(DWORD(size)) {}
  STDMETHODIMP QueryInterface(REFIID id, void** out) override {
    if (!out) return E_POINTER;
    *out = id == __uuidof(IUnknown) || id == __uuidof(IMediaBuffer) ? this : nullptr;
    if (!*out) return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return ULONG(InterlockedIncrement(&users_)); }
  STDMETHODIMP_(ULONG) Release() override {
    const LONG left = InterlockedDecrement(&users_);
    if (!left) delete this;
    return ULONG(left);
  }
  STDMETHODIMP SetLength(DWORD length) override {
    if (length > bytes_.size()) return E_INVALIDARG;
    used_ = length;
    return S_OK;
  }
  STDMETHODIMP GetMaxLength(DWORD* most) override {
    if (!most) return E_POINTER;
    *most = DWORD(bytes_.size());
    return S_OK;
  }
  STDMETHODIMP GetBufferAndLength(BYTE** bytes, DWORD* length) override {
    if (bytes) *bytes = bytes_.data();
    if (length) *length = used_;
    return bytes || length ? S_OK : E_POINTER;
  }
  const int16_t* Samples() const { return reinterpret_cast<const int16_t*>(bytes_.data()); }
  size_t Used() const { return used_; }

 private:
  ~Buffer() = default;
  std::vector<uint8_t> bytes_;
  DWORD used_ = 0;
  LONG users_ = 0;
};

// WMA codes its music in pieces of 512 to 2048 frames. The first two are before the music (the encoder's delay): the
// decoder leaves them out by itself, after Flush too. A block starts with a running number and how many pieces begin in
// the one before or in it and end in it; the first block counts one too many, and the very last piece isn't counted.
class Wma final : public Decoder {
 public:
  explicit Wma(AsfAudio audio) : audio_(std::move(audio)) {
    const int64_t piece = audio_.rate <= 16000 ? 512 : audio_.rate <= 22050 ? 1024 : 2048;
    int64_t pieces = 0;
    const bool counted = audio_.extra[4] & 2;  // (else there is one in each block)
    for (size_t at = 0; at < audio_.blocks.size(); at += audio_.block) pieces += counted ? audio_.blocks[at] & 15 : 1;
    length_ = (pieces - 2) * piece;
  }
  bool Open() {
    decoder_ = Create(audio_);
    return decoder_ && Seek(0);
  }
  int Rate() const override { return audio_.rate; }
  int64_t Length() const override { return length_; }
  std::vector<std::string> Comments() const override { return {}; }  // (no loop points, as in the PC's files)
  size_t Read(int16_t* frames, size_t count) override {
    count = size_t(std::min<int64_t>(int64_t(count), left_));
    size_t done = 0;
    while (done < count) {
      if (used_ == made_ && !Next()) {
        left_ = 0;
        return done;
      }
      if (skip_) {
        const size_t some = size_t(std::min<int64_t>(skip_, int64_t(made_ - used_)));
        skip_ -= int64_t(some), used_ += some;
        continue;
      }
      const size_t channels = size_t(audio_.channels);
      const int16_t* from = out_->Samples() + used_ * channels;
      const size_t some = std::min(count - done, made_ - used_);
      for (size_t i = 0; i < some; ++i) {
        frames[(done + i) * 2] = from[i * channels];
        frames[(done + i) * 2 + 1] = from[i * channels + channels - 1];
      }
      done += some, used_ += some, left_ -= int64_t(some);
    }
    return done;
  }
  bool Seek(int64_t frame) override {
    if (frame < 0 || frame > length_ || FAILED(decoder_->Flush())) return false;
    at_ = made_ = used_ = 0;
    ended_ = false;
    skip_ = frame;
    left_ = length_ - frame;
    return true;
  }

 private:
  // The next frames in out_; false at the end or when the decoder gives up.
  bool Next() {
    made_ = used_ = 0;
    for (int empty = 0; empty < 100;) {
      out_->SetLength(0);
      DMO_OUTPUT_DATA_BUFFER result{out_.Get(), 0, 0, 0};
      DWORD unused = 0;
      if (FAILED(decoder_->ProcessOutput(0, 1, &result, &unused))) return false;
      made_ = out_->Used() / size_t(audio_.channels * 2);
      if (made_) return true;
      if (result.dwStatus & DMO_OUTPUT_DATA_BUFFERF_INCOMPLETE) {  // (it says there is more)
        ++empty;
      } else if (at_ < audio_.blocks.size()) {
        const ComPtr<Buffer> block(new Buffer(&audio_.blocks[at_], audio_.block));
        at_ += audio_.block;
        if (FAILED(decoder_->ProcessInput(0, block.Get(), 0, 0, 0))) return false;
      } else if (!ended_) {
        ended_ = true;
        decoder_->Discontinuity(0);  // (now it gives the last piece)
      } else {
        return false;
      }
    }
    return false;
  }

  Com com_;  // (first: everything below ends before it)
  AsfAudio audio_;
  ComPtr<IMediaObject> decoder_;
  ComPtr<Buffer> out_{new Buffer(1 << 16)};
  int64_t length_ = 0;
  size_t at_ = 0;                // the next block
  size_t made_ = 0, used_ = 0;   // frames in out_, and how many of them are given
  int64_t skip_ = 0, left_ = 0;  // frames to leave out first; frames to give until the end
  bool ended_ = false;           // the decoder knows that no block follows
};
}  // namespace

bool CanDecodeWma() {
  // Asked with the format of every song on the disc: a decoder that is there but refuses it is no use.
  static const bool found = [] {
    const Com com;
    AsfAudio disc;
    disc.channels = 2, disc.rate = 44100, disc.bits_a_second = 128016, disc.block = 5945;
    disc.extra = {0x00, 0x88, 0x00, 0x00, 0x0F, 0x00, 0xE5, 0x5C, 0x00, 0x00};
    const auto decoder = Create(disc);
    return decoder && SUCCEEDED(decoder->Flush());
  }();
  return found;
}
std::unique_ptr<Decoder> OpenWma(std::vector<uint8_t> file, std::string& error) {
  if (!CanDecodeWma()) {
    error = kNoWmaDecoder;
    return nullptr;
  }
  AsfAudio audio;
  if (auto problem = ReadAsf(file, audio)) {
    error = std::move(*problem);
    return nullptr;
  }
  auto decoder = std::make_unique<Wma>(std::move(audio));
  if (decoder->Length() <= 0) {
    error = "no music in it";
    return nullptr;
  }
  if (!decoder->Open()) {
    error = "Windows' WMA decoder doesn't take it";
    return nullptr;
  }
  return decoder;
}
}  // namespace outrun::extra_music

#else
namespace outrun::extra_music {
bool CanDecodeWma() { return false; }
std::unique_ptr<Decoder> OpenWma(std::vector<uint8_t>, std::string& error) {
  error = kNoWmaDecoder;
  return nullptr;
}
}  // namespace outrun::extra_music
#endif
