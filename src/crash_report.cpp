// Last-chance crash report (crash_report.h).
//
// Adapted from darkuni/outrun-arcade-recomp src/crash_handler.cpp, MIT licence:
//   Copyright (c) 2026 darkuni
//   Permission is hereby granted, free of charge, to any person obtaining a copy
//   of this software and associated documentation files (the "Software"), to deal
//   in the Software without restriction, including without limitation the rights
//   to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
//   copies of the Software, and to permit persons to whom the Software is
//   furnished to do so, subject to the following conditions:
//   The above copyright notice and this permission notice shall be included in all
//   copies or substantial portions of the Software.
//   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
//   IMPLIED. Full text: packaging/licenses/LICENSE-darkuni-outrun-arcade-recomp.txt.
//
// The handler uses plain Win32 calls and fixed buffers only: the heap, the
// logger or the C++ runtime may be what broke. Report and dump go to the
// player log folder (logs\ beside outrun.exe). Module names are file names
// only, so the text report carries no user folders.
#include "crash_report.h"
#if !defined(_WIN32)
// Linux: no crash report file yet (the SDK's own signal handling stays in
// charge); the player log still asks for the report's name.
namespace outrun::crash_report {
void Reassert() {}
const char* ReportName() { return ""; }
}  // namespace outrun::crash_report
#else
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <psapi.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>

#pragma comment(lib, "dbghelp.lib")

namespace {
wchar_t g_dir[MAX_PATH] = {};  // ...\logs\ (with the trailing backslash)
char g_report_name[64] = {};
HANDLE g_file = INVALID_HANDLE_VALUE;
LPTOP_LEVEL_EXCEPTION_FILTER g_first_previous = nullptr;  // before the static install
LPTOP_LEVEL_EXCEPTION_FILTER g_previous = nullptr;        // replaced by the last install
volatile LONG g_entered = 0;

void Out(const char* fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  int n = _vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, ap);
  va_end(ap);
  if (n < 0) n = static_cast<int>(strlen(buf));
  DWORD written = 0;
  if (g_file != INVALID_HANDLE_VALUE) WriteFile(g_file, buf, DWORD(n), &written, nullptr);
}

struct Module {
  uintptr_t base, end;
  char name[64];
};
Module g_modules[512];
int g_module_count = 0;

void CollectModules() {
  HMODULE handles[512];
  DWORD needed = 0;
  HANDLE process = GetCurrentProcess();
  if (!K32EnumProcessModules(process, handles, sizeof(handles), &needed)) return;
  int n = int(needed / sizeof(HMODULE));
  if (n > 512) n = 512;
  g_module_count = 0;
  for (int i = 0; i < n; ++i) {
    MODULEINFO info = {};
    if (!K32GetModuleInformation(process, handles[i], &info, sizeof(info))) continue;
    Module& m = g_modules[g_module_count++];
    m.base = reinterpret_cast<uintptr_t>(info.lpBaseOfDll);
    m.end = m.base + info.SizeOfImage;
    char path[MAX_PATH] = {};
    GetModuleFileNameA(handles[i], path, MAX_PATH);
    const char* slash = strrchr(path, '\\');
    strncpy_s(m.name, slash ? slash + 1 : path, _TRUNCATE);
  }
}

const Module* FindModule(uintptr_t a) {
  for (int i = 0; i < g_module_count; ++i)
    if (a >= g_modules[i].base && a < g_modules[i].end) return &g_modules[i];
  return nullptr;
}

void Where(const char* label, uintptr_t a) {
  if (const Module* m = FindModule(a))
    Out("%s %016llX  %s+0x%llX\r\n", label, (unsigned long long)a, m->name, (unsigned long long)(a - m->base));
  else
    Out("%s %016llX\r\n", label, (unsigned long long)a);
}

const char* CodeName(DWORD code) {
  switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: return "access violation";
    case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer divide by zero";
    case EXCEPTION_BREAKPOINT: return "breakpoint";
    case EXCEPTION_IN_PAGE_ERROR: return "in-page error";
    case 0xC0000409: return "stack buffer overrun / fail fast";
    case 0xE06D7363: return "C++ exception";
    default: return "exception";
  }
}

