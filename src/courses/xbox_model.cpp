// The stage models of the original Xbox OutRun 2 and Coast 2 Coast -> this game's: Or2XboxModel in
// setup/portable/Or2XboxModel.cs (the research behind it: tools/scud_daytona).
//
// OutRun 2's files are Sumo containers version 12: 32-bit textures in Morton order, normals packed into 32 bits, quads and
// triangle lists, and the matrices next to each object. Coast 2 Coast's have the PC edition's records (version 10) with the
// same textures and normals as OutRun 2's. ToPc turns either into the PC edition's container, which ConvertPcModel turns
// into this game's. What isn't understood is refused.
//
// The sums below must come out the same on every processor: no fused multiply-add (CMakeLists.txt sets
// -ffp-contract=off for this file as well).
#include "model.h"

#include <algorithm>
#include <cmath>

#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

namespace outrun::courses {
namespace {
constexpr int64_t kNode = 56, kGroup = 20, kFormat = 44, kMaterial = 88;
constexpr uint32_t kTriangleList = 5, kTriangleStrip = 6, kQuadList = 8, kNone = 0xFFFFFFFF;

std::string Hex(uint32_t v) {
  std::string text;
  do text.insert(text.begin(), "0123456789ABCDEF"[v & 15]);
  while (v >>= 4);
  return "0x" + text;
}

// One part of the file; everything read from it is checked against its end.
class Part {
 public:
  Part(const Bytes& data, int64_t start, int64_t length) : data_(data), start_(start), length_(length) {}
  // The place in Data() of `count` records of `size` bytes.
  int64_t At(int64_t offset, int64_t count, int64_t size, const char* what) const {
    if (offset < 0 || count < 0 || count > length_ || offset + count * size > length_) throw Damaged(std::string(what) + " is outside the file");
    return start_ + offset;
  }
  uint32_t U32(int64_t at) const { return Le32(&data_[size_t(At(at, 1, 4, "a record"))]); }
  int32_t I32(int64_t at) const { return int32_t(U32(at)); }
  const uint8_t* Data(int64_t at) const { return data_.data() + at; }
  const Bytes& All() const { return data_; }

