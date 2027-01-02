// OutRun native renderer (Plume), after GoldenEye XBLA's and Perfect Dark's, 2026-11-03
//
// Native renderer shader translation on the player's PC. See native_shaders.h.

#include "native_shaders.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>  // IStream and friends, left out by WIN32_LEAN_AND_MEAN, for dxcapi.h
#else
#include <dxcapi.h>  // (first: its WinAdapter.h types, which win32_compat.h then leaves alone)
#include "win32_compat.h"
#include <dlfcn.h>
#endif

#include <dxcapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cwchar>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <regex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <rex/cvar.h>
#include <rex/logging/api.h>
#include <rex/logging/macros.h>

#include "pch.h"  // XenosRecomp's common header (its sources build with it precompiled)
#include "shader_recompiler.h"

REXCVAR_DEFINE_BOOL(gpu_native_translate, true, "GPU",
                    "Native renderer: translate the game's shaders on this PC when they are first created "
                    "(cached in native_shaders)");

REXCVAR_DEFINE_BOOL(gpu_native_keep_hlsl, false, "GPU",
                    "Native renderer test: also save each translated shader's HLSL in the shader cache");

namespace outrun::player_log { std::string Where(); }  // (player_log.cpp: stage or screen, for failures)
namespace outrun::native_shaders {
namespace {

// Bumped whenever a translated shader changes: XenosRecomp fixes or patch_hlsl.
// 2: bool-conditioned exec blocks (cexec bN) honour their condition.
// 3: Perfect Dark: normal/tangent/binormal/fog interpolators; overlapping
//    constant arrays cut at the next constant (native\refs\XenosRecomp).
// 4: vertex shaders' texture fetches as SampleLevel.
// 5: the CUBE instruction's source swizzle (environment-map directions).
// 6: constants as one register file (no per-name members).
// 7: 2D fetches with unnormalized coordinates (tx_coord_denorm) take texels.
// 12: pixel shaders' 2D fetches go through tfetch2DShadow (Car Shadows, car_shadow_filter).
// 13: Car Shadows Ultra: nine linear taps two texels apart (a wider tent than High's four).
// 14: Sun Highlights (sun_highlight_vertex / _pixel).
constexpr int kTranslationVersion = 14;

// The cache folder's translations, read into memory at start by a background thread (and each new
// translation added as it is written), so the game thread never opens shader files: a race's first
// frame opened ~100 shaders' files and checked others' (open, read, close; ~20 ms of a 45-70 ms
// frame, overnight audit). Anything not found here is read from the folder as before.
struct MemShader {
  std::vector<uint8_t> code;  // the final .dxil / .spv
  int64_t cb = -1;            // the .cbsize value (-1: none)
};
std::mutex g_mem_mutex;
std::unordered_map<uint64_t, std::shared_ptr<const MemShader>> g_mem[4];  // [vertex * 2 + spirv]
std::atomic<bool> g_mem_preloading[2] = {false, false};  // [spirv]
std::unordered_map<uint64_t, std::shared_ptr<const MemShader>>& mem_map(bool vertex, bool spirv) {
  return g_mem[(vertex ? 2 : 0) + (spirv ? 1 : 0)];
}
void mem_put(uint64_t hash, bool vertex, bool spirv, std::vector<uint8_t> code, int64_t cb, bool replace = true) {
  auto m = std::make_shared<MemShader>();
  m->code = std::move(code);
  m->cb = cb;
  std::lock_guard lock(g_mem_mutex);
  auto& slot = mem_map(vertex, spirv)[hash];
  if (replace || !slot) slot = std::move(m);
}
bool read_whole(const std::filesystem::path& path, std::vector<uint8_t>& out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  f.seekg(0, std::ios::end);
  const std::streamoff size = f.tellg();
  if (size <= 0) return false;
  out.resize(size_t(size));
  f.seekg(0, std::ios::beg);
  return bool(f.read(reinterpret_cast<char*>(out.data()), size));
}

// XenosRecomp's shared definitions, prepended to every translated shader.
constexpr char kShaderCommon[] =
#include "outrun_shader_common.inc"
    ;

// Containers known to send XenosRecomp into a runaway loop (52 GB in an
// earlier run): recorded as failed without translating.
constexpr uint64_t kSkip[] = {0x0C3F44DB1C250822ull};

std::wstring exe_folder() {
  wchar_t path[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
  std::wstring s(path, path + n);
  const size_t slash = s.find_last_of(L"\\/");
  return slash == std::wstring::npos ? L"." : s.substr(0, slash);
}

std::atomic<bool> g_spirv{false};

std::wstring file_name(uint64_t hash, bool vertex, const wchar_t* ext) {
  wchar_t name[64];
  swprintf(name, 64, L"\\%016llX.%ls.%ls", static_cast<unsigned long long>(hash), vertex ? L"vs" : L"ps", ext);
  return CacheDir() + name;
}

bool write_file(const std::wstring& path, const void* data, size_t size) {
  // Written under a temporary name and renamed, so a cut-off write never
  // leaves a broken shader in the cache.
  const std::wstring tmp = path + L".tmp";
  FILE* f = _wfopen(tmp.c_str(), L"wb");
  if (!f) return false;
  const bool ok = std::fwrite(data, 1, size, f) == size;
  std::fclose(f);
  if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    DeleteFileW(tmp.c_str());
    return false;
  }
  return true;
}

void replace_once(std::string& s, const std::string& from, const std::string& to) {
  const size_t at = s.find(from);
  if (at != std::string::npos) s.replace(at, from.size(), to);
}

// Smooth foliage (native_gpu.cpp g_foliage_a2c): after each alpha test, with
// spec bit 3 the pixel's sample coverage (SV_Coverage) comes from its alpha
// sharpened around the threshold (c17.z; the clip's own threshold is then 0),
// so cut-out edges are anti-aliased. The alpha written stays the game's (the
// race's glare reads the scene's alpha). c17.w: the scene's sample count.
// Bit 3 is never set otherwise: every sample is covered, as before.
std::string smooth_foliage(std::string text) {
  const std::string clip = "clip(oC0.w - g_AlphaThreshold);";
  if (text.find(clip) == std::string::npos) return text;
  const std::string target = "out float4 oC0 : SV_Target0";
  const size_t sig = text.find(target);
  if (sig == std::string::npos) return text;
  text.insert(sig, "out uint oNativeMask : SV_Coverage, ");
  const size_t body = text.find('{', sig);
  if (body == std::string::npos) return text;
  text.insert(body + 1, "\n\toNativeMask = 0xFFFFFFFFu;");
  // c17.w: bits 0-7 the sample count; bit 8 soft cut-off instead of coverage (blended draws that don't write
  // alpha: the alpha fades over the sharpened ramp, every sample covered); bits 16-31 the largest alpha change
  // per pixel (x1000) still turned into coverage: above it (cut-outs far smaller than their texels, as a distant
  // flower field) the hard cut is kept, as without the setting (0: no limit).
  const std::string a2c =
      clip + " [branch] if (g_SpecConstants() & 8u) { const uint w = g_NativeA2CSamples; const float fw = "
             "max(fwidth(oC0.w), 1e-6); const float c = saturate(0.5 + (oC0.w - g_NativeA2CThreshold) / fw); "
             "const uint n = max(w & 255u, 1u); const float fwmax = float(w >> 16) / 1000.0; "
             "[branch] if (fw < 1.0 / 1024.0 || (fwmax > 0.0 && fw > fwmax)) { oNativeMask = oC0.w >= g_NativeA2CThreshold ? 0xFFFFFFFFu : 0u; } "
             "else [branch] if (w & 256u) { oC0.w *= c; } "
             "else { const uint k = uint(c * float(n) + 0.5); oNativeMask = k >= n ? 0xFFFFFFFFu : (1u << k) - 1u; } }";
  for (size_t at = text.find(clip); at != std::string::npos; at = text.find(clip, at + a2c.size()))
    text.replace(at, clip.size(), a2c);
  return text;
}

// Car Shadows (docs/CAR-SHADOWS.md): a pixel shader's 2D fetches go through tfetch2DShadow, which is the
// game's own fetch unless this draw's shared constants name the race's shadow map (c19.x, its descriptor
// index) and a High / Ultra filter (c19.y): High takes four taps around the point, half a texel apart or half the
// pixel's footprint in the map if that is wider; Ultra nine (a 3x3 tent, 1-2-1 weights) two texels or the footprint
// apart: a soft edge about five texels wide (its 4096 map: as soft as High's 2048 one at 1x, but smooth), the same at
// every Render Scale, where High and Ultra used to share the 4096 cap and look the same, averaged with the linear sampler the renderer gives the
// map at those levels (a tent over the map's texels, wider where the map is minified, so far shadows do
// not shimmer). Original (0): the same Sample call as before.
std::string car_shadow_filter(std::string text) {
  if (text.find("SV_Target0") == std::string::npos) return text;  // (pixel shaders only: Sample needs derivatives)
  static const std::regex call(R"(\btfetch2D\((\w+_Texture2DDescriptorIndex), (\w+_SamplerDescriptorIndex), )");
  if (!std::regex_search(text, call)) return text;
  text = std::regex_replace(text, call, "tfetch2DShadow(g_NativeShadowIndex, g_NativeShadowMode, $1, $2, ");
  const std::string anchor = "// A fetch with unnormalized coordinates";
  const size_t at = text.find(anchor);
  if (at == std::string::npos) return text;  // (not reached: then the shader fails to compile and is reported)
  text.insert(at,
              "float4 tfetch2DShadow(uint shadowIndex, uint shadowMode, uint resourceDescriptorIndex, uint samplerDescriptorIndex, "
              "float2 texCoord, float2 offset)\n{\n"
              "    [branch] if (shadowMode != 0u && resourceDescriptorIndex == shadowIndex)\n    {\n"
              "        Texture2D<float4> texture = g_Texture2DDescriptorHeap[resourceDescriptorIndex];\n"
              "        SamplerState samplerState = g_SamplerDescriptorHeap[samplerDescriptorIndex];\n"
              "        const float2 texel = 1.0 / float2(getTexture2DDimensions(texture));\n"
              "        const float2 c = texCoord + offset * texel;\n"
              "        const float2 foot = max(abs(ddx(c)), abs(ddy(c)));\n"
              "        [branch] if (shadowMode >= 2u)\n        {\n"
              "            const float2 e = max(2.0 * texel, foot);\n"
              "            float4 sum = 4.0 * XR_SAMPLE(texture, samplerState, c);\n"
              "            sum += 2.0 * (XR_SAMPLE(texture, samplerState, c + float2(-e.x, 0.0)) + XR_SAMPLE(texture, samplerState, c + float2(e.x, 0.0)) +\n"
              "                          XR_SAMPLE(texture, samplerState, c + float2(0.0, -e.y)) + XR_SAMPLE(texture, samplerState, c + float2(0.0, e.y)));\n"
              "            sum += XR_SAMPLE(texture, samplerState, c - e) + XR_SAMPLE(texture, samplerState, c + float2(e.x, -e.y)) +\n"
              "                   XR_SAMPLE(texture, samplerState, c + float2(-e.x, e.y)) + XR_SAMPLE(texture, samplerState, c + e);\n"
              "            return sum / 16.0;\n        }\n"
              "        const float2 d = max(0.5 * texel, 0.5 * foot);\n"
              "        return 0.25 * (XR_SAMPLE(texture, samplerState, c + float2(-d.x, -d.y)) + XR_SAMPLE(texture, samplerState, c + float2(d.x, -d.y)) +\n"
              "                       XR_SAMPLE(texture, samplerState, c + float2(-d.x, d.y)) + XR_SAMPLE(texture, samplerState, c + d));\n"
              "    }\n    return tfetch2D(resourceDescriptorIndex, samplerDescriptorIndex, texCoord, offset);\n}\n\n");
  return text;
}

// Sun Highlights (docs/CAR-LIGHT.md). The game's lit vertex shaders work out a highlight from the sun (Blinn's
// half vector, CV_SPECULAR: colour and power) for cars, wheels, chrome and drivers, but their half vector is
// view + light with both pointing at the surface, so its dot with the normal is negative on every sunlit side and the
// shader cuts the highlight to 0. With the setting on (c19.z) the pixel shader works it out from the same numbers, per
// pixel: the vertex shader passes the normal (TEXCOORD14; w 1 = this vertex shader has a highlight), the half vector the
// right way round (TEXCOORD15; w the sun on the surface) and the highlight's colour in the sun's light and power
// (TEXCOORD13). No game shader uses those three. Off: the game's own result, unchanged.
std::string sun_highlight_vertex(std::string text) {
  if (text.find("CV_SPECULAR.w") == std::string::npos) return text;
  static const std::regex half(R"(\n\t(r\d+\.\w+ = ([^;\n]+) \+ CV_LIGHT_DIRECTION\.zyx;))");
  static const std::regex sun(R"(\n\t\w+(?:\.\w)? = dot\(-(r\d+)\.(\w)(\w)(\w), CV_LIGHT_DIRECTION\.zxy\);)");
  const std::string vars = "\n\tfloat ps = 0.0;", end = "\n\toPos.xy = oPos.xy * g_NativePosScale";
  std::smatch h, n;
  if (!std::regex_search(text, h, half) || !std::regex_search(text, n, sun) || text.find(vars) == std::string::npos ||
      text.find(end) == std::string::npos || text.find("#define CV_LIGHT_DIFFUSE ") == std::string::npos)
    return text;
  const std::string half_code = "\n\tnSunH = -(" + h[2].str() + " + CV_LIGHT_DIRECTION.zyx).zyx;";
  const std::string normal_code = "\n\tnSunN = " + n[1].str() + "." + n[3].str() + n[4].str() + n[2].str() +
                                  "; nSunL = dot(-nSunN, CV_LIGHT_DIRECTION.xyz);";
  const size_t ha = size_t(h.position(0)), na = size_t(n.position(0));
  text.insert(std::max(ha, na), ha > na ? half_code : normal_code);
  text.insert(std::min(ha, na), ha > na ? normal_code : half_code);
  replace_once(text, vars, vars + "\n\tfloat3 nSunN = 0.0, nSunH = 0.0; float nSunL = 0.0;");
  replace_once(text, end,
               "\n\toTexCoord13 = float4(CV_SPECULAR.xyz * saturate(CV_LIGHT_DIFFUSE.xyz * 1.67), CV_SPECULAR.w);"
               "\n\toTexCoord14 = float4(nSunN, 1.0);\n\toTexCoord15 = float4(nSunH, nSunL);" + end);
  return text;
}

std::string sun_highlight_pixel(std::string text) {
  static const std::regex input(R"(= iColor1;)");
  static const std::regex finish(R"(\n\toC0\.xyz = r\d+\.\w+ \* (r\d+)\.www \+ \1\.xyz;)");
  static const std::regex shade(R"(\n\t(r\d+)\.(\w+) = saturate\(r\d+\.\w+ \+ C6\.xyz\);)");
  static const std::regex shade_scalar(R"(\n\tps = (saturate\(C6\.x \+ r\d+\.\w\));)");
  const std::string vars = "\n\tfloat ps = 0.0;", anchor = "// A fetch with unnormalized coordinates";
  if (!std::regex_search(text, input) || !std::regex_search(text, finish) || text.find(vars) == std::string::npos ||
      text.find(anchor) == std::string::npos)
    return text;
  text = std::regex_replace(text, input, "= nativeSunOn(g_NativeSunMode, iTexCoord14) ? float4(0.0, 0.0, 0.0, iColor1.w) : iColor1;");
  text = std::regex_replace(text, shade, "$&\n\tnSunShade = $1.$2;");
  text = std::regex_replace(text, shade_scalar, "$&\n\tnSunShade = $1;");
  // (after the fog, which also dims the highlight; r.w is the fog's share of the surface)
  text = std::regex_replace(text, finish,
                            "$&\n\t[branch] if (nativeSunOn(g_NativeSunMode, iTexCoord14)) oC0.xyz = "
                            "nativeSun(oC0.xyz, $1.w, nSunShade, iTexCoord13, iTexCoord14.xyz, iTexCoord15, g_NativeSunStrength);");
  replace_once(text, vars, vars + "\n\tfloat3 nSunShade = 1.0;");
  // The highlight: mostly a core five times narrower than the game's lobe (at the game's width whole panels turned pale with
  // the sun ahead) and a faint halo of the game's, none in the shadow map's shade. It levels
  // off at three quarters and is laid over the picture as a screen blend, so a flat panel at the sun's mirror angle keeps
  // some of its colour instead of burning out to white.
  text.insert(text.find(anchor),
              "bool nativeSunOn(uint mode, float4 n)\n{\n    return mode != 0u && n.w > 0.5;\n}\n"
              "float3 nativeSun(float3 c, float fog, float3 shade, float4 spec, float3 n, float4 h, float strength)\n{\n"
              "    const float nh = clamp(dot(normalize(n), normalize(h.xyz)), 1e-4, 1.0);\n"
              "    const float p = max(spec.w, 1.0);\n"
              "    const float lobe = 0.22 * pow(nh, p) + 1.40 * pow(nh, 5.0 * p);\n"
              "    const float3 s = spec.xyz * (0.75 * (1.0 - exp(-strength * lobe)) * saturate(fog) * smoothstep(0.0, 0.15, h.w)) * smoothstep(0.5, 1.0, shade);\n"
              "    return c + saturate(s) * (1.0 - saturate(c));\n}\n\n");
  return text;
}
std::string sun_highlight(std::string text) {
  return text.find("SV_Target0") == std::string::npos ? sun_highlight_vertex(std::move(text))
                                                      : sun_highlight_pixel(std::move(text));
}

// The HLSL the renderer needs, as GoldenEye's native/translate_shaders.ps1 makes it: the
// spec constants and position scale/offset come from the shared constants
// (c17.y, c18), alpha test is always compiled in (threshold 0 = off).
std::string patch_hlsl(std::string text, bool spirv) {
  if (spirv) {
    // XenosRecomp's Vulkan side: constants through buffer addresses in push
    // constants. The same shared fields (c17.y, c18) as below, and the spec
    // constants from there instead of a pipeline specialisation constant.
    replace_once(text, "[[vk::constant_id(0)]] const uint g_SpecConstants = 0;\n\n#define g_SpecConstants() g_SpecConstants",
                 "#define g_NativeSpecConstants vk::RawBufferLoad<uint>(g_PushConstants.SharedConstants + 276)\n"
                 "#define g_NativePosScale vk::RawBufferLoad<float2>(g_PushConstants.SharedConstants + 288)\n"
                 "#define g_NativePosOffset vk::RawBufferLoad<float2>(g_PushConstants.SharedConstants + 296)\n"
                 "#define g_SpecConstants() g_NativeSpecConstants");
    replace_once(text, "oPos.xy += g_HalfPixelOffset * oPos.w;",
                 "oPos.xy = oPos.xy * g_NativePosScale + g_NativePosOffset * oPos.w;");
    text = "#define g_NativeA2CThreshold vk::RawBufferLoad<float>(g_PushConstants.SharedConstants + 280)\n"
           "#define g_NativeA2CSamples vk::RawBufferLoad<uint>(g_PushConstants.SharedConstants + 284)\n"
           "#define g_NativeShadowIndex vk::RawBufferLoad<uint>(g_PushConstants.SharedConstants + 304)\n"
           "#define g_NativeShadowMode vk::RawBufferLoad<uint>(g_PushConstants.SharedConstants + 308)\n"
           "#define g_NativeSunMode vk::RawBufferLoad<uint>(g_PushConstants.SharedConstants + 312)\n"
           "#define g_NativeSunStrength vk::RawBufferLoad<float>(g_PushConstants.SharedConstants + 316)\n" + text;
    return sun_highlight(car_shadow_filter(smooth_foliage(text)));
  }
  replace_once(text, "float g_AlphaThreshold : packoffset(c17.x);",
               "float g_AlphaThreshold : packoffset(c17.x); \\\n    uint g_NativeSpecConstants : packoffset(c17.y); \\\n"
               "    float g_NativeA2CThreshold : packoffset(c17.z); \\\n    uint g_NativeA2CSamples : packoffset(c17.w); \\\n"
               "    float2 g_NativePosScale : packoffset(c18.x); \\\n    float2 g_NativePosOffset : packoffset(c18.z); \\\n"
               "    uint g_NativeShadowIndex : packoffset(c19.x); \\\n    uint g_NativeShadowMode : packoffset(c19.y); \\\n"
               "    uint g_NativeSunMode : packoffset(c19.z); \\\n    float g_NativeSunStrength : packoffset(c19.w);");
  replace_once(text, "oPos.xy += g_HalfPixelOffset * oPos.w;",
               "oPos.xy = oPos.xy * g_NativePosScale + g_NativePosOffset * oPos.w;");
  return sun_highlight(car_shadow_filter(smooth_foliage(text))) + "\nuint g_SpecConstants() { return g_NativeSpecConstants; }\n";
}

// Bytes of its constant buffer a shader reads: the highest register its
// VertexShaderConstants / PixelShaderConstants cbuffer declares (as
// GoldenEye's native/cb_sizes.py).
uint32_t cb_bytes(const std::string& text, bool vertex) {
  // Perfect Dark's XenosRecomp declares one register file and says how much of
  // it the shader's constants cover.
  const std::string marker = "// xr-registers-used ";
  if (const size_t m = text.find(marker); m != std::string::npos)
    return uint32_t(std::stoul(text.substr(m + marker.size(), 8))) * 16;
  const std::string name = vertex ? "cbuffer VertexShaderConstants" : "cbuffer PixelShaderConstants";
  const size_t at = text.find(name);
  if (at == std::string::npos) return 0;
  const size_t open = text.find('{', at), close = text.find('}', at);
  if (open == std::string::npos || close == std::string::npos || close < open) return 0;
  static const std::regex decl(R"(^\s*\w+\s+\w+(?:\[(\d+)\])?\s*:\s*packoffset\(c(\d+))");
  uint32_t top = 0;
  size_t line = open + 1;
  while (line < close) {
    size_t end = text.find('\n', line);
    if (end == std::string::npos || end > close) end = close;
    std::smatch m;
    const std::string l = text.substr(line, end - line);
    if (std::regex_search(l, m, decl))
      top = std::max<uint32_t>(top, uint32_t(std::stoul(m[2].str()) + (m[1].matched ? std::stoul(m[1].str()) : 1)));
    line = end + 1;
  }
  return top * 16;
}

struct Dxc {
  IDxcCompiler3* compiler = nullptr;
  IDxcUtils* utils = nullptr;
  // dxcompiler.dll (and the dxil.dll it signs with) is loaded only here, when a
  // shader is translated: the exe must still start without it (Xenos mode).
  Dxc() {
    static const auto create = [] {
#if defined(_WIN32)
      HMODULE dll = LoadLibraryW(L"dxcompiler.dll");
      return dll ? reinterpret_cast<DxcCreateInstanceProc>(GetProcAddress(dll, "DxcCreateInstance")) : nullptr;
#else
      // libdxcompiler beside the game (SPIR-V needs no dxil library).
#if defined(__APPLE__)
#define OUTRUN_DXC_LIBRARY "libdxcompiler.dylib"
#else
#define OUTRUN_DXC_LIBRARY "libdxcompiler.so"
#endif
      const auto so = outrun::compat::HostPath((exe_folder() + L"/" OUTRUN_DXC_LIBRARY).c_str());
      void* dll = dlopen(so.c_str(), RTLD_NOW | RTLD_LOCAL);
      if (!dll) dll = dlopen(OUTRUN_DXC_LIBRARY, RTLD_NOW | RTLD_LOCAL);
      return dll ? reinterpret_cast<DxcCreateInstanceProc>(dlsym(dll, "DxcCreateInstance")) : nullptr;
#endif
    }();
    if (!create) return;
    create(CLSID_DxcCompiler, IID_PPV_ARGS(&compiler));
    create(CLSID_DxcUtils, IID_PPV_ARGS(&utils));
  }
  ~Dxc() {
    if (compiler) compiler->Release();
    if (utils) utils->Release();
  }
  bool compile(const std::string& source, bool vertex, bool spirv, std::vector<uint8_t>& dxil, std::string& errors) {
    return compile(source, vertex ? L"vs_6_0" : L"ps_6_0", dxil, errors, spirv, vertex);
  }
  // SPIR-V as XenosRecomp builds it (DX buffer layout; vertex shaders flip Y
  // into Vulkan's clip space).
  bool compile(const std::string& source, const wchar_t* profile, std::vector<uint8_t>& dxil, std::string& errors,
               bool spirv = false, bool vertex = false) {
    if (!compiler) {
      errors = "dxcompiler.dll could not be loaded";
      return false;
    }
    DxcBuffer buffer{source.data(), source.size(), DXC_CP_UTF8};
    std::vector<const wchar_t*> args = {L"-T", profile, L"-HV", L"2021", L"-all-resources-bound",
                                        L"-Wno-ignored-attributes", L"-Qstrip_debug"};
    if (spirv) {
      args.insert(args.end(), {L"-spirv", L"-fvk-use-dx-layout", L"-fspv-target-env=vulkan1.2"});
      if (vertex) args.push_back(L"-fvk-invert-y");
    } else {
      args.push_back(L"-Qstrip_reflect");
    }
    IDxcResult* result = nullptr;
    if (FAILED(compiler->Compile(&buffer, args.data(), UINT32(args.size()), nullptr, IID_PPV_ARGS(&result))) || !result) {
      errors = "DXC Compile failed";
      return false;
    }
    HRESULT status = E_FAIL;
    result->GetStatus(&status);
    IDxcBlobUtf8* messages = nullptr;
    if (SUCCEEDED(result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&messages), nullptr)) && messages) {
      if (messages->GetStringLength()) errors.assign(messages->GetStringPointer(), messages->GetStringLength());
      messages->Release();
    }
    IDxcBlob* object = nullptr;
    if (SUCCEEDED(status) && SUCCEEDED(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&object), nullptr)) && object) {
      const auto* p = static_cast<const uint8_t*>(object->GetBufferPointer());
      dxil.assign(p, p + object->GetBufferSize());
      object->Release();
    }
    result->Release();
    return SUCCEEDED(status) && !dxil.empty();
  }
};

