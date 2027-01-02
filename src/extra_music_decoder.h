#pragma once
// Extra music: what the player's music files need decoded, OGG Vorbis from the PC's Sound folder (extra_music_vorbis.cpp),
// WMA from the original Xbox disc (extra_music_wma.cpp) and ADX from OutRun 2's (extra_music_adx.cpp). A decoder belongs to
// one thread.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace outrun::extra_music {
class Decoder {
 public:
  virtual ~Decoder() = default;
  virtual int Rate() const = 0;
  virtual int64_t Length() const = 0;                       // frames
  virtual std::vector<std::string> Comments() const = 0;    // "NAME=value"
  virtual size_t Read(int16_t* frames, size_t count) = 0;   // stereo; 0 at the end or when the file is damaged
  virtual bool Seek(int64_t frame) = 0;
};
// Whether this build can play OGG files at all.
bool CanDecodeVorbis();
// Nothing, with a reason, when `file` isn't an OGG Vorbis file. It keeps the file's bytes.
std::unique_ptr<Decoder> OpenVorbis(std::vector<uint8_t> file, std::string& error);
// The same for WMA files (ASF with the ordinary codec, 0x161; not Pro, Lossless or Voice), with Windows' own decoder.
// Windows N has none without the Media Feature Pack; the other systems' builds have none at all.
#if defined(_WIN32)
inline constexpr const char* kNoWmaDecoder = "Windows has no WMA decoder (Windows N: install the Media Feature Pack)";
#else
inline constexpr const char* kNoWmaDecoder = "this build has no WMA decoder";
#endif
bool CanDecodeWma();
std::unique_ptr<Decoder> OpenWma(std::vector<uint8_t> file, std::string& error);
// The same for ADX files (the ordinary kind, not encrypted), on every system. Its samples are made `louder` times as loud.
std::unique_ptr<Decoder> OpenAdx(std::vector<uint8_t> file, std::string& error, int louder = 1);
}  // namespace outrun::extra_music
