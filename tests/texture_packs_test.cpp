// Stand-alone checks of src/texture_packs.cpp and src/ai_upscale.cpp (no game, no renderer):
//   texture_packs_test <work dir> [cpu]
//   texture_packs_test <work dir> dump-all <resources> [dds] [keys.txt]: Dump all textures (texture_dump_all.cpp) on the
//     game files in <resources>\assets and \extra into <work dir>\textures\dumps, twice (the second writes nothing),
//     and the file name of every unique texture into keys.txt (to compare with tools/texture_keys.py and a dump made
//     while playing).
// keys, dumps (PNG and DDS), a hand-edited dump replacing its texture, a pack folder added while running, AI 2x and
// 4x made and then loaded from the cache, keep-original, a pack image winning over AI, live switching.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>

#include <set>
#include <string>

#include "ai_upscale.h"
#include "texture_dump_all.h"
#include "texture_packs.h"

namespace tp = outrun::texture_packs;
namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

// a 64x64 RGBA8 test texture with a pattern, lettering-like strokes and an alpha ramp
std::vector<uint8_t> Pattern(uint32_t w, uint32_t h, bool alpha, uint32_t seed) {
  std::vector<uint8_t> px(size_t(w) * h * 4);
  for (uint32_t y = 0; y < h; y++)
    for (uint32_t x = 0; x < w; x++) {
      uint8_t* p = &px[(size_t(y) * w + x) * 4];
      p[0] = uint8_t((x * 4 + seed) & 255);
      p[1] = uint8_t((y * 4) & 255);
      p[2] = ((x / 8 + y / 8) & 1) ? 220 : 30;
      p[3] = alpha ? uint8_t(x * 255 / (w - 1)) : 255;
    }
  return px;
}

