// outrun patch (j, 2026-12-17): texture dumps, texture packs and AI upscaled textures (texture_packs.h).
//
// Brought over from the Breakdown port (sdk/runtime/gpu/texturedumper.cpp, commits 415b4a6, 572b198, 4f95304,
// e93f74a, 9ab93ee, 0c9d40d): the pack listing and folder watch, the loader thread, the AI thread, the grain step,
// the block compression and the DDS files. What differs is how OutRun's textures are named and made ready:
//
// Where OutRun's textures become PC textures (Plume, src/native_gpu.cpp):
//   - texture_slot(tex) reads the guest texture's 24-byte fetch constant (D3D object +28) and keys its host copy by a
//     hash of those 24 bytes (Native::textures_by_fetch). Resolves (render targets copied out of EDRAM, the frame
//     copies the effects sample, the shadow map, depth) are in Native::resolved / resolved_base and return before
//     that: they are never keyed here, so never dumped or replaced.
//   - The guest bytes are read through the physical address in dword 1 (CAFF-loaded textures at 0xE0000000 through
//     gpu_view, others through cpu_view_of_physical). Every texture is re-hashed (XXH3 of its whole tiled span) once
//     a frame when used, because OutRun rewrites some in place (the car's paint colour goes into its body texture);
//     a changed one is prepared and uploaded again.
//   - prepare_texture -> prepare_2d -> prepare_bc: DXT1/3/5 (formats 18/19/20) with the plain swizzle and whole
//     blocks stay compressed (BC1/2/3): untile_blocks_seh untiles (tiled_offset, XGAddress2DTiledOffset) and swaps
//     each 16-bit word (8in16), level 0 at the base address and the game's own mips from dword 5. Everything else
//     goes to prepare_rgba: decode_texture_seh untiles, swaps by the fetch endian and decodes (k_8, 1555, 565, 8_8,
//     4444, 8888, DXT) to RGBA8 with the fetch swizzle applied; fill_rgba_levels rebuilds mips with a box filter.
//     Cube maps (prepare_cube) are six base levels.
//   - commit_texture creates the Plume texture and copies the prepared levels in (game thread, start of a draw);
//     the texture worker (gpu_native_async_textures) prepares on its own thread and the game thread commits.
//   - Images the build draws itself win: Settings > HUD's Sharp/HD textures (hud::prepare, ResolvedTexture::
//     hud_mode) and the menu atlas with keyboard key caps (keyglyphs::apply, ResolvedTexture::keyboard) are never
//     keyed, so neither a pack nor AI replaces them.
//
// A texture's key here is XXH3-64 of its level 0 as prepared (the BC blocks, or the RGBA8 texels), rows tightly
// packed, seeded with XXH3-64 of {Xenos format, width, height, form (0 blocks, 1 RGBA8)}: the same on every run and
// PC, whatever address the texture is loaded at. It is worked out when the texture is prepared (made or rewritten),
// never per frame. tools/texture_keys.py works out the same keys from the game's files.
//
// The classic (Xenos) renderer is the SDK's own texture cache: it takes no replacements (left out).
#include "texture_packs.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#else
#include <sys/inotify.h>
#include <unistd.h>
#include <cstdlib>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <xxhash.h>

#include "ai_upscale.h"
#include "texture_log.h"

// block compression of AI images, PNG files (third_party/stb, public domain)
#define STB_DXT_IMPLEMENTATION
#define STB_DXT_STATIC
#include "../third_party/stb/stb_dxt.h"
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_TGA
#define STBI_ONLY_BMP
#include "../third_party/stb/stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include "../third_party/stb/stb_image_write.h"

