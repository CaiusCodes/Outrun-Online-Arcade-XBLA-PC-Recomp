#include "stage_files.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>

namespace outrun::courses {
namespace {
constexpr int64_t kOldQuad = 80, kNewQuad = 64, kNormals = 48;
}

Bytes WithSize(const Bytes& data) {
  Bytes result;
  result.reserve(data.size() + 4);
  Append32(result, uint32_t(data.size()));
  Append(result, data.data(), data.size());
  return result;
}

// The shades at the corners of a road quad leave its record (four fractions, 80 -> 64 bytes) for a table of four bytes a
// quad at the end.
Bytes ConvertCollision(const Bytes& data) {
  if (data.size() < 64 || !std::equal(data.begin(), data.begin() + 8, "COLI0105")) throw Damaged("not a collision file of the original Xbox game");
  const int64_t quads = U32(data, 8);
  int64_t at[9];  // grid, cell lists, types, quads, normals, three tables, end
  for (int i = 0; i < 8; ++i) at[i] = U32(data, 16 + i * 4);
  at[8] = int64_t(data.size());
  for (int i = 0; i < 8; ++i)
    if (at[i] % 16 || at[i] < 64 || at[i + 1] < at[i] || at[i + 1] > at[8]) throw Damaged("collision section " + std::to_string(i) + " is outside the file");
  if (at[4] - at[3] < quads * kOldQuad || at[5] - at[4] < quads * kNormals || at[3] - at[2] < quads || at[7] - at[6] < quads * 2)
    throw Damaged("collision sections are shorter than their quad count");
  Bytes records, shades;
  for (int64_t i = 0; i < quads; ++i) {
    const uint8_t* from = &data[size_t(at[3] + i * kOldQuad)];
    Append(records, from, size_t(kNewQuad));
    for (int k = 0; k < 4; ++k) {
      const double shade = F32(from + kNewQuad + k * 4);
      if (!(shade >= 0 && shade <= 1)) throw Damaged("collision quad " + std::to_string(i) + " has a wrong shade");
      shades.push_back(uint8_t(shade * 255));
    }
  }
  Bytes result(64);
  std::copy_n("COLI0200", 8, result.begin());
  std::copy_n(data.begin() + 8, 8, result.begin() + 8);
  std::copy_n("NEW COLL FMT", 12, result.begin() + 52);
  for (int i = 0; i < 9; ++i) {
    Put32(&result[size_t(16 + i * 4)], uint32_t(result.size()));
    if (i == 3) Append(result, records.data(), records.size());
    else if (i == 8) Append(result, shades.data(), shades.size());
    else Append(result, data.data() + at[i], size_t(at[i + 1] - at[i]));
    result.resize((result.size() + 31) / 32 * 32);
  }
  return result;
}

int CheckCollision(const Bytes& data) {
  const int64_t quads = U32(data, 8);
  const int64_t need[9] = {0, 0, quads, quads * kNewQuad, quads * kNormals, quads, quads * 2, 0, quads * 4};
  int64_t at[10];
  for (int i = 0; i < 9; ++i) at[i] = U32(data, 16 + i * 4);
  at[9] = int64_t(data.size());
  for (int i = 0; i < 9; ++i)
    if (at[i] % 16 || at[i + 1] > at[9] || at[i + 1] - at[i] < need[i]) throw Damaged("collision section " + std::to_string(i) + " is too short");
  if (quads == 0) throw Damaged("a collision file without road");
  // A grid cell: low half = first entry in the cell lists, high half = where its sub-cells begin.
  for (int64_t p = at[0]; p + 2 <= at[1]; p += 2)
    if (U16(data, p) > (at[2] - at[1]) / 2) throw Damaged("a collision grid cell points outside the cell lists");
  int last = 0;
  for (int64_t i = 0; i < quads; ++i) last = std::max(last, int(U16(data, at[6] + i * 2)));
  return last + 1;
}

// Per model object a table with one list of node numbers per course section, each ending with -1.
int CheckVisibility(const Bytes& data, const std::vector<int>& nodes) {
  constexpr int64_t kBody = 4;
  if (data.size() < 16 || U32(data, 0) != data.size() - 4) throw Damaged("visibility file size does not match its size word");
  const int64_t tables = int64_t(U32(data, kBody + 8) / 4) - 2, length = int64_t(data.size()) - kBody;
  int64_t sections = -1;
  if (tables != int64_t(nodes.size()))
    throw Damaged("visibility file has " + std::to_string(tables) + " objects, the model " + std::to_string(nodes.size()));
  for (int64_t t = 0; t < tables; ++t) {
    const int64_t start = U32(data, kBody + 8 + t * 4), end = t + 1 < tables ? int64_t(U32(data, kBody + 12 + t * 4)) : length;
    if (end > length || start + 4 > end) throw Damaged("visibility table " + std::to_string(t) + " is outside the file");
    const int64_t count = U32(data, kBody + start) / 4;
    if (start + count * 4 > end) throw Damaged("visibility table " + std::to_string(t) + " is too long");
    if (sections < 0) sections = count;
    if (count != sections) throw Damaged("visibility tables have different lengths");
    for (int64_t i = 0; i < count; ++i)
      for (int64_t at = start + U32(data, kBody + start + i * 4);; at += 2) {
        if (at + 2 > end) throw Damaged("a visibility list has no end");
        const int node = int16_t(U16(data, kBody + at));
        if (node == -1) break;
        if (node < 0 || node >= nodes[size_t(t)])
          throw Damaged("a visibility list names node " + std::to_string(node) + " of " + std::to_string(nodes[size_t(t)]));
      }
  }
  return int(sections);
}

// ---- the course file of a set, in the game's own format:
//   u32 blocks, u32 links, links x { u32 where, u32 target }, blocks x { u32 name hash, u32 count, u32 offset }, data
// SCRIPTDATA.BIN of the disc has the same format. All little-endian; offsets count from the start of the file.
namespace {
using Words = std::vector<uint32_t>;
constexpr uint32_t kNoNumber = 0x7F800000;
bool NoNumber(uint32_t v) { return (v & kNoNumber) == kNoNumber; }  // (NaN or infinite)

// The game finds a block by the hash of its upper-case name.
uint32_t Hash(std::string_view name) {
  uint32_t v = 0;
  for (const char c : name) v = v * 131 + uint8_t(c >= 'a' && c <= 'z' ? c - 32 : c);
  return v;
}
// Up to four letters as one word.
uint32_t Tag(std::string_view code) {
  uint8_t b[4] = {};
  for (size_t i = 0; i < code.size() && i < 4; ++i) b[i] = uint8_t(code[i]);
  return Le32(b);
}

class RouteFile {
 public:
  size_t Add(const std::string& name, size_t count, Words data = {}) {
    blocks_.push_back({Hash(name), uint32_t(count), std::move(data)});
    return blocks_.size() - 1;
  }
  // The word `word` of block `block` holds where block `target` starts.
  void Link(size_t block, size_t word, size_t target) { links_.push_back({block, word, target}); }
  void Fill(size_t block, Words data) { blocks_[block].data = std::move(data); }
  Bytes ToFile() const {
    std::vector<uint32_t> starts;
    size_t at = 8 + 8 * links_.size() + 12 * blocks_.size();
    for (const Block& b : blocks_) starts.push_back(uint32_t(at)), at += b.data.size() * 4;
    Bytes result;
    Append32(result, uint32_t(blocks_.size())), Append32(result, uint32_t(links_.size()));
    for (const auto& [block, word, target] : links_) Append32(result, starts[block] + uint32_t(word * 4)), Append32(result, starts[target]);
    std::vector<size_t> order(blocks_.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return blocks_[a].hash < blocks_[b].hash; });
    for (const size_t k : order) Append32(result, blocks_[k].hash), Append32(result, blocks_[k].count), Append32(result, starts[k]);
    for (const Block& b : blocks_)
      for (const uint32_t v : b.data) Append32(result, v);
    return result;
  }

