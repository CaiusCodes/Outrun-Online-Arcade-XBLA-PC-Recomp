// Scud Race and Daytona routes (extra_routes.h).
//
// The original Xbox OutRun 2 has seven bonus stages, 6A-6D (Scud Race) and 7A-7C (Daytona), each set one line of stages.
// This game has no numbers for them: its 66 stage numbers and 547 file numbers are fixed tables with checks all over the
// code. So while such a route runs, OutRun 2 stages without special code of their own lend theirs:
//   Scud Race 6A 6B 6C 6D = 1 LAKE, 2 INDU, 3 ALPI, 4 SNOW      Daytona 7B 7C 7A = 5 CLOU, 6 CAST, 8 FORE
// Begin puts a changed copy of each borrowed stage definition into the table at 0x8255AE20, changes the per-stage tables
// that hold section numbers, and points the borrowed stage folders at the converted ones; End puts everything back. The
// routes run as race layout 1 (OutRun 2, 5 stages), which makes the game use OutRun 2's signs, sounds and goals; the
// number of stages comes from the course file. Between the stages lie OutRun 2's own forks, whose two sides lead to the
// same next stage, and after the last one an OutRun 2 goal. Its ground and its ending are used, but it isn't drawn: the
// last stage's own road runs on behind the finish line at the same height, and the two flickered through each other.
//
// Files: resources\extra\Stage\6A holds the converted stage under the borrowed one's file names (cs_CS_LAKE_smt.sz),
// because the file system follows a link for the folder of a file only and then looks for the name in there.
//
// The course file (resources\extra\Scripts\csc_data_scud.bin, made from the player's copy) has the course in the game's
// own format, which the game loads itself, and the values of the stage definitions, which are read here
// (tools/scud_routes/build_routes.py describes the layout).
//
// Results: the game would file a finished route under OutRun 2's goals and show OutRun 2's course map and ranking after
// the ending. These routes go from the ending straight to "Game Over" instead; KeepSaved is the second lock: the rankings
// in the save stay as they were.
#include "generated/default/outrun_init.h"
#include "extra_records.h"
#include "extra_routes.h"
#include <rex/cvar.h>
#include <rex/filesystem/vfs.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include "win32_compat.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <fstream>
#include <optional>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

REXCVAR_DEFINE_STRING(extra_or2_image, "", "OutRun",
                      "Your own OutRun 2 (Xbox) disc image. Setup made the Scud Race and Daytona stages from it, and its "
                      "songs play from it");

