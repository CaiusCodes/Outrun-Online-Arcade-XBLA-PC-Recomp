#pragma once
// Extra music: Windows Media Audio files (ASF), as the original Xbox disc of OutRun 2006: Coast 2 Coast has them. An ASF
// file is a row of objects, each { 16 bytes of name, u64 size with these 24 bytes }: a header with the file's and the
// stream's properties, then the data in packets of one fixed size. This reads what the decoder needs (extra_music_wma.cpp):
// the format and the audio stream's blocks, one after another. Every place and size is checked against the bytes there are.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace outrun::extra_music {
struct AsfAudio {
  int channels = 0, rate = 0, bits_a_second = 0;
  size_t block = 0;             // bytes the decoder takes at once
  std::vector<uint8_t> extra;   // the decoder's options, from behind the format
  std::vector<uint8_t> blocks;  // the music: a whole number of blocks
};

// Little-endian numbers from `data`. Past its end: zeros, and `ended`.
struct AsfBytes {
  std::span<const uint8_t> data;
  size_t at = 0;
  bool ended = false;
  std::span<const uint8_t> Take(uint64_t count) {
    if (count > data.size() - at) {
      ended = true;
      at = data.size();
      return {};
    }
    at += size_t(count);
    return data.subspan(at - size_t(count), size_t(count));
  }
  uint64_t Number(int bytes) {
    uint64_t value = 0;
    int shift = 0;
    for (const uint8_t b : Take(uint64_t(bytes))) value |= uint64_t(b) << shift, shift += 8;
    return value;
  }
  // A number whose size is written elsewhere in two bits: none, 1, 2 or 4 bytes.
  uint32_t Sized(uint32_t type) { return uint32_t(Number("\0\1\2\4"[type & 3])); }
};

