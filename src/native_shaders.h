// OutRun native renderer (Plume), after GoldenEye XBLA's and Perfect Dark's, 2026-11-03
//
// Native renderer: the game's Xenos shaders translated on the player's PC.
// Each shader container is turned into HLSL by XenosRecomp, patched the way
// GoldenEye's native/translate_shaders.ps1 patches it and compiled to DXIL with DXC on a
// few worker threads. The results are cached as <hash>.vs|ps.final.dxil and
// .cbsize (constant-buffer bytes read), so each shader is translated once.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace outrun::native_shaders {

// <exe folder>\cache\native_shaders\v<N> (OutRun keeps outrun.exe in resources\,
// beside cache\); N = the translation version.
const std::wstring& CacheDir();

// Vulkan (SPIR-V, <hash>.vs|ps.final.spv) or Direct3D 12 (DXIL) output; set
// before the first Request (the renderer's API is chosen at start). Its first call for an API
// also starts a background thread that reads that API's translations into memory.
void SetSpirv(bool spirv);
bool Spirv();
// The compiled shader's file name in CacheDir ("final.spv" or "final.dxil").
const wchar_t* FinalExtension();

// Queues a translation of `container` (a shader container as the renderer
// rebuilds it from guest memory; `hash` = its cache name). Does nothing when
// translation is off, the shader is cached or it is already queued.
void Request(uint64_t hash, std::vector<uint8_t> container);

// A translation kept in memory (read from the cache folder at start, or translated since): its
// final code for the current API and its .cbsize value (-1: none). False: read the folder.
bool Cached(uint64_t hash, bool vertex, std::vector<uint8_t>& code, int64_t& cb);

// Waits for a queued or running translation of `hash`. Returns whether one
// finished with the cache files written (false: none queued, or it failed).
bool Wait(uint64_t hash);

// Translations finished so far (and the start's cache read): the pipeline warm-up waits for this to
// change (WaitForTranslations: until it is no longer `seen`, or `timeout_ms`) instead of polling.
uint64_t TranslationsDone();
uint64_t WaitForTranslations(uint64_t seen, int timeout_ms);

// Translations the renderer had to wait for on the game thread (not ready in time), for the logs.
uint32_t GameThreadWaits();

// Compiles HLSL to DXIL with DXC for `profile` (e.g. L"cs_6_0"): the
// renderer's own small passes. False (with `errors`) if DXC is missing.
bool CompileDxil(const std::string& source, const wchar_t* profile, std::vector<uint8_t>& dxil, std::string& errors);

// Player log: translations are summed into one line per batch (a second
// without one, or 10 s at most); each shader's own line is debug level.
// Called once a frame; `force` writes what is pending.
void FlushTranslationSummary(bool force = false);

}  // namespace outrun::native_shaders
