// Extra courses: which course set a race uses, and where its stages are read from (extra_courses.h).
//
// The game is built on OutRun 2006's engine and still has both of its course sets. The global at 0x82817138 picks one:
//   0 csc_data_cvt      the original 15 stages (ids 15-29), 5 a race
//   1 csc_data_2        OutRun 2's 15 stages (ids 0-14), 5 a race
//   2 csc_data_cvt_ren  the original stages, all 15 in one race
//   3 csc_data_2_ren    OutRun 2's stages, all 15 in one race
// Every single player race starts in sub_82184460, which reads it for the chosen mode from a table of 12-byte entries at
// 0x8255C764 (race type, layout, id) that only ever says 0 or 2. The course data, signs, sound and end scenes for 1 and
// 3 ship with the game; only the Stage folders are missing. So with the OutRun 2 set chosen, sub_82184460 runs with 1
// instead of 0 (3 instead of 2) in that entry, and the 15 Stage folders come from resources\extra, where Setup put them
// (setup/portable/Or2Converter.cs). Multiplayer races take another path and are never changed.
//
// Scud Race and Daytona run as layout 1 too, with a course file and stage values of their own: extra_routes.cpp. They
// only fit the 5-stage OutRun mode, so every mode chosen for them becomes that one.
//
// Records: the game keeps its rankings and ghosts by layout, and its leaderboards have no board for OutRun 2 (board to
// view table 0x8209C318: views only for the original goals), so nothing of the original set is overwritten. The one
// exception is the play counters (48 bytes a layout from 0x82851BC0): the fourth layout's run over the first entries of
// the original ranking at 0x82851C4C. KeepRanking below puts those back.
//
// Achievements: the game keeps 12 flags at 0x82A66448 (earned) and their progress at 0x82A66460, which it saves as the
// 4-byte profile setting 0x63E83FFD: byte 1 bits 3-7 goals A-E reached, bits 0-2 online wins in a row; byte 2 bits 1-6
// single player races finished (50 = achievement), bit 7 an online race is running. It would count races on the extra
// courses too, where a goal can be nearer than on the original ones. They count for the original courses only.
#include "generated/default/outrun_init.h"
#include "extra_courses.h"
#include "extra_records.h"
#include "extra_reverse.h"
#include "extra_routes.h"
#include "extra_voices.h"
#include "player_log.h"
#include <rex/cvar.h>
#include <rex/filesystem/devices/host_path_device.h>
#include <rex/filesystem/vfs.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include "win32_compat.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <system_error>

REXCVAR_DEFINE_INT32(outrun_course_set, 0, "OutRun",
                     "Course set for single player races: 0 Original, 1 OutRun 2, 2 Scud Race, 3 Daytona. The extra sets "
                     "need the files that Setup makes from your own copy of the game")
    .range(0, 3);