namespace outrun::extra::routes {
namespace {
constexpr uint32_t kDefinitions = 0x8255AE20, kDefinitionSize = 0x98;  // 66 pointers to stage definitions
constexpr uint32_t kForks = 0x8255AF28;      // pointers to the definitions of forks and goal areas; +4 the model's file
constexpr uint32_t kForkModel = 0x828510EC;  // the file of the fork or goal area that is loaded
constexpr uint32_t kNoStage = 66, kNoFile = 547;
constexpr uint32_t kLayout = 0x82817138;
// Per-stage tables with section numbers of the borrowed stage; the row is the stage number.
constexpr uint32_t kSplits = 0x82097860;                                   // u16 x 2: where split 1 and 2 are
constexpr uint32_t kRanges = 0x8207CA18;                                   // 16 x {i16 first, i16 last}, -1 ends
constexpr std::array<uint32_t, 2> kOtherRanges = {0x820616F8, 0x82060678};  // the same, for things OutRun 2 lacks
constexpr uint32_t kExtraPart = 0x820797E0;                                // u32: one more object part of the stage
constexpr uint32_t kEndSign = 0x82079D18;                                   // u32 x 5: object part of the sign at the stage's end
constexpr uint32_t kPlaces = 0x8255AD18;                                   // pointers to {stage, area, section, ...}
// Results of the race: times by [stage of the race * 4 + split], kept twice (exact and as shown).
constexpr uint32_t kTimes = 0x828517A8, kShownTimes = 0x82851898, kGoalReached = 0x8285160B, kTimedStage = 0x82851A68;

struct RouteStage { const char* borrowed; const char* code; uint32_t id; const char* name; };
struct Route {
  CourseSet set;
  const char* folder;    // in the game's Scripts\bin, a link to resources\extra\Scripts
  const char* course;    // the course file and its blocks
  const char* manifest;  // in resources\extra, written last
  const char* header;    // its first line
  uint32_t goal;         // the goal area its course file ends with (build_routes.py, GOAL_FORKS)
  std::vector<RouteStage> stages;
};
const std::array<Route, 2> kRoutes = {{
    {CourseSet::kScudRace, "scud", "csc_data_scud", "scud-manifest.txt", "OutRun2 Xbox Scud Race v1", 10,
     {{"LAKE", "6A", 1, "Scud Race 1"}, {"INDU", "6B", 2, "Scud Race 2"}, {"ALPI", "6C", 3, "Scud Race 3"},
      {"SNOW", "6D", 4, "Scud Race 4"}}},
    {CourseSet::kDaytona, "daytona", "csc_data_daytona", "daytona-manifest.txt", "OutRun2 Xbox Daytona v1", 13,
     {{"CLOU", "7B", 5, "Daytona 1"}, {"CAST", "7C", 6, "Daytona 2"}, {"FORE", "7A", 8, "Daytona 3"}}},
}};
const Route* Find(CourseSet set) {
  for (const auto& route : kRoutes)
    if (route.set == set) return &route;
  return nullptr;
}

std::atomic<const Route*> g_active{nullptr};
bool Same(const std::string& a, const char* b) { return _stricmp(a.c_str(), b) == 0; }
std::vector<std::pair<uint32_t, uint32_t>> g_saved;         // guest words changed by Begin: address, old value
std::vector<std::pair<std::string, std::string>> g_links;   // folder of the game -> folder in resources\extra

// The part of the course file the game does not read itself (build_routes.py, STAGE).
struct StageValues {
  uint32_t id = 0, sections = 0, word_3c = 0, word_5c = 0, split1 = 0, split2 = 0;
  std::array<uint32_t, 6> start{};  // position and heading, float bits
  bool has_objects = false;
  std::vector<std::pair<uint16_t, uint16_t>> lanes;  // section, lanes; section 0xFFFF ends
  std::vector<std::pair<int16_t, int16_t>> ranges;
};

// A course script file: u32 blocks, u32 links, links x {where, target}, blocks x {name hash, count, offset}, data;
// little-endian, offsets from the start of the file.
class CourseFile {
 public:
  bool Load(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    data_.assign(std::istreambuf_iterator<char>(file), {});
    if (data_.size() < 8) return false;
    blocks_ = Word(0);
    links_ = Word(4);
    return blocks_ < 1000 && links_ < 10000 && 8 + 8ull * links_ + 12ull * blocks_ <= data_.size();
  }
  uint32_t Word(uint32_t at) const {
    if (at > data_.size() || data_.size() - at < 4) {
      bad_ = true;
      return 0;
    }
    uint32_t value;
    std::memcpy(&value, data_.data() + at, 4);
    return value;
  }
  bool Block(std::string_view name, uint32_t& offset, uint32_t& count) const {
    uint32_t hash = 0;
    for (const char c : name) hash = hash * 131 + uint8_t(c >= 'a' && c <= 'z' ? c - 32 : c);
    for (uint32_t i = 0; i < blocks_; ++i) {
      const uint32_t at = 8 + 8 * links_ + 12 * i;
      if (Word(at) != hash) continue;
      count = Word(at + 4);
      offset = Word(at + 8);
      return true;
    }
    return false;
  }
  uint32_t Link(uint32_t where) const {  // 0 = none
    for (uint32_t i = 0; i < links_; ++i)
      if (Word(8 + 8 * i) == where) return Word(12 + 8 * i);
    return 0;
  }
  bool bad() const { return bad_; }

