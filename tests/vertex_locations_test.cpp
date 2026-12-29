// vertex_locations.h on small hand-made SPIR-V modules.
#include "vertex_locations.h"

#include <cstdio>

using namespace outrun::vertex_locations;

namespace {
struct Variable { uint32_t id, storage, location; };  // storage: 1 input, 3 output

std::vector<uint8_t> Module(const std::vector<Variable>& variables) {
  std::vector<uint32_t> w = {0x07230203, 0x00010300, 0, 100, 0};
  for (const Variable& v : variables) w.insert(w.end(), {(4u << 16) | 71, v.id, 30, v.location});
  for (const Variable& v : variables) w.insert(w.end(), {(4u << 16) | 59, 1, v.id, v.storage});
  std::vector<uint8_t> bytes(w.size() * 4);
  std::memcpy(bytes.data(), w.data(), bytes.size());
  return bytes;
}

bool Check(const char* name, std::vector<uint8_t> module, Result result, const std::vector<uint8_t>& expected) {
  const bool ok = Lower(module) == result && module == expected;
  std::printf("%s: %s\n", name, ok ? "ok" : "FAILED");
  return ok;
}
}  // namespace

int main() {
  bool ok = true;
  // The waterfall's inputs, with an output that has the number 29 as well.
  ok &= Check("moved", Module({{5, 1, 0}, {6, 1, 1}, {7, 1, 15}, {8, 1, 29}, {9, 3, 29}}), Result::kMoved,
              Module({{5, 1, 0}, {6, 1, 1}, {7, 1, 15}, {8, 1, 14}, {9, 3, 29}}));
  const auto plain = Module({{5, 1, 0}, {6, 1, 1}, {9, 3, 14}});
  ok &= Check("nothing to move", plain, Result::kUnchanged, plain);
  const auto taken = Module({{5, 1, 0}, {6, 1, 14}, {8, 1, 29}});
  ok &= Check("14 in use", taken, Result::kTaken, taken);
  auto cut = Module({{8, 1, 29}});
  cut.resize(cut.size() - 4);
  ok &= Check("truncated", cut, Result::kUnchanged, cut);
  ok &= Check("empty", {}, Result::kUnchanged, {});
  return ok ? 0 : 1;
}
