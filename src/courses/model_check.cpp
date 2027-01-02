// Follows everything the game follows when it loads and draws an unpacked *_smt (version 13): Or2ModelCheck in
// setup/portable/Or2XboxModel.cs. A model that fails here would make the game read outside the file.
#include "model.h"

#include <algorithm>
#include <cmath>

namespace outrun::courses {
namespace {
void Need(bool condition, const std::string& text) {
  if (!condition) throw Damaged("the converted model is not usable: " + text);
}
std::string Name(const std::string& what, int64_t number) { return what + " " + std::to_string(number) + " "; }

class Check {
 public:
  explicit Check(const Bytes& data) : data_(data) {
    Need(data.size() >= 40, "file too short");
    objects_ = Le32(&data[0]), textures_ = Le32(&data[4]), system_size_ = Le32(&data[8]), video_size_ = Le32(&data[12]);
    video_ = 16 + system_size_;
    Need(video_ + video_size_ == int64_t(data.size()), "file size does not match its header");
  }
  std::vector<int> Run() {
    Need(objects_ >= 1 && objects_ <= 1024, "object count " + std::to_string(objects_));
    Need(textures_ <= 4096, "texture count " + std::to_string(textures_));
    Need(Le32(&data_[20]) == objects_ && Le32(&data_[24]) == textures_, "the counts in the system part differ from the file header");
    Textures();
    std::vector<int> nodes;
    for (int64_t i = 0; i < objects_; ++i) nodes.push_back(Object(i));
    NoOverlap(used_system_), NoOverlap(used_video_);
    return nodes;
  }

 private:
  struct Claim {
    int64_t start, end;
    std::string name;
  };
  using Words = std::vector<uint32_t>;
  // `count` words of the system part.
  Words Read(int64_t at, int count, const std::string& what) const {
    Need(at % 4 == 0, what + " is not on a 4-byte boundary");
    Need(at >= 24 && at + count * int64_t(4) <= system_size_, what + " is outside the system part");
    Words words(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) words[size_t(i)] = Le32(&data_[size_t(16 + at + i * 4)]);
    return words;
  }
  // Marks a block as used; blocks must not overlap (checked at the end).
  void Use(std::vector<Claim>& blocks, int64_t start, int64_t size, const std::string& what) {
    Need(start >= 0 && size >= 0 && start + size <= (&blocks == &used_video_ ? video_size_ : system_size_), what + " runs past the end of its part");
    if (size > 0) blocks.push_back({start, start + size, what});
  }
  void Table(uint32_t at, int64_t count, int64_t size, const std::string& what) {
    Need(at % 4 == 0 && (count == 0 || at >= 24), what + " is outside the system part");
    Use(used_system_, at, count * size, what);
  }
  static void NoOverlap(std::vector<Claim>& blocks) {
    std::sort(blocks.begin(), blocks.end(), [](const Claim& a, const Claim& b) { return a.start < b.start; });
    for (size_t i = 1; i < blocks.size(); ++i) Need(blocks[i].start >= blocks[i - 1].end, blocks[i].name + " overlaps " + blocks[i - 1].name);
  }

