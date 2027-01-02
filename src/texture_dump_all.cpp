// outrun patch (j, 2027-01-01): Dump all textures (texture_dump_all.h).
#include "texture_dump_all.h"
#include "texture_log.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_set>
#if defined(_WIN32)
#include <windows.h>
#elif defined(__linux__)
#include <sys/resource.h>
#endif

namespace outrun::texture_dump_all {
namespace fs = std::filesystem;
using texture_packs::Fmt;
using texture_packs::Source;

namespace {

// ---------------------------------------------------------------- the files

std::vector<uint8_t> ReadAll(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  if (!in) return {};
  in.seekg(0, std::ios::end);
  const auto size = std::streamoff(in.tellg());
  if (size <= 0) return {};
  std::vector<uint8_t> d(static_cast<size_t>(size));
  in.seekg(0);
  in.read(reinterpret_cast<char*>(d.data()), size);
  if (!in) return {};
  return d;
}
// the file as the game reads it: a zlib stream (78 ..) inflated, anything else as it is
bool Unpacked(const fs::path& p, std::vector<uint8_t>& out) {
  std::vector<uint8_t> d = ReadAll(p);
  if (d.empty()) return false;
  if (d[0] != 0x78) {
    out = std::move(d);
    return true;
  }
  return texture_packs::Inflate(d.data(), d.size(), out);
}
bool Fits(const std::vector<uint8_t>& d, uint64_t at, uint64_t n) { return at <= d.size() && n <= d.size() - at; }
uint32_t Le(const std::vector<uint8_t>& d, uint64_t at) {
  uint32_t v;
  std::memcpy(&v, &d[at], 4);
  return v;
}
uint32_t Be(const std::vector<uint8_t>& d, uint64_t at) {
  return uint32_t(d[at]) << 24 | uint32_t(d[at + 1]) << 16 | uint32_t(d[at + 2]) << 8 | d[at + 3];
}

// one texture record: its 6-word fetch constant, and where its data is (base: offset of the texture's data in `data`)
struct Record {
  uint32_t f[6];
  const std::vector<uint8_t>* data;
  uint64_t base;
};
// the D3D texture header at `hdr` (type 3), its fetch constant 28 bytes in
bool Header(const std::vector<uint8_t>& d, uint64_t hdr, uint32_t f[6]) {
  if (!Fits(d, hdr, 28 + 24) || Be(d, hdr) != 3) return false;
  for (int i = 0; i < 6; i++) f[i] = Be(d, hdr + 28 + 4 * i);
  return true;
}

// *_smt.sz: a model and its textures (texture_keys.py textures_smt)
void ModelRecords(const std::vector<uint8_t>& d, std::vector<Record>& out) {
  if (!Fits(d, 0, 16)) return;
  const uint32_t n = Le(d, 4), body = Le(d, 8), gpu_size = Le(d, 12);
  if (n == 0 || uint64_t(0x10) + body + gpu_size != d.size()) return;
  const uint8_t tag[4] = {'X', 'P', 'R', '0'};
  const auto it = std::search(d.begin(), d.end(), tag, tag + 4);
  if (it == d.end()) return;
  const uint64_t xpr = uint64_t(it - d.begin());
  if (!Fits(d, xpr, 12)) return;
  const uint32_t hsize = Le(d, xpr + 8);
  if (xpr < 4ull * n || hsize < 12 || (hsize - 12) / 20 != n) return;
  const uint64_t gpu = 0x10 + uint64_t(body);
  for (uint32_t k = 0; k < n; k++) {
    if (!Fits(d, xpr + 12 + 20ull * k + 4, 4)) return;
    const uint32_t data_off = Le(d, xpr + 12 + 20ull * k + 4);
    const uint64_t hdr = 0x10 + uint64_t(Le(d, xpr - 4ull * n + 4ull * k));
    Record r{{}, &d, gpu + data_off};
    if (Header(d, hdr, r.f)) out.push_back(r);
  }
}
// Sprite\*xst.sz: a sprite sheet (texture_keys.py textures_xst)
void SpriteRecords(const std::vector<uint8_t>& d, std::vector<Record>& out) {
  if (!Fits(d, 0, 20)) return;
  const uint32_t head = Le(d, 0), gpu_size = Le(d, 4), table = Le(d, 12), n = Le(d, 16);
  if (8ull + head + gpu_size > d.size()) return;
  for (uint32_t k = 0; k < n; k++) {
    const uint64_t at = 8ull + table + 8ull * k;
    if (!Fits(d, at, 8)) return;
    const uint32_t hdr = Le(d, at), data_off = Le(d, at + 4);
    Record r{{}, &d, 8ull + head + data_off};
    if (hdr && Header(d, 8ull + hdr, r.f)) out.push_back(r);
  }
}
// PL_XB\Projects\*\*.dat: PTEX chunks, their data in the .gpz beside (texture_keys.py textures_ptex)
void PageRecords(const std::vector<uint8_t>& d, const fs::path& gpz_path, std::vector<uint8_t>& gpz,
                 std::vector<Record>& out) {
  for (uint64_t off = 0; Fits(d, off, 16);) {
    const uint32_t size = Be(d, off + 4);
    bool tag_ok = size >= 16;
    for (int i = 0; i < 4 && tag_ok; i++) {
      const uint8_t c = d[off + i];
      tag_ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ';
    }
    if (!tag_ok) break;
    if (std::memcmp(&d[off], "PTEX", 4) == 0 && Fits(d, off + 16, 12)) {
      const uint64_t payload = off + 16;
      const uint32_t pages = Be(d, payload + 4), table = Be(d, payload + 8);
      if (gpz.empty() && !Unpacked(gpz_path, gpz)) return;
      for (uint32_t k = 0; k < pages; k++) {
        const uint64_t at = payload + table + 8ull * k;
        if (!Fits(d, at, 8)) break;
        const uint32_t hdr = Be(d, at), data_off = Be(d, at + 4);
        Record r{{}, &gpz, 4ull + data_off};
        if (Header(d, payload + hdr, r.f)) out.push_back(r);
      }
    }
    off += size;
  }
}

// ---------------------------------------------------------------- native_gpu.cpp's preparation (texture_keys.py)

constexpr uint32_t kSwizzleIdentity = 0x688;
struct Fields {
  uint32_t fmt, endian, w, h, pitch, swizzle, dim;
  bool tiled;
};
Fields Parse(const uint32_t f[6]) {
  return {f[1] & 0x3F,          (f[1] >> 6) & 3,        (f[2] & 0x1FFF) + 1, ((f[2] >> 13) & 0x1FFF) + 1,
          ((f[0] >> 22) & 0x1FF) * 32, (f[3] >> 1) & 0xFFF, (f[5] >> 9) & 3,  bool((f[0] >> 31) & 1)};
}
// bytes a block, texels a block side, for the formats Plume keys
bool TexFormat(uint32_t fmt, uint32_t& bpb, uint32_t& block) {
  switch (fmt) {
    case 2: bpb = 1, block = 1; return true;
    case 3: case 4: case 10: case 15: bpb = 2, block = 1; return true;
    case 6: bpb = 4, block = 1; return true;
    case 18: bpb = 8, block = 4; return true;
    case 19: case 20: bpb = 16, block = 4; return true;
    default: return false;
  }
}
uint32_t BitLength(uint32_t v) {
  uint32_t n = 0;
  while (v) n++, v >>= 1;
  return n;
}
// XGAddress2DTiledOffset (native_gpu.cpp tiled_offset), in blocks
int64_t TiledOffset(int64_t x, int64_t y, int64_t pitch, int64_t bpb) {
  const int64_t aligned = (pitch + 31) & ~int64_t(31);
  const int64_t log_bpp = (bpb >> 2) + ((bpb >> 1) >> (bpb >> 2));
  const int64_t macro = ((x >> 5) + (y >> 5) * (aligned >> 5)) << (log_bpp + 7);
  const int64_t micro = ((x & 7) + ((y & 6) << 2)) << log_bpp;
  const int64_t off = macro + ((micro & ~int64_t(15)) << 1) + (micro & 15) + ((y & 8) << (3 + log_bpp)) + ((y & 1) << 4);
  return (((off & ~int64_t(511)) << 3) + ((off & 448) << 2) + (off & 63) + ((y & 16) << 7) +
          (((((y & 8) >> 2) + (x >> 3)) & 3) << 6)) >> log_bpp;
}
void PackedBase(const uint32_t f[6], uint32_t w, uint32_t h, uint32_t block, uint32_t& ox, uint32_t& oy) {
  ox = oy = 0;
  if (!((f[5] >> 11) & 1)) return;
  const uint32_t lw = BitLength(w - 1), lh = BitLength(h - 1);
  if (std::min(lw, lh) > 4) return;
  if (lw > lh) oy = 16 / block;
  else ox = 16 / block;
}
// the level's blocks in row order, as read from guest memory (zeros past the file's data)
std::vector<uint8_t> Gather(const Record& r, bool tiled, uint32_t bw, uint32_t bh, uint32_t pitch_blocks, uint32_t bpb,
                            uint32_t ox, uint32_t oy) {
  std::vector<uint8_t> out(size_t(bw) * bh * bpb);
  const std::vector<uint8_t>& d = *r.data;
  uint8_t* o = out.data();
  for (uint32_t by = 0; by < bh; by++)
    for (uint32_t bx = 0; bx < bw; bx++, o += bpb) {
      const int64_t idx = tiled ? TiledOffset(bx + ox, by + oy, pitch_blocks, bpb)
                                : int64_t(by + oy) * pitch_blocks + bx + ox;
      const uint64_t start = r.base + uint64_t(idx) * bpb;
      if (start >= d.size()) continue;
      std::memcpy(o, &d[start], size_t(std::min<uint64_t>(bpb, d.size() - start)));
    }
  return out;
}
void Swap16(std::vector<uint8_t>& b) {
  for (size_t i = 0; i + 1 < b.size(); i += 2) std::swap(b[i], b[i + 1]);
}
uint32_t Bits(uint32_t v, int shift, uint32_t mask) { return (v >> shift) & mask; }

// one block's texels (block*block, x y z w), little-endian bytes (decode_blocks)
void DecodeBlock(uint32_t fmt, const uint8_t* b, int32_t out[16][4]) {
  const uint32_t c = uint32_t(b[0]) | uint32_t(b[1]) << 8;
  switch (fmt) {
    case 2: out[0][0] = out[0][1] = out[0][2] = out[0][3] = b[0]; return;
    case 10: out[0][0] = b[0], out[0][1] = b[1], out[0][2] = 0, out[0][3] = 255; return;
    case 4:
      out[0][0] = int32_t(Bits(c, 11, 31) * 255 / 31), out[0][1] = int32_t(Bits(c, 5, 63) * 255 / 63);
      out[0][2] = int32_t(Bits(c, 0, 31) * 255 / 31), out[0][3] = 255;
      return;
    case 3:
      out[0][0] = int32_t(Bits(c, 0, 31) * 255 / 31), out[0][1] = int32_t(Bits(c, 5, 31) * 255 / 31);
      out[0][2] = int32_t(Bits(c, 10, 31) * 255 / 31), out[0][3] = (c >> 15) ? 255 : 0;
      return;
    case 15:
      for (int k = 0; k < 4; k++) out[0][k] = int32_t(Bits(c, 4 * k, 15) * 17);
      return;
    case 6:
      for (int k = 0; k < 4; k++) out[0][k] = b[k];
      return;
    default: break;
  }
  const uint8_t* cb = fmt == 18 ? b : b + 8;
  const uint32_t c0 = uint32_t(cb[0]) | uint32_t(cb[1]) << 8, c1 = uint32_t(cb[2]) | uint32_t(cb[3]) << 8;
  int32_t pal[4][4];
  const auto rgb = [](uint32_t v, int32_t p[4]) {
    p[0] = int32_t(Bits(v, 11, 31) * 255 / 31), p[1] = int32_t(Bits(v, 5, 63) * 255 / 63), p[2] = int32_t(Bits(v, 0, 31) * 255 / 31);
  };
  rgb(c0, pal[0]);
  rgb(c1, pal[1]);
  const bool four = fmt != 18 || c0 > c1;
  for (int k = 0; k < 3; k++) {
    pal[2][k] = four ? (2 * pal[0][k] + pal[1][k]) / 3 : (pal[0][k] + pal[1][k]) / 2;
    pal[3][k] = four ? (pal[0][k] + 2 * pal[1][k]) / 3 : 0;
  }
  pal[0][3] = pal[1][3] = pal[2][3] = 255;
  pal[3][3] = four ? 255 : 0;
  const uint32_t bits = uint32_t(cb[4]) | uint32_t(cb[5]) << 8 | uint32_t(cb[6]) << 16 | uint32_t(cb[7]) << 24;
  for (int t = 0; t < 16; t++)
    for (int k = 0; k < 4; k++) out[t][k] = pal[(bits >> (2 * t)) & 3][k];
  if (fmt == 19) {
    for (int t = 0; t < 16; t++) out[t][3] = int32_t(((b[t / 2] >> (4 * (t & 1))) & 15) * 17);
  } else if (fmt == 20) {
    const int32_t a0 = b[0], a1 = b[1];
    int32_t a8[8];
    for (int k = 2; k < 8; k++)
      a8[k] = a0 > a1 ? ((8 - k) * a0 + (k - 1) * a1) / 7 : ((6 - k) * a0 + (k - 1) * a1) / 5;
    a8[0] = a0, a8[1] = a1;
    if (!(a0 > a1)) a8[6] = 0, a8[7] = 255;
    uint64_t ab = 0;
    for (int k = 0; k < 6; k++) ab |= uint64_t(b[2 + k]) << (8 * k);
    for (int t = 0; t < 16; t++) out[t][3] = a8[(ab >> (3 * t)) & 7];
  }
}

// level 0 as Plume prepares it (prepare_bc, else prepare_rgba), into `found`; false for a texture Plume never keys
bool Prepare(const Record& r, Found& found) {
  const Fields x = Parse(r.f);
  uint32_t bpb, block;
  if (x.dim != 1 || !TexFormat(x.fmt, bpb, block) || x.w > 4096 || x.h > 4096) return false;
  Source& s = found.source;
  s.xenos_format = x.fmt;
  s.width = x.w;
  s.height = x.h;
  const bool pow2 = (x.w & (x.w - 1)) == 0 && (x.h & (x.h - 1)) == 0;
  if ((x.fmt == 18 || x.fmt == 19 || x.fmt == 20) && x.swizzle == kSwizzleIdentity && x.w % 4 == 0 && x.h % 4 == 0 &&
      (pow2 || x.tiled)) {  // prepare_bc: the blocks as they are, 16-bit swapped
    const uint32_t bw = x.w / 4, bh = x.h / 4;
    uint32_t ox, oy;
    PackedBase(r.f, x.w, x.h, 4, ox, oy);
    found.data = Gather(r, x.tiled, bw, bh, std::max(x.pitch / 4, bw), bpb, ox, oy);
    if (x.endian == 1 || x.endian == 2) Swap16(found.data);
    s.format = x.fmt == 18 ? Fmt::BC1 : x.fmt == 19 ? Fmt::BC2 : Fmt::BC3;
    s.pitch = bw * bpb;
  } else {  // prepare_rgba: decoded to RGBA8 with the fetch swizzle
    const uint32_t bw = (x.w + block - 1) / block, bh = (x.h + block - 1) / block;
    const uint32_t pitch = std::max(x.pitch, x.w);
    uint32_t ox, oy;
    PackedBase(r.f, x.w, x.h, block, ox, oy);
    std::vector<uint8_t> blocks = Gather(r, x.tiled, bw, bh, std::max(pitch / block, bw), bpb, ox, oy);
    if (bpb >= 4) {
      for (size_t i = 0; i + 3 < blocks.size(); i += 4) {
        uint8_t* w = &blocks[i];
        if (x.endian == 1) std::swap(w[0], w[1]), std::swap(w[2], w[3]);
        else if (x.endian == 2) std::swap(w[0], w[3]), std::swap(w[1], w[2]);
        else if (x.endian == 3) std::swap(w[0], w[2]), std::swap(w[1], w[3]);
      }
    } else if (x.endian == 1 || x.endian == 2) {
      if (bpb == 2) Swap16(blocks);
      else std::fill(blocks.begin(), blocks.end(), uint8_t(0));  // (one byte: the swap leaves 0, as there)
    }
    found.data.assign(size_t(x.w) * x.h * 4, 0);
    int32_t tex[16][4];
    uint32_t sel[4];
    for (int c = 0; c < 4; c++) sel[c] = (x.swizzle >> (3 * c)) & 7;
    for (uint32_t by = 0; by < bh; by++)
      for (uint32_t bx = 0; bx < bw; bx++) {
        DecodeBlock(x.fmt, &blocks[(size_t(by) * bw + bx) * bpb], tex);
        for (uint32_t t = 0; t < block * block; t++) {
          const uint32_t px = bx * block + t % block, py = by * block + t / block;
          if (px >= x.w || py >= x.h) continue;
          uint8_t* o = &found.data[(size_t(py) * x.w + px) * 4];
          for (int c = 0; c < 4; c++) o[c] = uint8_t(sel[c] < 4 ? tex[t][sel[c]] : sel[c] == 4 ? 0 : 255);
        }
      }
    s.format = Fmt::RGBA8;
    s.pitch = x.w * 4;
  }
  s.data = found.data.data();
  found.key = texture_packs::SourceKey(s);
  return true;
}

bool EndsWith(const std::string& s, const char* tail) {
  const size_t n = std::strlen(tail);
  if (s.size() < n) return false;
  for (size_t i = 0; i < n; i++)
    if (std::tolower(static_cast<unsigned char>(s[s.size() - n + i])) != tail[i]) return false;
  return true;
}

// ---------------------------------------------------------------- the worker

std::mutex g_lock;
Progress g_progress;
std::chrono::steady_clock::time_point g_since = std::chrono::steady_clock::now();
std::atomic<bool> g_cancel{false}, g_running{false};
std::thread g_thread;
std::function<void()> g_on_change;

void Notify() {
  std::function<void()> f;
  {
    std::lock_guard l(g_lock);
    f = g_on_change;
  }
  if (f) f();
}
void SetState(State s) {
  {
    std::lock_guard l(g_lock);
    g_progress.state = s;
    g_since = std::chrono::steady_clock::now();
  }
  Notify();
}
uint64_t FreeBytes(const fs::path& dir) {
  std::error_code ec;
  const auto sp = fs::space(dir, ec);
  return ec ? UINT64_MAX : sp.available;
}
// what a dump takes on disk, from the level 0 bytes as RGBA8 of every record (duplicates included): the game with its
// extra courses measured 2.83 GB of those, 376 MB of PNG and 301 MB of DDS files (docs/TEXTURE-FORMATS.md); a quarter more
uint64_t Estimate(uint64_t rgba_bytes, bool dds) { return dds ? rgba_bytes / 8 : rgba_bytes / 6; }
constexpr uint64_t kReserve = 256ull << 20;  // left free on the disk
constexpr int kRestMs = 4, kBatchRestMs = 60;   // the writer's pace (after each file, after every 32)

void Run(fs::path resources, bool dds) {
#if defined(_WIN32)
  // below normal, not lowest or background mode: at those the thread is starved while it holds the C runtime's
  // heap lock, and the game's threads then wait for it (measured: 85-110 ms frames every few seconds). The rests
  // between files keep it from taking much time.
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
  SetThreadDescription(GetCurrentThread(), L"OutRun texture dump");
#elif defined(__linux__)
  setpriority(PRIO_PROCESS, 0, 10);  // (Linux: this thread only; elsewhere it would be the whole game)
#endif
  const auto t0 = std::chrono::steady_clock::now();
  const fs::path dumps = resources / "textures" / "dumps";
  std::error_code ec;
  fs::create_directories(dumps, ec);
  // a .part file left by a dump that was stopped: never a whole texture
  for (fs::directory_iterator it(dumps, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
    if (EndsWith(it->path().filename().string(), ".part")) fs::remove(it->path(), ec);
  const auto files = ListFiles(resources);
  TEXLOG_INFO("Dump all textures: {} files in {} ({}), counting", files.size(), (resources / "assets").string(),
              dds ? "DDS" : "PNG");
  // 1: count the records and estimate the size
  uint32_t total = 0;
  uint64_t rgba = 0;
  for (const auto& [path, kind] : files) {
    if (g_cancel) break;
    const int n = ReadFile(path, kind, nullptr, &rgba);
    if (n > 0) total += uint32_t(n);
  }
  const uint64_t need = Estimate(rgba, dds), free = FreeBytes(dumps);
  {
    std::lock_guard l(g_lock);
    g_progress.total = total;
    g_progress.need_mb = (need + (1 << 20) - 1) >> 20;
  }
  if (g_cancel) {
    TEXLOG_INFO("Dump all textures: cancelled while counting");
    SetState(State::Cancelled);
    g_running = false;
    return;
  }
  if (!total) {
    TEXLOG_WARN("Dump all textures: no game textures found under {}", resources.string());
    SetState(State::NoFiles);
    g_running = false;
    return;
  }
  // (files already there take no more room: a rough estimate either way, so only an obvious shortage stops it here)
  if (free != UINT64_MAX && free < need + kReserve) {
    TEXLOG_WARN("Dump all textures: about {} MB needed, {} MB free: not started", need >> 20, free >> 20);
    SetState(State::NoSpace);
    g_running = false;
    return;
  }
  TEXLOG_INFO("Dump all textures: {} texture records, about {} MB, {} MB free", total, need >> 20,
              free == UINT64_MAX ? 0 : free >> 20);
  SetState(State::Dumping);
  // 2: dump each key once
  std::unordered_set<uint64_t> seen;
  std::unordered_set<std::string> present;
  for (fs::directory_iterator it(dumps, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
    present.insert(it->path().filename().string());
  uint32_t checked = 0, written = 0, existing = 0;
  bool full = false;
  auto last_note = std::chrono::steady_clock::now();
  for (const auto& [path, kind] : files) {
    if (g_cancel || full) break;
    if (FreeBytes(dumps) < (64ull << 20)) {
      full = true;
      break;
    }
    const int n = ReadFile(path, kind, [&](Found& f) {
      if (g_cancel || full || !seen.insert(f.key).second) return;
      const std::string name = texture_packs::DumpFileName(f.key, f.source, dds);
      if (present.count(name)) {
        existing++;
        return;
      }
      if (texture_packs::WriteDumpFile(dumps / fs::path(std::u8string(name.begin(), name.end())), f.source, dds)) {
        written++;
        present.insert(name);
        // paced: a short rest after each file and a longer one after every 32, so the disk (and a sync client
        // watching the folder) never has a long burst to catch up on while the game runs (docs/TEXTURE-FORMATS.md)
        std::this_thread::sleep_for(std::chrono::milliseconds(written % 32 ? kRestMs : kBatchRestMs));
      } else if (FreeBytes(dumps) < (64ull << 20)) {
        full = true;
      }
    });
    if (n > 0) checked += uint32_t(n);
    {
      std::lock_guard l(g_lock);
      g_progress.checked = std::min(checked, total);
      g_progress.written = written;
      g_progress.existing = existing;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - last_note > std::chrono::milliseconds(250)) Notify(), last_note = now;
    std::this_thread::yield();
  }
  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  {
    std::lock_guard l(g_lock);
    g_progress.checked = full || g_cancel ? checked : total;
    g_progress.written = written;
    g_progress.existing = existing;
  }
  if (full) {
    TEXLOG_WARN("Dump all textures: disk full, stopped after {} new files ({:.1f} s)", written, secs);
    SetState(State::DiskFull);
  } else if (g_cancel) {
    TEXLOG_INFO("Dump all textures: cancelled, {} new files, {} already there ({:.1f} s)", written, existing, secs);
    SetState(State::Cancelled);
  } else {
    TEXLOG_INFO("Dump all textures: done, {} unique textures, {} new files, {} already there, in {:.1f} s", seen.size(),
                written, existing, secs);
    SetState(State::Done);
  }
  g_running = false;
}

}  // namespace

std::vector<std::pair<fs::path, Kind>> ListFiles(const fs::path& resources) {
  std::vector<std::pair<fs::path, Kind>> out;
  for (const char* top : {"assets", "extra"}) {
    std::error_code ec;
    const fs::path root = resources / top;
    std::vector<std::pair<fs::path, Kind>> here;
    for (fs::recursive_directory_iterator it(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (!it->is_regular_file(ec)) continue;
      const std::string name = it->path().filename().string();
      if (EndsWith(name, "_smt.sz")) here.emplace_back(it->path(), Kind::Model);
      else if (EndsWith(name, "xst.sz")) here.emplace_back(it->path(), Kind::Sprites);
      else if (EndsWith(name, ".dat")) {
        const std::string rel = fs::relative(it->path(), root, ec).generic_string();
        if (rel.rfind("PL_XB/", 0) == 0) here.emplace_back(it->path(), Kind::Pages);
      }
    }
    // the scanner's order: models, then sprite sheets, then pages, each sorted
    std::sort(here.begin(), here.end(), [](const auto& a, const auto& b) {
      return a.second != b.second ? a.second < b.second : a.first < b.first;
    });
    out.insert(out.end(), here.begin(), here.end());
  }
  return out;
}

int ReadFile(const fs::path& path, Kind kind, const std::function<void(Found&)>& each, uint64_t* raw_bytes) {
  std::vector<uint8_t> d, gpz;
  if (kind == Kind::Pages) {
    d = ReadAll(path);
    if (d.empty()) return -1;
  } else if (!Unpacked(path, d)) {
    return -1;
  }
  std::vector<Record> records;
  if (kind == Kind::Model) ModelRecords(d, records);
  else if (kind == Kind::Sprites) SpriteRecords(d, records);
  else {
    fs::path g = path;
    g.replace_extension(".gpz");
    std::error_code ec;
    if (!fs::exists(g, ec)) return 0;
    PageRecords(d, g, gpz, records);
  }
  for (const Record& r : records) {
    const Fields x = Parse(r.f);
    uint32_t bpb, block;
    if (x.dim != 1 || !TexFormat(x.fmt, bpb, block) || x.w > 4096 || x.h > 4096) continue;
    if (raw_bytes) *raw_bytes += uint64_t(x.w) * x.h * 4;
    if (!each) continue;
    Found f;
    if (Prepare(r, f)) each(f);
  }
  return int(records.size());
}

bool Toggle(const fs::path& resources, bool dds) {
  if (g_running) {
    g_cancel = true;
    TEXLOG_INFO("Dump all textures: cancel asked");
    return false;
  }
  if (g_thread.joinable()) g_thread.join();
  g_cancel = false;
  g_running = true;
  {
    std::lock_guard l(g_lock);
    g_progress = {};
  }
  SetState(State::Counting);
  g_thread = std::thread(Run, resources, dds);
  return true;
}
void Cancel() {
  if (g_running) g_cancel = true;
}
bool Running() { return g_running; }
Progress Get() {
  std::lock_guard l(g_lock);
  Progress p = g_progress;
  p.since = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_since).count();
  return p;
}
void SetOnChange(std::function<void()> f) {
  std::lock_guard l(g_lock);
  g_on_change = std::move(f);
}
void Shutdown() {
  g_cancel = true;
  if (g_thread.joinable()) g_thread.join();
  std::lock_guard l(g_lock);
  g_on_change = nullptr;
}

}  // namespace outrun::texture_dump_all
