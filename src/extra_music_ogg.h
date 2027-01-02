#pragma once
// Extra music: a look at the player's OGG file before the decoder gets it. stb_vorbis trusts its input in places: it
// doesn't check the pages' checksums, it reads through a null pointer when a codebook has no codes in use
// (github.com/nothings/stb issue 2073), and it takes a comment's length as written, up to 2 GB in a tiny file (pull
// request 2082). So a damaged file, or one like that, is refused here; its track then falls back like any other that
// can't be played (extra_music.cpp, AfterStep).
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace outrun::extra_music {
// The checksum of an OGG page, with its own four bytes (22-25) taken as 0.
inline uint32_t OggChecksum(std::span<const uint8_t> page) {
  static const auto table = [] {
    std::array<uint32_t, 256> made{};
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t value = i << 24;
      for (int bit = 0; bit < 8; ++bit) value = value << 1 ^ (value & 0x80000000u ? 0x04C11DB7u : 0);
      made[i] = value;
    }
    return made;
  }();
  uint32_t sum = 0;
  for (size_t i = 0; i < page.size(); ++i) sum = sum << 8 ^ table[(sum >> 24) ^ (i >= 22 && i < 26 ? 0 : page[i])];
  return sum;
}

// Bits of a Vorbis packet, lowest first. Past the end: zeros, and `ended`.
struct VorbisBits {
  std::span<const uint8_t> data;
  uint64_t at = 0;
  bool ended = false;
  void Skip(uint64_t count) {
    at += count;
    if (at > data.size() * uint64_t(8)) ended = true;
  }
  uint32_t Take(int count) {
    uint32_t value = 0;
    for (int i = 0; i < count; ++i) {
      const uint64_t bit = at + uint64_t(i);
      if (bit / 8 < data.size()) value |= uint32_t(data[size_t(bit / 8)] >> (bit % 8) & 1) << i;
    }
    Skip(uint64_t(count));
    return value;
  }
};

// The codebooks at the start of the setup packet. Returns what is wrong, or nothing.
inline std::optional<std::string> CodebookProblem(std::span<const uint8_t> setup) {
  if (setup.size() < 8 || std::memcmp(setup.data(), "\5vorbis", 7) != 0) return "no Vorbis setup";
  VorbisBits bits{setup.subspan(7)};
  const uint32_t books = bits.Take(8) + 1;
  for (uint32_t book = 0; book < books; ++book) {
    if (bits.Take(24) != 0x564342) return "a damaged codebook";
    const uint32_t dimensions = bits.Take(16), entries = bits.Take(24);
    uint32_t used = 0;
    if (bits.Take(1)) {  // lengths in order
      bits.Skip(5);
      for (int lengths = 0; used < entries; ++lengths) {
        int width = 0;
        while ((entries - used) >> width) ++width;
        const uint32_t count = bits.Take(width);
        if (bits.ended || lengths >= 32 || count > entries - used) return "a damaged codebook";
        used += count;
      }
    } else {
      const bool sparse = bits.Take(1) != 0;
      for (uint32_t i = 0; i < entries && !bits.ended; ++i) {
        if (sparse && !bits.Take(1)) continue;
        bits.Skip(5);
        ++used;
      }
    }
    if (!bits.ended && used == 0) return "a codebook without codes";
    const uint32_t lookup = bits.Take(4);
    if (lookup > 2 || dimensions == 0) return "a damaged codebook";
    if (lookup) {
      bits.Skip(64);
      const uint32_t width = bits.Take(4) + 1;
      bits.Skip(1);
      uint64_t values = uint64_t(entries) * dimensions;
      if (lookup == 1) {  // the largest number whose power `dimensions` is not above `entries`
        const auto fits = [&](uint64_t root) {
          uint64_t power = 1;
          for (uint32_t i = 0; i < dimensions && root > 1; ++i)
            if ((power *= root) > entries) return false;
          return true;
        };
        for (values = 1; values < entries && fits(values + 1);) ++values;
      }
      bits.Skip(values * width);
    }
    if (bits.ended) return "its setup is cut short";
  }
  return {};
}

// The comment packet: every length in it must fit in it. Returns what is wrong, or nothing.
inline std::optional<std::string> CommentProblem(std::span<const uint8_t> packet) {
  if (packet.size() < 7 || std::memcmp(packet.data(), "\3vorbis", 7) != 0) return "no Vorbis comments";
  size_t at = 7;
  const auto number = [&]() -> std::optional<uint32_t> {
    if (packet.size() - at < 4) return {};
    const auto* b = &packet[at];
    at += 4;
    return uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
  };
  const auto text = [&] {
    const auto length = number();
    if (!length || *length > packet.size() - at) return false;
    at += *length;
    return true;
  };
  if (!text()) return "damaged comments";  // (who made the encoder)
  const auto count = number();
  if (!count || *count > (packet.size() - at) / 4) return "damaged comments";
  for (uint32_t i = 0; i < *count; ++i)
    if (!text()) return "damaged comments";
  return {};
}

// What keeps `file` from the decoder, or nothing: every page whole and with the right checksum, comments that fit, and
// codebooks it can use.
inline std::optional<std::string> OggProblem(std::span<const uint8_t> file) {
  std::vector<uint8_t> comments, setup;  // the second and third packet
  int packets = 0;
  bool last = false;
  for (size_t at = 0; at < file.size();) {
    const auto rest = file.subspan(at);
    if (rest.size() < 27 || std::memcmp(rest.data(), "OggS", 4) != 0) {
      if (last) break;  // (something added behind the music, a tag for example)
      return at ? "damaged at byte " + std::to_string(at) : "not an OGG file";
    }
    const size_t segments = rest[26];
    size_t size = 27 + segments;
    if (rest.size() < size) return "cut short";
    for (size_t i = 0; i < segments; ++i) size += rest[27 + i];
    if (rest.size() < size) return "cut short";
    const uint32_t sum = uint32_t(rest[22]) | uint32_t(rest[23]) << 8 | uint32_t(rest[24]) << 16 | uint32_t(rest[25]) << 24;
    if (OggChecksum(rest.first(size)) != sum) return "damaged at byte " + std::to_string(at);
    size_t part = 27 + segments;
    for (size_t i = 0; i < segments && packets < 3; ++i) {
      const size_t length = rest[27 + i];
      if (packets > 0) {
        auto& packet = packets == 1 ? comments : setup;
        packet.insert(packet.end(), rest.begin() + ptrdiff_t(part), rest.begin() + ptrdiff_t(part + length));
      }
      part += length;
      if (length < 255) ++packets;
    }
    last = (rest[5] & 4) != 0;
    at += size;
  }
  if (packets < 3) return "no music in it";
  if (auto problem = CommentProblem(comments)) return problem;
  return CodebookProblem(setup);
}
}  // namespace outrun::extra_music