  void Textures() {
    const int64_t pointers = 24 + objects_ * 60 + 4, table = pointers + textures_ * 4;
    Need(Read(table, 1, "texture table")[0] == 0x30525058, "texture table not found");
    Use(used_system_, 0, table + 12 + textures_ * 20, "file tables");
    for (int64_t i = 0; i < textures_; ++i) {
      const std::string what = "texture " + std::to_string(i);
      const Words record = Read(table + 12 + i * 20, 5, what);  // { type, place, 0, format, size }
      Need(record[0] == 0x00040001, what + " has a wrong type");
      const uint32_t at = Read(pointers + i * 4, 1, what)[0];
      Use(used_system_, at, 52, what + " header");
      Words header = Read(at, 13, what + " header");
      for (uint32_t& v : header) v = v << 24 | (v & 0xFF00) << 8 | (v >> 8 & 0xFF00) | v >> 24;
      Need(record[1] % 4096 == 0, what + " is not on a 4096-byte boundary"), Need(header[0] == 3, what + " header is not a texture header");
      Use(used_video_, record[1], TextureBytes(header, record[3], what), what);
    }
  }
  // The size of a tiled texture, from the Xbox 360 texture words themselves.
  static int64_t TextureBytes(const Words& header, uint32_t word, const std::string& what) {
    const int width = int(header[9] & 0x1FFF) + 1, height = int(header[9] >> 13 & 0x1FFF) + 1, mips = int(header[11] >> 6 & 15) + 1;
    const int gpu = int(header[8] & 0x3F);
    Need(width == 1 << (word >> 20 & 15) && height == 1 << (word >> 24 & 15), what + " size differs between its two records");
    Need(mips == std::max(1, int(word >> 16 & 15)), what + " level count differs between its two records");
    Need(gpu == 6 || gpu == 18 || gpu == 19 || gpu == 20, what + " has GPU format " + std::to_string(gpu));
    Need(int(header[7] >> 22 & 0x1FF) * 32 >= width, what + " row length is smaller than the picture");
    const int side = gpu == 6 ? 1 : 4, bytes = gpu == 6 ? 4 : gpu == 18 ? 8 : 16;
    int64_t total = 0;
    for (int level = 0; level < mips; ++level) {
      const int64_t w = std::max(1, width >> level), h = std::max(1, height >> level);
      const int64_t across = ((w + side - 1) / side + 31) / 32 * 32, down = ((h + side - 1) / side + 31) / 32 * 32;
      total += (across * down * bytes + 4095) / 4096 * 4096;
      if (std::min(w, h) <= 16) break;  // the small levels share one block
    }
    return (header[12] >> 9 & 3) == 3 ? total * 6 : total;
  }

  int Object(int64_t number) {
    const std::string name = Name("object", number);
    const Words q = Read(24 + number * 60, 15, name + "record"), h = Read(q[5], 13, name + "header");
    Use(used_system_, q[5], 52, name + "header"), Need(q[6] == q[5], name + "has two headers");
    const uint32_t formats = h[9], parts = h[10], materials = h[11], colours = h[12];
    Need(formats > 0 && formats <= 64 && materials > 0 && materials <= 4096 && colours > 0 && colours <= 4096, name + "has unreasonable counts");
    bool same = h[0] == q[7] && h[1] == q[4];
    for (size_t k = 2; k < 9; ++k) same &= h[k] == q[k + 6];
    Need(same, name + "record and header differ");

    int64_t lists = 0, matrices = 0, groups = 0;
    const int nodes = Nodes(q[7], name, lists, matrices);
    Table(q[7], nodes, 56, name + "nodes"), Table(q[8], lists, 8, name + "draw lists");
    if (matrices > 0) Need(q[4] % 16 == 0, name + "matrices are not on a 16-byte boundary"), Table(q[4], matrices, 64, name + "matrices");
    for (int64_t i = 0; i < lists; ++i) {
      const Words list = Read(q[8] + i * 8, 2, name + "draw list");
      if (int32_t(list[0]) < 0) {
        Need(list[1] == 0, name + "draw list " + std::to_string(i) + " has no first group");
        continue;
      }
      Need(list[1] > 0, name + "draw list " + std::to_string(i) + " is empty");
      groups = std::max(groups, int64_t(list[0]) + list[1]);
    }
    Table(q[9], groups, 20, name + "draw groups"), Table(q[10], parts, 32, name + "draw parts"), Table(q[13], materials, 88, name + "materials");
    Table(q[14], colours, 72, name + "colours"), Table(q[12], formats, 44, name + "vertex formats");
    Table(q[3], int64_t(formats) * materials, 24, name + "runtime table");
    Table(q[2], formats, 16, name + "vertex buffer table"), Table(q[1], formats, 4, name + "index buffer table");

    std::vector<Buffers> buffers;
    for (int64_t i = 0; i < formats; ++i) buffers.push_back(Format(q, i, name + "format " + std::to_string(i) + " "));
    for (int64_t i = 0; i < materials; ++i)
      Material(Read(q[13] + i * 88, 22, name + "material"), colours, name + "material " + std::to_string(i) + " ");

    std::vector<bool> seen(parts);
    int64_t primitives = 0;
    for (int64_t g = 0; g < groups; ++g) {
      const Words group = Read(q[9] + g * 20, 5, name + "draw group");  // { format, first opaque, first transparent, counts }
      const std::string which = name + "group " + std::to_string(g);
      Need(group[0] < formats, which + " uses format " + std::to_string(group[0]));
      const Buffers& f = buffers[group[0]];
      for (size_t side = 1; side < 3; ++side) {
        const int64_t first = int32_t(group[side]), count = group[side + 2];
        if (first < 0) {
          Need(first == -1 && count == 0, which + " counts parts without a first part");
          continue;
        }
        Need(first + count <= int64_t(parts), which + " uses parts past the end");
        for (int64_t i = first; i < first + count; ++i) {
          seen[size_t(i)] = true;
          const std::string what = name + "part " + std::to_string(i) + " ";
          const Words part = Read(q[10] + i * 32, 4, what);  // { first vertex, material, primitives }
          Need(part[1] < materials, what + "uses material " + std::to_string(part[1])), Need(part[3] >= 1, what + "has no primitive");
          primitives = std::max(primitives, int64_t(part[2]) + part[3]);
          for (int64_t e = part[2]; e < int64_t(part[2]) + part[3]; ++e) {
            const Words primitive = Read(q[11] + e * 16, 4, what + "primitive");  // { type, first index, triangles, - }
            Need(primitive[0] == 6, what + "is not a triangle strip"), Need(primitive[2] > 0, what + "is empty");
            const int64_t from = primitive[1], to = from + primitive[2] + 2;
            Need(to <= f.indices, what + "reads past the index data");
            int highest = 0;
            for (int64_t p = video_ + f.index_at + from * 2, n = to - from; n > 0; --n, p += 2)
              highest = std::max(highest, data_[size_t(p)] << 8 | data_[size_t(p) + 1]);
            Need(int64_t(part[0]) + highest < f.vertices, what + "reads a vertex that does not exist");
          }
        }
      }
    }
    for (const bool one : seen) Need(one, name + "has parts that belong to no group");
    Table(q[11], primitives, 16, name + "primitives");
    return nodes;
  }

