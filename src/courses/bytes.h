// Reading and writing the little-endian files of the extra course converter (docs/LINUX-COURSES.md), on any system.
#pragma once
#include <bit>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace outrun::courses {

using Bytes = std::vector<uint8_t>;

// A file of the player's copy that is damaged or not understood; what() says why, in English, for a bug report.
struct Damaged : std::runtime_error {
  using std::runtime_error::runtime_error;
};
// A disk or access error: stops the import at once.
struct DiskError : std::runtime_error {
  using std::runtime_error::runtime_error;
};
// The same, while writing.
struct WriteError : DiskError {
  using DiskError::DiskError;
};
// The player pressed Cancel.
struct Cancelled : std::runtime_error {
  Cancelled() : std::runtime_error("cancelled") {}
};

inline uint16_t Le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
inline uint32_t Le32(const uint8_t* p) {
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
inline uint32_t Be32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | uint32_t(p[3]);
}
inline void Put32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v), p[1] = uint8_t(v >> 8), p[2] = uint8_t(v >> 16), p[3] = uint8_t(v >> 24);
}
inline float F32(const uint8_t* p) { return std::bit_cast<float>(Le32(p)); }

inline void Append(Bytes& to, const uint8_t* from, size_t count) { to.insert(to.end(), from, from + count); }
inline void Append32(Bytes& to, uint32_t v) {
  to.resize(to.size() + 4);
  Put32(to.data() + to.size() - 4, v);
}

// The u32 at `at` of a whole file.
inline uint32_t U32(const Bytes& b, int64_t at) {
  if (at < 0 || at + 4 > int64_t(b.size())) throw Damaged("a record is outside the file");
  return Le32(b.data() + at);
}
inline uint16_t U16(const Bytes& b, int64_t at) {
  if (at < 0 || at + 2 > int64_t(b.size())) throw Damaged("a record is outside the file");
  return Le16(b.data() + at);
}

}  // namespace outrun::courses