 private:
  struct Block {
    uint32_t hash, count;
    Words data;
  };
  std::vector<Block> blocks_;
  std::vector<std::array<size_t, 3>> links_;
};

// The words of a named block of SCRIPTDATA.BIN, and its record count.
Words Script(const Bytes& file, const std::string& name, uint32_t& count) {
  const uint32_t n = U32(file, 0), linked = U32(file, 4);
  const int64_t directory = 8 + int64_t(8) * linked, length = int64_t(file.size());
  if (directory + int64_t(12) * n > length) throw Damaged("SCRIPTDATA.BIN is not an OutRun 2 script file");
  for (int64_t i = 0; i < n; ++i) {
    if (U32(file, directory + 12 * i) != Hash(name)) continue;
    const int64_t start = U32(file, directory + 12 * i + 8);
    int64_t end = length;
    for (int64_t k = 0; k < n; ++k) {
      const int64_t other = U32(file, directory + 12 * k + 8);
      if (other > start && other < end) end = other;
    }
    count = U32(file, directory + 12 * i + 4);
    if (start > end || count > 1000) throw Damaged(name + " in SCRIPTDATA.BIN can't be read");
    Words words;
    for (int64_t k = 0; k < (end - start) / 4; ++k) words.push_back(U32(file, start + k * 4));
    return words;
  }
  throw Damaged(name + " is missing in SCRIPTDATA.BIN");
}

// CSCDATA.BIN: { stages at, stages, forks at, forks }, tables of record offsets. Offsets in a record count from it.
class StageData {
 public:
  explicit StageData(const Bytes& file) : file_(file) {
    const uint32_t at = U32(file, 0), n = U32(file, 4), forks_at = U32(file, 8), m = U32(file, 12);
    if (at != 16 || n == 0 || n >= 200 || m == 0 || m >= 200) throw Damaged("CSCDATA.BIN is not an OutRun 2 stage file");
    for (int64_t i = 0; i < n; ++i) stages.push_back(U32(file, at + 4 * i));
    for (int64_t i = 0; i < m; ++i) forks.push_back(U32(file, forks_at + 4 * i));
  }
  Words stages, forks;
  uint32_t Word(uint32_t record, int word) const { return U32(file_, record + int64_t(4) * word); }
  // Appends places and directions, as they are; a damaged one can be no number at all.
  void Floats(Words& to, uint32_t record, int word, int count) const {
    for (int i = 0; i < count; ++i) {
      to.push_back(Word(record, word + i));
      if (NoNumber(to.back())) throw Damaged("CSCDATA.BIN has a place that is not a number");
    }
  }
  // The stage's code in the name of its collision file: "6A" for "coli_CS_6A".
  std::string Code(uint32_t record, std::string_view prefix) const {
    const uint32_t offset = Word(record, 3);
    std::string name;
    if (offset)
      for (size_t at = size_t(record) + offset; at < file_.size() && file_[at] && name.size() < 64; ++at) name += char(file_[at]);
    std::string code = name.starts_with(prefix) ? name.substr(prefix.size()) : "";
    code.resize(std::min(code.find('_'), code.size()));
    if (code.empty() || code.size() > 4) throw Damaged("CSCDATA.BIN has an unexpected collision name");
    return code;
  }
  // { u16 section, u16 lanes, f32 lane width, u32 0 } up to section 0xFFFF -> { u32 section, u32 lanes, f32 width }.
  Words Lanes(uint32_t record) const {
    Words rows;
    const uint32_t offset = Word(record, 46);
    if (!offset) return rows;
    for (int64_t at = int64_t(record) + offset; rows.size() < 256 * 3; at += 12) {
      const uint32_t first = U32(file_, at), width = U32(file_, at + 4);
      if (NoNumber(width)) throw Damaged("CSCDATA.BIN has a lane width that is not a number");
      rows.insert(rows.end(), {first & 0xFFFF, first >> 16, width});
      if ((first & 0xFFFF) == 0xFFFF) return rows;
    }
    throw Damaged("a lane table has no end");
  }
  // The largest section number of each stage number.
  std::map<int, int> Lengths() const {
    std::map<int, int> result;
    for (const uint32_t record : stages) {
      const uint32_t stage = Word(record, 0);
      if (stage >= 200) throw Damaged("CSCDATA.BIN has a wrong stage number");
      int& length = result[int(stage)];
      length = std::max(length, int(Word(record, 48) & 0xFFFF));
    }
    return result;
  }