  int Nodes(uint32_t at, const std::string& name, int64_t& lists, int64_t& matrices) const {
    std::vector<int> open{0};
    std::vector<bool> seen;
    int count = 0;
    while (!open.empty()) {
      const int index = open.back();
      open.pop_back();
      const std::string what = name + "node " + std::to_string(index);
      const Words node = Read(at + int64_t(index) * 56, 14, name + "node");
      if (size_t(index) >= seen.size()) seen.resize(size_t(index) + 1);
      Need(!seen[size_t(index)], what + " is linked twice");
      seen[size_t(index)] = true, ++count;
      for (size_t k = 1; k < 5; ++k) Need(std::fabs(std::bit_cast<float>(node[k])) < 1e7f, what + " has a wild sphere");
      Need(std::bit_cast<float>(node[4]) >= 0, what + " has a negative radius");
      Need(int32_t(node[10]) >= 0, what + " has no draw list");
      for (size_t k = 11; k < 14; ++k) Need(int32_t(node[k]) >= -1, what + " has a wrong detail level");
      for (size_t k = 10; k < 14; ++k) lists = std::max(lists, int32_t(node[k]) + int64_t(1));  // (its own list, and its detail levels')
      matrices = std::max(matrices, int32_t(node[7]) + int64_t(1));
      for (size_t k = 8; k < 10; ++k)
        if (node[k] != 0xFFFFFFFF) Need(int32_t(node[k]) >= 0, what + " has a wrong link"), open.push_back(int(node[k]));
    }
    Need(int(seen.size()) == count, name + "nodes are not all linked");
    return count;
  }