tp::Lookup Wait(uint64_t key, tp::Image& out, tp::Settings s, int ms = 60000) {
  auto t0 = std::chrono::steady_clock::now();
  for (;;) {
    tp::Update(s);
    tp::Lookup r = tp::Take(key, out);
    if (r != tp::Lookup::Loading) return r;
    if (std::chrono::steady_clock::now() - t0 > std::chrono::milliseconds(ms)) return r;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
}

namespace dump_all = outrun::texture_dump_all;
dump_all::Progress RunDump(const fs::path& resources, bool dds) {
  CHECK(dump_all::Toggle(resources, dds));
  while (dump_all::Running()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  return dump_all::Get();
}
int DumpAll(const fs::path& work, const fs::path& game, bool dds, const char* keys_path) {
  // <game> stands for the game's resources folder: the dump reads <game>\assets and \extra (links to a copy's are fine)
  // and writes <game>\textures\dumps, which the cancel check at the end empties again.
  const fs::path dumps = game / "textures" / "dumps";
  std::set<std::string> names, all;
  size_t keyed = 0;
  for (const auto& [path, kind] : dump_all::ListFiles(game))
    dump_all::ReadFile(path, kind, [&](dump_all::Found& f) {
      keyed++;
      names.insert(tp::DumpFileName(f.key, f.source, dds));
    });
  std::printf("files %zu, keyed records %zu, unique textures %zu\n", dump_all::ListFiles(game).size(), keyed, names.size());
  if (keys_path) {
    std::ofstream out(keys_path);
    for (const auto& n : names) out << n << '\n';
  }
  const auto t0 = std::chrono::steady_clock::now();
  auto p = RunDump(game, dds);
  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::printf("first run: state %d, records %u / %u, new %u, existing %u, %.1f s\n", int(p.state), p.checked, p.total,
              p.written, p.existing, secs);
  CHECK(p.state == dump_all::State::Done);
  CHECK(p.checked == p.total);
  size_t parts = 0, files = 0;
  uint64_t bytes = 0;
  for (const auto& e : fs::directory_iterator(dumps)) {
    files++;
    bytes += e.file_size();
    if (e.path().extension() == ".part") parts++;
    if (e.path().extension() != ".part" && !names.count(e.path().filename().string()))
      std::printf("not a listed name: %s\n", e.path().filename().string().c_str());
  }
  std::printf("in dumps: %zu files, %zu .part, %.1f MB\n", files, parts, double(bytes) / (1 << 20));
  CHECK(parts == 0);
  CHECK(p.written + p.existing == names.size());
  p = RunDump(game, dds);
  std::printf("second run: new %u, existing %u\n", p.written, p.existing);
  CHECK(p.state == dump_all::State::Done && p.written == 0 && p.existing == names.size());
  // cancel: a started dump stops when asked
  fs::remove_all(dumps);
  CHECK(dump_all::Toggle(game, dds));
  for (int i = 0; i < 1200 && dump_all::Running() && dump_all::Get().written < 50; i++)  // (cancel while writing)
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  CHECK(!dump_all::Toggle(game, dds));  // (running: this cancels)
  while (dump_all::Running()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  p = dump_all::Get();
  std::printf("cancelled run: state %d, new %u\n", int(p.state), p.written);
  CHECK(p.state == dump_all::State::Cancelled && p.written > 0);
  size_t left = 0;
  for (const auto& e : fs::directory_iterator(dumps)) left += e.path().extension() == ".part";
  CHECK(left == 0);  // (only whole files)
  dump_all::Shutdown();
  (void)work;
  std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
  return g_fail ? 1 : 0;
}

int main(int argc, char** argv) {
  fs::path root = argc > 1 ? fs::path(argv[1]) : fs::path("tp-work");
  if (argc > 3 && std::strcmp(argv[2], "dump-all") == 0)
    return DumpAll(root, argv[3], argc > 4 && std::strcmp(argv[4], "dds") == 0, argc > 5 ? argv[5] : nullptr);
  if (argc > 2 && std::strcmp(argv[2], "cpu") == 0) outrun::ai_upscale::ForceCpu(true);
  fs::remove_all(root);
  fs::create_directories(root);
  tp::Init(root);

  auto px = Pattern(64, 64, false, 0);
  tp::Source src{6, 64, 64, tp::Fmt::RGBA8, px.data(), 64 * 4};
  // padded rows hash the same as tight ones
  std::vector<uint8_t> padded(512 * 64, 0xAB);
  for (int y = 0; y < 64; y++) std::memcpy(&padded[y * 512], &px[y * 256], 256);
  tp::Source srcp = src;
  srcp.data = padded.data();
  srcp.pitch = 512;
  const uint64_t key = tp::SourceKey(src);
  CHECK(key == tp::SourceKey(srcp));
  std::printf("key %016llx\n", (unsigned long long)key);

  // off: nothing
  tp::Settings s;
  tp::Update(s);
  CHECK(!tp::Active());
  CHECK(tp::Key(src) == 0);

  // dump PNG, then DDS
  s.dump = true;
  tp::Update(s);
  CHECK(tp::Key(src) == key);
  tp::Dump(key, src);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  char name[64];
  std::snprintf(name, sizeof name, "64x64_%016llx_8888.png", (unsigned long long)key);
  CHECK(fs::exists(root / "dumps" / name));
  s.dump_format = 1;
  tp::Update(s);
  tp::Dump(key, src);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  std::snprintf(name, sizeof name, "64x64_%016llx_8888.dds", (unsigned long long)key);
  CHECK(fs::exists(root / "dumps" / name));
  tp::Image back;
  CHECK(tp::ReadImage(root / "dumps" / name, back) && back.levels[0].px == px);

  // a hand-edited dump in a pack folder added while running replaces the texture, at 2x its size
  s.packs = true;
  tp::Update(s);
  CHECK(tp::Take(key, back) == tp::Lookup::None);
  fs::create_directories(root / "replacement" / "My pack");
  {
    tp::Image edited;
    edited.width = edited.height = 128;
    edited.levels.push_back({std::vector<uint8_t>(128 * 128 * 4, 200), 128 * 4});
    std::snprintf(name, sizeof name, "128x128_%016llx_8888.png", (unsigned long long)key);
    CHECK(tp::WritePng(root / "replacement" / "My pack" / name, edited));
  }
  tp::Image got;
  auto t0 = std::chrono::steady_clock::now();
  tp::Lookup r = tp::Lookup::None;
  while (std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5)) {
    tp::Update(s);
    if ((r = tp::Take(key, got)) == tp::Lookup::Ready) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  CHECK(r == tp::Lookup::Ready && got.width == 128 && got.levels.size() == 8 && got.levels[0].px[0] == 200);
  // asked again (made anew): loaded again
  CHECK(Wait(key, got, s) == tp::Lookup::Ready);
  // a pack picked by name; another name does not have it
  s.pack = "My pack";
  CHECK(Wait(key, got, s) == tp::Lookup::Ready);
  s.pack = "Other";
  tp::Update(s);
  CHECK(tp::Take(key, got) == tp::Lookup::None);
  CHECK(tp::Packs().size() == 1 && tp::Packs()[0] == "My pack");

  // AI 2x (test: every texture), made, then loaded from the cache after a restart of the setting
  s = {};
  s.ai = 2;
  s.ai_all = true;
  tp::Update(s);
  uint64_t ai2 = tp::Key(src);
  CHECK(ai2 != key);
  auto t1 = std::chrono::steady_clock::now();
  CHECK(Wait(ai2, got, s) == tp::Lookup::Ready);
  std::printf("AI 2x of 64x64: %.0f ms on %s -> %ux%u %s, %zu levels\n",
              std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count(),
              outrun::ai_upscale::Device(), got.width, got.height, got.format == tp::Fmt::BC1 ? "BC1" : "BC3",
              got.levels.size());
  CHECK(got.width == 128 && got.format == tp::Fmt::BC1 && got.levels.size() == 8);
  CHECK(tp::GetStats().ai_made == 1);
  // 4x with alpha
  auto pxa = Pattern(64, 64, true, 9);
  tp::Source srca{20, 64, 64, tp::Fmt::RGBA8, pxa.data(), 64 * 4};
  s.ai = 4;
  tp::Update(s);
  uint64_t ai4 = tp::Key(srca);
  CHECK(Wait(ai4, got, s) == tp::Lookup::Ready && got.width == 256 && got.format == tp::Fmt::BC3);
  std::vector<uint8_t> top = tp::DecodeRgba(got.format, got.levels[0].px.data(), got.levels[0].pitch, 256, 256);
  CHECK(top[3] < 16 && top[(255) * 4 + 3] > 240);  // alpha stretched: clear at the left, solid at the right
  CHECK(tp::GetStats().ai_made == 2);
  // the switch back to 2x: no new upscale, the file loads
  s.ai = 2;
  tp::Update(s);
  CHECK(tp::Key(src) == ai2);
  CHECK(Wait(ai2, got, s) == tp::Lookup::Ready && got.width == 128);
  CHECK(tp::GetStats().ai_made == 2 && tp::GetStats().ai_loaded >= 1);
  // dumping with AI on dumps the console's own under its own name
  s.dump = true;
  s.dump_format = 0;
  tp::Update(s);
  uint64_t k2 = tp::Key(src);
  tp::Dump(k2, src);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  std::snprintf(name, sizeof name, "64x64_%016llx_8888.png", (unsigned long long)key);
  CHECK(fs::exists(root / "dumps" / name));
  // keep-original.txt
  {
    std::ofstream(root / "ai" / "keep-original.txt") << std::hex << key << "\n";
  }
  s.ai = 4;
  tp::Update(s);
  s.ai = 2;
  tp::Update(s);
  CHECK(tp::Key(src) == key);
  fs::remove(root / "ai" / "keep-original.txt");
  // a pack image wins over AI
  s.ai = 4;
  s.packs = true;
  s.pack.clear();
  tp::Update(s);
  std::this_thread::sleep_for(std::chrono::milliseconds(700));
  tp::Update(s);
  CHECK(tp::Key(src) == key);
  CHECK(Wait(key, got, s) == tp::Lookup::Ready && got.levels[0].px[0] == 200);
  // under 32: never upscaled
  auto small = Pattern(16, 16, false, 1);
  tp::Source srcs{6, 16, 16, tp::Fmt::RGBA8, small.data(), 64};
  CHECK(tp::Key(srcs) == tp::SourceKey(srcs));
  // without ai_all, an unknown texture stays the console's
  s.ai_all = false;
  tp::Update(s);
  CHECK(tp::Key(srca) == tp::SourceKey(srca));

  auto st = tp::GetStats();
  std::printf("stats: made %u loaded %u failed %u pack %u dumped %u\n", st.ai_made, st.ai_loaded, st.ai_failed,
              st.pack_loaded, st.dumped);
  std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
  return g_fail ? 1 : 0;
}