struct Job {
  uint64_t hash = 0;
  bool spirv = false;  // the output the renderer asked for (jobs are keyed by hash and this)
  std::vector<uint8_t> container;
  bool done = false, ok = false;
};

// Batches of translations for the summary line (FlushTranslationSummary).
struct Summary {
  std::mutex mutex;
  int count = 0, vertex = 0;
  double ms = 0, first = 0, last = 0;
} g_summary;
double seconds_now() {
  LARGE_INTEGER t, f;
  QueryPerformanceCounter(&t);
  QueryPerformanceFrequency(&f);
  return double(t.QuadPart) / double(f.QuadPart);
}
void note_translated(bool vertex, double ms) {
  std::lock_guard lock(g_summary.mutex);
  const double now = seconds_now();
  if (!g_summary.count) g_summary.first = now;
  ++g_summary.count;
  g_summary.vertex += vertex;
  g_summary.ms += ms;
  g_summary.last = now;
}

struct Pool {
  std::mutex mutex;
  std::condition_variable work, finished;
  std::deque<std::shared_ptr<Job>> queue;
  std::unordered_map<uint64_t, std::shared_ptr<Job>> jobs;  // queued, running or done
  bool started = false;
  uint64_t done_count = 0;  // translations finished (and the start's cache read): TranslationsDone