// What is wrong with `file`, or nothing and its music in `audio`.
inline std::optional<std::string> ReadAsf(std::span<const uint8_t> file, AsfAudio& audio) {
  using Name = uint8_t[16];
  static constexpr Name kHeader = {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
  static constexpr Name kData = {0x36, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
  static constexpr Name kFile = {0xA1, 0xDC, 0xAB, 0x8C, 0x47, 0xA9, 0xCF, 0x11, 0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65};
  static constexpr Name kStream = {0x91, 0x07, 0xDC, 0xB7, 0xB7, 0xA9, 0xCF, 0x11, 0x8E, 0xE6, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65};
  static constexpr Name kAudio = {0x40, 0x9E, 0x69, 0xF8, 0x4D, 0x5B, 0xCF, 0x11, 0xA8, 0xFD, 0x00, 0x80, 0x5F, 0x5C, 0x44, 0x2B};
  static constexpr Name kSpread = {0x50, 0xCD, 0xC3, 0xBF, 0x8F, 0x61, 0xCF, 0x11, 0x8B, 0xB2, 0x00, 0xAA, 0x00, 0xB4, 0xE2, 0x20};
  const auto is = [](std::span<const uint8_t> bytes, const Name& name) {
    return bytes.size() >= 16 && std::memcmp(bytes.data(), name, 16) == 0;
  };
  // The next object of `in`: its name, and its bytes behind the size.
  const auto object = [](AsfBytes& in, std::span<const uint8_t>& name) {
    name = in.Take(16);
    const uint64_t size = in.Number(8);
    if (size < 24) in.ended = true;
    return AsfBytes{in.ended ? std::span<const uint8_t>{} : in.Take(size - 24)};
  };

  AsfBytes in{file};
  std::span<const uint8_t> name;
  AsfBytes header = object(in, name);
  if (!is(name, kHeader)) return "not a Windows Media file";
  if (in.ended) return "cut short";
  uint64_t packets = 0;
  size_t packet = 0;
  uint32_t stream = 0;  // the audio stream's number; 0 = none yet
  header.Take(6);       // (how many objects, and two fixed bytes)
  while (header.at < header.data.size()) {
    AsfBytes part = object(header, name);
    if (header.ended) return "a damaged header";
    if (is(name, kFile)) {
      part.Take(32);
      packets = part.Number(8);
      part.Take(28);
      const uint64_t least = part.Number(4), most = part.Number(4);
      if (part.ended || least != most || least < 16 || least > 1u << 20) return "unusable packets";
      packet = size_t(least);
    } else if (is(name, kStream) && !stream) {
      const bool sound = is(part.Take(16), kAudio), spread = is(part.Take(16), kSpread);
      part.Take(8);
      const uint64_t format_size = part.Number(4), spread_size = part.Number(4), flags = part.Number(2);
      part.Take(4);
      AsfBytes format{part.Take(format_size)}, order{part.Take(spread_size)};
      if (part.ended) return "a damaged header";
      if (!sound) continue;
      const uint64_t codec = format.Number(2);
      audio.channels = int(format.Number(2));
      const uint64_t rate = format.Number(4), bytes_a_second = format.Number(4);
      audio.block = size_t(format.Number(2));
      format.Take(2);
      const auto extra = format.Take(format.Number(2));
      if (format.ended) return "a damaged header";
      if (codec != 0x161) return "not an ordinary WMA file";
      if (flags & 0x8000) return "a protected file";
      if (spread && order.Number(1) > 1) return "its music is stored in another order";
      // (Blocks are a few KB; the decoder's options are in the first six bytes of `extra`.)
      if (audio.channels < 1 || audio.channels > 2 || rate < 8000 || rate > 48000 || bytes_a_second < 500 ||
          bytes_a_second > 100000 || audio.block < 16 || audio.block > 32768 || extra.size() < 6)
        return "an unusable format";
      audio.rate = int(rate);
      audio.bits_a_second = int(bytes_a_second * 8);
      audio.extra.assign(extra.begin(), extra.end());
      stream = uint32_t(flags & 0x7F);
    }
  }
  if (!packet || !stream) return "no music in it";

  AsfBytes data;
  do {
    if (in.at == file.size()) return "no music in it";
    data = object(in, name);
    if (in.ended) return "cut short";
  } while (!is(name, kData));
  data.Take(26);  // (the file's name, the number of packets again, two fixed bytes)
  if (packets > (data.data.size() - data.at) / packet) return "cut short";
  audio.blocks.clear();
  audio.blocks.reserve(size_t(packets) * packet);
  for (uint64_t i = 0; i < packets; ++i) {
    AsfBytes p{data.Take(packet)};
    uint32_t types = uint32_t(p.Number(1));
    if (types & 0x80) {  // (a note on lost packets first)
      p.Take(types & 0x0F);
      types = uint32_t(p.Number(1));
    }
    const uint32_t sizes = uint32_t(p.Number(1));
    const uint32_t whole = p.Sized(types >> 5);
    p.Sized(types >> 1);
    const uint32_t unused = p.Sized(types >> 3);
    p.Take(6);  // (when it is sent)
    const uint32_t many = types & 1 ? uint32_t(p.Number(1)) : 0;
    const size_t used = types >> 5 & 3 ? whole : packet;
    if (p.ended || used > packet || unused > used || used - unused < p.at) return "a damaged packet";
    p.data = p.data.first(used - unused);
    for (uint32_t left = types & 1 ? many & 0x3F : 1; left; --left) {
      const uint32_t from = uint32_t(p.Number(1)) & 0x7F;
      p.Sized(sizes >> 4);
      p.Sized(sizes >> 2);
      const uint32_t note = p.Sized(sizes);
      if (note == 1) return "its packets are packed another way";
      p.Take(note);
      const auto bytes = p.Take(types & 1 ? p.Sized(many >> 6) : p.data.size() - p.at);
      if (p.ended) return "a damaged packet";
      if (from == stream) audio.blocks.insert(audio.blocks.end(), bytes.begin(), bytes.end());
    }
  }
  if (audio.blocks.empty()) return "no music in it";
  if (audio.blocks.size() % audio.block) return "a part of its music is missing";
  return {};
}
}  // namespace outrun::extra_music
