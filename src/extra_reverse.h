#pragma once
// The courses in reverse, the parts that need no running game (extra_courses.cpp, extra_records.cpp, extra_reverse_test).
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
namespace outrun::extra::reverse {
constexpr uint32_t kFirst = 30;            // stage ids 30-59 are 0-29 in reverse, in folders with this ending:
constexpr const char* kEnding = "_R";
constexpr uint32_t kRecord = 0x78;         // bytes of a stage's record in the game's stage table

// The course files of the 15 stages in one race have a second block with them in reverse:
// "csc_data_2_ren_course" and "csc_data_2_reverse_ren_course". The 5-stage files have none: their block's own name.
inline std::string BlockName(std::string_view block) {
  const size_t at = block.find("_ren_course");
  if (at == std::string_view::npos || block.find("_reverse") != std::string_view::npos) return std::string(block);
  return std::string(block.substr(0, at)) + "_reverse" + std::string(block.substr(at));
}

// Turns a stage's record round: +28 stage id, +20 its definition, +0 the definition's first word. Forks, goals and the place
// on the map stay. `word` reads a word of the game's memory, `definition` gives a stage id's definition. A record that is in
// reverse already stays as it is.
inline bool TurnRecord(std::span<uint8_t> record, const std::function<uint32_t(uint32_t)>& definition,
                       const std::function<uint32_t(uint32_t)>& word) {
  const auto get = [&](size_t at) {
    return uint32_t(record[at]) << 24 | uint32_t(record[at + 1]) << 16 | uint32_t(record[at + 2]) << 8 | record[at + 3];
  };
  const auto put = [&](size_t at, uint32_t value) {
    for (int i = 0; i < 4; ++i) record[at + i] = uint8_t(value >> (24 - 8 * i));
  };
  if (record.size() < 32) return false;
  const uint32_t id = get(28);
  if (id >= kFirst) return false;
  const uint32_t to = definition(id + kFirst);
  put(0, word(to));
  put(20, to);
  put(28, id + kFirst);
  return true;
}

// A stage's list of other cars beside the normal traffic (rivals, lorries): rows of 20 bytes, +0 the stage id, up to a row
// with 66 or more. The game copies the lists of stages 0-29 for 30-59 and turns section and lane round, but leaves the normal
// stage's id in them, so no row ever fits. Returns how many rows got the reverse stage's id.
inline int NumberRows(uint32_t row, uint32_t stage, const std::function<uint32_t(uint32_t)>& word,
                      const std::function<void(uint32_t, uint32_t)>& store) {
  int numbered = 0;
  for (int i = 0; i < 64; ++i, row += 20) {
    const uint32_t id = word(row);
    if (id >= 66) break;
    if (id + kFirst != stage) continue;
    store(row, stage);
    ++numbered;
  }
  return numbered;
}

// Copies `kept` over `now`. Returns how many bytes were different; `first` = the first of them.
inline size_t PutBack(std::span<uint8_t> now, std::span<const uint8_t> kept, size_t& first) {
  size_t changed = 0;
  first = 0;
  for (size_t i = 0; i < std::min(now.size(), kept.size()); ++i) {
    if (now[i] == kept[i]) continue;
    if (!changed++) first = i;
    now[i] = kept[i];
  }
  return changed;
}
}  // namespace outrun::extra::reverse