  void start() {
    if (started) return;
    started = true;
    // Leave the game thread and one more core alone.
    const unsigned n = std::max(1u, std::min(6u, std::thread::hardware_concurrency() > 2
                                                     ? std::thread::hardware_concurrency() - 2
                                                     : 1u));
    for (unsigned i = 0; i < n; ++i) std::thread([this] { run(); }).detach();
  }

  void run() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    Dxc dxc;
    for (;;) {
      std::shared_ptr<Job> job;
      {
        std::unique_lock lock(mutex);
        work.wait(lock, [this] { return !queue.empty(); });
        job = std::move(queue.front());
        queue.pop_front();
      }
      const bool ok = translate(*job, dxc);
      {
        std::lock_guard lock(mutex);
        job->ok = ok;
        job->done = true;
        job->container.clear();
        job->container.shrink_to_fit();
        ++done_count;
      }
      finished.notify_all();
    }
  }

  static bool translate(const Job& job, Dxc& dxc) {
    const auto& c = job.container;
    if (c.size() < 36 || std::find(std::begin(kSkip), std::end(kSkip), job.hash) != std::end(kSkip)) return false;
    const bool vertex = (c[3] & 1) != 0;  // container flags 0x102A11xx: bit 0 = vertex shader
    const LARGE_INTEGER t0 = [] { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t; }();
    std::string hlsl;
    try {
      ShaderRecompiler recompiler;
      recompiler.recompile(c.data(), std::string_view(kShaderCommon, sizeof(kShaderCommon) - 1));
      hlsl = patch_hlsl(std::move(recompiler.out), job.spirv);
      // Vertex shaders' texture fetches as SampleLevel (shader_common.h's XR_SAMPLE).
      if (vertex) hlsl = "#define XR_VERTEX_SHADER 1\n" + hlsl;
    } catch (...) {
      REXKRNL_WARN("ORNATIVE shader {:016X}: translation failed ({})", job.hash, outrun::player_log::Where());
      return false;
    }
    if (REXCVAR_GET(gpu_native_keep_hlsl)) write_file(file_name(job.hash, vertex, L"hlsl"), hlsl.data(), hlsl.size());
    std::vector<uint8_t> dxil;
    std::string errors;
    if (!dxc.compile(hlsl, vertex, job.spirv, dxil, errors)) {
      REXKRNL_WARN("ORNATIVE shader {:016X}: compile failed ({}): {}", job.hash, outrun::player_log::Where(),
                   errors.substr(0, 400));
      return false;
    }
    const uint32_t cb_value = cb_bytes(hlsl, vertex);
    const std::string cb = std::to_string(cb_value);
    if (!write_file(file_name(job.hash, vertex, L"cbsize"), cb.data(), cb.size()) ||
        !write_file(file_name(job.hash, vertex, job.spirv ? L"final.spv" : L"final.dxil"), dxil.data(), dxil.size()))
      return false;
    mem_put(job.hash, vertex, job.spirv, dxil, cb_value);
    LARGE_INTEGER t1, f;
    QueryPerformanceCounter(&t1);
    QueryPerformanceFrequency(&f);
    const double ms = double(t1.QuadPart - t0.QuadPart) * 1000.0 / double(f.QuadPart);
    REXKRNL_DEBUG("ORNATIVE shader {:016X} ({}) translated in {:.0f} ms", job.hash, vertex ? "vs" : "ps", ms);
    note_translated(vertex, ms);
    return true;
  }
};