 private:
  const Bytes& file_;
};

// default.xbe has a table of up to 16 section ranges { i16 first, i16 last } per stage number, closed by (-1,-1). Its place
// isn't fixed, so it is found by its shape: every stage must have ranges, and in three quarters of the rows (a few of the
// real ones don't) they must fit the stage's length.
using Range = std::array<int, 2>;
using Ranges = std::map<int, std::vector<Range>>;
std::vector<Range> Row(const Bytes& exe, int64_t at) {
  std::vector<Range> row;
  for (int i = 0; i < 16; ++i) {
    const Range range{int16_t(U16(exe, at + i * 4)), int16_t(U16(exe, at + i * 4 + 2))};
    if (range[0] == -1 && range[1] == -1) return row;
    row.push_back(range);
  }
  return {};
}
Ranges FindRanges(const Bytes& exe, const std::map<int, int>& lengths) {
  const int first = lengths.begin()->first, last = lengths.rbegin()->first;
  const int64_t size = 0x40 * int64_t(last - first + 1), length = int64_t(exe.size());
  std::optional<Ranges> found;
  std::set<int64_t> tried;
  for (int64_t at = 0; at + 4 <= length;) {
    if (Le32(&exe[size_t(at)]) != 0xFFFFFFFF) {
      ++at;
      continue;
    }
    for (int64_t start = at - 0x3C; start < at; start += 4) {
      if (start < 0 || start + size > length || !tried.insert(start).second) continue;
      Ranges rows;
      size_t good = 0;
      for (const auto& [stage, sections] : lengths) {
        const auto row = Row(exe, start + 0x40 * int64_t(stage - first));
        if (row.empty()) break;
        auto& kept = rows[stage];
        for (const Range& r : row)
          if (r[0] >= 0 && r[0] < r[1] && r[1] <= sections) kept.push_back(r);
        if (kept.size() == row.size()) ++good;
      }
      if (rows.size() < lengths.size() || good * 4 < lengths.size() * 3) continue;
      if (found) throw Damaged("default.xbe has more than one table of course sections");
      found = std::move(rows);
    }
    at += 4;
  }
  if (!found) throw Damaged("default.xbe has no table of course sections");
  return *found;
}

// Fork ids are only looked up while a course file loads; the game code puts its own definitions there.
constexpr uint32_t kFirstJoin = 67;
}  // namespace