  static uint32_t VertexSize(uint32_t fvf, uint32_t kind) {
    if (kind == 3) return fvf == 0 ? 52 : 0;
    switch (fvf) {
      case 0x012: return 24;
      case 0x052: return 28;
      case 0x112: return 32;
      case 0x152: return 36;
      case 0x212: return 40;
      case 0x252: return 44;
      case 0x312: return 48;
      default: return 0;
    }
  }
  struct Buffers {
    int64_t index_at, indices, vertices;
  };
  Buffers Format(const Words& q, int64_t number, const std::string& name) {
    const Words w = Read(q[12] + number * 44, 11, name);
    const uint32_t streams = w[0], index_bytes = w[6], vertex_bytes = w[7], stride = w[9];
    Need(streams >= 1 && streams <= 4, name + "has " + std::to_string(streams) + " vertex streams");
    Need(w[10] == 0 || w[10] == 2 || w[10] == 3, name + "has kind " + std::to_string(w[10]));
    Need(stride != 0 && stride == VertexSize(w[8], w[10]), name + "vertex size " + std::to_string(stride) + " does not fit its format");
    Need(index_bytes % 2 == 0, name + "has an odd index size");
    Need(vertex_bytes % stride == 0 && vertex_bytes > 0, name + "vertex data is not whole vertices");
    Need(vertex_bytes / stride <= 0x10000 * 64, name + "has too many vertices");
    const uint32_t record = Read(q[1] + number * 4, 1, name)[0];
    const Words index = Read(record, 3, name + "index record");  // { 0, place, header }
    Use(used_system_, record, 12, name + "index record"), Use(used_system_, index[2], 32, name + "index header");
    Use(used_video_, index[1], index_bytes, name + "indices");
    Need(index[1] % 2 == 0, name + "indices are not on a 2-byte boundary");
    for (int64_t k = 0; k < streams; ++k) {
      const uint32_t vertex_record = Read(q[2] + number * 16 + k * 4, 1, name)[0];
      const Words buffer = Read(vertex_record, 3, name + "vertex record");
      Use(used_system_, vertex_record, 12, name + "vertex record"), Use(used_system_, buffer[2], 32, name + "vertex header");
      Use(used_video_, buffer[1], vertex_bytes, name + "vertices");
      Need(buffer[1] % 4 == 0, name + "vertices are not on a 4-byte boundary");
      for (int64_t v = buffer[1]; v < int64_t(buffer[1]) + vertex_bytes; v += stride)
        for (int c = 0; c < 6; ++c) {
          const double value = std::bit_cast<float>(Be32(&data_[size_t(video_ + v + c * 4)]));
          if (!(std::fabs(value) < (c < 3 ? 1e6 : 1.0100001))) Need(false, name + "has a wild vertex " + (c < 3 ? "position" : "normal"));
        }
    }
    return {index[1], index_bytes / 2, vertex_bytes / stride};
  }
  void Material(const Words& w, uint32_t colours, const std::string& what) const {
    Need(w[0] < colours, what + "uses colour set " + std::to_string(w[0]) + " of " + std::to_string(colours));
    Need((w[1] >> 8 & 15) <= 10 && (w[1] >> 12 & 15) <= 10 && (w[1] >> 16 & 7) <= 4, what + "has a wrong blend mode");
    for (size_t stage = 2; stage < 22; stage += 5) {
      const uint32_t flags = w[stage], bias = w[stage + 2], texture = w[stage + 4], u = flags >> 10 & 7, v = flags >> 13 & 7;
      if (texture == 0xFFFFFFFF) continue;
      Need(texture < textures_, what + "uses texture " + std::to_string(texture) + " of " + std::to_string(textures_));
      Need(u >= 1 && u <= 5 && v >= 1 && v <= 5, what + "has a wrong address mode");
      Need((flags >> 21 & 31) <= 12, what + "has a wrong texture operation");
      Need(bias < 16 || bias > 0xFFFFFFF0, what + "has a wrong sharpness");
    }
  }

  const Bytes& data_;
  int64_t system_size_ = 0, video_size_ = 0, video_ = 0, objects_ = 0, textures_ = 0;
  std::vector<Claim> used_system_, used_video_;
};
}  // namespace

std::vector<int> CheckModel(const Bytes& file) { return Check(file).Run(); }

}  // namespace outrun::courses
