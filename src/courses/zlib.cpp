#include "zlib.h"

#include <algorithm>
#include <array>

namespace outrun::courses {
namespace {
constexpr size_t kLargest = size_t(256) << 20;  // (the largest file of a stage has 26 MB)
constexpr uint16_t kLengthBase[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                    31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr uint8_t kLengthBits[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr uint16_t kDistanceBase[] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                      193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr uint8_t kDistanceBits[] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                     6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
constexpr uint8_t kCodeOrder[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

uint32_t Adler(const Bytes& data) {
  uint32_t a = 1, b = 0;
  for (size_t i = 0; i < data.size();) {
    for (const size_t end = std::min(data.size(), i + 5552); i < end; ++i) a += data[i], b += a;
    a %= 65521, b %= 65521;
  }
  return b << 16 | a;
}
uint32_t Crc(const Bytes& data) {
  uint32_t table[256];
  for (uint32_t n = 0; n < 256; ++n) {
    uint32_t c = n;
    for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ c >> 1 : c >> 1;
    table[n] = c;
  }
  uint32_t crc = 0xFFFFFFFF;
  for (const uint8_t byte : data) crc = table[(crc ^ byte) & 0xFF] ^ crc >> 8;
  return ~crc;
}

// ---- reading
[[noreturn]] void Broken() { throw Damaged("the file is damaged (compressed data)"); }

struct BitReader {
  const uint8_t *at, *end;
  uint64_t bits = 0;
  int count = 0, beyond = 0;
  void Fill() {
    while (count <= 48) {
      if (at < end) bits |= uint64_t(*at++) << count;
      else if (++beyond > 8) Broken();  // (zero bits behind the end, for the last symbol's look-ahead only)
      count += 8;
    }
  }
  uint32_t Take(int n) {
    if (count < n) Fill();
    const uint32_t value = uint32_t(bits & ((uint64_t(1) << n) - 1));
    bits >>= n, count -= n;
    return value;
  }
  // Back to whole bytes: the bytes already taken in and not used are put back.
  void Align() {
    bits >>= count % 8, count -= count % 8;
    const int unread = count / 8 - beyond;
    if (unread < 0) Broken();
    at -= unread, bits = 0, count = 0, beyond = 0;
  }
};

// A Huffman code: codes of up to kFast bits by table, longer ones bit by bit.
struct Decoder {
  static constexpr int kFast = 10;
  std::array<uint16_t, 1 << kFast> fast{};  // symbol << 4 | length, 0: longer
  std::array<uint16_t, 16> counts{};
  std::array<uint16_t, 320> symbols{};
  void Build(const uint8_t* lengths, int n) {
    counts.fill(0), fast.fill(0);
    for (int i = 0; i < n; ++i) ++counts[lengths[i]];
    int left = 1;
    for (int length = 1; length < 16; ++length) {
      left = left * 2 - counts[length];
      if (left < 0) Broken();
    }
    // (a code that is not complete is only allowed with a single symbol)
    if (left > 0 && n - counts[0] > 1) Broken();
    std::array<uint16_t, 16> next{};
    for (int length = 1; length < 15; ++length) next[length + 1] = uint16_t(next[length] + counts[length]);
    std::array<uint32_t, 16> code{};
    for (int length = 1; length < 15; ++length) code[length + 1] = (code[length] + counts[length]) << 1;
    for (int i = 0; i < n; ++i) {
      const int length = lengths[i];
      if (!length) continue;
      symbols[next[length]++] = uint16_t(i);
      uint32_t value = code[length]++, turned = 0;
      if (length > kFast) continue;
      for (int k = 0; k < length; ++k) turned = turned << 1 | (value >> k & 1);
      for (; turned < 1u << kFast; turned += 1u << length) fast[turned] = uint16_t(i << 4 | length);
    }
    counts[0] = 0;
  }
  int Read(BitReader& in) const {
    if (in.count < 15) in.Fill();
    if (const uint16_t entry = fast[in.bits & ((1u << kFast) - 1)]) {
      in.bits >>= entry & 15, in.count -= entry & 15;
      return entry >> 4;
    }
    int code = 0, first = 0, index = 0;
    for (int length = 1; length < 16; ++length) {
      code |= int(in.bits >> (length - 1) & 1);
      const int count = counts[length];
      if (code - count < first) {
        in.bits >>= length, in.count -= length;
        return symbols[index + (code - first)];
      }
      index += count, first = (first + count) << 1, code <<= 1;
    }
    Broken();
  }
};

Bytes Inflate(const uint8_t* data, size_t size) {
  BitReader in{data, data + size};
  Bytes out;
  out.reserve(std::min(size * 5, kLargest));
  Decoder literals, distances;
  for (bool last = false; !last;) {
    last = in.Take(1);
    const uint32_t kind = in.Take(2);
    if (kind == 3) Broken();
    if (kind == 0) {
      in.Align();
      if (in.end - in.at < 4 || (Le16(in.at) ^ Le16(in.at + 2)) != 0xFFFF) Broken();
      const size_t count = Le16(in.at);
      in.at += 4;
      if (size_t(in.end - in.at) < count || out.size() + count > kLargest) Broken();
      Append(out, in.at, count);
      in.at += count;
      continue;
    }
    uint8_t lengths[320] = {};
    if (kind == 1) {
      for (int i = 0; i < 288; ++i) lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
      literals.Build(lengths, 288);
      std::fill(lengths, lengths + 32, uint8_t(5));
      distances.Build(lengths, 32);
    } else {
      const int n = int(in.Take(5)) + 257, d = int(in.Take(5)) + 1, c = int(in.Take(4)) + 4;
      if (n > 286 || d > 30) Broken();
      for (int i = 0; i < c; ++i) lengths[kCodeOrder[i]] = uint8_t(in.Take(3));
      Decoder codes;
      codes.Build(lengths, 19);
      std::fill(lengths, lengths + 320, uint8_t(0));
      for (int i = 0; i < n + d;) {
        const int symbol = codes.Read(in);
        if (symbol < 16) {
          lengths[i++] = uint8_t(symbol);
          continue;
        }
        if (symbol == 16 && i == 0) Broken();
        const uint8_t value = symbol == 16 ? lengths[i - 1] : 0;
        int repeat = symbol == 16 ? 3 + int(in.Take(2)) : symbol == 17 ? 3 + int(in.Take(3)) : 11 + int(in.Take(7));
        if (i + repeat > n + d) Broken();
        while (repeat--) lengths[i++] = value;
      }
      if (!lengths[256]) Broken();
      distances.Build(lengths + n, d);  // (first: Build of the other one doesn't change `lengths`)
      literals.Build(lengths, n);
    }
    for (;;) {
      const int symbol = literals.Read(in);
      if (symbol < 256) {
        if (out.size() >= kLargest) Broken();
        out.push_back(uint8_t(symbol));
        continue;
      }
      if (symbol == 256) break;
      if (symbol > 285) Broken();
      const size_t length = kLengthBase[symbol - 257] + in.Take(kLengthBits[symbol - 257]);
      const int slot = distances.Read(in);
      if (slot > 29) Broken();
      const size_t distance = kDistanceBase[slot] + in.Take(kDistanceBits[slot]);
      if (distance > out.size() || out.size() + length > kLargest) Broken();
      const size_t to = out.size();
      out.resize(to + length);
      for (size_t i = 0; i < length; ++i) out[to + i] = out[to + i - distance];
    }
  }
  if (in.count / 8 < in.beyond) Broken();  // (it ended behind the end of the file)
  return out;
}

// ---- writing
struct BitWriter {
  Bytes& out;
  uint64_t bits = 0;
  int count = 0;
  void Put(uint32_t value, int n) {
    bits |= uint64_t(value) << count, count += n;
    for (; count >= 8; bits >>= 8, count -= 8) out.push_back(uint8_t(bits));
  }
  void Align() {
    if (count) out.push_back(uint8_t(bits));
    bits = 0, count = 0;
  }
};

// The code lengths (1 to `most`) of a Huffman code for `counts`, and its codes, turned round for the writer. At least two
// symbols get a code, as zlib does it: some readers want that.
template <size_t N>
struct Encoder {
  std::array<uint8_t, N> lengths{};
  std::array<uint16_t, N> codes{};
  void Build(std::array<uint32_t, N> counts, int most) {
    for (size_t i = 0, used = N - size_t(std::count(counts.begin(), counts.end(), 0u)); used < 2; ++i)
      if (!counts[i]) counts[i] = 1, ++used;
    std::vector<uint16_t> order;
    for (size_t i = 0; i < N; ++i)
      if (counts[i]) order.push_back(uint16_t(i));
    std::stable_sort(order.begin(), order.end(), [&](uint16_t a, uint16_t b) { return counts[a] < counts[b]; });
    // Huffman's tree with two queues: the symbols from rare to frequent, and the nodes made of them.
    const size_t n = order.size();
    std::vector<uint64_t> weight(2 * n - 1);
    std::vector<uint32_t> parent(2 * n - 1);
    for (size_t i = 0; i < n; ++i) weight[i] = counts[order[i]];
    for (size_t leaf = 0, node = n, made = n; made < 2 * n - 1; ++made)
      for (int k = 0; k < 2; ++k) {
        const size_t pick = node >= made || (leaf < n && weight[leaf] <= weight[node]) ? leaf++ : node++;
        weight[made] += weight[pick], parent[pick] = uint32_t(made);
      }
    std::vector<int> depth(2 * n - 1);
    std::array<int, 64> of{};  // codes of each length
    for (size_t i = 2 * n - 2; i-- > 0;) depth[i] = depth[parent[i]] + 1;
    for (size_t i = 0; i < n; ++i) ++of[std::min(depth[i], most)];
    // Codes cut to `most` bits take too much room: longer codes for others until it fits.
    uint64_t room = 0;
    for (int length = 1; length <= most; ++length) room += uint64_t(of[length]) << (most - length);
    for (; room > uint64_t(1) << most; --room) {
      --of[most];
      for (int length = most - 1; length > 0; --length)
        if (of[length]) {
          --of[length], of[length + 1] += 2;
          break;
        }
    }
    lengths.fill(0), codes.fill(0);
    size_t next = 0;
    for (int length = most; length > 0; --length)
      for (int k = 0; k < of[length]; ++k) lengths[order[next++]] = uint8_t(length);
    uint32_t code = 0;
    for (int length = 1; length <= most; ++length, code <<= 1)
      for (size_t i = 0; i < N; ++i) {
        if (lengths[i] != length) continue;
        uint32_t turned = 0;
        for (int k = 0; k < length; ++k) turned = turned << 1 | (code >> k & 1);
        codes[i] = uint16_t(turned), ++code;
      }
  }
  void Put(BitWriter& out, size_t symbol) const { out.Put(codes[symbol], lengths[symbol]); }
};

int LengthSlot(int length) { return int(std::upper_bound(std::begin(kLengthBase), std::end(kLengthBase), length) - kLengthBase) - 1; }
int DistanceSlot(int distance) {
  return int(std::upper_bound(std::begin(kDistanceBase), std::end(kDistanceBase), distance) - kDistanceBase) - 1;
}

struct Token {
  uint16_t length, distance;  // length 0: `distance` is a plain byte
};

void WriteBlock(BitWriter& out, const std::vector<Token>& tokens, bool last) {
  std::array<uint32_t, 286> literalCounts{};
  std::array<uint32_t, 30> distanceCounts{};
  literalCounts[256] = 1;
  for (const Token t : tokens) {
    if (!t.length) ++literalCounts[t.distance];
    else ++literalCounts[size_t(257 + LengthSlot(t.length))], ++distanceCounts[size_t(DistanceSlot(t.distance))];
  }
  Encoder<286> literals;
  Encoder<30> distances;
  literals.Build(literalCounts, 15), distances.Build(distanceCounts, 15);
  size_t n = 286, d = 30;
  while (n > 257 && !literals.lengths[n - 1]) --n;
  while (d > 1 && !distances.lengths[d - 1]) --d;
  // The code lengths, with runs: 16 = the one before again, 17 and 18 = zeros.
  std::vector<uint8_t> all(literals.lengths.begin(), literals.lengths.begin() + ptrdiff_t(n));
  all.insert(all.end(), distances.lengths.begin(), distances.lengths.begin() + ptrdiff_t(d));
  std::vector<std::array<uint8_t, 3>> runs;  // symbol, extra value, extra bits
  for (size_t i = 0; i < all.size();) {
    size_t same = 1;
    while (i + same < all.size() && all[i + same] == all[i]) ++same;
    if (!all[i] && same >= 3) {
      same = std::min<size_t>(same, 138);
      if (same < 11) runs.push_back({17, uint8_t(same - 3), 3});
      else runs.push_back({18, uint8_t(same - 11), 7});
      i += same;
      continue;
    }
    runs.push_back({all[i], 0, 0});
    ++i, --same;
    for (; all[i - 1] && same >= 3;) {
      const size_t take = std::min<size_t>(same, 6);
      runs.push_back({16, uint8_t(take - 3), 2});
      i += take, same -= take;
    }
  }
  std::array<uint32_t, 19> runCounts{};
  for (const auto& run : runs) ++runCounts[run[0]];
  Encoder<19> codes;
  codes.Build(runCounts, 7);
  size_t c = 19;
  while (c > 4 && !codes.lengths[kCodeOrder[c - 1]]) --c;
  out.Put(last, 1), out.Put(2, 2), out.Put(uint32_t(n - 257), 5), out.Put(uint32_t(d - 1), 5), out.Put(uint32_t(c - 4), 4);
  for (size_t i = 0; i < c; ++i) out.Put(codes.lengths[kCodeOrder[i]], 3);
  for (const auto& run : runs) codes.Put(out, run[0]), out.Put(run[1], run[2]);
  for (const Token t : tokens) {
    if (!t.length) {
      literals.Put(out, t.distance);
      continue;
    }
    const int length = LengthSlot(t.length), distance = DistanceSlot(t.distance);
    literals.Put(out, size_t(257 + length)), out.Put(uint32_t(t.length - kLengthBase[length]), kLengthBits[length]);
    distances.Put(out, size_t(distance)), out.Put(uint32_t(t.distance - kDistanceBase[distance]), kDistanceBits[distance]);
  }
  literals.Put(out, 256);
}

void Deflate(const Bytes& data, Bytes& result) {
  constexpr int kWindow = 32768, kHashBits = 15, kLongest = 258, kChain = 64, kGood = 64;
  const int64_t size = int64_t(data.size());
  std::vector<int32_t> head(1 << kHashBits, -1), before(kWindow, -1);
  const auto hash = [&](int64_t at) {
    return (uint32_t(data[size_t(at)]) << 16 | uint32_t(data[size_t(at) + 1]) << 8 | data[size_t(at) + 2]) * 0x9E3779B1u >> (32 - kHashBits);
  };
  const auto insert = [&](int64_t at) {
    if (at + 3 > size) return;
    const uint32_t h = hash(at);
    before[size_t(at % kWindow)] = head[h], head[h] = int32_t(at);
  };
  // The longest earlier copy of what is at `at`, at least `least` bytes.
  const auto find = [&](int64_t at, int least) {
    Token best{0, 0};
    const int most = int(std::min<int64_t>(kLongest, size - at));
    if (most < 3) return best;
    int64_t from = head[hash(at)];
    for (int tries = kChain; from >= 0 && at - from < kWindow && tries--;) {
      const uint8_t *a = &data[size_t(at)], *b = &data[size_t(from)];
      if (int(best.length) < least || b[best.length] == a[best.length]) {
        int length = 0;
        while (length < most && a[length] == b[length]) ++length;
        // (a copy of three bytes from far away takes more room than the bytes)
        if (length > int(best.length) && length >= least && (length > 3 || at - from < 4096)) {
          best = {uint16_t(length), uint16_t(at - from)};
          if (length == most) break;
        }
      }
      const int64_t next = before[size_t(from % kWindow)];
      if (next >= from) break;
      from = next;
    }
    return best;
  };
  BitWriter out{result};
  std::vector<Token> tokens;
  tokens.reserve(32768);
  int64_t at = 0;
  Token found = find(0, 3);
  while (at < size) {
    if (tokens.size() >= 32000) WriteBlock(out, tokens, false), tokens.clear();
    insert(at);
    if (!found.length) {
      tokens.push_back({0, data[size_t(at++)]});
      if (at < size) found = find(at, 3);
      continue;
    }
    // A longer copy that starts one byte later is better.
    if (found.length < kGood && at + 1 < size) {
      if (const Token later = find(at + 1, found.length + 1); later.length) {
        tokens.push_back({0, data[size_t(at++)]});
        found = later;
        continue;
      }
    }
    tokens.push_back(found);
    for (int i = 1; i < found.length; ++i) insert(at + i);
    at += found.length;
    if (at < size) found = find(at, 3);
  }
  WriteBlock(out, tokens, true);
  out.Align();
}
}  // namespace

Bytes Unzip(const Bytes& data) {
  if (data.size() < 6 || (data[0] & 0x0F) != 8 || (data[0] << 8 | data[1]) % 31 != 0 || (data[1] & 0x20) != 0)
    throw Damaged("not a zlib file");
  Bytes result = Inflate(data.data() + 2, data.size() - 2);
  if (Adler(result) != Be32(data.data() + data.size() - 4)) throw Damaged("the file is damaged (checksum)");
  return result;
}

Bytes Unpack(const Bytes& data) {
  size_t start = 0;
  if (data.size() > 4 && std::equal(data.begin(), data.begin() + 4, "or2 "))
    while (start < 64 && start + 1 < data.size() && !(data[start] == 0x1F && data[start + 1] == 0x8B)) ++start;
  if (start + 18 > data.size() || data[start] != 0x1F || data[start + 1] != 0x8B) return Unzip(data);
  // The gzip header: 10 bytes, then what its flags say.
  size_t at = start + 10;
  const uint8_t flags = data[start + 3];
  const size_t end = data.size() - 8;
  if (data[start + 2] != 8 || flags & 0xE0) throw Damaged("not a gzip file");
  if (flags & 4) at = at + 2 <= end ? at + 2 + Le16(&data[at]) : end + 1;
  for (const int text : {8, 16})
    if (flags & text) {
      while (at < end && data[at]) ++at;
      ++at;
    }
  if (flags & 2) at += 2;
  if (at > end) throw Damaged("the file is damaged (gzip header)");
  Bytes result = Inflate(&data[at], data.size() - at);
  if (uint32_t(result.size()) != Le32(&data[data.size() - 4])) throw Damaged("the file is damaged (size)");
  if (Crc(result) != Le32(&data[data.size() - 8])) throw Damaged("the file is damaged (checksum)");
  return result;
}

Bytes Zip(const Bytes& data) {
  Bytes result{0x78, 0xDA};
  result.reserve(data.size() / 3 + 64);
  Deflate(data, result);
  const uint32_t adler = Adler(data);
  for (const int shift : {24, 16, 8, 0}) result.push_back(uint8_t(adler >> shift));
  return result;
}

}  // namespace outrun::courses