 private:
  std::vector<char> data_;
  uint32_t blocks_ = 0, links_ = 0;
  mutable bool bad_ = false;
};

// Returns what is wrong, or nothing.
std::optional<std::string> ReadValues(const Route& route, const std::filesystem::path& extra, std::vector<StageValues>& out) {
  CourseFile file;
  const std::string name = route.course;
  if (!file.Load(extra / "Scripts" / (name + ".bin"))) return "Scripts\\" + name + ".bin can't be read";
  uint32_t at = 0, count = 0;
  if (!file.Block(name + "_stages", at, count) || count != route.stages.size()) return name + " has no stage values";
  for (uint32_t i = 0; i < count; ++i, at += 80) {
    StageValues v;
    v.id = file.Word(at);
    v.sections = file.Word(at + 12);
    for (uint32_t k = 0; k < 6; ++k) v.start[k] = file.Word(at + 16 + 4 * k);
    v.word_3c = file.Word(at + 40);
    v.word_5c = file.Word(at + 44);
    v.split1 = file.Word(at + 48);
    v.split2 = file.Word(at + 52);
    const uint32_t lanes = file.Link(at + 56), lane_count = file.Word(at + 60);
    const uint32_t ranges = file.Link(at + 64), range_count = file.Word(at + 68);
    v.has_objects = file.Word(at + 72) != 0;
    if (v.id != route.stages[i].id || !lanes || lane_count < 2 || lane_count > 256 || range_count > 15 ||
        v.sections < 10 || v.sections > 4000)
      return name + ": stage " + std::to_string(i + 1) + " has wrong values";
    for (uint32_t k = 0; k < lane_count; ++k)
      v.lanes.emplace_back(uint16_t(file.Word(lanes + 12 * k)), uint16_t(file.Word(lanes + 12 * k + 4)));
    if (v.lanes.back().first != 0xFFFF) return name + ": a lane table has no end";
    for (uint32_t k = 0; ranges && k < range_count; ++k) {
      const uint32_t pair = file.Word(ranges + 4 * k);
      v.ranges.emplace_back(int16_t(pair & 0xFFFF), int16_t(pair >> 16));
    }
    out.push_back(std::move(v));
  }
  if (file.bad()) return name + ".bin is cut short";
  return {};
}

void Write(uint8_t* base, uint32_t address, uint32_t value) {
  const uint32_t old = REX_LOAD_U32(address);
  if (old == value) return;
  g_saved.emplace_back(address, old);
  REX_STORE_U32(address, value);
}

// The game's constants (0x82000000-0x820FFFFF) are read-only: the tables above become writable, once.
bool Unlock(rex::memory::Memory* memory) {
  static const bool done = [&] {
    constexpr std::array<std::pair<uint32_t, uint32_t>, 6> tables = {{{kSplits, 4}, {kRanges, 64}, {kOtherRanges[0], 64},
                                                                      {kOtherRanges[1], 64}, {kExtraPart, 4}, {kEndSign, 20}}};
    for (const auto& [address, row] : tables) {
      auto* heap = memory->LookupHeap(address);
      if (!heap || !heap->Protect(address, row * kNoStage,
                                  rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite))
        return false;
    }
    return true;
  }();
  return done;
}
}  // namespace

bool IsRoute(CourseSet set) { return Find(set) != nullptr; }
bool Active() { return g_active.load() != nullptr; }
// True while the goal area behind Scud Race's or Daytona's last stage is loaded.
bool HideGoalArea(uint8_t* base) {
  const Route* route = g_active.load();
  return route && REX_LOAD_U32(kForkModel) == REX_LOAD_U32(REX_LOAD_U32(kForks + route->goal * 4) + 4);
}
const char* CourseName() {
  const auto* route = g_active.load();
  return route ? route->course : "";
}
std::string CourseFileName() {
  const auto* route = g_active.load();
  return route ? std::string(route->folder) + "\\" + route->course : std::string();
}
std::string StageCode(const std::string& borrowed) {
  if (const auto* route = g_active.load())
    for (const auto& stage : route->stages)
      if (Same(borrowed, stage.borrowed)) return stage.code;
  return {};
}
const char* StageName(const std::string& borrowed, int& number) {
  if (const auto* route = g_active.load())
    for (size_t i = 0; i < route->stages.size(); ++i)
      if (Same(borrowed, route->stages[i].borrowed)) {
        number = int(i) + 1;
        return route->stages[i].name;
      }
  return nullptr;
}

bool Available(CourseSet set, const std::filesystem::path& extra) {
  static std::array<std::optional<bool>, 2> known;
  const auto* route = Find(set);
  if (!route) return false;
  auto& answer = known[size_t(route - kRoutes.data())];
  if (answer) return *answer;
  answer = false;
  std::error_code error;
  if (!std::filesystem::exists(extra / route->manifest, error)) return false;  // (the normal case: nothing added)
  std::set<std::string> folders;
  auto problem = CheckManifest(extra, route->manifest, route->header, folders);
  for (const auto& stage : route->stages)
    if (!problem && !folders.contains(stage.code)) problem = std::string("no files for stage ") + stage.code;
  std::vector<StageValues> values;
  if (!problem) problem = ReadValues(*route, extra, values);
  if (problem) REXLOG_WARN("Extra courses: {} is off: {}", CourseSetName(set), *problem);
  else REXLOG_INFO("Extra courses: {} is complete in resources\\extra", CourseSetName(set));
  answer = !problem;
  return *answer;
}

// The stages of the race that starts, and guest memory for their copies (kept for the session): a definition and a lane
// table a stage, and one empty list of places. (main thread)
static std::vector<StageValues> g_values;
static std::array<uint32_t, 2> g_blocks{};

bool Ready(CourseSet set) {
  const auto* route = Find(set);
  if (!route) return false;
  auto* kernel = rex::system::kernel_state();
  g_values.clear();
  auto problem = kernel && kernel->file_system() ? ReadValues(*route, ExtraDir(), g_values) : std::optional<std::string>("no file system");
  if (!problem && !Unlock(kernel->memory())) problem = "tables are read-only";
  auto& block = g_blocks[size_t(route - kRoutes.data())];
  if (!problem && !block) {
    uint32_t size = 16;
    for (const auto& v : g_values) size += kDefinitionSize + uint32_t(v.lanes.size()) * 4;
    block = kernel->memory()->SystemHeapAlloc(size);
    if (!block) problem = "no memory";
  }
  if (problem) REXLOG_ERROR("Extra courses: {} can't start: {}", CourseSetName(set), *problem);
  return !problem;
}

void Begin(uint8_t* base, CourseSet set) {
  const auto* route = Find(set);
  if (!route || g_active.load() == route) return;  // (a retry, or the game asks again until the file is there)
  End(base);
  auto* files = rex::system::kernel_state()->file_system();
  const auto& values = g_values;
  const uint32_t block = g_blocks[size_t(route - kRoutes.data())];
  uint32_t at = block + 16;
  for (uint32_t i = 0; i < 4; ++i) REX_STORE_U32(block + i * 4, kNoStage);

  for (const auto& v : values) {
    const uint32_t original = REX_LOAD_U32(kDefinitions + v.id * 4), copy = at;
    at += kDefinitionSize;
    const uint32_t lanes = at;
    for (const auto& [section, count] : v.lanes) {
      REX_STORE_U32(at, uint32_t(section) << 16 | count);
      at += 4;
    }
    for (uint32_t i = 0; i < kDefinitionSize; i += 4) REX_STORE_U32(copy + i, REX_LOAD_U32(original + i));
    REX_STORE_U32(copy + 0x30, 0);  // no hidden-parts files: these stages never had any
    REX_STORE_U32(copy + 0x34, 0);
    if (!v.has_objects) REX_STORE_U32(copy + 0x38, kNoFile);
    REX_STORE_U32(copy + 0x3C, v.word_3c);
    REX_STORE_U32(copy + 0x5C, v.word_5c);
    REX_STORE_U32(copy + 0x68, 0);  // the game's standard traffic
    REX_STORE_U32(copy + 0x6C, 0);
    REX_STORE_U32(copy + 0x70, 0);
    REX_STORE_U32(copy + 0x74, lanes);
    REX_STORE_U32(copy + 0x7C, v.sections << 16 | v.sections);
    for (uint32_t i = 0; i < 6; ++i) REX_STORE_U32(copy + 0x80 + i * 4, v.start[i]);

    Write(base, kDefinitions + v.id * 4, copy);
    Write(base, kSplits + v.id * 4, v.split1 << 16 | v.split2);
    for (uint32_t i = 0; i < 16; ++i)
      Write(base, kRanges + v.id * 64 + i * 4,
            i < v.ranges.size() ? uint32_t(uint16_t(v.ranges[i].first)) << 16 | uint16_t(v.ranges[i].second) : ~0u);
    for (const uint32_t table : kOtherRanges) Write(base, table + v.id * 64, ~0u);
    Write(base, kExtraPart + v.id * 4, ~0u);
    Write(base, kEndSign + v.id * 20, ~0u);
    Write(base, kPlaces + v.id * 4, block);
  }

  // A borrowed folder that is itself a link (the player has the OutRun 2 stages too) steps aside meanwhile.
  for (const auto& stage : route->stages) {
    LinkStage(files, stage.borrowed, false);
    g_links.emplace_back(std::string(kGameDevice) + "\\Stage\\" + stage.borrowed,
                         std::string(kExtraDevice) + "\\Stage\\" + stage.code);
  }
  g_links.emplace_back(std::string(kGameDevice) + "\\Scripts\\bin\\" + route->folder, std::string(kExtraDevice) + "\\Scripts");
  for (const auto& [from, to] : g_links) files->RegisterSymbolicLink(from, to);
  g_active = route;
  REXLOG_INFO("Extra courses: {} on: {} stages, {} folders, {} table entries", CourseSetName(set), values.size(),
              g_links.size(), g_saved.size());
}

void End(uint8_t* base) {
  const auto* route = g_active.exchange(nullptr);
  if (!route) return;
  for (auto it = g_saved.rbegin(); it != g_saved.rend(); ++it) REX_STORE_U32(it->first, it->second);
  g_saved.clear();
  auto* files = rex::system::kernel_state()->file_system();
  for (const auto& link : g_links) files->UnregisterSymbolicLink(link.first);
  g_links.clear();
  for (const auto& stage : route->stages) LinkStage(files, stage.borrowed, true);
  REXLOG_INFO("Extra courses: {} off", CourseSetName(route->set));
}

// sub_8212BCC0: takes the time at each split. Ten functions read the final time of a 5-stage race where the fifth
// stage's last split is; a shorter route puts it there itself.
void KeepFinalTime(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  original(ctx, base);
  if (!Active() || REX_LOAD_U8(kGoalReached) != 1) return;
  const uint32_t stage = REX_LOAD_U32(kTimedStage);
  if (stage >= 4) return;
  for (const uint32_t table : {kTimes, kShownTimes}) {
    const uint32_t time = REX_LOAD_U32(table + (stage * 4 + 2) * 4), last = table + (4 * 4 + 2) * 4;
    if (time != ~0u && REX_LOAD_U32(last) == ~0u) REX_STORE_U32(last, time);
  }
}

// sub_821304A8: the rankings of the results screens go into the save. After one of these routes the save's own go back
// into the screens instead (sub_821306C8). The same after a race in reverse, which has nothing of its own in the save.
void KeepSaved(PPCContext& ctx, uint8_t* base, PPCFunc* original, PPCFunc* reload) {
  if (RaceReverse()) return records::Restore(ctx, base, "the results are not saved");
  const CourseSet set = RaceCourseSet();
  if (!IsRoute(set) || REX_LOAD_U32(kLayout) != 1) {  // (the layout: a later multiplayer race has another one)
    original(ctx, base);
    return;
  }
  REXLOG_INFO("Extra courses: {}: the result is not saved with OutRun 2's records", CourseSetName(set));
  reload(ctx, base);
}
}  // namespace outrun::extra::routes

