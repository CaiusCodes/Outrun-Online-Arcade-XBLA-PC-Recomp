#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

// Editing the game's compiled menu scripts (SMOS, docs/MENU_SYSTEM.md) in memory: decode, small
// code builders, and an inserter that keeps every branch, local call and table where it points.
namespace outrun::smos {
inline uint32_t Read(std::span<const uint8_t> b, size_t p) {
  return (uint32_t(b[p]) << 24) | (uint32_t(b[p+1]) << 16) |
         (uint32_t(b[p+2]) << 8) | b[p+3];
}
inline void Write(std::vector<uint8_t>& b, size_t p, uint32_t v) {
  for (int i = 3; i >= 0; --i) { b[p+i] = uint8_t(v); v >>= 8; }
}
inline void Word(std::vector<uint8_t>& b, uint32_t v) {
  const auto p = b.size(); b.resize(p+4); Write(b, p, v);
}
inline void Array(std::vector<uint8_t>& b, uint32_t count) {
  b.insert(b.end(), {0x22, 8, 0}); Word(b, count);
}
inline std::vector<uint8_t> Push(std::initializer_list<uint32_t> values) {
  std::vector<uint8_t> b;
  for (auto value : values) { b.push_back(2); Word(b, value); }
  return b;
}

// Operand bytes per SMOS opcode, from the VM at 0x8218BF20 (the same table as
// tools/smos_bytecode.py); opcodes 4 and 0x2B carry a zero-terminated string.
inline int OperandBytes(uint8_t op) {
  static constexpr int8_t widths[0x5E] = {
      0, 4, 4, 4, -1, 2, 4, 1, 2, 2, 4, 1, 2, 1, 4, 1,   // 00-0F
      2, 0, 3, 2, 2, 2, 1, 0, 0, 1, 5, 0, 5, 0, 0, 0,    // 10-1F
      0, 0, 6, 0, 3, 0, 4, 2, 3, 2, 0, -1, 2, 4, 5, 4,   // 20-2F
      0, 0, 7, 4, 9, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,    // 30-3F
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,    // 40-4F
      0, 1, 2, 1, 2, 1, 2, 1, 1, 0, 0, 1, 5, 0};         // 50-5D
  return op < sizeof(widths) ? widths[op] : -2;
}

struct Instruction { size_t offset, size; uint8_t op; };

// Every instruction of the code section, as script offsets.
inline std::vector<Instruction> Decode(std::span<const uint8_t> script) {
  const size_t begin = Read(script, 12), end = begin+Read(script, 16);
  if (begin < 80 || end > script.size()) throw std::invalid_argument("SMOS code section out of range");
  std::vector<Instruction> code;
  for (size_t p = begin; p < end;) {
    const uint8_t op = script[p];
    const int width = OperandBytes(op);
    size_t size = 1;
    if (width == -1) {
      while (p+size < end && script[p+size]) ++size;
      ++size;
    } else if (width < 0) {
      throw std::invalid_argument("Unknown SMOS opcode");
    } else {
      size += size_t(width);
    }
    if (p+size > end) throw std::invalid_argument("Truncated SMOS instruction");
    code.push_back({p, size, op});
    p += size;
  }
  return code;
}

// Code placed before original instructions, optionally in place of the
// `removed` bytes there (whole instructions nothing jumps into). Branches and
// local calls keep their targets (one aimed at an insertion point lands on the
// inserted code, which then runs into the original instruction); the tables
// after the code move with it, as the loader's relative pointers expect.
struct Insertion { size_t at; std::vector<uint8_t> bytes; size_t removed = 0; };

class Relocation {
 public:
  Relocation(std::span<const uint8_t> script, std::vector<Insertion> insertions)
      : script_(script), insertions_(std::move(insertions)) {
    std::sort(insertions_.begin(), insertions_.end(), [](const auto& a, const auto& b) { return a.at < b.at; });
  }
  // New offset of an original position: of the instruction itself, or of the
  // code that runs first when control arrives there (land = true).
  size_t Map(size_t offset, bool land = false) const {
    int64_t moved = int64_t(offset);
    for (const auto& insertion : insertions_) {
      if (offset > insertion.at && offset < insertion.at+insertion.removed)
        throw std::logic_error("Position inside replaced code");
      if (insertion.at < offset || (!land && !insertion.removed && insertion.at == offset))
        moved += int64_t(insertion.bytes.size())-int64_t(insertion.removed);
    }
    return size_t(moved);
  }
  size_t Added() const {
    int64_t total = 0;
    for (const auto& insertion : insertions_) total += int64_t(insertion.bytes.size())-int64_t(insertion.removed);
    if (total < 0) throw std::logic_error("SMOS code shrank");
    return size_t(total);
  }
  std::vector<uint8_t> Build() const {
    const auto code = Decode(script_);
    const size_t codeEnd = Read(script_, 12)+Read(script_, 16);
    auto boundary = [&](size_t at) {
      return std::any_of(code.begin(), code.end(), [&](const auto& i) { return i.offset == at; });
    };
    for (const auto& insertion : insertions_) {
      if (!boundary(insertion.at) || !boundary(insertion.at+insertion.removed))
        throw std::logic_error("Insertion is not at an instruction");
    }
    auto replaced = [&](size_t offset) {
      return std::any_of(insertions_.begin(), insertions_.end(),
                         [&](const auto& i) { return offset >= i.at && offset < i.at+i.removed; });
    };
    const size_t added = Added();
    if (added % 4) throw std::logic_error("SMOS table alignment changed");
    std::vector<uint8_t> result;
    size_t cursor = 0;
    for (const auto& insertion : insertions_) {
      result.insert(result.end(), script_.begin()+cursor, script_.begin()+insertion.at);
      result.insert(result.end(), insertion.bytes.begin(), insertion.bytes.end());
      cursor = insertion.at+insertion.removed;
    }
    result.insert(result.end(), script_.begin()+cursor, script_.end());
    // Relative branches (13-15: 16-bit, from the instruction's end) and local
    // calls (34: 32-bit at operand byte 1, from the end).
    for (const auto& i : code) {
      if (replaced(i.offset)) continue;
      if (i.op == 0x13 || i.op == 0x14 || i.op == 0x15) {
        const auto old = int16_t(uint16_t(script_[i.offset+1] << 8 | script_[i.offset+2]));
        const auto target = int64_t(i.offset+i.size)+old;
        const auto source = Map(i.offset);
        const auto displacement = int64_t(Map(size_t(target), true))-int64_t(source+i.size);
        if (displacement < -32768 || displacement > 32767) throw std::logic_error("Branch out of range");
        result[source+1] = uint8_t(uint16_t(displacement) >> 8);
        result[source+2] = uint8_t(displacement);
      } else if (i.op == 0x34) {
        const auto old = int32_t(Read(script_, i.offset+2));
        const auto target = int64_t(i.offset+i.size)+old;
        const auto source = Map(i.offset);
        Write(result, source+2, uint32_t(int64_t(Map(size_t(target), true))-int64_t(source+i.size)));
      }
    }
    // Header: script and code sizes, then every table offset past the code,
    // and the debug table's own entries.
    Write(result, 8, Read(script_, 8)+uint32_t(added));
    Write(result, 16, Read(script_, 16)+uint32_t(added));
    for (size_t field : {20, 24, 28, 44, 52}) {
      const auto value = Read(script_, field);
      if (value >= codeEnd) Write(result, field, value+uint32_t(added));
    }
    // Functions other scripts call by name: count, then name hash and place in the code each.
    const auto exports = Read(script_, 20), begin = Read(script_, 12);
    for (uint32_t i = 0; i < Read(script_, exports); ++i) {
      const auto p = exports+4+i*8+4;
      Write(result, p+added, uint32_t(Map(begin+Read(script_, p), true)-begin));
    }
    const auto debugTable = Read(script_, 44);
    for (uint32_t i = 0; i < Read(script_, 48); ++i) {
      const auto p = debugTable+i*4;
      const auto value = Read(script_, p);
      Write(result, p+added, value >= codeEnd ? value+uint32_t(added) : value);
    }
    return result;
  }

 private:
  std::span<const uint8_t> script_;
  std::vector<Insertion> insertions_;
};
}  // namespace outrun::smos
