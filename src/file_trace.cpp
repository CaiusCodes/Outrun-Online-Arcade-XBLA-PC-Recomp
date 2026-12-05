// Test: outrun_file_trace logs the kernel file calls (read, write, query,
// set information, close) with their arguments and results, the first 400.
// For comparing the Windows and Linux builds' save handling. Off by default.
#include "generated/default/outrun_init.h"
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include <atomic>
#include <stdexcept>

#include "win32_compat.h"

REXCVAR_DEFINE_BOOL(outrun_file_trace, false, "OutRun/Diagnostics",
                    "Test: log the game's file reads, writes, queries and closes (the first 400)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace outrun::file_trace {
// Armed by the first save file opened (player_log.cpp), so game data reads at
// boot do not use up the lines.
std::atomic<bool> armed{false};
void Arm() { armed = true; }
}  // namespace outrun::file_trace
namespace {
std::atomic<uint32_t> g_lines{0};
bool Tracing() {
  return REXCVAR_GET(outrun_file_trace) && outrun::file_trace::armed.load() && g_lines.fetch_add(1) < 400;
}

PPCFunc* Original(const char* name) {
  auto* f = reinterpret_cast<PPCFunc*>(GetProcAddress(GetModuleHandleW(L"rexruntime.dll"), name));
  if (!f) throw std::runtime_error(std::string("file trace: no original ") + name);
  return f;
}
}  // namespace

#define OUTRUN_TRACE_CALL(name, fmtstr, ...)                                   \
  REX_HOOK_RAW(__imp__##name) {                                                \
    static PPCFunc* original = Original("__imp__" #name);                      \
    if (!REXCVAR_GET(outrun_file_trace)) { original(ctx, base); return; }      \
    const uint32_t a3 = ctx.r3.u32, a4 = ctx.r4.u32, a5 = ctx.r5.u32, a6 = ctx.r6.u32, a7 = ctx.r7.u32, \
                   a8 = ctx.r8.u32, a9 = ctx.r9.u32, a10 = ctx.r10.u32;        \
    (void)a3; (void)a4; (void)a5; (void)a6; (void)a7; (void)a8; (void)a9; (void)a10; \
    original(ctx, base);                                                       \
    if (Tracing()) REXLOG_INFO("File trace: " #name " " fmtstr " -> {:08X}", __VA_ARGS__, ctx.r3.u32); \
  }

// NtReadFile / NtWriteFile(handle, event, apc, apc_ctx, io_status, buffer, length, byte_offset*)
OUTRUN_TRACE_CALL(NtReadFile, "h={:08X} ev={:08X} apc={:08X} buf={:08X} len={} off={} iosb=({:08X},{})", a3, a4, a5,
                  a8, a9, a10 ? int64_t(REX_LOAD_U64(a10)) : -1, a7 ? REX_LOAD_U32(a7) : 0u,
                  a7 ? REX_LOAD_U32(a7 + 4) : 0u)
OUTRUN_TRACE_CALL(NtWriteFile, "h={:08X} ev={:08X} apc={:08X} buf={:08X} len={} off={} iosb=({:08X},{})", a3, a4, a5,
                  a8, a9, a10 ? int64_t(REX_LOAD_U64(a10)) : -1, a7 ? REX_LOAD_U32(a7) : 0u,
                  a7 ? REX_LOAD_U32(a7 + 4) : 0u)
// NtQueryInformationFile / NtSetInformationFile(handle, io_status, info, length, class)
OUTRUN_TRACE_CALL(NtQueryInformationFile, "h={:08X} class={} len={} info[0..15]={:08X} {:08X} {:08X} {:08X}", a3, a7,
                  a6, a5 ? REX_LOAD_U32(a5) : 0u, a5 ? REX_LOAD_U32(a5 + 4) : 0u, a5 ? REX_LOAD_U32(a5 + 8) : 0u,
                  a5 ? REX_LOAD_U32(a5 + 12) : 0u)
OUTRUN_TRACE_CALL(NtSetInformationFile, "h={:08X} class={} len={} info[0..7]={:08X} {:08X}", a3, a7, a6,
                  a5 ? REX_LOAD_U32(a5) : 0u, a5 ? REX_LOAD_U32(a5 + 4) : 0u)
OUTRUN_TRACE_CALL(NtQueryFullAttributesFile, "attrs={:08X} out={:08X}", a3, a4)
OUTRUN_TRACE_CALL(NtFlushBuffersFile, "h={:08X}", a3)