REX_HOOK_RAW(sub_8212BCC0) { outrun::extra::routes::KeepFinalTime(ctx, base, __imp__sub_8212BCC0); }

// Names. The game has none for these stages and would show the borrowed ones', and both sides of a fork lead to the same
// next stage. So during such a route it shows no names, no signs over the road and no "easy" or "hard" at a fork.
namespace outrun::extra::routes {
namespace {
constexpr uint32_t kNoForkSign = 0x828BF806;   // u8: 1 = no sign over the road at the fork (the game's own, for goals)
constexpr uint32_t kGoalListName = 0x2C004D;   // sprite: a stage's picture and name in the list at the goal
constexpr uint32_t kGoalListRow = 0x2C0013;    // sprite: a row of that list, always five, each followed by "Stage 1"-"Stage 5"
constexpr uint32_t kGoalListLabels = 0x820C5CD8;  // u32[15]: the sprites "Stage 1"-"Stage 15"
constexpr uint32_t kStageDone = 0x828519FC;    // u8[15]: this stage of the race is finished
bool g_no_difficulty = false;                  // (main thread)
int g_goal_row = -1;                           // rows begun in the list being drawn; -1 = not in it (main thread)

// At the goal the game marks the fifth stage as finished (sub_8212B968), so the last one of a shorter route would keep the
// bar with "63%" instead of its time. The list counts the finished stages first, to know how many rows it has, then draws
// the rows' lines, then the times: the mark is set between the first two and taken back after the list.
uint32_t g_marked = 0;  // (main thread)
void ShowLastTime(uint8_t* base, size_t last) {
  if (last >= 4 || REX_LOAD_U8(kGoalReached) != 1 || REX_LOAD_U8(kStageDone + uint32_t(last))) return;
  g_marked = kStageDone + uint32_t(last);
  REX_STORE_U8(g_marked, 1);
}

// Whether the list at the goal shows this sprite: no names, and no rows for stages the route doesn't have.
bool ShowInGoalList(uint8_t* base, uint32_t sprite) {
  if (sprite == kGoalListName) return false;
  const auto* route = g_active.load();
  if (g_goal_row < 0 || !route) return true;
  if (sprite == kGoalListRow && ++g_goal_row == 1) ShowLastTime(base, route->stages.size() - 1);
  const bool row = sprite == kGoalListRow ||
                   (g_goal_row > 0 && g_goal_row <= 5 && sprite == REX_LOAD_U32(kGoalListLabels + (g_goal_row - 1) * 4));
  return !row || g_goal_row <= int(route->stages.size());
}
}  // namespace
}  // namespace outrun::extra::routes