REXCVAR_DEFINE_BOOL(outrun_test_course_or2, false, "OutRun",
                    "Test: every single player race uses the OutRun 2 course set, also without resources\\extra "
                    "(stage folders in assets\\Stage)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(outrun_test_reverse, 0, "OutRun",
                     "Test: 1 = the session starts with the courses in reverse, 2 = only its first race is; never set in a release")
    .range(0, 2)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace outrun::extra {
namespace {
// Stage folder names by the game's stage id; 0-14 are OutRun 2's.
constexpr std::array<const char*, 30> kCodes = {
    "PALM", "LAKE", "INDU", "ALPI", "SNOW", "CLOU", "CAST", "GHOS", "FORE", "DESE", "TULI", "METR", "RUIN", "CAPE", "IMPE",
    "BEAC", "SEQU", "NIAG", "LASV", "ALAS", "GRAN", "SANF", "AMAZ", "MACH", "YOSE", "MAYA", "NEWY", "PRIN", "FLOR", "EAST"};
constexpr size_t kOr2Stages = 15;
constexpr const char* kOr2Header = "OutRun2 C2C import v1";
constexpr uint32_t kReverse = reverse::kFirst;
constexpr const char* kReverseEnding = reverse::kEnding;

constexpr uint32_t kLayout = 0x82817138, kModeTable = 0x8255C764, kOnline = 0x828BF9CD;
constexpr uint32_t kStageTable = 0x828BF7F8, kStageCount = 0x828BF800;
constexpr uint32_t kTimeLeft = 0x82851A70;  // of the race, 1/60 s
constexpr uint32_t kDefinitions = 0x8255AE20;  // pointers to the stage definitions, by stage id
constexpr uint32_t kRecord = reverse::kRecord;

std::atomic<int> g_race_set{0};
std::atomic<bool> g_race_reverse{false}, g_race_all{false};
bool g_mapped = false;  // the OutRun 2 stages come from resources\extra
bool g_loading_route = false;  // sub_82129240 is loading the course file of a Scud Race or Daytona route
bool g_loading_reverse = false;  // sub_82129240 is loading the course of a race in reverse
bool g_starting = false;  // sub_82184460 is starting a race
std::atomic<bool> g_reverse{false};  // the menu's choice

std::filesystem::path ResourcesDir() {
  wchar_t exe[32768] = {};
  GetModuleFileNameW(nullptr, exe, 32768);
  return std::filesystem::path(exe).parent_path();
}
std::filesystem::path Utf8Path(std::string text) {
#if !defined(_WIN32)
  std::replace(text.begin(), text.end(), char(92), '/');
#endif
  return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

}  // namespace

std::filesystem::path ExtraDir() { return ResourcesDir() / "extra"; }

std::optional<std::string> CheckManifest(const std::filesystem::path& extra, const std::string& name,
                                         const std::string& header, std::set<std::string>& stages) {
  std::ifstream manifest(extra / name, std::ios::binary);
  if (!manifest) return "no " + name;
  std::string line;
  const auto next = [&] {
    if (!std::getline(manifest, line)) return false;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return true;
  };
  if (!next() || line != header) return name + " is from another version";
  while (next()) {
    if (line.empty()) continue;
    const size_t tab = line.find('\t'), tab2 = tab == std::string::npos ? tab : line.find('\t', tab + 1);
    uint64_t size = 0;
    if (tab2 == std::string::npos ||
        std::from_chars(line.data() + tab + 1, line.data() + tab2, size).ptr != line.data() + tab2)
      return name + " has a bad line";
    const std::string file = line.substr(0, tab);
    std::error_code error;
    const auto actual = std::filesystem::file_size(extra / Utf8Path(file), error);
    if (error || actual != size) return file + (error ? " is missing" : " has another size");
    if (const size_t end = file.find('/', 6); file.compare(0, 6, "Stage/") == 0 && end != std::string::npos)
      stages.insert(file.substr(6, end - 6));
  }
  return {};
}

void LinkStage(rex::filesystem::VirtualFileSystem* files, const std::string& code, bool on) {
  if (!g_mapped) return;
  const std::string folder = "\\Stage\\" + code;
  if (on) files->RegisterSymbolicLink(kGameDevice + folder, kExtraDevice + folder);
  else files->UnregisterSymbolicLink(kGameDevice + folder);
}

namespace {
// A manifest of 15 stages, the first one kCodes[first]: all of them there, or not (said in the log). No manifest is the normal
// case: nothing added.
bool StageFiles(const char* what, const char* name, const char* header, size_t first, const char* ending) {
  const auto extra = ExtraDir();
  std::error_code error;
  if (!std::filesystem::exists(extra / name, error)) return false;
  std::set<std::string> stages;
  auto problem = CheckManifest(extra, name, header, stages);
  for (size_t i = first; i < first + kOr2Stages && !problem; ++i)
    if (!stages.contains(std::string(kCodes[i]) + ending)) problem = std::string("no files for stage ") + kCodes[i] + ending;
  if (problem) REXLOG_WARN("Extra courses: {} is off: {}", what, *problem);
  else REXLOG_INFO("Extra courses: {} is complete in resources\\extra", what);
  return !problem;
}

bool Or2Files() {
  static const bool available = StageFiles("OutRun 2", "or2-manifest.txt", kOr2Header, 0, "");
  return available;
}
// The reverse stages use the sky of the normal ones, so OutRun 2's need those too. (The original ones are in the game.)
bool Or2ReverseFiles() {
  static const bool available = Or2Files() && StageFiles("OutRun 2 in reverse", "or2-reverse-manifest.txt",
                                                         "OutRun2 C2C reverse import v1", 0, kReverseEnding);
  return available;
}
bool OriginalReverseFiles() {
  static const bool available = StageFiles("Original in reverse", "original-reverse-manifest.txt",
                                           "OutRun Online C2C reverse import v1", kOr2Stages, kReverseEnding);
  return available;
}

const char* LayoutName(uint32_t layout) {
  constexpr const char* names[] = {"original", "OutRun 2", "original, 15 continuous", "OutRun 2, 15 continuous"};
  return layout < 4 ? names[layout] : "?";
}
// The layout the chosen set has for one of the original ones, or the same.
uint32_t LayoutFor(CourseSet set, uint32_t original) {
  if (set == CourseSet::kOriginal) return original;
  if (routes::IsRoute(set)) return 1;
  return original == 0 ? 1u : original == 2 ? 3u : original;
}
}  // namespace

const char* CourseSetName(CourseSet set) {
  switch (set) {
    case CourseSet::kOutRun2: return "OutRun 2";
    case CourseSet::kScudRace: return "Scud Race";
    case CourseSet::kDaytona: return "Daytona";
    default: return "Original";
  }
}

bool CourseSetAvailable(CourseSet set) {
  switch (set) {
    case CourseSet::kOriginal: return true;
    case CourseSet::kOutRun2: return REXCVAR_GET(outrun_test_course_or2) || Or2Files();
    default: return routes::Available(set, ExtraDir());
  }
}

CourseSet GetCourseSet() {
  if (REXCVAR_GET(outrun_test_course_or2)) return CourseSet::kOutRun2;
  const auto set = CourseSet(std::clamp(int(REXCVAR_GET(outrun_course_set)), 0, 3));
  return CourseSetAvailable(set) ? set : CourseSet::kOriginal;
}

void SetCourseSet(CourseSet set) {
  REXLOG_INFO("Extra courses: course set {} chosen{}", CourseSetName(set), CourseSetAvailable(set) ? "" : " (files missing)");
  REXCVAR_SET(outrun_course_set, int(set));
}

bool ReverseAvailable(CourseSet set) {
  if (set == CourseSet::kOriginal) return OriginalReverseFiles();
  return set == CourseSet::kOutRun2 && Or2ReverseFiles();
}
bool GetReverse() {
  [[maybe_unused]] static const bool test = [] {
    if (REXCVAR_GET(outrun_test_reverse)) g_reverse = true;
    return true;
  }();
  return g_reverse && ReverseAvailable(GetCourseSet());
}
void SetReverse(bool on) {
  if (g_reverse.exchange(on) != on) REXLOG_INFO("Extra courses: {} direction chosen", on ? "reverse" : "normal");
}
bool RaceReverse() { return g_race_reverse; }
bool RaceAllStages() { return g_race_all; }
CourseSet RaceCourseSet() { return CourseSet(g_race_set.load()); }

std::filesystem::path StageDir(const std::string& code) {
  if (const auto own = routes::StageCode(code); !own.empty()) return ExtraDir() / "Stage" / own;
  const bool extra = code.ends_with(kReverseEnding) ||
                     (g_mapped && std::find(kCodes.begin(), kCodes.begin() + kOr2Stages, code) != kCodes.begin() + kOr2Stages);
  return ResourcesDir() / (extra ? "extra" : "assets") / "Stage" / code;
}

void Startup(rex::Runtime* runtime) {
  auto* files = runtime ? runtime->file_system() : nullptr;
  const bool or2 = Or2Files(), others = CourseSetAvailable(CourseSet::kScudRace) | CourseSetAvailable(CourseSet::kDaytona);
  const bool original_reverse = OriginalReverseFiles();
  if (!files || (!or2 && !others && !original_reverse)) return;
  auto device = std::make_unique<rex::filesystem::HostPathDevice>(kExtraDevice, ResourcesDir() / "extra", true);
  if (!device->Initialize() || !files->RegisterDevice(std::move(device))) {
    REXLOG_ERROR("Extra courses: resources\\extra can't be opened");
    return;
  }
  // The game opens game:\Stage\PALM\...; the file system follows links until none fits, so a link from the game
  // device's folder to ours is enough. No original stage's name starts with one of these.
  g_mapped = or2;
  for (size_t i = 0; i < kOr2Stages; ++i) LinkStage(files, kCodes[i], true);
  if (or2) voices::Startup(files, kGameDevice, runtime->cache_root());
  // (A link counts for every path that starts like it: OutRun 2's reach their reverse folders, \Stage\PALM_R, too.)
  if (original_reverse)
    for (size_t i = kOr2Stages; i < kCodes.size(); ++i) {
      const std::string folder = std::string("\\Stage\\") + kCodes[i] + kReverseEnding;
      files->RegisterSymbolicLink(kGameDevice + folder, kExtraDevice + folder);
    }
}

// Called by the hooks at the end of the file.
// The race in reverse is over: everything is the normal direction's again.
void EndReverse(PPCContext& ctx, uint8_t* base) {
  if (!g_race_reverse) return;
  records::End(ctx, base);
  g_race_reverse = false;
}

// sub_82184460: a single player race starts (mode 0 OutRun, 1 Heart Attack, 2 Time Attack, 3 OutRun and 4 Time Attack
// over 15 stages).
void StartRace(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  uint32_t mode = ctx.r5.u32;
  EndReverse(ctx, base);
  g_race_all = mode == 3 || mode == 4;
  if (mode > 4) {
    g_race_set = 0;
    original(ctx, base);
    return;
  }
  const bool online = REX_LOAD_U8(kOnline) != 0;
  CourseSet set = online ? CourseSet::kOriginal : GetCourseSet();
  if (routes::IsRoute(set) && !routes::Ready(set)) set = CourseSet::kOriginal;  // (without the route its files are missing)
  if (routes::IsRoute(set) && mode != 0) {
    REXLOG_INFO("Extra courses: {} has no mode {}: OutRun mode instead", CourseSetName(set), mode);
    ctx.r5.u64 = mode = 0;
  }
  const uint32_t entry = kModeTable + mode * 12, was = REX_LOAD_U32(entry + 4);
  const uint32_t layout = LayoutFor(set, was);
  g_race_set = int(layout == was ? CourseSet::kOriginal : set);
  // Only OutRun mode, with five or 15 stages, has a reverse direction. Time Attack is driven against the record and its ghost,
  // and reverse has neither. In Heart Attack the girlfriend's requests are laid out along the road for the normal direction
  // (0x8208DA88, 41 a course set), and the game takes the ids of the stages in reverse for other stages' special requests.
  const bool has_reverse = mode == 0 || mode == 3, reverse = !online && GetReverse();
  if (reverse && !has_reverse) REXLOG_INFO("Extra courses: mode {} has no reverse: the normal direction instead", mode);
  g_race_reverse = reverse && has_reverse;
  REXLOG_INFO("Extra courses: race start, mode {}, race type {}, course set {}{}: layout {} ({}), was {}{}", mode,
              REX_LOAD_U32(entry), CourseSetName(set), g_race_reverse ? " (reverse)" : "", layout, LayoutName(layout), was,
              online ? ", online" : "");
  if (layout != was) REX_STORE_U32(entry + 4, layout);
  if (g_race_reverse) records::Begin(base);
  g_starting = true;
  original(ctx, base);
  g_starting = false;
  if (REXCVAR_GET(outrun_test_reverse) == 2) SetReverse(false);
  if (layout != was) REX_STORE_U32(entry + 4, was);  // (the table is the game's; the next race asks again)
}

// sub_82129240: loads the course data of a layout (r3 0, 1, 5, 6 = layout 0-3): at a race's start, again when the race's own
// steps get to it (r4 = 1, at a retry too), and on the way back to the menus and for the title's demo race.
void LoadCourse(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  static std::atomic<uint32_t> last{~0u};
  const uint32_t name = ctx.r3.u32;
  if (!g_starting && !ctx.r4.u32) EndReverse(ctx, base);
  if (last.exchange(name) != name) {
    const uint32_t layout = name < 2 ? name : name == 5 ? 2 : name == 6 ? 3 : 4;
    REXLOG_INFO("Extra courses: course data {} ({}), layout global {}", name, LayoutName(layout), REX_LOAD_U32(kLayout));
  }
  // A Scud Race or Daytona route is on from here until the game loads any other course or a multiplayer race starts. (Back
  // in the menus the game loads this one again, so the route stays on there.)
  if (name == 1 && routes::IsRoute(RaceCourseSet())) routes::Begin(base, RaceCourseSet());
  else routes::End(base);
  g_loading_route = routes::Active();
  g_loading_reverse = RaceReverse() && !g_loading_route;
  original(ctx, base);
  g_loading_route = g_loading_reverse = false;
}

// sub_821D76A0: a multiplayer race starts. It gets its course without the two functions above.
void StartMultiplayerRace(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  EndReverse(ctx, base);
  g_race_set = 0;
  routes::End(base);
  original(ctx, base);
}

// sub_82128CD8(file name, block name, ...): with a route on, sub_82129240's two names (in its stack frame, 32 and 80
// bytes) become the route's. The files of the 15 stages in one race have a second block with them in reverse, which the game
// names itself elsewhere (sub_82179990): "csc_data_2_ren_course" and "csc_data_2_reverse_ren_course".
void NameCourse(PPCContext& ctx, uint8_t* base) {
  const auto put = [&](uint32_t at, const std::string& text) {
    for (size_t i = 0; i <= text.size(); ++i) REX_STORE_U8(at + uint32_t(i), uint8_t(text.c_str()[i]));
  };
  if (g_loading_route) {
    put(ctx.r3.u32, routes::CourseFileName());
    put(ctx.r4.u32, std::string(routes::CourseName()) + "_course");
    return;
  }
  std::string block;
  for (uint32_t i = 0; i < 79; ++i) {
    const char c = char(REX_LOAD_U8(ctx.r4.u32 + i));
    if (!c) break;
    block += c;
  }
  if (const std::string name = reverse::BlockName(block); name != block) put(ctx.r4.u32, name);
}

// The 5-stage courses have no such block. Their stage table, just loaded, gets the reverse stages: the same route and forks,
// stage id 30 more and its definition. It is what the game does itself to shuffle the stages of a course (sub_821A3F38); the
// first stage is also in two copies, the current one and the one a retry starts from. sub_82129360 places the first stage
// (its start at 0, 0) and has to run again.
void TurnRound(const PPCContext& ctx, uint8_t* base) {
  const uint32_t table = REX_LOAD_U32(kStageTable), count = REX_LOAD_U32(kStageCount);
  if (count != 15 || REX_LOAD_U32(table + 28) >= kReverse) return;
  const auto turn = [&](uint32_t at) {
    reverse::TurnRecord({base + at, kRecord}, [&](uint32_t id) { return REX_LOAD_U32(kDefinitions + id * 4); },
                        [&](uint32_t address) { return REX_LOAD_U32(address); });
  };
  for (uint32_t i = 0; i < count; ++i) turn(table + i * kRecord);
  for (const uint32_t copy : {0x82851310u, 0x82851018u}) turn(copy);
  PPCContext call = ctx;
  __imp__sub_82129360(call, base);
}

// sub_82128CD8: the course data becomes the stage table (0x78 bytes a stage, stage id at +28). Logged when it changes.
void ReadCourse(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  const bool reverse = g_loading_reverse;
  const uint32_t file = ctx.r5.u32;
  const bool loads = file && REX_LOAD_U32(file + 8) < 3;  // (3: the file is there and its table was made)
  if (g_loading_route || reverse) NameCourse(ctx, base);
  original(ctx, base);
  if (reverse && loads && ctx.r3.u32) TurnRound(ctx, base);
  const uint32_t table = REX_LOAD_U32(kStageTable), count = REX_LOAD_U32(kStageCount);
  if (table < 0x40000000u || count == 0 || count > 66) return;
  std::string stages;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t id = REX_LOAD_U32(table + i * kRecord + 28);
    if (i) stages += ' ';
    stages += id < kCodes.size()  ? std::string(kCodes[id])
              : id < 2 * kReverse ? std::string(kCodes[id - kReverse]) + kReverseEnding
                                  : std::to_string(id);
  }
  static std::mutex mutex;
  static std::string last;
  std::lock_guard lock(mutex);
  if (stages == last) return;
  last = stages;
  REXLOG_INFO("Extra courses: stage table, {} stages: {}", count, stages);
}

// sub_82158250: a race's end adds to the play counters. The fourth layout's 48 bytes are the first entries of the
// original ranking: put them back.
void KeepRanking(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  constexpr uint32_t kCounters = 0x82851BC0 + 3 * 48;
  if (REX_LOAD_U32(kLayout) != 3) {
    original(ctx, base);
    return;
  }
  std::array<uint32_t, 12> kept;
  for (uint32_t i = 0; i < kept.size(); ++i) kept[i] = REX_LOAD_U32(kCounters + i * 4);
  original(ctx, base);
  for (uint32_t i = 0; i < kept.size(); ++i) REX_STORE_U32(kCounters + i * 4, kept[i]);
}

// The running or last race was on an extra course (layouts 1 and 3 are never used online) or in reverse.
bool ExtraRace(uint8_t* base) {
  return RaceReverse() || (RaceCourseSet() != CourseSet::kOriginal && (REX_LOAD_U32(kLayout) & 1));
}

// The road's height at x, z on the first stage: sub_8211B968(area, 256, position, ..., found), the game's own query. It
// writes the height into the position; found 1 = no road there.
std::optional<float> RoadHeight(const PPCContext& ctx, uint8_t* base, float x, float z) {
  PPCContext call = ctx;
  call.r1.u64 = ctx.r1.u32 - 0xA0;  // (a stack frame of its own, 16 bytes aligned as the game's)
  const uint32_t at = call.r1.u32 + 0x50, found = call.r1.u32 + 0x60;
  REX_STORE_U32(call.r1.u32, ctx.r1.u32);
  REX_STORE_U32(at, std::bit_cast<uint32_t>(x));
  REX_STORE_U32(at + 4, 0);
  REX_STORE_U32(at + 8, std::bit_cast<uint32_t>(z));
  REX_STORE_U32(found, 1);
  call.r3.u64 = 0;
  call.r4.u64 = 256;
  call.r5.u64 = at;
  call.r6.u64 = call.r7.u64 = 0;
  call.r8.u64 = found;
  __imp__sub_8211B968(call, base);
  if (REX_LOAD_U32(found) == 1) return std::nullopt;
  return std::bit_cast<float>(REX_LOAD_U32(at + 4));
}

// sub_821A9FC0(car): puts the player's car at the start, always at (0, 0, -16) and level, and it stays so until "Go!". Every
// original course and OutRun 2 start on a level road at height 0. Scud Race's first one starts on a bridge that is 0.8
// higher there and climbs: the car's body was in the road until the race began. So on the extra courses the car gets the
// road's height and slope: +0x18 height (the start's copy at +0xCCC), +0x2C pitch, +0x30 roll (65536 = a full turn).
void PlaceCar(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  constexpr float kAxle = 1.3f, kSide = 0.8f;  // from the middle of the car
  const uint32_t car = ctx.r3.u32;
  original(ctx, base);
  if (!ExtraRace(base)) return;
  const float x = std::bit_cast<float>(REX_LOAD_U32(car + 0x14)), z = std::bit_cast<float>(REX_LOAD_U32(car + 0x1C));
  const auto height = RoadHeight(ctx, base, x, z), front = RoadHeight(ctx, base, x, z - kAxle),
             back = RoadHeight(ctx, base, x, z + kAxle), right = RoadHeight(ctx, base, x + kSide, z),
             left = RoadHeight(ctx, base, x - kSide, z);
  if (!height || !front || !back || !right || !left) return;
  const auto angle = [](float rise, float run) { return std::atan2(rise, run); };
  const float pitch = angle(*front - *back, 2 * kAxle), roll = angle(*right - *left, 2 * kSide);
  if (std::abs(*height) < 0.01f && std::abs(pitch) < 0.002f && std::abs(roll) < 0.002f) return;
  if (std::abs(pitch) > 0.35f || std::abs(roll) > 0.35f) return;  // (over 20 degrees: not a road to start on)
  constexpr float kTurn = 65536 / 6.2831853f;
  REX_STORE_U32(car + 0x18, std::bit_cast<uint32_t>(*height));
  REX_STORE_U32(car + 0xCCC, std::bit_cast<uint32_t>(*height));
  REX_STORE_U16(car + 0x2C, uint16_t(int16_t(std::lround(pitch * kTurn))));
  REX_STORE_U16(car + 0x30, uint16_t(int16_t(std::lround(roll * kTurn))));
  REXLOG_INFO("Extra courses: the start is at height {:.2f}, pitch {:.1f}, roll {:.1f} degrees", *height, pitch * 57.29578f,
              roll * 57.29578f);
}

// sub_8215CEA8(object): sets up the man with the flag beside the start, by layout from the table at 0x820818A8, at height 0
// too: 0x8289394C his place, object +0x10 his matrix (its last row, the place, at +0x40). He stood in the bridge to his waist.
void PlaceFlagMan(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  constexpr uint32_t kPlace = 0x8289394C;
  const uint32_t matrix = ctx.r3.u32 + 0x10;
  original(ctx, base);
  if (!ExtraRace(base)) return;
  const auto height = RoadHeight(ctx, base, std::bit_cast<float>(REX_LOAD_U32(kPlace)),
                                 std::bit_cast<float>(REX_LOAD_U32(kPlace + 8)));
  if (!height || std::abs(*height) < 0.01f) return;
  const float at = std::bit_cast<float>(REX_LOAD_U32(matrix + 0x34));
  REX_STORE_U32(kPlace + 4, std::bit_cast<uint32_t>(*height));
  REX_STORE_U32(matrix + 0x34, std::bit_cast<uint32_t>(at + *height));
  REXLOG_INFO("Extra courses: the flag man stands at height {:.2f} (was {:.2f})", *height, at);
}

// sub_821CC188(), before each race: makes the reverse stages' lists of rivals and lorries out of the normal ones.
void TurnTraffic(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  constexpr uint32_t kLists = 0x8255AD18;  // pointers, by stage id
  original(ctx, base);
  if (!RaceReverse()) return;
  int rows = 0;
  for (uint32_t stage = kReverse; stage < 2 * kReverse; ++stage)
    rows += reverse::NumberRows(REX_LOAD_U32(kLists + stage * 4), stage, [&](uint32_t at) { return REX_LOAD_U32(at); },
                                [&](uint32_t at, uint32_t value) { REX_STORE_U32(at, value); });
  REXLOG_INFO("Extra courses: {} rivals and lorries for the stages in reverse", rows);
}

// sub_82151400: sets up a race; copies the time limits for its course layout (450 bytes: 3 modes, 15 stages, 5 difficulties)
// from the table at 0x82097900. Sets 5 and 6 there are for 15 stages in one race. 8 and 9 follow the same plan with more time
// for most stages (45 s in all at the default difficulty) and nothing in this game asks for them; the reverse direction
// needs about that much more, so they are used for it. Five-stage races keep the normal limits.
void SetTimes(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  constexpr uint32_t kTimes = 0x82097900, kNow = 0x82851108, kBytes = 450;
  original(ctx, base);
  const uint32_t layout = REX_LOAD_U32(kLayout);
  if (!RaceReverse() || (layout != 2 && layout != 3)) return;
  std::memcpy(base + kNow, base + kTimes + (layout == 2 ? 8 : 9) * kBytes, kBytes);
  REXLOG_INFO("Extra courses: time limits for 15 stages in reverse");
}

// The player log takes the first gate file (cs_BK_*) for the start line. Scud Race and Daytona open theirs only about 11 s
// after "Go!", and until then the race counted as its countdown (so after a retry new textures were not spread over frames).
// Here the time left tells: it stands still through 3, 2, 1 and falls by one each step from "Go!" on. (One fall is not enough,
// there was one while a retry was still loading: it must have stood still for a second first.)
void WatchClock(uint8_t* base) {
  static uint32_t last = 0, still = 0;
  const uint32_t left = REX_LOAD_U32(kTimeLeft);
  if (left == last) {
    ++still;
    return;
  }
  if (left < last && last - left <= 8 && still >= 60) {
    REXLOG_INFO("Extra courses: the race clock runs, {:.1f} s left", double(left) / 60);
    player_log::OnRaceClock();
  }
  last = left;
  still = 0;
}
}  // namespace outrun::extra

