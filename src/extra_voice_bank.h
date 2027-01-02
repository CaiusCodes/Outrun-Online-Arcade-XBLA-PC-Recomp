#pragma once
// A bank of the game's voices (assets\Sound\*.PAK), the part that needs no running game (extra_voices.cpp, extra_voices_test).
// It is a row of sounds: id, size (both 4 bytes, low byte first), then that many bytes; id 0xFFFFFFFF ends it.
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>
namespace outrun::extra::voices {
inline uint32_t Low(std::span<const uint8_t> bytes, size_t at) {
  return bytes[at] | uint32_t(bytes[at + 1]) << 8 | uint32_t(bytes[at + 2]) << 16 | uint32_t(bytes[at + 3]) << 24;
}

// The sound `id` of a bank with its 8 bytes in front; empty if the bank doesn't have it.
inline std::span<const uint8_t> Find(std::span<const uint8_t> bank, uint32_t id) {
  for (size_t at = 0; at + 8 <= bank.size();) {
    const uint32_t is = Low(bank, at), size = Low(bank, at + 4);
    if (is == 0xFFFFFFFF || size > bank.size() - at - 8) break;
    if (is == id) return bank.subspan(at, 8 + size_t(size));
    at += 8 + size_t(size);
  }
  return {};
}

// A whole bank: one sound after the other up to the end mark, nothing cut off.
inline bool Whole(std::span<const uint8_t> bank) {
  for (size_t at = 0; at + 8 <= bank.size();) {
    const uint32_t is = Low(bank, at), size = Low(bank, at + 4);
    if (is == 0xFFFFFFFF) return at > 0;
    if (size > bank.size() - at - 8) break;
    at += 8 + size_t(size);
  }
  return false;
}

// A bank with these sounds (each once), from the banks that have them. `missing` = how many none of them had.
inline std::vector<uint8_t> Make(std::span<const uint32_t> ids, std::span<const std::vector<uint8_t>> banks, int& missing) {
  std::vector<uint8_t> made;
  missing = 0;
  for (size_t i = 0; i < ids.size(); ++i) {
    bool twice = false;
    for (size_t k = 0; k < i; ++k) twice |= ids[k] == ids[i];
    if (twice) continue;
    std::span<const uint8_t> sound;
    for (const auto& bank : banks)
      if (sound = Find(bank, ids[i]); !sound.empty()) break;
    if (sound.empty()) ++missing;
    made.insert(made.end(), sound.begin(), sound.end());
  }
  made.insert(made.end(), 8, uint8_t(0xFF));
  return made;
}

// `text` starts with `with`, in any case.
inline bool StartsLike(std::string_view text, std::string_view with) {
  const auto upper = [](char c) { return c >= 'a' && c <= 'z' ? char(c - 32) : c; };
  if (text.size() < with.size()) return false;
  for (size_t i = 0; i < with.size(); ++i)
    if (upper(text[i]) != upper(with[i])) return false;
  return true;
}

// "SPHAM_HAM_SR_5D1.PAK" (a girlfriend's or a language's voices, a special request of the OutRun 2 courses) -> where the
// part without the speaker starts; 0 for every other name, the original courses' "..._HAM_SR_CVT_5D1.PAK" and one with a
// folder in front (the game asks again with the name it was given) too.
inline size_t Or2Request(std::string_view name) {
  const size_t at = name.find("_HAM_SR_");
  return at == std::string_view::npos || at == 0 || name.substr(at + 8, 4) == "CVT_" || name.find(char(92)) < at ? 0 : at + 1;
}
}  // namespace outrun::extra::voices