// sub_8217B9E8: "Next Stage" with the picture and name of the stage behind the fork.
REX_HOOK_RAW(sub_8217B9E8) {
  if (!outrun::extra::routes::Active()) __imp__sub_8217B9E8(ctx, base);
}
// sub_82125D40: draws a fork or a goal area (only draws it: its ground, collision and trigger are elsewhere).
REX_HOOK_RAW(sub_82125D40) {
  using namespace outrun::extra::routes;
  if (!Active()) return __imp__sub_82125D40(ctx, base);
  if (HideGoalArea(base)) return;
  const uint8_t was = REX_LOAD_U8(kNoForkSign);
  REX_STORE_U8(kNoForkSign, 1);
  __imp__sub_82125D40(ctx, base);
  REX_STORE_U8(kNoForkSign, was);
}
// sub_8213D138: what the game says and shows in a fork; sub_8213F848: how hard the next stage is (0 = say nothing).
REX_HOOK_RAW(sub_8213D138) {
  using namespace outrun::extra::routes;
  g_no_difficulty = Active();
  __imp__sub_8213D138(ctx, base);
  g_no_difficulty = false;
}
REX_HOOK_RAW(sub_8213F848) {
  if (outrun::extra::routes::g_no_difficulty) ctx.r3.u64 = 0;
  else __imp__sub_8213F848(ctx, base);
}
// sub_82104B38: draws a sprite; sub_821A8AD8: the list of stages and times at the goal.
REX_HOOK_RAW(sub_82104B38) {
  if (!outrun::extra::routes::Active() || outrun::extra::routes::ShowInGoalList(base, ctx.r3.u32)) __imp__sub_82104B38(ctx, base);
}
REX_HOOK_RAW(sub_821A8AD8) {
  outrun::extra::routes::g_goal_row = outrun::extra::routes::Active() ? 0 : -1;
  __imp__sub_821A8AD8(ctx, base);
  outrun::extra::routes::g_goal_row = -1;
  if (const auto marked = std::exchange(outrun::extra::routes::g_marked, 0)) REX_STORE_U8(marked, 0);
}
REX_HOOK_RAW(sub_821304A8) { outrun::extra::routes::KeepSaved(ctx, base, __imp__sub_821304A8, __imp__sub_821306C8); }
// sub_82156F50: runs the course map after the ending, then picks the next screen: 26 = ranking, 27 = "Game Over" (what the
// game itself does in modes without a ranking).
REX_HOOK_RAW(sub_82156F50) {
  constexpr uint32_t kNext = 0x82817144, kGo = 0x82817151;
  const uint32_t layout = REX_LOAD_U32(0x82817138);
  const bool route = outrun::extra::routes::Active() && layout == 1;
  // (In reverse: the map of five stages is right, each stage is where it always is, but no ranking follows. The one of 15
  // stages is a picture with its start at the first stage, where a race in reverse ends: left out.)
  const bool other_way = outrun::extra::RaceReverse() && (layout == 2 || layout == 3);
  if (!route && !other_way) {
    __imp__sub_82156F50(ctx, base);
    if (outrun::extra::RaceReverse() && REX_LOAD_U8(kGo) == 1 && REX_LOAD_U32(kNext) == 26) REX_STORE_U32(kNext, 27);
    return;
  }
  REX_STORE_U32(kNext, 27);
  REX_STORE_U8(kGo, 1);
}
