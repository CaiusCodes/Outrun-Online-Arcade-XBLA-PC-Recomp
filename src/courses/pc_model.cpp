// The PC edition's models (container version 10) -> this game's (version 13): Or2Model in setup/portable/Or2Converter.cs.
//
// Version 10 ("pmt") is little-endian, with DDS textures and the index data in the system part. Version 13 ("smt") has
// Xenos tiled textures (DXT swapped 8-in-16, ARGB 8-in-32) with 52-byte big-endian headers, and behind them the vertex data
// swapped 8-in-32 and the index data swapped 8-in-16, both in the video part.
#include "model.h"

#include <algorithm>
#include <map>
#include <set>

namespace outrun::courses {
namespace {
int64_t At(int64_t v, const Bytes& p) {
  if (v < 0 || v > int64_t(p.size())) throw Damaged("offset outside the file");
  return v;
}
void Patch(Bytes& b, int64_t o, int64_t v) {
  if (v < 0 || v > int64_t(UINT32_MAX)) throw Damaged("offset out of range");
  if (o < 0 || o + 4 > int64_t(b.size())) throw Damaged("a record is outside the file");
  Put32(b.data() + o, uint32_t(v));
}
Bytes Slice(const Bytes& p, int64_t start, int64_t end) {
  if (start < 0 || end > int64_t(p.size()) || end < start) throw Damaged("data outside the file");
  return Bytes(p.begin() + start, p.begin() + end);
}
void Swap16(uint8_t* b, size_t size) {
  if (size % 2) throw Damaged("odd 16-bit data length");
  for (size_t i = 0; i < size; i += 2) std::swap(b[i], b[i + 1]);
}
void Swap32(uint8_t* b, size_t size) {
  if (size % 4) throw Damaged("32-bit data length not a multiple of 4");
  for (size_t i = 0; i < size; i += 4) std::swap(b[i], b[i + 3]), std::swap(b[i + 1], b[i + 2]);
}

// ---- the Xbox 360's texture layout
int64_t Align(int64_t v, int64_t n) { return (v + n - 1) / n * n; }
int Log2(int64_t v) {
  int r = 0;
  while ((int64_t(1) << r) < v) ++r;
  return r;
}
// Where the block (x, y) of a tiled picture of `pitch` blocks a row lies; lb: log2 of the bytes per block.
int64_t Tiled(int64_t x, int64_t y, int64_t pitch, int lb) {
  int64_t macro = ((y >> 5) * (pitch >> 5)) << (lb + 7), micro = ((y & 6) << 2) << lb;
  const int64_t row = macro + ((micro & ~int64_t(0xF)) << 1) + (micro & 0xF) + ((y & 8) << (3 + lb)) + ((y & 1) << 4);
  macro = (x >> 5) << (lb + 7), micro = (x & 7) << lb;
  const int64_t offset = row + macro + ((micro & ~int64_t(0xF)) << 1) + (micro & 0xF);
  return ((offset & ~int64_t(0x1FF)) << 3) + ((offset & 0x1C0) << 2) + (offset & 0x3F) + ((y & 16) << 7) +
         (((((y & 8) >> 2) + (x >> 3)) & 3) << 6);
}
// Texel offset of a mip level inside the packed tail.
void PackedOffset(int w, int h, int mip, int& ox, int& oy) {
  const int lw = Log2(w), lh = Log2(h), ls = std::min(lw, lh);
  if (ls > 4 + mip) throw Damaged("mip level not in the packed tail");
  const int b = ls > 4 ? ls - 4 : 0, pm = mip - b;
  ox = oy = 0;
  if (pm < 3) (lw > lh ? oy : ox) = 16 >> pm;
  else if (lw > lh) ox = (1 << (lw - b)) >> (pm - 2);
  else oy = (1 << (lh - b)) >> (pm - 2);
}
struct Level {
  int level;
  int64_t region, pitch, ox, oy;
};
// The first level in the packed tail.
int PackedStart(int w, int h, int mips) {
  for (int l = 0; l < mips; ++l)
    if (std::min(std::max(1, w >> l), std::max(1, h >> l)) <= 16) return l;
  return mips;
}
// bs, bd: bytes per block, texels per block side.
std::vector<Level> TextureLayout(int w, int h, int mips, int bs, int bd, int64_t& total, int64_t& base) {
  const auto blocks = [bd](int texels) { return int64_t(std::max(1, (texels + bd - 1) / bd)); };
  const int64_t bw = blocks(w), bh = blocks(h);
  std::vector<Level> levels;
  const int packed = PackedStart(w, h, mips);
  int ox, oy;
  if (packed == 0) {
    const int64_t pitch = Align(bw, 32);
    for (int l = 0; l < mips; ++l) {
      PackedOffset(w, h, l, ox, oy);
      if (mips == 1) ox = oy = 0;  // (one level: the header has no packed-tail bit, so it is read at 0)
      levels.push_back({l, 0, pitch, ox / bd, oy / bd});
    }
    total = Align(pitch * Align(bh, 32) * bs, 4096), base = 0;
    return levels;
  }
  base = Align(Align(bw, 32) * Align(bh, 32) * bs, 4096);
  levels.push_back({0, 0, Align(bw, 32), 0, 0});
  int64_t at = base;
  for (int l = 1; l < mips; ++l) {
    if (l < packed) {
      const int64_t pitch = Align(blocks(std::max(1, w >> l)), 32);
      levels.push_back({l, at, pitch, 0, 0});
      at += Align(pitch * Align(blocks(std::max(1, h >> l)), 32) * bs, 4096);
    } else {
      PackedOffset(w, h, l, ox, oy);
      levels.push_back({l, at, Align(blocks(w >> packed), 32), ox / bd, oy / bd});
    }
  }
  if (packed < mips) at += Align(Align(blocks(w >> packed), 32) * Align(blocks(h >> packed), 32) * bs, 4096);
  total = at;
  return levels;
}

struct Converted {
  Bytes data, header;
  int64_t slot;  // its room in the video part
  int64_t used;  // bytes read of the PC texture
};
// src: file offset of the PC texture; word: its format, levels and size.
Converted ConvertTexture(const Bytes& p, int64_t src, uint32_t word, bool compact_cubes) {
  const int format = int(word >> 8 & 0xFF), mips = std::max(1, int(word >> 16 & 0xF));
  const int w = 1 << (word >> 20 & 0xF), h = 1 << (word >> 24 & 0xF);
  const bool cube = word & 4;
  int bs = 0, bd = 4;
  uint32_t xenos = 0;
  switch (format) {
    case 0x0C: bs = 8, xenos = 0x52; break;                      // DXT1
    case 0x0E: bs = 16, xenos = 0x53; break;                     // DXT3
    case 0x0F: bs = 16, xenos = 0x54; break;                     // DXT5
    case 0x06: case 0x07: bs = 4, bd = 1, xenos = 0x86; break;   // ARGB, XRGB
    default: throw Damaged("unknown texture format " + std::to_string(format));
  }
  const int lb = bs == 4 ? 2 : bs == 8 ? 3 : 4;
  // Stage files have a 128-byte DDS header in front of each texture; fork objects store the blocks alone.
  int64_t at = src;
  if (src >= 0 && src + 4 <= int64_t(p.size()) && std::equal(p.begin() + src, p.begin() + src + 4, "DDS ")) at += 128;
  int64_t total, base;
  const auto levels = TextureLayout(w, h, mips, bs, bd, total, base);
  const int faces = cube ? 6 : 1;
  const int64_t size = total * faces;
  if (size > int64_t(1) << 30) throw Damaged("texture too large");
  Converted result;
  result.data.resize(size_t(size));
  Bytes line;
  for (int face = 0; face < faces; ++face)
    for (const Level& level : levels) {
      const int64_t across = std::max(1, (std::max(1, w >> level.level) + bd - 1) / bd);
      const int64_t down = std::max(1, (std::max(1, h >> level.level) + bd - 1) / bd);
      const size_t row = size_t(across * bs);
      for (int64_t y = 0; y < down; ++y, at += int64_t(row)) {
        if (at < 0 || at + int64_t(row) > int64_t(p.size())) throw Damaged("data outside the file");
        line.assign(p.begin() + at, p.begin() + at + int64_t(row));
        if (bd == 4) Swap16(line.data(), row);
        else Swap32(line.data(), row);
        for (int64_t x = 0; x < across; ++x) {
          const int64_t to = face * total + level.region + Tiled(x + level.ox, y + level.oy, level.pitch, lb);
          if (to < 0 || to + bs > size) throw Damaged("texture block outside its layout");
          std::copy_n(&line[size_t(x * bs)], bs, &result.data[size_t(to)]);
        }
      }
    }
  result.slot = compact_cubes ? size : total * faces * faces;  // (cube maps over-allocated, as the original tool does)
  const int64_t pitch = std::max(Align(w, 32 * bd), int64_t(32 * bd));
  const uint32_t mip_at = mips > 1 && PackedStart(w, h, mips) > 0 ? uint32_t(base) : 0;
  const uint32_t words[13] = {3, 1, 0, 0, 0, 0xFFFF0000, 0xFFFF0000,
                              0x80000002u | uint32_t(pitch / 32) << 22,
                              xenos,
                              uint32_t(w - 1) | uint32_t(h - 1) << 13 | uint32_t(faces - 1) << 26,
                              bd == 1 ? 0xC14u : 0xD10u,
                              uint32_t(mips - 1) << 6,
                              mip_at | (mips > 1 ? 0x800u : 0u) | (cube ? 3u : 1u) << 9};
  for (const uint32_t v : words)
    for (const int shift : {24, 16, 8, 0}) result.header.push_back(uint8_t(v >> shift));
  result.used = at - src;
  return result;
}
}  // namespace

Bytes ConvertPcModel(const Bytes& p, bool compact_cubes) {
  if (p.size() < 0x10 + 24) throw Damaged("file too short");
  constexpr int64_t kSystem = 0x10;
  const int64_t system_size = U32(p, 8), video_size = U32(p, 12), video_at = kSystem + system_size;
  if (video_at + video_size > int64_t(p.size())) throw Damaged("sizes don't match the file");
  const int64_t objects = U32(p, kSystem + 4), textures = U32(p, kSystem + 8);
  const int64_t pointers = 24 + objects * 60 + 4;  // in the system part
  const int64_t table = pointers + textures * 4;
  const int64_t xo = At(kSystem + table + 4, p) - 4;
  if (!std::equal(p.begin() + xo, p.begin() + xo + 4, "XPR0")) throw Damaged("texture table not where expected");
  struct Texture {
    int64_t record;
    uint32_t offset, format;
  };
  std::vector<Texture> texs;
  for (int64_t k = 0; k < textures; ++k) {
    const int64_t o = At(kSystem + table + 12 + k * 20 + 20, p) - 20;
    if (U32(p, o) != 0x00040001) throw Damaged("texture record " + std::to_string(k) + " not recognised");
    texs.push_back({o, U32(p, o + 4), U32(p, o + 12)});
  }
  // The vertex buffer records, and the index buffer records with their bytes, each once and in file order.
  std::set<uint32_t> vertex_records;
  std::map<uint32_t, uint32_t> index_records;
  for (int64_t oi = 0; oi < objects; ++oi) {
    const int64_t qo = At(kSystem + 24 + oi * 60 + 60, p) - 60;
    uint32_t q[15];
    for (int i = 0; i < 15; ++i) q[i] = U32(p, qo + i * 4);
    const uint32_t formats = U32(p, At(kSystem + int64_t(q[5]) + 52, p) - 52 + 9 * 4);
    for (int64_t j = 0; j < formats; ++j) {
      const int64_t fo = At(kSystem + int64_t(q[12]) + j * 44 + 32, p) - 32;
      const uint32_t streams = U32(p, fo);
      if (streams > 4) throw Damaged("mesh " + std::to_string(j) + " not recognised");  // (its record holds four)
      index_records[U32(p, At(kSystem + int64_t(q[1]) + j * 4 + 4, p) - 4)] = U32(p, fo + 24);
      for (int64_t k = 0; k < streams; ++k) vertex_records.insert(U32(p, At(kSystem + int64_t(q[2]) + j * 16 + k * 4 + 4, p) - 4));
    }
  }
  Bytes system = Slice(p, kSystem, kSystem + system_size), video, headers;

  // textures
  int64_t textures_end = 0;
  for (size_t k = 0; k < texs.size(); ++k) {
    const Texture& t = texs[k];
    const Converted made = ConvertTexture(p, video_at + t.offset, t.format, compact_cubes);
    textures_end = std::max(textures_end, int64_t(t.offset) + made.used);
    Patch(system, t.record - kSystem + 4, int64_t(video.size()));
    Patch(system, pointers + int64_t(k) * 4, system_size + int64_t(k) * 52);
    Append(video, made.data.data(), made.data.size());
    video.resize(video.size() + size_t(made.slot - int64_t(made.data.size())));
    Append(headers, made.header.data(), made.header.size());
  }
  const int64_t converted_end = int64_t(video.size());

  // vertex buffers: one region, kept in order
  if (vertex_records.empty()) throw Damaged("no vertex buffers");
  int64_t vertices_at = INT64_MAX;
  for (const uint32_t r : vertex_records) vertices_at = std::min(vertices_at, int64_t(U32(p, At(kSystem + int64_t(r) + 8, p) - 4)));
  // They follow the last texture, sometimes after padding (8 bytes in stage files, up to 0x800 in fork objects).
  if (vertices_at < textures_end || vertices_at - textures_end > 0x800) throw Damaged("vertex data not after the textures");
  if (vertices_at > video_size) throw Damaged("data outside the file");
  Append(video, p.data() + video_at + vertices_at, size_t(video_size - vertices_at));
  Swap32(video.data() + converted_end, size_t(video_size - vertices_at));
  int64_t header = system_size + int64_t(headers.size());
  for (const uint32_t r : vertex_records) {
    Patch(system, int64_t(r) + 4, int64_t(U32(p, kSystem + int64_t(r) + 4)) - vertices_at + converted_end);
    Patch(system, int64_t(r) + 8, header);
    header += 32;
  }
  // index buffers: from the system part, packed after the vertex data
  for (const auto& [r, bytes] : index_records) {
    const int64_t from = U32(p, kSystem + int64_t(r) + 4);
    Patch(system, int64_t(r) + 4, int64_t(video.size()));
    Patch(system, int64_t(r) + 8, header);
    header += 32;
    Bytes indices = Slice(p, kSystem + from, kSystem + from + bytes);
    Swap16(indices.data(), indices.size());
    Append(video, indices.data(), indices.size());
  }
  const size_t room = 32 * (vertex_records.size() + index_records.size());
  Bytes result(p.begin(), p.begin() + 0x10);
  Patch(result, 8, int64_t(system.size() + headers.size() + room));
  Patch(result, 12, int64_t(video.size()));
  result.reserve(0x10 + system.size() + headers.size() + room + video.size());
  Append(result, system.data(), system.size());
  Append(result, headers.data(), headers.size());
  result.resize(result.size() + room);
  Append(result, video.data(), video.size());
  return result;
}

}  // namespace outrun::courses