namespace outrun::texture_packs {

namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr size_t kKeyDigits = 16;
constexpr uint32_t kMaxSide = 16384;  // the largest 2D texture both APIs take
constexpr uint32_t kDumpDds = 1;
constexpr auto kSettle = std::chrono::milliseconds(500);  // files still being copied in
constexpr uint32_t kWatchRetry = 120;                     // frames between tries while the pack folder is missing
constexpr uint32_t kAiMinSide = 32;    // smaller ones gain nothing (and are mostly gradients and glows)
constexpr uint32_t kAiMaxSide = 1024;  // 4x of more would pass 4096 (and the front end's 2048 atlases are menus)

// the game's own textures, by their key, sorted: only these are upscaled (tools/texture_keys.py)
constexpr uint64_t kAiKnown[] = {
    0,  // (a placeholder, so the array is never empty: no texture has key 0)
#include "ai_textures.inc"
};
// j's review of every texture upscaled: textures whose wording or shape the upscaler spoils stay as the console's.
// Players can add more to textures\ai\keep-original.txt, one key in hex a line.
constexpr uint64_t kAiKeepOriginal[] = {
    0,
#include "ai_keep_original.inc"
};

struct State {
  fs::path root;
  Settings set;              // latched by Update
  std::atomic<bool> active{false};  // Active() reads it each draw without the lock
  std::atomic<uint32_t> generation{1};
  fs::path pack_dir, dump_dir, ai_dir;
#if defined(_WIN32)
  HANDLE watch = INVALID_HANDLE_VALUE;
#else
  int watch = -1;
#endif
  uint32_t watch_tries = 0;
  std::optional<Clock::time_point> changed;  // the last change seen, not listed yet
  std::once_flag worker, ai_worker;
  std::mutex lock;  // everything below
  uint32_t revision = 0;  // a load started before the settings or the pack changed is dropped
  std::unordered_map<uint64_t, fs::path> files;  // pack images by the key in their names
  std::condition_variable wake, ai_wake;
  std::deque<std::function<void()>> jobs, ai_jobs;
  std::unordered_set<uint64_t> asked;
  std::unordered_map<uint64_t, std::optional<Image>> loaded;  // empty: the file did not load / the upscale failed
  std::unordered_set<uint64_t> dumped;
  std::unordered_set<uint64_t> ai_files;  // AI keys with a file in ai_dir
  std::unordered_set<uint64_t> ai_keep;   // keys left as the console's
  std::unordered_set<uint64_t> ai_keys;   // AI keys handed out since the setting was latched
  std::unordered_map<uint64_t, uint64_t> ai_from;  // an AI key's console key (Dump names it by that)
  std::unordered_map<uint64_t, Image> ai_src;      // the console's image (RGBA8) of an AI key with no file yet
  bool ai_failed = false;
  Stats stats;
};

// never destroyed: the loader and AI threads wait on its condition variables until the process ends
State& g = *new State;

std::string Utf8(const fs::path& p) {
  std::u8string s = p.u8string();
  return std::string(s.begin(), s.end());
}

fs::path FromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

bool ExtIs(const fs::path& p, const char* ext) {
  std::string e = Utf8(p.extension());
  for (char& c : e) c = char(std::tolower(static_cast<unsigned char>(c)));
  return e == ext;
}

// Threads

void Work(std::deque<std::function<void()>>& jobs, std::condition_variable& wake) {
  for (;;) {
    std::function<void()> job;
    {
      std::unique_lock l(g.lock);
      wake.wait(l, [&] { return !jobs.empty(); });
      job = std::move(jobs.front());
      jobs.pop_front();
    }
    job();
  }
}

// the loader thread (pack images, AI images made before, dumps)
void Post(std::function<void()> job) {
  std::call_once(g.worker, [] { std::thread([] { Work(g.jobs, g.wake); }).detach(); });
  {
    std::lock_guard l(g.lock);
    g.jobs.push_back(std::move(job));
  }
  g.wake.notify_one();
}

// the AI thread: one texture at a time, beside the loader
void PostAi(std::function<void()> job) {
  std::call_once(g.ai_worker, [] { std::thread([] { Work(g.ai_jobs, g.ai_wake); }).detach(); });
  {
    std::lock_guard l(g.lock);
    g.ai_jobs.push_back(std::move(job));
  }
  g.ai_wake.notify_one();
}

// Formats

struct LevelShape {
  uint32_t pitch, rows;
};

LevelShape Shape(Fmt f, uint32_t w, uint32_t h) {
  const uint32_t bx = std::max(1u, (w + 3) / 4), by = std::max(1u, (h + 3) / 4);
  switch (f) {
    case Fmt::BC1: return {bx * 8, by};
    case Fmt::BC2:
    case Fmt::BC3:
    case Fmt::BC7: return {bx * 16, by};
    default: return {w * 4, h};
  }
}

uint32_t FullChain(uint32_t w, uint32_t h) {
  uint32_t n = 1;
  while ((std::max(w, h) >> n) > 0) n++;
  return n;
}

const char* XenosName(uint32_t f) {
  switch (f) {
    case 2: return "8";
    case 3: return "1555";
    case 4: return "565";
    case 6: return "8888";
    case 10: return "88";
    case 15: return "4444";
    case 18: return "DXT1";
    case 19: return "DXT3";
    case 20: return "DXT5";
    default: return "F";
  }
}

// Names

// the 16 hex digit part of a name such as 256x256_0123456789abcdef_DXT1, 0 without one
uint64_t KeyInName(const std::string& stem) {
  size_t start = 0;
  while (start <= stem.size()) {
    const size_t end = std::min(stem.find('_', start), stem.size());
    const std::string part = stem.substr(start, end - start);
    if (part.size() == kKeyDigits && part.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos)
      return std::strtoull(part.c_str(), nullptr, 16);
    start = end + 1;
  }
  return 0;
}

std::string DumpName(uint64_t key, const Source& s, const char* ext) {
  char name[96];
  std::snprintf(name, sizeof(name), "%ux%u_%016llx_%s.%s", s.width, s.height, static_cast<unsigned long long>(key),
                XenosName(s.xenos_format), ext);
  return name;
}

void ListPack(const fs::path& dir, std::unordered_map<uint64_t, fs::path>& files) {
  std::error_code ec;
  fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
  for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
    const fs::path& p = it->path();
    if (!(ExtIs(p, ".dds") || ExtIs(p, ".png"))) continue;
    if (const uint64_t key = KeyInName(Utf8(p.stem()))) files.emplace(key, p);
  }
  TEXLOG_INFO("Texture packs: {} images in {}", files.size(), Utf8(dir));
}

// DDS files

constexpr uint32_t FourCC(const char (&s)[5]) {
  return uint32_t(uint8_t(s[0])) | uint32_t(uint8_t(s[1])) << 8 | uint32_t(uint8_t(s[2])) << 16 |
         uint32_t(uint8_t(s[3])) << 24;
}

constexpr uint32_t kDdsMagic = FourCC("DDS ");
constexpr size_t kDdsFlags = 8, kDdsHeight = 12, kDdsWidth = 16, kDdsPitch = 20, kDdsMipCount = 28,
                 kDdsPixelSize = 76, kDdsPixelFlags = 80, kDdsFourCC = 84, kDdsBitCount = 88, kDdsRedMask = 92,
                 kDdsGreenMask = 96, kDdsBlueMask = 100, kDdsAlphaMask = 104, kDdsCaps = 108, kDdsHeaderBytes = 128,
                 kDx10Format = 128, kDx10HeaderBytes = 148;
constexpr uint32_t kDdsdRequired = 0x1007, kDdsdPitch = 0x8, kDdsdMipCount = 0x20000, kDdsdLinearSize = 0x80000;
constexpr uint32_t kDdpfAlphaPixels = 0x1, kDdpfFourCC = 0x4, kDdpfRgb = 0x40;
constexpr uint32_t kCapsComplex = 0x8, kCapsTexture = 0x1000, kCapsMipmap = 0x400000;
constexpr uint32_t kDxgiBc7 = 98, kDxgiBc7Srgb = 99, kDxgiRgba8 = 28, kDxgiBgra8 = 87, kDxgiBc1 = 71, kDxgiBc2 = 74,
                   kDxgiBc3 = 77;

uint32_t Read32(const std::vector<uint8_t>& b, size_t at) {
  uint32_t v;
  std::memcpy(&v, &b[at], 4);
  return v;
}
void Write32(std::vector<uint8_t>& b, size_t at, uint32_t v) { std::memcpy(&b[at], &v, 4); }