// sub_82191950: a goal reached (which goal, how many races, manual gears); sub_82191B28: the time or score of the race.
// Both only set achievement flags and progress.
REX_HOOK_RAW(sub_82191950) {
  if (!outrun::extra::ExtraRace(base)) return __imp__sub_82191950(ctx, base);
  REXLOG_INFO("Extra courses: {}{}: the race does not count for achievements",
              outrun::extra::CourseSetName(outrun::extra::RaceCourseSet()), outrun::extra::RaceReverse() ? " (reverse)" : "");
}
REX_HOOK_RAW(sub_82191B28) {
  if (!outrun::extra::ExtraRace(base)) __imp__sub_82191B28(ctx, base);
}
// sub_821AF860: moves the player's car; counts the frames in a row above 300 km/h at 0x82A66464 (600 = achievement).
REX_HOOK_RAW(sub_821AF860) {
  __imp__sub_821AF860(ctx, base);
  if (!outrun::extra::ExtraRace(base)) return;
  REX_STORE_U16(0x82A66464, 0);
  outrun::extra::WatchClock(base);
}

REX_HOOK_RAW(sub_82184460) { outrun::extra::StartRace(ctx, base, __imp__sub_82184460); }
REX_HOOK_RAW(sub_821D76A0) { outrun::extra::StartMultiplayerRace(ctx, base, __imp__sub_821D76A0); }
REX_HOOK_RAW(sub_821CC188) { outrun::extra::TurnTraffic(ctx, base, __imp__sub_821CC188); }
REX_HOOK_RAW(sub_82151400) { outrun::extra::SetTimes(ctx, base, __imp__sub_82151400); }
REX_HOOK_RAW(sub_82129240) { outrun::extra::LoadCourse(ctx, base, __imp__sub_82129240); }
REX_HOOK_RAW(sub_82128CD8) { outrun::extra::ReadCourse(ctx, base, __imp__sub_82128CD8); }
REX_HOOK_RAW(sub_82158250) { outrun::extra::KeepRanking(ctx, base, __imp__sub_82158250); }
REX_HOOK_RAW(sub_821A9FC0) { outrun::extra::PlaceCar(ctx, base, __imp__sub_821A9FC0); }
REX_HOOK_RAW(sub_8215CEA8) { outrun::extra::PlaceFlagMan(ctx, base, __imp__sub_8215CEA8); }