Pool& pool() {
  static Pool* p = new Pool;  // never destroyed: its threads run for the life of the process
  return *p;
}

}  // namespace

const std::wstring& CacheDir() {
  static const std::wstring dir = [] {
    // OutRun's portable layout: outrun.exe sits in resources\, beside cache\.
    const std::wstring cache = exe_folder() + L"\\cache";
    CreateDirectoryW(cache.c_str(), nullptr);
    std::wstring d = cache + L"\\native_shaders";
    CreateDirectoryW(d.c_str(), nullptr);
    // One folder per translation version: shaders from an older translator or
    // patch_hlsl are never picked up.
    d += L"\\v" + std::to_wstring(kTranslationVersion);
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
  }();
  return dir;
}

namespace {
// CacheDir() is built with '\' separators; the Linux file shims convert them, std::filesystem does not.
std::filesystem::path cache_folder() {
#if defined(_WIN32)
  return std::filesystem::path(CacheDir());
#else
  return outrun::compat::HostPath(CacheDir().c_str());
#endif
}

// Reads the cache folder's translations for this API into memory (see MemShader). Background
// thread, once; what the translator adds meanwhile is kept (it is the same or newer).
void preload(bool spirv) {
  const auto t0 = std::chrono::steady_clock::now();
  const std::wstring ext = spirv ? L".final.spv" : L".final.dxil";
  size_t count = 0, bytes = 0;
  std::error_code ec;
  for (std::filesystem::directory_iterator it(cache_folder(), ec), end; !ec && it != end;
       it.increment(ec)) {
    const std::wstring name = it->path().filename().wstring();
    // <16 hex digits>.vs<ext> or .ps<ext> (translations without the kind are left to the folder)
    const size_t tail = 3 + ext.size();
    if (name.size() != 16 + tail || name.compare(16 + 3, ext.size(), ext) != 0) continue;
    const std::wstring kind = name.substr(16, 3);
    if (kind != L".vs" && kind != L".ps") continue;
    wchar_t* stop = nullptr;
    const std::wstring digits = name.substr(0, 16);
    const uint64_t hash = std::wcstoull(digits.c_str(), &stop, 16);
    if (!stop || *stop) continue;
    std::vector<uint8_t> code;
    if (!read_whole(it->path(), code)) continue;
    int64_t cb = -1;
    std::vector<uint8_t> text;
    std::filesystem::path cb_path = it->path();
    cb_path.replace_filename(digits + kind + L".cbsize");
    if (read_whole(cb_path, text)) {
      text.push_back(0);
      unsigned v = 0;
      if (std::sscanf(reinterpret_cast<const char*>(text.data()), "%u", &v) == 1) cb = v;
    }
    bytes += code.size();
    ++count;
    mem_put(hash, kind == L".vs", spirv, std::move(code), cb, false);
  }
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  REXKRNL_INFO("ORNATIVE shader cache: {} translations ({:.1f} MB) read into memory in {:.0f} ms", count,
               double(bytes) / (1024.0 * 1024.0), ms);
}

std::atomic<uint32_t> g_game_waits{0};
}  // namespace