// form: 0 the format's own, 1 BGRA8 (to swap to RGBA8); false for one Plume cannot take
bool DdsFormat(const std::vector<uint8_t>& f, size_t& data, Fmt& fmt, bool& bgra) {
  data = kDdsHeaderBytes;
  bgra = false;
  const uint32_t flags = Read32(f, kDdsPixelFlags), cc = Read32(f, kDdsFourCC);
  if (flags & kDdpfFourCC) {
    if (cc == FourCC("DXT1")) return fmt = Fmt::BC1, true;
    if (cc == FourCC("DXT2") || cc == FourCC("DXT3")) return fmt = Fmt::BC2, true;
    if (cc == FourCC("DXT4") || cc == FourCC("DXT5")) return fmt = Fmt::BC3, true;
    if (cc != FourCC("DX10") || f.size() < kDx10HeaderBytes) return false;
    data = kDx10HeaderBytes;
    switch (Read32(f, kDx10Format)) {
      case kDxgiBc1: return fmt = Fmt::BC1, true;
      case kDxgiBc2: return fmt = Fmt::BC2, true;
      case kDxgiBc3: return fmt = Fmt::BC3, true;
      case kDxgiBc7:
      case kDxgiBc7Srgb: return fmt = Fmt::BC7, true;
      case kDxgiRgba8: return fmt = Fmt::RGBA8, true;
      case kDxgiBgra8: return fmt = Fmt::RGBA8, bgra = true, true;
      default: return false;
    }
  }
  if (!(flags & kDdpfRgb) || Read32(f, kDdsBitCount) != 32) return false;
  const uint32_t red = Read32(f, kDdsRedMask);
  if (red == 0x00FF0000u) return fmt = Fmt::RGBA8, bgra = true, true;
  return red == 0x000000FFu ? (fmt = Fmt::RGBA8, true) : false;
}