void WriteReport(EXCEPTION_POINTERS* ep) {
  if (!g_dir[0]) return;
  CreateDirectoryW(g_dir, nullptr);
  SYSTEMTIME t;
  GetLocalTime(&t);
  char stem[48];
  sprintf_s(stem, "crash-%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
  wchar_t path[MAX_PATH];
  // (a folder too long for the name: no report, rather than swprintf_s ending the process here;
  // the .dmp name below is as long)
  if (_snwprintf_s(path, _TRUNCATE, L"%s%hs.txt", g_dir, stem) < 0) return;
  g_file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (g_file == INVALID_HANDLE_VALUE) return;
  sprintf_s(g_report_name, "%s.txt", stem);

  CollectModules();
  const EXCEPTION_RECORD* er = ep ? ep->ExceptionRecord : nullptr;
  const CONTEXT* c = ep ? ep->ContextRecord : nullptr;
  Out("OutRun Online Arcade crash report\r\n");
  Out("%04d-%02d-%02d %02d:%02d:%02d, process %lu, thread %lu\r\n\r\n", t.wYear, t.wMonth, t.wDay, t.wHour,
      t.wMinute, t.wSecond, GetCurrentProcessId(), GetCurrentThreadId());
  if (er) {
    Out("Unhandled exception 0x%08lX (%s)\r\n", er->ExceptionCode, CodeName(er->ExceptionCode));
    Where("  at  ", reinterpret_cast<uintptr_t>(er->ExceptionAddress));
    if ((er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || er->ExceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
        er->NumberParameters >= 2) {
      const ULONG_PTR kind = er->ExceptionInformation[0];
      Out("  %s of %016llX\r\n", kind == 0 ? "read" : kind == 1 ? "write" : kind == 8 ? "execute" : "access",
          (unsigned long long)er->ExceptionInformation[1]);
    }
  }
  if (c) {
    Out("\r\nRAX %016llX RBX %016llX RCX %016llX RDX %016llX\r\n", c->Rax, c->Rbx, c->Rcx, c->Rdx);
    Out("RSI %016llX RDI %016llX RBP %016llX RSP %016llX\r\n", c->Rsi, c->Rdi, c->Rbp, c->Rsp);
    Out("R8  %016llX R9  %016llX R10 %016llX R11 %016llX\r\n", c->R8, c->R9, c->R10, c->R11);
    Out("R12 %016llX R13 %016llX R14 %016llX R15 %016llX\r\n", c->R12, c->R13, c->R14, c->R15);
    Where("RIP", c->Rip);
    // Values on the stack that point into a loaded module: return addresses,
    // plus some stale values. outrun.exe offsets map to functions via outrun.map.
    Out("\r\nStack values pointing into modules (RSP upward):\r\n");
    uintptr_t limit = c->Rsp + 64 * 1024;
    MEMORY_BASIC_INFORMATION mbi = {};
    if (VirtualQuery(reinterpret_cast<const void*>(c->Rsp), &mbi, sizeof(mbi))) {
      const uintptr_t region_end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
      if (region_end < limit) limit = region_end;
      if (mbi.State != MEM_COMMIT) limit = c->Rsp;
    }
    int shown = 0;
    for (auto p = reinterpret_cast<const uintptr_t*>(c->Rsp);
         reinterpret_cast<uintptr_t>(p + 1) <= limit && shown < 160; ++p) {
      if (FindModule(*p)) {
        char label[32];
        sprintf_s(label, "  [rsp+%05llX]", (unsigned long long)(reinterpret_cast<uintptr_t>(p) - c->Rsp));
        Where(label, *p);
        ++shown;
      }
    }
  }
  Out("\r\nModules:\r\n");
  for (int i = 0; i < g_module_count; ++i)
    Out("  %016llX-%016llX %s\r\n", (unsigned long long)g_modules[i].base, (unsigned long long)g_modules[i].end,
        g_modules[i].name);

  swprintf_s(path, L"%s%hs.dmp", g_dir, stem);
  HANDLE dump = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (dump != INVALID_HANDLE_VALUE) {
    MINIDUMP_EXCEPTION_INFORMATION info = {GetCurrentThreadId(), ep, FALSE};
    const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dump, MiniDumpNormal,
                                      ep ? &info : nullptr, nullptr, nullptr);
    CloseHandle(dump);
    Out("\r\nMinidump %s.dmp: %s\r\n", stem, ok ? "written" : "FAILED");
  }
  FlushFileBuffers(g_file);
  CloseHandle(g_file);
  g_file = INVALID_HANDLE_VALUE;
}

LONG WINAPI ReportFilter(EXCEPTION_POINTERS* ep) {
  if (InterlockedExchange(&g_entered, 1)) {
    // Reached again through a filter we chained to (or another thread crashed
    // meanwhile): hand on to what was installed before the static install.
    return g_first_previous ? g_first_previous(ep) : EXCEPTION_CONTINUE_SEARCH;
  }
  WriteReport(ep);
  if (g_previous && g_previous != ReportFilter) return g_previous(ep);
  return g_first_previous ? g_first_previous(ep) : EXCEPTION_CONTINUE_SEARCH;
}

struct Installer {
  Installer() {
    wchar_t exe[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (n && n < MAX_PATH - 8) {
      if (wchar_t* slash = wcsrchr(exe, L'\\')) {
        slash[1] = 0;
        swprintf_s(g_dir, L"%slogs\\", exe);
      }
    }
    g_first_previous = SetUnhandledExceptionFilter(ReportFilter);
  }
};
// Before ordinary static initializers (the runtime's and SDL's included).
#pragma warning(disable : 4073)
#pragma init_seg(lib)
Installer g_installer;
}  // namespace

namespace outrun::crash_report {
void Reassert() {
  const LPTOP_LEVEL_EXCEPTION_FILTER current = SetUnhandledExceptionFilter(ReportFilter);
  if (current != ReportFilter) g_previous = current;
}
const char* ReportName() { return g_report_name; }
}  // namespace outrun::crash_report
#endif  // _WIN32