 private:
  const Bytes& data_;
  int64_t start_, length_;
};

// A part being written.
class Output {
 public:
  explicit Output(int64_t capacity) { data.reserve(size_t(std::min(capacity, int64_t(64) << 20))); }
  Bytes data;
  int64_t Size() const { return int64_t(data.size()); }
  // Room for `count` more bytes, zero; returns its place.
  int64_t Grow(int64_t count) {
    if (Size() + count > int64_t(1) << 30) throw Damaged("the model is too large");
    const int64_t at = Size();
    data.resize(size_t(at + count));
    return at;
  }
  void Copy(const uint8_t* from, int64_t count) {
    const int64_t to = Grow(count);
    if (count) std::memcpy(&data[size_t(to)], from, size_t(count));
  }
  void U32(uint32_t v) { Patch(Grow(4), v); }
  void F32(double v) { U32(std::bit_cast<uint32_t>(float(v))); }
  void Patch(int64_t at, int64_t v) { Put32(&data[size_t(at)], uint32_t(v)); }
  void Pad(int64_t step) { Grow((step - Size() % step) % step); }
};

// ---- textures
struct TextureInfo {
  int format, mips, width, height;
  bool cube;
  explicit TextureInfo(uint32_t word)
      : format(int(word >> 8 & 0xFF)), mips(std::max(1, int(word >> 16 & 0xF))), width(1 << (word >> 20 & 0xF)),
        height(1 << (word >> 24 & 0xF)), cube(word & 4) {}
  bool Plain() const { return format == 0x06 || format == 0x07; }  // A8R8G8B8, X8R8G8B8
  // One face with all its levels, stored without gaps.
  int64_t Size() const {
    const int block = format == 0x0C ? 8 : format == 0x0E || format == 0x0F ? 16 : 0;
    if (!block && !Plain()) throw Damaged("texture format " + Hex(uint32_t(format)) + " is not supported");
    int64_t total = 0;
    for (int level = 0; level < mips; ++level) {
      const int64_t w = std::max(1, width >> level), h = std::max(1, height >> level);
      total += block ? (w + 3) / 4 * ((h + 3) / 4) * block : w * h * 4;
    }
    return total;
  }
};
// Morton order to plain rows: the address of a texel has the bits of x and y in turns, x first; the longer side's
// remaining bits follow on top. Each level is stored on its own.
Bytes Unswizzle(const uint8_t* data, const TextureInfo& info, int64_t size) {
  Bytes result(static_cast<size_t>(size));
  uint8_t* to = result.data();
  for (int level = 0; level < info.mips; ++level) {
    const int w = std::max(1, info.width >> level), h = std::max(1, info.height >> level);
    uint32_t x_mask = 0, y_mask = 0, bit = 1;
    for (int side = 1; side < w || side < h; side <<= 1) {
      if (side < w) x_mask |= bit, bit <<= 1;
      if (side < h) y_mask |= bit, bit <<= 1;
    }
    uint32_t ya = 0;
    for (int y = 0; y < h; ++y, ya = (ya - y_mask) & y_mask) {
      uint32_t xa = 0;
      for (int x = 0; x < w; ++x, xa = (xa - x_mask) & x_mask, to += 4) std::memcpy(to, data + size_t(xa | ya) * 4, 4);
    }
    data += int64_t(w) * h * 4;
  }
  return result;
}
// DXT1 blocks whose first colour isn't larger than the second can hold transparent texels (index 3).
bool HasHoles(const uint8_t* data, const TextureInfo& info) {
  if (info.format != 0x0C) return false;
  for (int64_t n = int64_t(std::max(1, info.width / 4)) * std::max(1, info.height / 4); n > 0; --n, data += 8) {
    if (Le16(data) > Le16(data + 2)) continue;
    const uint32_t texels = Le32(data + 4);
    if (texels & texels >> 1 & 0x55555555) return true;
  }
  return false;
}
// Writes one texture behind a marker in place of a DDS header (ConvertPcModel skips it). Returns its size.
int64_t WriteTexture(Output& video, const Part& source, int64_t at, uint32_t& word, bool& holes) {
  const TextureInfo info(word);
  const int64_t chain = info.Size();
  int64_t size = chain, step = chain;
  int faces = 1;
  if (info.cube) {
    // Cube maps: every face starts on 128 bytes. Only the full size is kept, because the game has no cube map with smaller
    // levels that would show how it wants them.
    if (info.Plain()) throw Damaged("a cube map without compression is not supported");
    word = (word & ~0xF0000u) | 0x10000, size = TextureInfo(word).Size(), step = (chain + 127) / 128 * 128, faces = 6;
  }
  video.Patch(video.Grow(128), 0x20534444);  // "DDS "
  for (int face = 0; face < faces; ++face) {
    const uint8_t* from = source.Data(source.At(at + face * step, 1, chain, "a texture"));
    if (info.Plain()) video.Copy(Unswizzle(from, info, chain).data(), size);
    else video.Copy(from, size);
  }
  holes = HasHoles(source.Data(source.At(at, 1, chain, "a texture")), info);
  return size * faces;
}

// ---- draw parts: the game only takes triangle strips
using Indices = std::vector<uint16_t>;
// Quad a,b,c,d -> b,b,a,c,d,d: the doubled ends join the quads, and the very last index isn't needed.
Indices QuadsToStrip(const Indices& q) {
  Indices strip;
  strip.reserve(q.size() / 4 * 6);
  for (size_t i = 0; i < q.size(); i += 4) strip.insert(strip.end(), {q[i + 1], q[i + 1], q[i], q[i + 2], q[i + 3], q[i + 3]});
  strip.pop_back();
  return strip;
}
// The strip that begins with the triangle at `first`, turned by `turn` corners, as long as the next one fits.
void Run(const Indices& t, size_t first, size_t turn, Indices& run) {
  run.clear();
  for (size_t k = 0; k < 3; ++k) run.push_back(t[first + (turn + k) % 3]);
  for (size_t i = first + 3; i < t.size(); i += 3) {
    const size_t n = run.size();
    uint16_t p = run[n - 2], q = run[n - 1];
    if (n % 2) std::swap(p, q);
    if (t[i] == p && t[i + 1] == q) run.push_back(t[i + 2]);
    else if (t[i + 1] == p && t[i + 2] == q) run.push_back(t[i]);
    else if (t[i + 2] == p && t[i] == q) run.push_back(t[i + 1]);
    else break;
  }
}
// Joins triangles in their own order (it matters for transparent parts). One that shares the right edge with the one before
// adds one index; otherwise a new run starts behind repeated indices.
Indices TrianglesToStrip(const Indices& t) {
  Indices strip, run, best;
  strip.reserve(t.size() * 2);
  for (size_t i = 0; i < t.size(); i += (best.size() - 2) * 3) {
    best.clear();
    for (size_t turn = 0; turn < 3; ++turn) {
      Run(t, i, turn, run);
      if (run.size() > best.size()) std::swap(best, run);
    }
    if (!strip.empty()) {
      // (once more when the run would start on an odd place: every second triangle is turned over)
      strip.push_back(uint16_t(strip.back())), strip.push_back(best[0]);
      if (strip.size() % 2) strip.push_back(best[0]);
    }
    strip.insert(strip.end(), best.begin(), best.end());
  }
  return strip;
}

// ---- vertices
int VertexSize(uint32_t fvf, bool packed) {
  if (fvf == 0) return packed ? 44 : 52;  // bump-mapped water: position, normal, two texture places, tangent
  return 12 + (fvf & 0x10 ? packed ? 4 : 12 : 0) + (fvf & 0x40 ? 4 : 0) + (fvf & 0x80 ? 4 : 0) + 8 * int(fvf >> 8 & 0xF);
}
double Fraction(uint32_t value, int bits) {
  const int32_t v = int32_t(value << (32 - bits)) >> (32 - bits);
  return std::max(-1.0, v / double((1 << (bits - 1)) - 1));
}
// Coast 2 Coast's water keeps the order of the PC edition's (and of this game's own water), but holds the direction across
// the ripples, of any length. The PC edition has the one along them, of length 1.
void WriteAlong(Output& video, const uint8_t* across, int64_t normal) {
  const double x = courses::F32(across), y = courses::F32(across + 4), z = courses::F32(across + 8);
  const uint8_t* n = &video.data[size_t(normal)];
  const double nx = courses::F32(n), ny = courses::F32(n + 4), nz = courses::F32(n + 8);
  double a = y * nz - z * ny, b = z * nx - x * nz, c = x * ny - y * nx;
  const double length = std::sqrt(a * a + b * b + c * c);
  if (length > 0) a /= length, b /= length, c /= length;
  video.F32(a), video.F32(b), video.F32(c);
}
// The normal is 11:11:10 signed fractions on the Xbox, three floats in the game. Water also changes its order: the game reads
// the tangent before the second texture place.
void WriteVertices(Output& video, const uint8_t* v, int64_t count, int64_t stride, bool water, bool c2c) {
  for (; count > 0; --count, v += stride) {
    const uint32_t normal = Le32(v + 12);
    video.Copy(v, 12);
    video.F32(Fraction(normal & 0x7FF, 11)), video.F32(Fraction(normal >> 11 & 0x7FF, 11)), video.F32(Fraction(normal >> 22, 10));
    if (!water) video.Copy(v + 16, stride - 16);
    else if (!c2c) video.Copy(v + 16, 8), video.Copy(v + 32, 12), video.Copy(v + 24, 8);
    else video.Copy(v + 16, 16), WriteAlong(video, v + 32, video.Size() - 28);
  }
}

// ---- materials
uint32_t StageFlags(uint32_t flags, bool holes) {
  if (flags & 0xC00) throw Damaged("unknown texture flags " + Hex(flags));
  uint32_t result = (flags & 0x3FF) | (flags >> 12 & 0xFFFF) << 10 | (flags & 0xF0000000);
  for (int shift = 10; shift <= 13; shift += 3) {
    const uint32_t mode = result >> shift & 7;
    if (mode == 5) result = (result & ~(7u << shift)) | 3u << shift;  // clamp to edge: only on the original Xbox
    else if (mode < 1 || mode > 3) throw Damaged("texture address mode " + std::to_string(mode) + " is not supported");
  }
  if (holes && (result >> 13 & 7) == 1) result |= 0x100;  // the game clamps V itself where a part stays inside 0..1
  return result;
}
void WriteMaterials(Output& system, const Part& source, int64_t at, int64_t count, uint32_t colours, const std::vector<bool>& holes) {
  source.At(at, count, kMaterial, "the material table");
  for (int64_t i = 0; i < count; ++i) {
    uint32_t w[22];
    for (int k = 0; k < 22; ++k) w[k] = source.U32(at + i * kMaterial + k * 4);
    if (w[0] >= colours) throw Damaged("a material uses a colour set that does not exist");
    for (int stage = 2; stage < 22; stage += 5) {
      if (w[stage + 4] == kNone) {
        w[stage] = 0x22400, w[stage + 1] = 0, w[stage + 2] = 0;
        continue;
      }
      if (w[stage + 4] >= holes.size()) throw Damaged("a material uses a texture that does not exist");
      w[stage] = StageFlags(w[stage], holes[w[stage + 4]]);
      const float bias = std::bit_cast<float>(w[stage + 2]);  // sharpness: a fraction on the Xbox, a whole number here
      if (!(bias > -16 && bias < 16)) throw Damaged("unexpected texture sharpness");
      w[stage + 2] = uint32_t(int32_t(bias));
    }
    for (const uint32_t word : w) system.U32(word);
  }
}

// ---- objects
struct Layout {
  uint32_t fvf = 0, kind = 0;
  int64_t streams = 0, stride = 0, index_at = 0, index_count = 0, vertex_bytes = 0, vertex_at[4] = {}, index_record = 0;
  Indices strips;
};
// An object that is written, up to what lies behind all objects: its matrices and index data.
struct Model {
  uint32_t record[15] = {};
  int64_t matrices_at = 0, matrices = 0;
  uint32_t formats = 0, parts = 0, materials = 0, colours = 0;
  std::vector<Layout> layouts;
};

// The node count isn't stored: the child and next links from node 0 must cover all of 0..n-1.
int CountNodes(const Part& source, int64_t at) {
  std::vector<int> open{0};
  std::vector<bool> seen;
  int count = 0;
  while (!open.empty()) {
    const int index = open.back();
    open.pop_back();
    source.At(at + int64_t(index) * kNode, 1, kNode, "a node");
    if (size_t(index) >= seen.size()) seen.resize(size_t(index) + 1);
    if (seen[size_t(index)]) throw Damaged("node " + std::to_string(index) + " is linked twice");
    seen[size_t(index)] = true, ++count;
    const int child = source.I32(at + int64_t(index) * kNode + 32), next = source.I32(at + int64_t(index) * kNode + 36);
    if (next >= 0) open.push_back(next);
    if (child >= 0) open.push_back(child);
  }
  if (int(seen.size()) != count) throw Damaged("the node links do not cover all nodes");
  return count;
}

// Vertex format `i` of an object (q: its record): where its vertices and indices lie.
Layout ReadLayout(const Part& source, const Part& vertices, const uint32_t* q, int64_t i) {
  const int64_t at = int64_t(q[12]) + i * kFormat;
  Layout f;
  f.fvf = source.U32(at + 32), f.kind = source.U32(at + 40);
  const uint32_t streams = source.U32(at), index_bytes = source.U32(at + 24), vertex_bytes = source.U32(at + 28), stride = source.U32(at + 36);
  if (streams < 1 || streams > 4) throw Damaged("unexpected number of vertex streams: " + std::to_string(streams));
  const bool known = stride == uint32_t(VertexSize(f.fvf, true)) && (f.kind == 3 ? f.fvf == 0 : f.kind != 1 && (f.fvf & 0x10));  // (kind 3: water)
  if (!known)
    throw Damaged("vertex layout " + Hex(f.fvf) + " of kind " + std::to_string(f.kind) + " and " + std::to_string(stride) + " bytes is not supported");
  if (vertex_bytes % stride || index_bytes % 2) throw Damaged("vertex or index data is not whole");
  f.streams = streams, f.stride = stride, f.vertex_bytes = vertex_bytes, f.index_count = index_bytes / 2;
  f.index_at = source.At(source.U32(int64_t(source.U32(int64_t(q[1]) + i * 4)) + 4), index_bytes, 1, "index data");
  for (int64_t k = 0; k < streams; ++k)
    f.vertex_at[k] = vertices.At(source.U32(int64_t(source.U32(int64_t(q[2]) + i * 16 + k * 4)) + 4), vertex_bytes, 1, "vertex data");
  return f;
}

// The vertex formats and what follows them: the game's own table, vertex and index buffers.
void WriteBuffers(Output& system, Output& video, const Part& vertices, Model& model, bool c2c) {
  uint32_t* record = model.record;
  const int64_t formats = model.formats;
  record[12] = uint32_t(system.Size());
  for (const Layout& f : model.layouts) {
    const int size = VertexSize(f.fvf, false);
    system.U32(uint32_t(f.streams)), system.Grow(20), system.U32(uint32_t(f.strips.size()) * 2);
    system.U32(uint32_t(f.vertex_bytes / f.stride * size)), system.U32(f.fvf), system.U32(uint32_t(size)), system.U32(f.kind);
  }
  record[3] = uint32_t(system.Size()), system.Grow(formats * model.materials * 24);  // filled in by the game
  // Vertex buffers: a table of four records a format, then the records { 0, place, 0 }.
  record[2] = uint32_t(system.Size());
  int64_t records = system.Size() + formats * 16;
  for (int64_t i = 0; i < formats * 4; ++i) system.U32(uint32_t(records + i * 12));
  for (const Layout& f : model.layouts)
    for (int64_t k = 0; k < 4; ++k) {
      const int64_t at = system.Grow(12);
      if (k >= f.streams) continue;
      video.Pad(16), system.Patch(at + 4, video.Size());
      WriteVertices(video, vertices.Data(f.vertex_at[k]), f.vertex_bytes / f.stride, f.stride, f.kind == 3, c2c);
    }
  record[1] = uint32_t(system.Size()), records = system.Size() + formats * 4;
  for (int64_t i = 0; i < formats; ++i) system.U32(uint32_t(records + i * 12));
  for (Layout& f : model.layouts) f.index_record = system.Grow(12);
}

Model WriteObject(Output& system, Output& video, const Part& source, const Part& vertices, int64_t record_at, const std::vector<bool>& holes) {
  uint32_t q[15], h[13];
  for (int i = 0; i < 15; ++i) q[i] = source.U32(record_at + i * 4);
  for (int i = 0; i < 13; ++i) h[i] = source.U32(int64_t(q[5]) + i * 4);
  if (h[0] != 0x30 || q[7] != q[5] + 0x30) throw Damaged("not a model of the original Xbox OutRun 2");
  Model model;
  model.formats = h[9], model.materials = h[10], model.colours = h[11];
  const uint32_t formats = model.formats, materials = model.materials, colours = model.colours;
  if (formats > 64 || materials > 4096 || colours > 4096) throw Damaged("unreasonable counts in a model header");
  uint32_t* record = model.record;
  const int64_t node_at = q[7], list_at = q[8], group_at = q[9], part_at = q[10];

  // nodes
  const int nodes = CountNodes(source, node_at);
  int64_t lists = 0;
  record[7] = uint32_t(system.Size());
  for (int64_t i = 0; i < nodes; ++i) {
    const int64_t at = node_at + i * kNode;
    const uint32_t flags = source.U32(at);
    model.matrices = std::max(model.matrices, source.I32(at + 28) + int64_t(1)), lists = std::max(lists, source.I32(at + 40) + int64_t(1));
    if (flags & ~0xDEFu) throw Damaged("unknown node flags " + Hex(flags));  // (0xDEF: seen in the game's own stages)
    for (int k = 11; k < 14; ++k)
      if (source.I32(at + k * 4) != -1) throw Damaged("a node has extra detail levels");
    const int64_t copy = system.Size();
    system.Copy(source.Data(source.At(at, 1, kNode, "a node")), kNode);
    if (!(flags & 0x20)) {
      if (source.I32(at + 24) != 0) throw Damaged("a node has an animation channel but is not animated");
      system.Patch(copy + 24, kNone);
    }
  }
  model.matrices_at = model.matrices > 0 ? source.At(q[4], model.matrices, 64, "the matrix table") : 0;

  // draw lists { first group, groups } and draw groups { format, first opaque part, first transparent part, counts }
  record[8] = uint32_t(system.Size()), system.Copy(source.Data(source.At(list_at, lists, 8, "the draw lists")), lists * 8);
  int64_t groups = 0, parts = 0;
  for (int64_t i = 0; i < lists; ++i) {
    const int first = source.I32(list_at + i * 8);
    const uint32_t count = source.U32(list_at + i * 8 + 4);
    if (first >= 0) groups = std::max(groups, first + int64_t(count));
    else if (count) throw Damaged("a draw list has groups but no first group");
  }
  record[9] = uint32_t(system.Size()), system.Copy(source.Data(source.At(group_at, groups, kGroup, "the draw groups")), groups * kGroup);
  for (int64_t i = 0; i < groups; ++i)
    for (int k = 1; k < 3; ++k) {
      const int first = source.I32(group_at + i * kGroup + k * 4);
      const uint32_t count = source.U32(group_at + i * kGroup + 8 + k * 4);
      if (first >= 0) parts = std::max(parts, first + int64_t(count));
      else if (count) throw Damaged("a draw group counts parts but has no first part");
    }
  source.At(part_at, parts, 16, "the draw parts"), model.parts = uint32_t(parts);
  std::vector<int> format(size_t(parts), -1);
  for (int64_t i = 0; i < groups; ++i) {
    const uint32_t f = source.U32(group_at + i * kGroup);
    if (f >= formats) throw Damaged("a draw group uses a vertex format that does not exist");
    for (int k = 1; k < 3; ++k) {
      int64_t first = source.I32(group_at + i * kGroup + k * 4);
      if (first < 0) continue;
      for (uint32_t n = source.U32(group_at + i * kGroup + 8 + k * 4); n > 0; --n, ++first) {
        int& used = format[size_t(first)];
        if (used != -1 && used != int(f)) throw Damaged("a draw part is used with two vertex formats");
        used = int(f);
      }
    }
  }

  // vertex formats
  for (int64_t i = 0; i < formats; ++i) model.layouts.push_back(ReadLayout(source, vertices, q, i));

  // draw parts, each with one primitive { type, first index, triangles or quads, - }
  std::vector<uint32_t> primitives(size_t(parts) * 3);
  std::vector<int64_t> stamp(65536);
  record[10] = uint32_t(system.Size());
  for (int64_t i = 0; i < parts; ++i) {
    if (format[size_t(i)] < 0) throw Damaged("draw part " + std::to_string(i) + " belongs to no draw group");
    const int64_t at = part_at + i * 16;
    const uint32_t first = source.U32(at), material = source.U32(at + 4);
    const int64_t primitive = int64_t(q[11]) + int64_t(source.U32(at + 8)) * 16;
    if (source.U32(at + 12) != 1) throw Damaged("a draw part has " + std::to_string(source.U32(at + 12)) + " primitives");
    if (material >= materials) throw Damaged("a draw part uses a material that does not exist");
    Layout& f = model.layouts[size_t(format[size_t(i)])];
    const uint32_t type = source.U32(primitive), start = source.U32(primitive + 4);
    const int64_t amount = source.U32(primitive + 8);
    if (type != kTriangleList && type != kTriangleStrip && type != kQuadList) throw Damaged("primitive type " + std::to_string(type) + " is not supported");
    if (amount == 0) throw Damaged("a draw part has no primitives");
    const int64_t count = type == kTriangleList ? amount * 3 : type == kQuadList ? amount * 4 : amount + 2;
    if (start + count > f.index_count) throw Damaged("a draw part reads past its index data");
    Indices indices(static_cast<size_t>(count));
    const uint8_t* index = source.Data(f.index_at + int64_t(start) * 2);
    for (auto& one : indices) one = Le16(index), index += 2;

    // The sphere round its vertices: the centre of their box, and the largest distance from it.
    double xl = 0, yl = 0, zl = 0, xh = 0, yh = 0, zh = 0, far = 0;
    int distinct = 0;
    const auto place = [&](uint16_t n, double& x, double& y, double& z) {
      const int64_t v = (int64_t(first) + n) * f.stride;
      if (v + 12 > f.vertex_bytes) throw Damaged("a draw part uses a vertex that does not exist");
      const uint8_t* p = vertices.Data(f.vertex_at[0] + v);
      x = courses::F32(p), y = courses::F32(p + 4), z = courses::F32(p + 8);
    };
    double x, y, z;
    for (const uint16_t n : indices) {
      if (stamp[n] == i + 1) continue;
      stamp[n] = i + 1, ++distinct;
      place(n, x, y, z);
      if (distinct == 1) xl = xh = x, yl = yh = y, zl = zh = z;
      else xl = std::min(xl, x), xh = std::max(xh, x), yl = std::min(yl, y), yh = std::max(yh, y), zl = std::min(zl, z), zh = std::max(zh, z);
    }
    const double cx = (xl + xh) / 2, cy = (yl + yh) / 2, cz = (zl + zh) / 2;
    for (const uint16_t n : indices) {
      place(n, x, y, z);
      const double dx = x - cx, dy = y - cy, dz = z - cz;
      far = std::max(far, std::sqrt(dx * dx + dy * dy + dz * dz));
    }
    system.U32(first), system.U32(material), system.U32(uint32_t(i)), system.U32(1);
    system.F32(cx), system.F32(cy), system.F32(cz), system.F32(far);
    const Indices strip = type == kTriangleList ? TrianglesToStrip(indices) : type == kQuadList ? QuadsToStrip(indices) : std::move(indices);
    primitives[size_t(i) * 3] = uint32_t(f.strips.size()), primitives[size_t(i) * 3 + 1] = uint32_t(strip.size()) - 2;
    primitives[size_t(i) * 3 + 2] = uint32_t(distinct / 3);
    f.strips.insert(f.strips.end(), strip.begin(), strip.end());
  }
  record[11] = uint32_t(system.Size());
  for (size_t i = 0; i < size_t(parts); ++i) {
    system.U32(kTriangleStrip);
    for (size_t k = 0; k < 3; ++k) system.U32(primitives[i * 3 + k]);
  }

  record[13] = uint32_t(system.Size()), WriteMaterials(system, source, q[13], materials, colours, holes);
  record[14] = uint32_t(system.Size());
  const int64_t colour = source.At(q[14], colours, 68, "the material colours");
  for (int64_t i = 0; i < colours; ++i) system.Copy(source.Data(colour + i * 68), 68), system.U32(0);
  WriteBuffers(system, video, vertices, model, false);
  return model;
}

// An object of Coast 2 Coast: the PC edition's records already, so most of it is copied. CheckModel looks at what the
// records say; here it is only checked that they lie in the file.
Model WriteC2cObject(Output& system, Output& video, const Part& source, const Part& vertices, int64_t record_at, const std::vector<bool>& holes) {
  uint32_t q[15], h[13];
  for (int i = 0; i < 15; ++i) q[i] = source.U32(record_at + i * 4);
  for (int i = 0; i < 13; ++i) h[i] = source.U32(int64_t(q[5]) + i * 4);
  // The header names the object's tables again: by their place in the file, or in one old file (Deep Lake's sky) from the
  // header on.
  if (h[0] != q[7] && q[5] + h[0] != q[7]) throw Damaged("not a model of the original Xbox Coast 2 Coast");
  Model model;
  model.formats = h[9], model.parts = h[10], model.materials = h[11], model.colours = h[12];
  if (model.formats > 64 || model.materials > 4096 || model.colours > 4096) throw Damaged("unreasonable counts in a model header");
  uint32_t* record = model.record;
  const int64_t node_at = q[7], list_at = q[8], part_at = q[10], parts = model.parts;
  const auto copy = [&](uint32_t from, int64_t count, int64_t size, const char* what) {
    const uint32_t to = uint32_t(system.Size());
    system.Copy(source.Data(source.At(from, count, size, what)), count * size);
    return to;
  };

  const int nodes = CountNodes(source, node_at);
  int64_t lists = 0, groups = 0, primitives = 0;
  for (int64_t i = 0; i < nodes; ++i) {
    const int64_t at = node_at + i * kNode;
    model.matrices = std::max(model.matrices, source.I32(at + 28) + int64_t(1));
    for (int k = 10; k < 14; ++k) lists = std::max(lists, source.I32(at + k * 4) + int64_t(1));  // (its own list, and its detail levels')
  }
  model.matrices_at = model.matrices > 0 ? source.At(q[4], model.matrices, 64, "the matrix table") : 0;
  source.At(list_at, lists, 8, "the draw lists"), source.At(part_at, parts, 32, "the draw parts");
  for (int64_t i = 0; i < lists; ++i)
    if (source.I32(list_at + i * 8) >= 0) groups = std::max(groups, int64_t(source.U32(list_at + i * 8)) + source.U32(list_at + i * 8 + 4));
  for (int64_t i = 0; i < parts; ++i)
    primitives = std::max(primitives, int64_t(source.U32(part_at + i * 32 + 8)) + source.U32(part_at + i * 32 + 12));
  record[7] = copy(q[7], nodes, kNode, "the nodes");
  for (int64_t i = 0; i < nodes; ++i)
    if (!(source.U32(node_at + i * kNode) & 0x20)) system.Patch(record[7] + i * kNode + 24, kNone);  // (as in WriteObject)
  record[8] = copy(q[8], lists, 8, "the draw lists"), record[9] = copy(q[9], groups, kGroup, "the draw groups");
  record[10] = copy(q[10], parts, 32, "the draw parts"), record[11] = copy(q[11], primitives, 16, "the primitives");
  // The PC edition marks every texture with transparent texels like this: the game then clamps V itself where a part stays
  // inside 0..1. (It marks some others too, which nothing on the disc tells.)
  record[13] = copy(q[13], model.materials, kMaterial, "the material table");
  for (int64_t i = 0; i < model.materials; ++i)
    for (int stage = 2; stage < 22; stage += 5) {
      const int64_t at = i * kMaterial + stage * 4;
      const uint32_t texture = source.U32(int64_t(q[13]) + at + 16);
      if (texture == kNone) continue;
      if (texture >= holes.size()) throw Damaged("a material uses a texture that does not exist");
      if (holes[texture]) system.Patch(record[13] + at, source.U32(int64_t(q[13]) + at) | 0x100);
    }
  record[14] = copy(q[14], model.colours, 72, "the material colours");
  for (int64_t i = 0; i < model.formats; ++i) {
    Layout f = ReadLayout(source, vertices, q, i);
    f.strips.resize(size_t(f.index_count));
    const uint8_t* index = source.Data(f.index_at);
    for (auto& one : f.strips) one = Le16(index), index += 2;
    model.layouts.push_back(std::move(f));
  }
  WriteBuffers(system, video, vertices, model, true);
  return model;
}

// An unpacked *_SMT of OutRun 2 or *_pmt of Coast 2 Coast for the Xbox -> an unpacked container version 10 (*_pmt), laid out
// as the PC edition's.
Bytes ToPc(const Bytes& file) {
  if (file.size() < 0x10 + 24) throw Damaged("file too short");
  const uint32_t objects = Le32(&file[0]), textures = Le32(&file[4]);
  const int64_t system_size = Le32(&file[8]), video_size = Le32(&file[12]);
  if (0x10 + system_size + video_size > int64_t(file.size())) throw Damaged("file is shorter than its header says");
  const Part from(file, 0x10, system_size), pictures(file, 0x10 + system_size, video_size);
  if (from.U32(4) != objects || from.U32(8) != textures) throw Damaged("object or texture count does not match");
  if (objects < 1 || objects > 1024 || textures > 4096) throw Damaged("unreasonable counts in the file header");
  const int64_t table = 24 + int64_t(objects) * 60 + 4 + int64_t(textures) * 4;
  if (from.U32(table) != 0x30525058) throw Damaged("texture table not found");  // "XPR0"
  const int64_t table_size = 12 + int64_t(textures) * 20, headers = table + table_size;
  Output system(system_size + system_size / 2), video(video_size + video_size / 3 + textures * 256);
  system.Grow(headers + int64_t(objects) * 52), system.Patch(4, objects), system.Patch(8, textures), system.Patch(table, 0x30525058);

  std::vector<bool> holes(textures);
  int64_t end = 0;
  for (uint32_t i = 0; i < textures; ++i) {
    const int64_t at = table + 12 + int64_t(i) * 20;
    uint32_t word = from.U32(at + 12);
    if (from.U32(at) != 0x00040001) throw Damaged("texture record " + std::to_string(i) + " has an unknown type");
    video.Pad(128);
    const int64_t place = video.Size();
    bool hole = false;
    const int64_t size = WriteTexture(video, pictures, from.U32(at + 4), word, hole);
    holes[i] = hole;
    system.Patch(at, 0x00040001), system.Patch(at + 4, place), system.Patch(at + 12, word), system.Patch(at + 16, size);
    end = place + 128 + size;
  }
  system.Patch(table + 4, end + table_size), system.Patch(table + 8, table_size);

  // OutRun 2 has a shorter model header (0x30 bytes) with the nodes right behind it.
  const uint32_t first = from.U32(24 + 20);
  const bool c2c = from.U32(first) != 0x30 || from.U32(24 + 28) != first + 0x30;
  std::vector<Model> models;
  for (uint32_t i = 0; i < objects; ++i)
    models.push_back((c2c ? WriteC2cObject : WriteObject)(system, video, from, pictures, 24 + int64_t(i) * 60, holes));
  // Behind all objects: their matrices, then their index data.
  system.Pad(16);
  for (Model& m : models) m.record[4] = uint32_t(system.Size()), system.Copy(file.data() + m.matrices_at, m.matrices * 64);
  for (const Model& m : models)
    for (const Layout& f : m.layouts) {
      system.Pad(16), system.Patch(f.index_record + 4, system.Size());
      const int64_t to = system.Grow(int64_t(f.strips.size()) * 2);
      for (size_t k = 0; k < f.strips.size(); ++k) {
        system.data[size_t(to) + k * 2] = uint8_t(f.strips[k]);
        system.data[size_t(to) + k * 2 + 1] = uint8_t(f.strips[k] >> 8);
      }
    }
  system.Pad(16), video.Pad(16);
  for (uint32_t i = 0; i < objects; ++i) {
    Model& m = models[i];
    uint32_t* r = m.record;
    const int64_t header = headers + int64_t(i) * 52;
    r[5] = r[6] = uint32_t(header);
    const uint32_t words[13] = {r[7], r[4], r[8], r[9], r[10], r[11], r[12], r[13], r[14], m.formats, m.parts, m.materials, m.colours};
    for (int k = 0; k < 13; ++k) system.Patch(header + k * 4, words[k]);
    for (int k = 0; k < 15; ++k) system.Patch(24 + int64_t(i) * 60 + k * 4, r[k]);
  }
  Bytes result;
  result.reserve(size_t(16 + system.Size() + video.Size()));
  Append32(result, objects), Append32(result, textures), Append32(result, uint32_t(system.Size())), Append32(result, uint32_t(video.Size()));
  Append(result, system.data.data(), system.data.size()), Append(result, video.data.data(), video.data.size());
  return result;
}
}  // namespace

Bytes ConvertXboxModel(const Bytes& file, std::vector<int>& nodes) {
  Bytes result = ConvertPcModel(ToPc(file), true);
  nodes = CheckModel(result);
  return result;
}

}  // namespace outrun::courses