bool ReadDds(const fs::path& path, Image& img) {
  std::ifstream in(path, std::ios::binary);
  std::vector<uint8_t> f{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  if (f.size() < kDdsHeaderBytes || Read32(f, 0) != kDdsMagic) return false;
  size_t at = 0;
  bool bgra = false;
  if (!DdsFormat(f, at, img.format, bgra)) return false;
  img.width = Read32(f, kDdsWidth);
  img.height = Read32(f, kDdsHeight);
  if (!img.width || !img.height || img.width > kMaxSide || img.height > kMaxSide) return false;
  const uint32_t mips = Read32(f, kDdsFlags) & kDdsdMipCount ? Read32(f, kDdsMipCount) : 1;
  const uint32_t levels = std::clamp(mips, 1u, FullChain(img.width, img.height));
  for (uint32_t l = 0; l < levels; l++) {
    const LevelShape s = Shape(img.format, std::max(img.width >> l, 1u), std::max(img.height >> l, 1u));
    const size_t bytes = size_t(s.pitch) * s.rows;
    if (at + bytes > f.size()) break;  // a short file: the levels it holds
    img.levels.push_back({std::vector<uint8_t>(f.begin() + at, f.begin() + at + bytes), s.pitch});
    at += bytes;
  }
  const uint32_t flags = Read32(f, kDdsPixelFlags);
  const bool opaque = img.format == Fmt::RGBA8 && !(flags & kDdpfFourCC) && !(flags & kDdpfAlphaPixels);
  for (Level& l : img.levels)
    for (size_t i = 0; i + 3 < l.px.size() && (bgra || opaque); i += 4) {
      if (bgra) std::swap(l.px[i], l.px[i + 2]);
      if (opaque) l.px[i + 3] = 0xFF;
    }
  return !img.levels.empty();
}

std::vector<uint8_t> DdsHeader(const Image& img) {
  std::vector<uint8_t> h(img.format == Fmt::BC7 ? kDx10HeaderBytes : kDdsHeaderBytes);
  const bool bc = img.format != Fmt::RGBA8;
  const uint32_t levels = uint32_t(img.levels.size());
  Write32(h, 0, kDdsMagic);
  Write32(h, 4, 124);
  Write32(h, kDdsFlags, kDdsdRequired | kDdsdMipCount | (bc ? kDdsdLinearSize : kDdsdPitch));
  Write32(h, kDdsHeight, img.height);
  Write32(h, kDdsWidth, img.width);
  Write32(h, kDdsPitch, bc ? uint32_t(img.levels[0].px.size()) : img.levels[0].pitch);
  Write32(h, kDdsMipCount, levels);
  Write32(h, kDdsPixelSize, 32);
  Write32(h, kDdsCaps, kCapsTexture | (levels > 1 ? kCapsComplex | kCapsMipmap : 0));
  if (bc) {
    uint32_t cc = FourCC("DXT1");
    if (img.format == Fmt::BC2) cc = FourCC("DXT3");
    if (img.format == Fmt::BC3) cc = FourCC("DXT5");
    if (img.format == Fmt::BC7) {
      cc = FourCC("DX10");
      Write32(h, kDx10Format, kDxgiBc7);
      Write32(h, kDx10Format + 4, 3);  // TEXTURE2D
      Write32(h, kDx10Format + 12, 1);  // array size
    }
    Write32(h, kDdsPixelFlags, kDdpfFourCC);
    Write32(h, kDdsFourCC, cc);
    return h;
  }
  Write32(h, kDdsPixelFlags, kDdpfRgb | kDdpfAlphaPixels);
  Write32(h, kDdsBitCount, 32);
  Write32(h, kDdsRedMask, 0x000000FFu);
  Write32(h, kDdsGreenMask, 0x0000FF00u);
  Write32(h, kDdsBlueMask, 0x00FF0000u);
  Write32(h, kDdsAlphaMask, 0xFF000000u);
  return h;
}

bool ReadPng(const fs::path& path, Image& img) {
  std::ifstream in(path, std::ios::binary);
  std::vector<uint8_t> f{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  int w = 0, h = 0, n = 0;
  uint8_t* px = f.empty() ? nullptr : stbi_load_from_memory(f.data(), int(f.size()), &w, &h, &n, 4);
  if (!px) return false;
  const bool ok = w > 0 && h > 0 && uint32_t(w) <= kMaxSide && uint32_t(h) <= kMaxSide;
  if (ok) {
    img.format = Fmt::RGBA8;
    img.width = uint32_t(w);
    img.height = uint32_t(h);
    img.levels.push_back({std::vector<uint8_t>(px, px + size_t(w) * h * 4), uint32_t(w) * 4});
  }
  stbi_image_free(px);
  return ok;
}

// Mipmaps

std::vector<uint8_t> HalveRgba(const std::vector<uint8_t>& px, uint32_t w, uint32_t h) {
  const uint32_t hw = std::max(w / 2, 1u), hh = std::max(h / 2, 1u);
  std::vector<uint8_t> out(size_t(hw) * hh * 4);
  for (uint32_t y = 0; y < hh; y++)
    for (uint32_t x = 0; x < hw; x++) {
      const uint32_t x0 = std::min(2 * x, w - 1), x1 = std::min(2 * x + 1, w - 1);
      const uint32_t y0 = std::min(2 * y, h - 1), y1 = std::min(2 * y + 1, h - 1);
      for (uint32_t c = 0; c < 4; c++) {
        const uint32_t sum = px[(size_t(y0) * w + x0) * 4 + c] + px[(size_t(y0) * w + x1) * 4 + c] +
                             px[(size_t(y1) * w + x0) * 4 + c] + px[(size_t(y1) * w + x1) * 4 + c];
        out[(size_t(y) * hw + x) * 4 + c] = uint8_t((sum + 2) / 4);
      }
    }
  return out;
}

// an RGBA8 image with only level 0 gets a box filtered chain, so a bigger image does not shimmer at a distance
void AddMipmaps(Image& img) {
  if (img.levels.size() > 1 || img.format != Fmt::RGBA8) return;
  uint32_t w = img.width, h = img.height;
  std::vector<uint8_t> cur = img.levels[0].px;
  while (w > 1 || h > 1) {
    cur = HalveRgba(cur, w, h);
    w = std::max(w / 2, 1u), h = std::max(h / 2, 1u);
    img.levels.push_back({cur, w * 4});
  }
}

// Loading

void Load(uint64_t key, const fs::path& path, uint32_t revision, bool ai) {
  Image img;
  bool ok = ReadImage(path, img);
  // a BC texture's top level is whole blocks
  if (ok && img.format != Fmt::RGBA8 && ((img.width | img.height) & 3)) ok = false;
  if (ok) {
    AddMipmaps(img);
    img.full_chain = true;
  } else {
    TEXLOG_ERROR("Texture packs: {} did not load", Utf8(path));
  }
  std::lock_guard l(g.lock);
  if (revision != g.revision) return;
  if (ok) (ai ? g.stats.ai_loaded : g.stats.pack_loaded)++;
  g.loaded[key] = ok ? std::optional<Image>(std::move(img)) : std::nullopt;
}

// AI textures

uint64_t AiKey(uint64_t key, uint32_t scale) {
  const uint32_t tag[] = {0x4941524Fu /* "ORAI" */, scale};
  const uint64_t k = XXH3_64bits_withSeed(tag, sizeof(tag), key);
  return k ? k : 2;
}

fs::path AiPath(uint64_t key) {
  char name[32];
  std::snprintf(name, sizeof(name), "%016llx.dds", static_cast<unsigned long long>(key));
  return g.ai_dir / name;
}

uint32_t Expand565(uint16_t c, int shift, int bits) {
  const uint32_t v = (c >> shift) & ((1u << bits) - 1);
  return bits == 5 ? (v << 3 | v >> 2) : (v << 2 | v >> 4);
}

// one BC1 colour block into a 4x4 RGBA8 tile; the three colour mode only for BC1 itself
void ColourBlock(const uint8_t* b, bool bc1, uint8_t out[16][4]) {
  const uint16_t c0 = uint16_t(b[0] | b[1] << 8), c1 = uint16_t(b[2] | b[3] << 8);
  uint32_t pal[4][4];
  for (int i = 0; i < 2; i++) {
    const uint16_t c = i ? c1 : c0;
    pal[i][0] = Expand565(c, 11, 5), pal[i][1] = Expand565(c, 5, 6), pal[i][2] = Expand565(c, 0, 5), pal[i][3] = 255;
  }
  for (int k = 0; k < 3; k++) {
    if (!bc1 || c0 > c1) {
      pal[2][k] = (2 * pal[0][k] + pal[1][k]) / 3;
      pal[3][k] = (pal[0][k] + 2 * pal[1][k]) / 3;
    } else {
      pal[2][k] = (pal[0][k] + pal[1][k]) / 2;
      pal[3][k] = 0;
    }
  }
  pal[2][3] = 255;
  pal[3][3] = bc1 && c0 <= c1 ? 0 : 255;
  const uint32_t bits = uint32_t(b[4] | b[5] << 8 | b[6] << 16 | uint32_t(b[7]) << 24);
  for (int i = 0; i < 16; i++)
    for (int k = 0; k < 4; k++) out[i][k] = uint8_t(pal[(bits >> (2 * i)) & 3][k]);
}

void AlphaBlock(const uint8_t* b, uint8_t out[16][4]) {
  uint32_t a[8] = {b[0], b[1]};
  for (int i = 2; i < 8; i++) {
    if (a[0] > a[1]) a[i] = ((8 - i) * a[0] + (i - 1) * a[1]) / 7;
    else if (i < 6) a[i] = ((6 - i) * a[0] + (i - 1) * a[1]) / 5;
    else a[i] = i == 6 ? 0 : 255;
  }
  uint64_t bits = 0;
  for (int i = 0; i < 6; i++) bits |= uint64_t(b[2 + i]) << (8 * i);
  for (int i = 0; i < 16; i++) out[i][3] = uint8_t(a[(bits >> (3 * i)) & 7]);
}

// RGBA8 into BC1 (opaque) or BC3 blocks, edge blocks filled with their last row and column
Level CompressRgba(const std::vector<uint8_t>& px, uint32_t w, uint32_t h, bool alpha) {
  const uint32_t bw = std::max(1u, (w + 3) / 4), bh = std::max(1u, (h + 3) / 4), step = alpha ? 16 : 8;
  Level l{std::vector<uint8_t>(size_t(bw) * bh * step), bw * step};
  for (uint32_t by = 0; by < bh; by++)
    for (uint32_t bx = 0; bx < bw; bx++) {
      uint8_t tile[64];
      for (uint32_t i = 0; i < 16; i++) {
        const uint32_t x = std::min(bx * 4 + i % 4, w - 1), y = std::min(by * 4 + i / 4, h - 1);
        std::memcpy(&tile[i * 4], &px[(size_t(y) * w + x) * 4], 4);
      }
      stb_compress_dxt_block(&l.px[size_t(by) * l.pitch + bx * step], tile, alpha ? 1 : 0, STB_DXT_HIGHQUAL);
    }
  return l;
}

// RGB of the console's image (sw x sh) at w x h, Catmull-Rom, edges clamped
std::vector<float> ResizeRgbCubic(const uint8_t* src, uint32_t sw, uint32_t sh, uint32_t w, uint32_t h) {
  auto taps = [](uint32_t n, uint32_t sn, std::vector<int>& idx, std::vector<float>& wt) {
    idx.resize(size_t(n) * 4), wt.resize(size_t(n) * 4);
    for (uint32_t i = 0; i < n; i++) {
      const float f = (i + 0.5f) * sn / n - 0.5f, b = std::floor(f), t = f - b;
      const float k[4] = {((-0.5f * t + 1.0f) * t - 0.5f) * t, (1.5f * t - 2.5f) * t * t + 1.0f,
                          ((-1.5f * t + 2.0f) * t + 0.5f) * t, (0.5f * t - 0.5f) * t * t};
      for (int j = 0; j < 4; j++) {
        idx[i * 4 + j] = std::clamp(int(b) - 1 + j, 0, int(sn) - 1);
        wt[i * 4 + j] = k[j];
      }
    }
  };
  std::vector<int> xi, yi;
  std::vector<float> xw, yw;
  taps(w, sw, xi, xw);
  taps(h, sh, yi, yw);
  std::vector<float> row(size_t(w) * sh * 3), out(size_t(w) * h * 3);
  for (uint32_t y = 0; y < sh; y++)
    for (uint32_t x = 0; x < w; x++)
      for (uint32_t c = 0; c < 3; c++) {
        float v = 0;
        for (int j = 0; j < 4; j++) v += xw[x * 4 + j] * src[(size_t(y) * sw + xi[x * 4 + j]) * 4 + c];
        row[(size_t(y) * w + x) * 3 + c] = v;
      }
  for (uint32_t y = 0; y < h; y++)
    for (uint32_t x = 0; x < w; x++)
      for (uint32_t c = 0; c < 3; c++) {
        float v = 0;
        for (int j = 0; j < 4; j++) v += yw[y * 4 + j] * row[(size_t(yi[y * 4 + j]) * w + x) * 3 + c];
        out[(size_t(y) * w + x) * 3 + c] = v;
      }
  return out;
}

// on the AI thread: the console's image upscaled, block compressed with its whole mip chain, saved, handed to Take
void MakeAi(uint64_t key, Image src, uint32_t scale, fs::path path, uint32_t revision) {
  const auto t0 = Clock::now();
  std::optional<Image> made;
  Image img;
  const bool ok = MakeAiImage(src.levels[0].px, src.width, src.height, scale, img);
  if (ok) {
    // a file part written (the game closed) would load as a broken image: written aside, then named
    fs::path part = path;
    part += ".part";
    std::error_code ec;
    fs::remove(part, ec);
    if (WriteDds(part, img)) fs::rename(part, path, ec);
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    TEXLOG_INFO("AI textures: made {:016x} {}x{} -> {}x{} in {:.0f} ms", key, src.width, src.height, img.width,
                img.height, ms);
    img.full_chain = true;
    made = std::move(img);
  }
  std::lock_guard l(g.lock);
  if (!ok) {
    g.stats.ai_failed++;
    if (!g.ai_failed) TEXLOG_ERROR("AI textures: the upscaler did not run; textures stay the console's");
    g.ai_failed = true;
  } else {
    g.stats.ai_made++;
    g.ai_files.insert(key);  // the next ask loads the file
  }
  if (revision != g.revision) return;
  g.loaded[key] = std::move(made);
}

// textures\ai\<scale>x: the files made before, and the keys players asked to keep
void ListAi() {
  std::unordered_set<uint64_t> files;
  std::error_code ec;
  fs::create_directories(g.ai_dir, ec);
  for (fs::directory_iterator it(g.ai_dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
    const fs::path& p = it->path();
    if (!ExtIs(p, ".dds")) continue;
    if (const uint64_t key = KeyInName(Utf8(p.stem()))) files.insert(key);
  }
  std::unordered_set<uint64_t> keep(std::begin(kAiKeepOriginal) + 1, std::end(kAiKeepOriginal));
  std::ifstream list(g.root / "ai" / "keep-original.txt");
  for (std::string line; std::getline(list, line);)
    if (const uint64_t k = std::strtoull(line.c_str(), nullptr, 16)) keep.insert(k);
  TEXLOG_INFO("AI textures: {}x, {} made before in {}, {} kept original, {} on the list", g.set.ai, files.size(),
              Utf8(g.ai_dir), keep.size(), std::size(kAiKnown) - 1);
  std::lock_guard l(g.lock);
  g.ai_files = std::move(files);
  g.ai_keep = std::move(keep);
}

// Folder watch

#if defined(_WIN32)
void EnsureWatch() {
  if (g.watch != INVALID_HANDLE_VALUE || g.watch_tries++ % kWatchRetry) return;
  g.watch = FindFirstChangeNotificationW(g.pack_dir.c_str(), TRUE,
                                         FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                             FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE);
  if (g.watch != INVALID_HANDLE_VALUE) g.changed = Clock::time_point{};
}

void NoteFolderChange(Clock::time_point now) {
  if (g.watch == INVALID_HANDLE_VALUE || WaitForSingleObject(g.watch, 0) != WAIT_OBJECT_0) return;
  g.changed = now;
  if (FindNextChangeNotification(g.watch)) return;
  FindCloseChangeNotification(g.watch);  // the folder went away
  g.watch = INVALID_HANDLE_VALUE;
}

void CloseWatch() {
  if (g.watch != INVALID_HANDLE_VALUE) FindCloseChangeNotification(g.watch);
  g.watch = INVALID_HANDLE_VALUE;
}
#else
// the pack folder and the folders in it (packs added while running are folders), with inotify
void EnsureWatch() {
  if (g.watch >= 0 || g.watch_tries++ % kWatchRetry) return;
  const int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (fd < 0) return;
  constexpr uint32_t mask = IN_CREATE | IN_DELETE | IN_CLOSE_WRITE | IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE_SELF |
                            IN_MOVE_SELF;
  if (inotify_add_watch(fd, g.pack_dir.c_str(), mask) < 0) {
    close(fd);
    return;
  }
  std::error_code ec;
  for (fs::recursive_directory_iterator it(g.pack_dir, ec); !ec && it != fs::recursive_directory_iterator();
       it.increment(ec))
    if (it->is_directory(ec)) inotify_add_watch(fd, it->path().c_str(), mask & ~(IN_DELETE_SELF | IN_MOVE_SELF));
  g.watch = fd;
  g.changed = Clock::time_point{};
}

void CloseWatch() {
  if (g.watch >= 0) close(g.watch);
  g.watch = -1;
}

void NoteFolderChange(Clock::time_point now) {
  if (g.watch < 0) return;
  alignas(inotify_event) char buf[4096];
  bool any = false, gone = false, dirs = false;
  for (ssize_t n; (n = read(g.watch, buf, sizeof buf)) > 0;) {
    any = true;
    for (char* p = buf; p < buf + n;) {
      auto* e = reinterpret_cast<inotify_event*>(p);
      if (e->mask & (IN_DELETE_SELF | IN_MOVE_SELF)) gone = true;
      if (e->mask & IN_ISDIR) dirs = true;
      p += sizeof(inotify_event) + e->len;
    }
  }
  if (any) g.changed = now;
  if (gone || dirs) CloseWatch();  // made again (with the new folders) at the next Update
  if (dirs) g.watch_tries = 0;
}
#endif

// the settings into g.set; false when none changed
bool Latch(const Settings& in) {
  Settings now = in;
  if (now.ai != 2 && now.ai != 4) now.ai = 0;
  if (!now.packs) now.pack.clear();
  if (now == g.set) return false;
  const bool ai_changed = now.ai != g.set.ai || now.ai_all != g.set.ai_all;
  fs::path pack_dir = g.root / "replacement";
  if (!now.pack.empty()) pack_dir /= FromUtf8(now.pack);
  std::unique_lock l(g.lock);
  const bool pack_changed = now.packs != g.set.packs || pack_dir != g.pack_dir;
  g.set = now;
  if (pack_changed) {
    g.pack_dir = pack_dir;
    l.unlock();
    CloseWatch();  // the new folder is watched (and listed) at once
    g.watch_tries = 0;
    g.changed.reset();
    l.lock();
    g.files.clear();  // nothing from the old pack, also while the new folder is missing
    if (now.packs) TEXLOG_INFO("Texture packs: {}", now.pack.empty() ? "all of textures/replacement" : now.pack);
  }
  if (ai_changed) {
    g.ai_dir = g.root / "ai" / (now.ai == 4 ? "4x" : "2x");
    g.ai_keys.clear();
    g.ai_from.clear();
    g.ai_src.clear();
  }
  // every texture is looked up again: images of the old pack or scale already handed out go
  g.revision++;
  g.asked.clear();
  g.loaded.clear();
  g.dumped.clear();  // a texture dumped in the other format is dumped again
  l.unlock();
  if (ai_changed && now.ai) ListAi();
  if (now.dump) {
    g.dump_dir = g.root / "dumps";
    std::error_code ec;
    fs::create_directories(g.dump_dir, ec);
    fs::create_directories(g.root / "replacement", ec);  // ready for the edited images
    TEXLOG_INFO("Texture dumps: {} into {}", now.dump_format == kDumpDds ? "DDS" : "PNG", Utf8(g.dump_dir));
  }
  return true;
}

// lists the pack once its folder is watched, then again once its files changed and settled; true when listed
bool UpdatePackFiles() {
  const Clock::time_point now = Clock::now();
  EnsureWatch();
  NoteFolderChange(now);
  if (!g.changed || now - *g.changed < kSettle) return false;
  g.changed.reset();
  std::unordered_map<uint64_t, fs::path> files;
  ListPack(g.pack_dir, files);
  std::lock_guard l(g.lock);
  g.files = std::move(files);
  g.revision++;
  g.asked.clear();
  g.loaded.clear();
  return true;
}

void RecomputeActive() {
  std::lock_guard l(g.lock);
  g.active = g.set.dump || g.set.ai || (g.set.packs && !g.files.empty());
}

}  // namespace

void Init(const fs::path& root) { g.root = root; }
const fs::path& Root() { return g.root; }

bool Update(const Settings& s) {
  const bool changed = Latch(s);
  const bool reloaded = g.set.packs && UpdatePackFiles();
  if (changed || reloaded) {
    RecomputeActive();
    g.generation++;
  }
  return changed || reloaded;
}

uint32_t Generation() { return g.generation; }

bool Active() { return g.active.load(std::memory_order_relaxed); }

uint64_t SourceKey(const Source& s) {
  const uint32_t shape[] = {s.xenos_format, s.width, s.height, s.format == Fmt::RGBA8 ? 1u : 0u};
  const uint64_t seed = XXH3_64bits(shape, sizeof(shape));
  const LevelShape ls = Shape(s.format, s.width, s.height);
  uint64_t key;
  if (s.pitch == ls.pitch) {
    key = XXH3_64bits_withSeed(s.data, size_t(ls.pitch) * ls.rows, seed);
  } else {  // rows padded (Plume's 256-byte upload pitch): hashed as if tightly packed
    // (Copied together and hashed in one go: XXH3's streaming state on the stack gave other keys, or crashed, in
    // optimised clang builds on Windows; tools/texture_keys.py makes the same keys offline.)
    std::vector<uint8_t> tight(size_t(ls.pitch) * ls.rows);
    for (uint32_t r = 0; r < ls.rows; r++) std::memcpy(tight.data() + size_t(r) * ls.pitch, s.data + size_t(r) * s.pitch, ls.pitch);
    key = XXH3_64bits_withSeed(tight.data(), tight.size(), seed);
  }
  return key ? key : 1;
}

uint64_t Key(const Source& s) {
  Settings set;
  {
    std::lock_guard l(g.lock);
    if (!g.active) return 0;
    set = g.set;
  }
  const uint64_t key = SourceKey(s);
  if (!set.ai || s.width < kAiMinSide || s.height < kAiMinSide || s.width > kAiMaxSide || s.height > kAiMaxSide)
    return key;
  if (!set.ai_all && !std::binary_search(std::begin(kAiKnown), std::end(kAiKnown), key)) return key;
  const uint64_t ai_key = AiKey(key, set.ai);
  bool need_src = false;
  {
    std::lock_guard l(g.lock);
    if (set.packs && g.files.count(key)) return key;  // a pack image wins over AI
    if (g.ai_keep.count(key)) return key;
    if (g.ai_keys.count(ai_key) && (g.ai_files.count(ai_key) || g.ai_src.count(ai_key) || g.asked.count(ai_key)))
      return ai_key;
    need_src = !g.ai_files.count(ai_key);
  }
  Image src;
  if (need_src) {
    std::vector<uint8_t> px = DecodeRgba(s.format, s.data, s.pitch, s.width, s.height);
    if (px.empty()) return key;
    src.width = s.width;
    src.height = s.height;
    src.levels.push_back({std::move(px), s.width * 4});
  }
  std::lock_guard l(g.lock);
  g.ai_keys.insert(ai_key);
  g.ai_from[ai_key] = key;
  if (need_src && !g.ai_src.count(ai_key)) g.ai_src[ai_key] = std::move(src);
  return ai_key;
}

void Dump(uint64_t key, const Source& s) {
  bool dds;
  fs::path dir;
  {
    std::lock_guard l(g.lock);
    if (!key || !g.set.dump) return;
    // a texture drawn AI upscaled is dumped as the console's, by its own name
    if (auto it = g.ai_from.find(key); it != g.ai_from.end()) key = it->second;
    if (g.set.packs && g.files.count(key)) return;
    if (!g.dumped.insert(key).second) return;
    dds = g.set.dump_format == kDumpDds;
    dir = g.dump_dir;
  }
  Image img;
  img.format = s.format;
  img.width = s.width;
  img.height = s.height;
  const LevelShape ls = Shape(s.format, s.width, s.height);
  Level lv{std::vector<uint8_t>(size_t(ls.pitch) * ls.rows), ls.pitch};
  for (uint32_t r = 0; r < ls.rows; r++) std::memcpy(&lv.px[size_t(r) * ls.pitch], s.data + size_t(r) * s.pitch, ls.pitch);
  img.levels.push_back(std::move(lv));
  const fs::path path = dir / DumpName(key, s, dds ? "dds" : "png");
  Post([path, dds, img = std::move(img)] {
    std::error_code ec;
    if (fs::exists(path, ec)) return;
    if (dds ? WriteDds(path, img) : WritePng(path, img)) {
      std::lock_guard l(g.lock);
      g.stats.dumped++;
    }
  });
}

Lookup Take(uint64_t key, Image& out) {
  std::unique_lock l(g.lock);
  if (!key || !g.active) return Lookup::None;
  auto ready = [&]() -> std::optional<Lookup> {
    auto it = g.loaded.find(key);
    if (it == g.loaded.end()) return std::nullopt;
    if (!it->second) return Lookup::None;  // stays None (the console's) till the settings or pack change
    out = std::move(*it->second);
    g.loaded.erase(it);
    g.asked.erase(key);  // asked again (the texture made anew, a new stage): loaded again from its file
    return Lookup::Ready;
  };
  if (g.set.ai && g.ai_keys.count(key)) {  // an AI key: its file, or made on the AI thread; the console's till then
    if (auto r = ready()) return *r;
    if (!g.asked.insert(key).second) return Lookup::Loading;
    const uint32_t revision = g.revision;
    const fs::path path = AiPath(key);
    auto src = g.ai_src.find(key);
    if (g.ai_files.count(key) || src == g.ai_src.end()) {  // made before
      l.unlock();
      Post([key, path, revision] { Load(key, path, revision, true); });
    } else {
      Image img = std::move(src->second);
      g.ai_src.erase(src);
      const uint32_t scale = g.set.ai;
      l.unlock();
      PostAi([key, img = std::move(img), scale, path, revision]() mutable {
        MakeAi(key, std::move(img), scale, path, revision);
      });
    }
    return Lookup::Loading;
  }
  if (!g.set.packs) return Lookup::None;
  auto file = g.files.find(key);
  if (file == g.files.end()) return Lookup::None;
  if (auto r = ready()) return *r;
  if (!g.asked.insert(key).second) return Lookup::Loading;
  const uint32_t revision = g.revision;
  const fs::path path = file->second;
  l.unlock();
  Post([key, path, revision] { Load(key, path, revision, false); });
  return Lookup::Loading;
}

std::vector<std::string> Packs() {
  std::vector<std::string> out;
  std::error_code ec;
  for (fs::directory_iterator it(g.root / "replacement", ec); !ec && it != fs::directory_iterator(); it.increment(ec))
    if (it->is_directory(ec)) out.push_back(Utf8(it->path().filename()));
  std::sort(out.begin(), out.end());
  return out;
}

void OpenFolder(const fs::path& dir) {
  std::error_code ec;
  fs::create_directories(dir, ec);
#if defined(_WIN32)
  ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
  // xdg-open on its own process, so the game never waits for the file browser
  if (fork() == 0) {
    execlp("xdg-open", "xdg-open", dir.c_str(), static_cast<char*>(nullptr));
    _exit(127);
  }
#endif
}

std::string DumpFileName(uint64_t key, const Source& s, bool dds) { return DumpName(key, s, dds ? "dds" : "png"); }

bool Inflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out) {
  if (size < 2 || size > size_t(INT32_MAX)) return false;
  int len = 0;
  char* p = stbi_zlib_decode_malloc_guesssize_headerflag(reinterpret_cast<const char*>(data), int(size),
                                                         int(std::min<size_t>(size * 4, 64u << 20)), &len, 1);
  if (!p) return false;
  out.assign(reinterpret_cast<uint8_t*>(p), reinterpret_cast<uint8_t*>(p) + len);
  STBI_FREE(p);
  return true;
}

bool WriteDumpFile(const fs::path& path, const Source& s, bool dds) {
  Image img;
  img.format = s.format;
  img.width = s.width;
  img.height = s.height;
  const LevelShape ls = Shape(s.format, s.width, s.height);
  Level lv{std::vector<uint8_t>(size_t(ls.pitch) * ls.rows), ls.pitch};
  for (uint32_t r = 0; r < ls.rows; r++) std::memcpy(&lv.px[size_t(r) * ls.pitch], s.data + size_t(r) * s.pitch, ls.pitch);
  img.levels.push_back(std::move(lv));
  fs::path part = path;
  part += ".part";
  std::error_code ec;
  if (!(dds ? WriteDds(part, img) : WritePng(part, img))) {
    fs::remove(part, ec);
    return false;
  }
  fs::rename(part, path, ec);
  if (ec) {
    fs::remove(part, ec);
    return false;
  }
  return true;
}

Stats GetStats() {
  std::lock_guard l(g.lock);
  return g.stats;
}

bool ReadImage(const fs::path& path, Image& img) { return ExtIs(path, ".dds") ? ReadDds(path, img) : ReadPng(path, img); }

bool WriteDds(const fs::path& path, const Image& img) {
  if (img.levels.empty()) return false;
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  const std::vector<uint8_t> header = DdsHeader(img);
  out.write(reinterpret_cast<const char*>(header.data()), std::streamsize(header.size()));
  for (const Level& l : img.levels) out.write(reinterpret_cast<const char*>(l.px.data()), std::streamsize(l.px.size()));
  if (!out) TEXLOG_ERROR("Texture dumps: {} not written", Utf8(path));
  return bool(out);
}

bool WritePng(const fs::path& path, const Image& img) {
  if (img.levels.empty()) return false;
  const Level& top = img.levels[0];
  std::vector<uint8_t> px = DecodeRgba(img.format, top.px.data(), top.pitch, img.width, img.height);
  if (px.empty()) return false;
  int len = 0;
  unsigned char* png = stbi_write_png_to_mem(px.data(), int(img.width * 4), int(img.width), int(img.height), 4, &len);
  bool ok = false;
  if (png) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(png), len);
    ok = bool(out);
    STBIW_FREE(png);
  }
  if (!ok) TEXLOG_ERROR("Texture dumps: {} not written", Utf8(path));
  return ok;
}

