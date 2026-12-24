#pragma once
// Vulkan promises only 16 vertex inputs (maxVertexInputAttributes: locations 0 to 15), and small Adreno GPUs
// (610, 612) have no more. XenosRecomp gives a blended shape's second normal (NORMAL1) location 29: on such a GPU
// the shader read garbage there, and what it lights flickered black (the waterfalls of stage Water Falls).
// Moved to 14, TEXCOORD6's: none of the 200 vertex shaders seen in the game uses that one.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace outrun::vertex_locations {
constexpr uint32_t kNormal1Translated = 29, kNormal1 = 14;

enum class Result { kUnchanged, kMoved, kTaken };

// Moves the input in a translated vertex shader (SPIR-V); native_gpu.cpp's vk_location gives the same number to the
// vertex layout. Outputs have locations too and are left alone. kTaken: 14 is in use, the shader is not changed.
inline Result Lower(std::vector<uint8_t>& spirv) {
  constexpr uint32_t kMagic = 0x07230203, kOpVariable = 59, kOpDecorate = 71, kLocation = 30, kInput = 1;
  if (spirv.size() < 20 || spirv.size() % 4) return Result::kUnchanged;
  std::vector<uint32_t> words(spirv.size() / 4);
  std::memcpy(words.data(), spirv.data(), spirv.size());
  if (words[0] != kMagic) return Result::kUnchanged;
  std::vector<uint32_t> inputs;
  size_t normal1 = 0;
  for (const bool decorations : {false, true}) {  // (decorations come first in the file, variables after)
    for (size_t i = 5; i < words.size();) {
      const uint32_t op = words[i] & 0xFFFF, length = words[i] >> 16;
      if (!length || i + length > words.size()) return Result::kUnchanged;
      if (!decorations && op == kOpVariable && length >= 4 && words[i + 3] == kInput) inputs.push_back(words[i + 2]);
      if (decorations && op == kOpDecorate && length == 4 && words[i + 2] == kLocation &&
          std::find(inputs.begin(), inputs.end(), words[i + 1]) != inputs.end()) {
        if (words[i + 3] == kNormal1) return Result::kTaken;
        if (words[i + 3] == kNormal1Translated) normal1 = i + 3;
      }
      i += length;
    }
  }
  if (!normal1) return Result::kUnchanged;
  std::memcpy(spirv.data() + normal1 * 4, &kNormal1, 4);
  return Result::kMoved;
}
}  // namespace outrun::vertex_locations