bool Cached(uint64_t hash, bool vertex, std::vector<uint8_t>& code, int64_t& cb) {
  std::shared_ptr<const MemShader> m;
  {
    std::lock_guard lock(g_mem_mutex);
    const auto& map = mem_map(vertex, g_spirv.load());
    const auto it = map.find(hash);
    if (it == map.end()) return false;
    m = it->second;
  }
  code = m->code;
  cb = m->cb;
  return true;
}

void Request(uint64_t hash, std::vector<uint8_t> container) {
  if (!REXCVAR_GET(gpu_native_translate) || container.size() < 36) return;
  const bool vertex = (container[3] & 1) != 0;
  {  // translated already (in memory: no file check on the game thread)
    std::lock_guard lock(g_mem_mutex);
    if (mem_map(vertex, g_spirv.load()).count(hash)) return;
  }
  Pool& p = pool();
  {
    std::lock_guard lock(p.mutex);
    const uint64_t key = hash ^ (g_spirv.load() ? 0x5350495256ull : 0);
    if (p.jobs.count(key)) return;
    if (GetFileAttributesW(file_name(hash, vertex, FinalExtension()).c_str()) != INVALID_FILE_ATTRIBUTES) return;
    auto job = std::make_shared<Job>();
    job->hash = hash;
    job->spirv = g_spirv.load();
    job->container = std::move(container);
    p.jobs[key] = job;
    p.queue.push_back(std::move(job));
    p.start();
  }
  p.work.notify_one();
}