std::vector<uint8_t> DecodeRgba(Fmt f, const uint8_t* data, uint32_t pitch, uint32_t w, uint32_t h) {
  std::vector<uint8_t> px(size_t(w) * h * 4);
  if (f == Fmt::RGBA8) {
    for (uint32_t y = 0; y < h; y++) std::memcpy(&px[size_t(y) * w * 4], data + size_t(y) * pitch, size_t(w) * 4);
    return px;
  }
  if (f == Fmt::BC7) return {};
  const uint32_t step = f == Fmt::BC1 ? 8 : 16;
  for (uint32_t by = 0; by < (h + 3) / 4; by++)
    for (uint32_t bx = 0; bx < (w + 3) / 4; bx++) {
      const uint8_t* b = data + size_t(by) * pitch + bx * step;
      uint8_t tile[16][4];
      if (f == Fmt::BC1) {
        ColourBlock(b, true, tile);
      } else {
        ColourBlock(b + 8, false, tile);
        if (f == Fmt::BC3) AlphaBlock(b, tile);
        else
          for (int i = 0; i < 16; i++) tile[i][3] = uint8_t(((b[i / 2] >> (4 * (i & 1))) & 15) * 17);
      }
      for (uint32_t i = 0; i < 16; i++) {
        const uint32_t x = bx * 4 + i % 4, y = by * 4 + i / 4;
        if (x < w && y < h) std::memcpy(&px[(size_t(y) * w + x) * 4], tile[i], 4);
      }
    }
  return px;
}

