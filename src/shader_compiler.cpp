// Shaders the game doesn't ship. Its 991 shaders lie ready made in the Buffers folder; for a material that needs another one
// it puts HLSL together from tables of text and runs the compiler built into default.xex. The original stages never do that
// in a race, the extra courses do, and three things went wrong:
//   - the compiler gives up on a shader with longjmp, which needs setjmp_address and longjmp_address in outrun_manifest.toml;
//   - the table of texture kinds has 26 combinations, and OutRun 2's Metropolis has materials with others. The game then
//     left the texture lines out, so the shader couldn't be compiled. BuildPixelShader adds the missing lines;
//   - after a failure the game tried its fallback, which was the same shader again, until the stack was full. Compile makes a
//     plain one instead (the lit colour without textures).
#include "generated/default/outrun_init.h"
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <string>

namespace {
constexpr uint32_t kMaterial = 0x8265C968;       // 268 bytes: the material the shader is for
constexpr uint32_t kTextureKinds = kMaterial + 240;  // u32: 5 bits for each of 4 textures; 0 none, 1 picture, 2 cube, 8 shadow map
// Three tables with 26 entries of 12 bytes, {texture kinds, 0, text}: the samplers, the inputs, and the lines that read them.
constexpr uint32_t kSamplers = 0x825991E0, kInputs = 0x82599318, kReads = 0x82599450, kEntries = 26;
constexpr uint32_t kFromBuildPixelShader = 0x820E8298;  // return address of its call to the compiler

// Guest address of a text, kept for good. 0: no memory.
uint32_t GuestText(uint8_t* base, const std::string& text) {
  const uint32_t at = rex::system::kernel_state()->memory()->SystemHeapAlloc(uint32_t(text.size() + 1));
  if (at) std::memcpy(base + at, text.c_str(), text.size() + 1);
  return at;
}

// The three texts for a combination, in the words of the game's own. False: a kind of texture it has no words for.
bool TextureTexts(uint32_t kinds, std::array<std::string, 3>& texts) {
  constexpr const char* kRegisters[] = {"REGZERO", "REGONE", "REGTWO", "REGTHREE"};
  if (kinds >> 20) return false;
  for (uint32_t i = 0; i < 4; ++i) {
    const uint32_t kind = kinds >> (5 * i) & 31;
    if (!kind) continue;
    const std::string n = std::to_string(i), tex = "tex" + n, in = "In.Tex" + n;
    texts[0] += (kind == 2 ? "samplerCUBE " : "sampler2D ") + tex + " : register(s" + n + ");\n";
    texts[1] += "float4 Tex" + n + " : TEXCOORD" + n + ";\n";
    texts[2] += std::string(kRegisters[i]) + " = ";
    if (kind == 2) texts[2] += "texCUBE(" + tex + ", " + in + ");\n";
    else if (kind == 1) texts[2] += (i == 3 ? "tex2Dproj(" : "tex2D(") + tex + ", " + in + ");\n";
    else if (kind == 8 && i == 3) texts[2] += "tex2Dproj(tex3, In.Tex3).x > In.Tex3.z ? 1.0f : 0.0f;\n";
    else return false;
  }
  return true;
}

// sub_820E7C88: the pixel shader for the material, from the cache, from Buffers or from the compiler.
void BuildPixelShader(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  const uint32_t kinds = REX_LOAD_U32(kTextureKinds);
  for (uint32_t i = 0; i < kEntries; ++i)
    if (REX_LOAD_U32(kSamplers + i * 12) == kinds) return original(ctx, base);
  static std::map<uint32_t, std::array<uint32_t, 3>> known;  // (main thread)
  auto [entry, added] = known.try_emplace(kinds);
  auto& at = entry->second;
  if (added) {
    std::array<std::string, 3> texts;
    if (TextureTexts(kinds, texts))
      for (size_t i = 0; i < texts.size(); ++i) at[i] = GuestText(base, texts[i]);
    REXLOG_INFO("Shaders: a material with textures {} {} {} {}, which the game has no text for: {}", kinds & 31, kinds >> 5 & 31,
                kinds >> 10 & 31, kinds >> 15 & 31, at[0] && at[1] && at[2] ? "added" : "not known");
  }
  if (!at[0] || !at[1] || !at[2]) return original(ctx, base);
  // The last entry of each table stands in for it during the call.
  constexpr std::array<uint32_t, 3> kTables = {kSamplers, kInputs, kReads};
  constexpr uint32_t kLast = (kEntries - 1) * 12;
  std::array<std::array<uint32_t, 2>, 3> was;
  for (size_t i = 0; i < kTables.size(); ++i) {
    was[i] = {REX_LOAD_U32(kTables[i] + kLast), REX_LOAD_U32(kTables[i] + kLast + 8)};
    REX_STORE_U32(kTables[i] + kLast, kinds);
    REX_STORE_U32(kTables[i] + kLast + 8, at[i]);
  }
  original(ctx, base);
  for (size_t i = 0; i < kTables.size(); ++i) {
    REX_STORE_U32(kTables[i] + kLast, was[i][0]);
    REX_STORE_U32(kTables[i] + kLast + 8, was[i][1]);
  }
}

// sub_822AAB78: D3DXCompileShader(source, length, defines, include, function, profile, flags, shader**; on the stack:
// errors**, constants**).
void Compile(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  if (uint32_t(ctx.lr) != kFromBuildPixelShader) return original(ctx, base);
  const PPCContext call = ctx;
  original(ctx, base);
  if (ctx.r3.s32 >= 0) return;
  std::string why;
  if (const uint32_t errors = REX_LOAD_U32(call.r1.u32 + 84); errors && REX_LOAD_U32(errors)) {
    // ID3DXBuffer: {vtable, references, size, data}
    const uint32_t buffer = REX_LOAD_U32(errors), size = std::min(REX_LOAD_U32(buffer + 8), 300u), data = REX_LOAD_U32(buffer + 12);
    if (data)
      for (uint32_t i = 0; i < size; ++i) {
        const char c = char(REX_LOAD_U8(data + i));
        if (!c) break;
        why += c >= ' ' && c < 127 ? c : ' ';
      }
  }
  const uint32_t kinds = REX_LOAD_U32(kTextureKinds);
  REXLOG_WARN("Shaders: one can't be compiled ({:08X}, textures {:08X}): {}; its surfaces are drawn without textures",
              ctx.r3.u32, kinds, why);
  static const std::string plain = "float4 PS_Main(float4 Color : COLOR0) : COLOR { return Color; }\n";
  static const uint32_t text = GuestText(base, plain);
  if (!text) return;
  ctx = call;
  ctx.r3.u64 = text;
  ctx.r4.u64 = plain.size();
  original(ctx, base);
}
}  // namespace

REX_HOOK_RAW(sub_820E7C88) { BuildPixelShader(ctx, base, __imp__sub_820E7C88); }
REX_HOOK_RAW(sub_822AAB78) { Compile(ctx, base, __imp__sub_822AAB78); }