// The stages run one after the other: between two of them lies the borrowed stage's own fork, both sides leading on, and
// after the last one an OutRun 2 goal.
Bytes BuildRoute(const SetFiles& set, const Bytes& script, const Bytes& cscdata, const Bytes& exe) {
  const bool scud = set.manifest == kScudRace.manifest;
  const size_t n = set.codes.size();
  const Words ids = scud ? Words{1, 2, 3, 4} : Words{5, 6, 8};               // stage numbers borrowed (src/extra_routes.cpp)
  const uint32_t goal_slot = scud ? 10 : 14, goal_fork = scud ? 10 : 13;  // the ending is picked by goal slot - 10
  const std::string source = scud ? "ScudCourse" : "DaytonaCourse", name = scud ? "csc_data_scud" : "csc_data_daytona";
  uint32_t count = 0, unused = 0;
  const Words rows = Script(script, source, count), times = Script(script, scud ? "OutrunTimes_SCUD" : "OutrunTimes_DAYTONA", unused);
  if (count != n || rows.size() != n * 13 || times.size() < n) throw Damaged(source + " in SCRIPTDATA.BIN is not the course this was made for");
  const StageData stages(cscdata);
  const Ranges ranges = FindRanges(exe, stages.Lengths());
  RouteFile route;

  // OutRun 2's records name their exits by record number. The game wants slots of its route pyramid: depth d starts at
  // d * (d + 1) / 2, and a right exit moves one column.
  Words slots(n), cells(n), course, joins;
  uint32_t column = 0;
  for (size_t i = 0; i < n; ++i) {
    const int left = int(rows[i * 13 + 6]), right = int(rows[i * 13 + 7]), on = int(i) + 1;
    const bool last = i == n - 1;
    if ((left != -1 && left != on) || (right != -1 && right != on) || (left == right) != last || (last && left != -1))
      throw Damaged(source + " is not one line of stages");
    cells[i] = uint32_t(i * (i + 1) / 2) + column, slots[i] = last ? goal_slot : cells[i];
    if (right != -1) ++column;
    if (times[i] == 0 || times[i] >= 600) throw Damaged(source + " has a wrong time");
  }
  for (size_t i = 0; i < n; ++i) {
    const uint32_t next = i < n - 1 ? slots[i + 1] : 0xFFFFFFFF, join = rows[i * 13 + 5];
    if (std::find(joins.begin(), joins.end(), join) == joins.end()) joins.push_back(join);
    uint32_t record[30] = {};
    record[1] = slots[i], record[4] = times[i], record[7] = ids[i], record[8] = i < n - 1 ? ids[i] : goal_fork;
    record[9] = record[10] = 0xFFFFFFFF, record[11] = record[12] = next, record[29] = cells[i] != slots[i] ? cells[i] + 1 : 0;
    course.insert(course.end(), std::begin(record), std::end(record));
  }
  route.Add(name + "_course", n, course);
  const size_t stage_block = route.Add(name + "_stages", n), join_block = route.Add(name + "_joins", joins.size());

  Words values;
  for (size_t i = 0; i < n; ++i) {
    const uint32_t number = rows[i * 13 + 4];
    if (number >= stages.stages.size()) throw Damaged(source + " names a stage that does not exist");
    const uint32_t record = stages.stages[number], none = stages.Word(record, 4), stage = stages.Word(record, 0);  // (none: the file number for "no file")
    const std::string code = stages.Code(record, "coli_CS_");
    if (code != set.codes[i]) throw Damaged(source + " has stage " + code + " where " + std::string(set.codes[i]) + " was expected");
    const uint32_t sections = stages.Word(record, 48) & 0xFFFF, turned = stages.Word(record, 27);
    const Words lanes = stages.Lanes(record);
    const auto& row = ranges.at(int(stage));
    if (sections < 10 || sections > 4000 || lanes.size() < 2 * 3 || row.size() > 15) throw Damaged("CSCDATA.BIN has wrong values for stage " + code);  // (as the game checks)
    Words packed;
    for (const Range& r : row) packed.push_back(uint32_t(r[0] & 0xFFFF) | uint32_t(r[1]) << 16);
    const size_t lane_block = route.Add(name + "_lanes_" + code, lanes.size() / 3, lanes);
    const size_t range_block = route.Add(name + "_ranges_" + code, row.size(), packed);
    const size_t at = values.size();
    values.insert(values.end(), {ids[i], number, Tag(code), sections});
    stages.Floats(values, record, 55, 6);
    values.insert(values.end(), {stages.Word(record, 17), turned << 16 | turned >> 16, sections * 36 / 100, sections * 72 / 100, 0,
                                 uint32_t(lanes.size() / 3), 0, uint32_t(row.size()), stages.Word(record, 14) != none ? 1u : 0u,
                                 stages.Word(record, 29) != none ? 1u : 0u});
    route.Link(stage_block, at + 14, lane_block), route.Link(stage_block, at + 16, range_block);
  }
  route.Fill(stage_block, std::move(values));

  values = {};
  for (size_t i = 0; i < joins.size(); ++i) {
    if (joins[i] >= stages.forks.size()) throw Damaged(source + " names a fork that does not exist");
    const uint32_t record = stages.forks[joins[i]];
    const bool model = stages.Word(record, 1) != stages.Word(record, 14);  // (a goal area has no road model of its own)
    const std::string code = model ? stages.Code(record, "coli_BK_") : "";
    const Words lanes = model ? stages.Lanes(record) : Words{};
    const size_t at = values.size();
    values.insert(values.end(), {kFirstJoin + uint32_t(i), joins[i], Tag(code), stages.Word(record, 48) & 0xFFFF, model ? 1u : 0u});
    stages.Floats(values, record, 49, 12);
    values.insert(values.end(), {0, uint32_t(lanes.size() / 3)});
    if (!lanes.empty()) route.Link(join_block, at + 17, route.Add(name + "_lanes_" + code, lanes.size() / 3, lanes));
  }
  route.Fill(join_block, std::move(values));
  return route.ToFile();
}

}  // namespace outrun::courses
