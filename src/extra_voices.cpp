// Heart Attack on the OutRun 2 courses: the voices of the special requests.
//
// From the third stage on the girlfriend may have a special request. Its voices are in a bank of their own, by speaker, course
// set and stage: SPHAM_HAM_SR_CVT_5D1.PAK for the original courses, SPHAM_HAM_SR_5D1.PAK for the OutRun 2 ones. The game has
// the names and the lists of sounds of both, but only the files of the original courses. It then asked for the missing file
// for ever, and since nothing else was loaded meanwhile, the road ended behind that stage.
//
// All the sounds are there, in the banks of the original courses. So a missing bank is made from those the first time it is
// asked for, with the game's own list, in the cache folder: it can be made again at any time.
#include "generated/default/outrun_init.h"
#include "extra_courses.h"
#include "extra_routes.h"
#include "extra_voice_bank.h"
#include "extra_voices.h"
#include <rex/cvar.h>
#include <rex/filesystem/devices/host_path_device.h>
#include <rex/filesystem/vfs.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

REXCVAR_DEFINE_BOOL(outrun_test_special_requests, false, "OutRun",
                    "Test: Heart Attack has a special request in every stage from the third on, whatever the results before; "
                    "never set in a release")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace outrun::extra::voices {
namespace {
// On the game's device, linked to our folder. A link counts for every path that starts like it, in any case, so no file of the
// game may: its music has or2ed1.xma.
constexpr const char* kFolder = "SR2";
constexpr const char* kDevice = "\\Device\\OutRunVoices";
rex::filesystem::VirtualFileSystem* g_files = nullptr;
std::string g_link;              // the link's full name
std::filesystem::path g_folder;  // where the made banks are
constexpr uint32_t kBanks = 0x8209BB00, kBankRow = 12, kBankCount = 163;  // +0 name, +4 list of sounds (16 bit: count, ids)

std::string Text(uint8_t* base, uint32_t at) {
  std::string text;
  for (char c; text.size() < 64 && (c = char(REX_LOAD_U8(at + uint32_t(text.size())))) != 0;) text += c;
  return text;
}

std::vector<uint8_t> Read(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

// The game's folder of sounds, in any case (Linux tells "Sound" and "SOUND" apart).
std::filesystem::path SoundFolder() {
  std::error_code error;
  for (std::filesystem::directory_iterator i(ExtraDir().parent_path() / "assets", error), end; !error && i != end; i.increment(error))
    if (const auto name = i->path().filename().string(); name.size() == 5 && StartsLike(name, "SOUND")) return i->path();
  return {};
}

bool MakeBank(uint8_t* base, const std::string& name, size_t rest, const std::filesystem::path& to) {
  std::vector<uint32_t> ids;
  for (uint32_t i = 0; i < kBankCount && ids.empty(); ++i) {
    const uint32_t row = kBanks + i * kBankRow;
    if (Text(base, REX_LOAD_U32(row)) != name.substr(rest)) continue;
    const uint32_t list = REX_LOAD_U32(row + 4);
    for (uint32_t k = 0; k < REX_LOAD_U16(list); ++k) ids.push_back(REX_LOAD_U16(list + 2 + k * 2));
  }
  if (ids.empty()) return false;
  std::error_code error;
  std::vector<std::filesystem::path> files;
  const std::string speaker = name.substr(0, rest) + "HAM_";
  for (std::filesystem::directory_iterator i(SoundFolder(), error), end; !error && i != end; i.increment(error))
    if (StartsLike(i->path().filename().string(), speaker)) files.push_back(i->path());
  std::sort(files.rbegin(), files.rend());  // (the special requests first: a few of them have everything)
  std::vector<std::vector<uint8_t>> banks;
  std::vector<uint8_t> made;
  int missing = int(ids.size());
  for (size_t i = 0; i < files.size() && missing; ++i) {
    banks.push_back(Read(files[i]));
    made = Make(ids, banks, missing);
  }
  if (made.size() <= 8) return false;
  const auto part = std::filesystem::path(to).replace_extension(".part");
  {
    std::ofstream file(part, std::ios::binary);
    file.write(reinterpret_cast<const char*>(made.data()), std::streamsize(made.size()));
    if (!file.flush()) return false;
  }
  std::filesystem::rename(part, to, error);
  if (!error) REXLOG_INFO("Extra courses: voices {} made from {} banks, {} bytes, {} sounds missing", name, banks.size(), made.size(), missing);
  return !error;
}
}  // namespace

void Startup(rex::filesystem::VirtualFileSystem* files, const std::string& game, const std::filesystem::path& cache) {
  g_folder = cache / "or2_voices";
  std::error_code error;
  std::filesystem::create_directories(g_folder, error);
  auto device = std::make_unique<rex::filesystem::HostPathDevice>(kDevice, g_folder, true);
  if (!device->Initialize() || !files->RegisterDevice(std::move(device))) {
    REXLOG_WARN("Extra courses: no folder for the voices of OutRun 2's special requests");
    return;
  }
  g_link = game + "\\SOUND\\" + kFolder;
  files->RegisterSymbolicLink(g_link, kDevice);
  g_files = files;
}

// sub_8210C5A0(file name, place): loads a bank from \SOUND, asked again every step until it is there. The name is in the
// caller's frame (300 bytes) when it has a speaker.
void LoadBank(PPCContext& ctx, uint8_t* base) {
  static std::map<std::string, std::string> names;  // as asked for -> what is loaded
  const std::string name = Text(base, ctx.r3.u32);
  const size_t rest = Or2Request(name);
  if (!rest) return;
  auto known = names.find(name);
  if (known == names.end()) {
    const auto file = g_folder / name;
    std::string use = std::string(kFolder) + "\\" + name;
    // (Opening a file finds only what the device knows already; looking it up makes a new one known.)
    if (!g_files || (!Whole(Read(file)) && !MakeBank(base, name, rest, file)) ||
        !g_files->ResolvePath(g_link + "\\" + name)) {
      use = name.substr(0, rest) + "HAM_SR_CVT_" + name.substr(rest + 7);
      REXLOG_WARN("Extra courses: voices {} can't be made: {} instead, some will be silent", name, use);
    }
    known = names.emplace(name, use).first;
  }
  for (size_t i = 0; i <= known->second.size(); ++i) REX_STORE_U8(ctx.r3.u32 + uint32_t(i), uint8_t(known->second.c_str()[i]));
}

// sub_8213EF88(place in the pyramid): chooses a stage's request (row of 68 bytes per stage of the race: +0 which special one,
// 0 = the normal one; +4 its number, from sub_8213EDB8(which, place)).
void ChooseRequest(PPCContext& ctx, uint8_t* base) {
  const uint32_t place = ctx.r3.u32, stage = place < 1 ? 0 : place < 3 ? 1 : place < 6 ? 2 : place < 10 ? 3 : 4;
  __imp__sub_8213EF88(ctx, base);
  if (!REXCVAR_GET(outrun_test_special_requests) || stage < 2 || place > 14) return;
  const uint32_t row = 0x8286DCB0 + stage * 68;
  REX_STORE_U8(row, uint8_t(stage - 1));
  ctx.r3.u64 = stage - 1;
  ctx.r4.u64 = place;
  __imp__sub_8213EDB8(ctx, base);
  REX_STORE_U32(row + 4, ctx.r3.u32);
  REXLOG_INFO("Extra courses: test: special request {} for stage {} (place {}), number {}", stage - 1, stage + 1, place, ctx.r3.u32);
}
}  // namespace outrun::extra::voices

REX_HOOK_RAW(sub_8213EF88) { outrun::extra::voices::ChooseRequest(ctx, base); }
REX_HOOK_RAW(sub_8210C5A0) {
  outrun::extra::voices::LoadBank(ctx, base);
  __imp__sub_8210C5A0(ctx, base);
}