bool CompileDxil(const std::string& source, const wchar_t* profile, std::vector<uint8_t>& dxil, std::string& errors) {
  Dxc dxc;
  return dxc.compile(source, profile, dxil, errors, g_spirv.load());
}

void SetSpirv(bool spirv) {
  g_spirv = spirv;
  if (!g_mem_preloading[spirv ? 1 : 0].exchange(true)) {
    std::thread([spirv] {
#if defined(_WIN32)
      SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
      try {
        preload(spirv);
      } catch (...) {  // (a path the library cannot convert, say): the folder is read as before
        REXKRNL_WARN("ORNATIVE shader cache: not read into memory");
      }
      {  // (the pipeline warm-up waits for this as for a translation)
        Pool& p = pool();
        std::lock_guard lock(p.mutex);
        ++p.done_count;
      }
      pool().finished.notify_all();
    }).detach();
  }
}
bool Spirv() { return g_spirv.load(); }
const wchar_t* FinalExtension() { return g_spirv.load() ? L"final.spv" : L"final.dxil"; }

bool Wait(uint64_t hash) {
  Pool& p = pool();
  std::unique_lock lock(p.mutex);
  const auto it = p.jobs.find(hash ^ (g_spirv.load() ? 0x5350495256ull : 0));
  if (it == p.jobs.end()) return false;
  const std::shared_ptr<Job> job = it->second;
  if (!job->done) g_game_waits.fetch_add(1, std::memory_order_relaxed);
  p.finished.wait(lock, [&] { return job->done; });
  return job->ok;
}

uint32_t GameThreadWaits() { return g_game_waits.load(std::memory_order_relaxed); }

uint64_t TranslationsDone() {
  Pool& p = pool();
  std::lock_guard lock(p.mutex);
  return p.done_count;
}

uint64_t WaitForTranslations(uint64_t seen, int timeout_ms) {
  Pool& p = pool();
  std::unique_lock lock(p.mutex);
  p.finished.wait_for(lock, std::chrono::milliseconds(timeout_ms), [&] { return p.done_count != seen; });
  return p.done_count;
}

void FlushTranslationSummary(bool force) {
  std::lock_guard lock(g_summary.mutex);
  if (!g_summary.count) return;
  const double now = seconds_now();
  if (!force && now - g_summary.last < 1.0 && now - g_summary.first < 10.0) return;
  REXKRNL_INFO("ORNATIVE shaders: {} translated ({} vs, {} ps) over {:.1f} s, {:.0f} ms each on average",
               g_summary.count, g_summary.vertex, g_summary.count - g_summary.vertex, g_summary.last - g_summary.first,
               g_summary.ms / g_summary.count);
  g_summary.count = g_summary.vertex = 0;
  g_summary.ms = g_summary.first = g_summary.last = 0;
}

}  // namespace outrun::native_shaders