// the AI smooths away the console's fine grain: the original's fine detail (its cubic upscale less a blur of it)
// is added back, softened where it is strong so hard edges and bold patterns do not get harsh
void AddGrain(std::vector<uint8_t>& px, uint32_t w, uint32_t h, const uint8_t* src, uint32_t sw, uint32_t sh) {
  std::vector<float> up = ResizeRgbCubic(src, sw, sh, w, h), tmp(up.size()), blur(up.size());
  const float sigma = float(w) / sw;  // 2 pixels at 2x, 4 at 4x
  const int r = int(std::ceil(sigma * 3));
  std::vector<float> k(size_t(r) * 2 + 1);
  float sum = 0;
  for (int i = -r; i <= r; i++) sum += k[i + r] = std::exp(-0.5f * i * i / (sigma * sigma));
  for (float& v : k) v /= sum;
  for (uint32_t y = 0; y < h; y++)
    for (uint32_t x = 0; x < w; x++)
      for (uint32_t c = 0; c < 3; c++) {
        float v = 0;
        for (int i = -r; i <= r; i++) v += k[i + r] * up[(size_t(y) * w + std::clamp(int(x) + i, 0, int(w) - 1)) * 3 + c];
        tmp[(size_t(y) * w + x) * 3 + c] = v;
      }
  for (uint32_t y = 0; y < h; y++)
    for (uint32_t x = 0; x < w; x++)
      for (uint32_t c = 0; c < 3; c++) {
        float v = 0;
        for (int i = -r; i <= r; i++)
          v += k[i + r] * tmp[(size_t(std::clamp(int(y) + i, 0, int(h) - 1)) * w + x) * 3 + c];
        blur[(size_t(y) * w + x) * 3 + c] = v;
      }
  constexpr float kStrength = 0.7f, kSoft = 24.0f;
  for (size_t i = 0, n = size_t(w) * h; i < n; i++)
    for (uint32_t c = 0; c < 3; c++) {
      float gr = up[i * 3 + c] - blur[i * 3 + c];
      gr *= kStrength * kSoft / (kSoft + std::fabs(gr));
      px[i * 4 + c] = uint8_t(std::clamp(px[i * 4 + c] + gr + 0.5f, 0.0f, 255.0f));
    }
}

bool MakeAiImage(const std::vector<uint8_t>& rgba, uint32_t sw, uint32_t sh, uint32_t scale, Image& img) {
  std::vector<uint8_t> px;
  if (!ai_upscale::Upscale4x(rgba.data(), sw, sh, px)) return false;
  uint32_t w = sw * 4, h = sh * 4;
  if (scale == 2) px = HalveRgba(px, w, h), w /= 2, h /= 2;
  AddGrain(px, w, h, rgba.data(), sw, sh);
  bool alpha = false;
  for (size_t i = 3; i < px.size() && !alpha; i += 4) alpha = px[i] != 255;
  img = {};
  img.format = alpha ? Fmt::BC3 : Fmt::BC1;
  img.width = w;
  img.height = h;
  for (;;) {
    img.levels.push_back(CompressRgba(px, w, h, alpha));
    if (w == 1 && h == 1) break;
    px = HalveRgba(px, w, h);
    w = std::max(w / 2, 1u), h = std::max(h / 2, 1u);
  }
  return true;
}

}  // namespace outrun::texture_packs
