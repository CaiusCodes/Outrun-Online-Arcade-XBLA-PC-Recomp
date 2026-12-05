// Crash report (src/crash_report.cpp): a child copy of this test crashes with
// an access violation; the parent checks logs\crash-*.txt and .dmp beside it.
#include "crash_report.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

static LONG WINAPI Chained(EXCEPTION_POINTERS*) {
  // Filter replaced by "the runtime": the report must still be written first.
  OutputDebugStringA("chained filter reached\n");
  return EXCEPTION_EXECUTE_HANDLER;  // end the child quietly
}

int main(int argc, char** argv) {
  wchar_t exe[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  const fs::path logs = fs::path(exe).parent_path() / "logs";
  if (argc > 1 && std::string(argv[1]) == "--crash") {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter(Chained);  // as the runtime/player log would
    outrun::crash_report::Reassert();      // report filter back on top
    volatile int* p = reinterpret_cast<int*>(0x10);
    *p = 1;
    return 0;
  }
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(logs, ec))
    if (e.path().filename().string().rfind("crash-", 0) == 0) fs::remove(e.path(), ec);
  std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --crash";
  STARTUPINFOW si{sizeof(si)};
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return 1;
  if (WaitForSingleObject(pi.hProcess, 20000) != WAIT_OBJECT_0) {
    TerminateProcess(pi.hProcess, 9);
    return 2;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  fs::path txt, dmp;
  for (const auto& e : fs::directory_iterator(logs, ec)) {
    const auto name = e.path().filename().string();
    if (name.rfind("crash-", 0) != 0) continue;
    if (e.path().extension() == ".txt") txt = e.path();
    if (e.path().extension() == ".dmp") dmp = e.path();
  }
  if (txt.empty() || dmp.empty() || fs::file_size(dmp) == 0) return 3;
  std::stringstream ss;
  ss << std::ifstream(txt).rdbuf();
  const std::string report = ss.str();
  const std::string user = fs::path(exe).parent_path().string();
  if (report.find("Unhandled exception 0xC0000005 (access violation)") == std::string::npos) return 4;
  if (report.find("write of 0000000000000010") == std::string::npos) return 5;
  if (report.find("crash_report_test.exe+0x") == std::string::npos) return 6;  // module+offset
  if (report.find("RIP") == std::string::npos || report.find("Modules:") == std::string::npos) return 7;
  if (report.find("Minidump " + dmp.stem().string() + ".dmp: written") == std::string::npos) return 8;
  if (report.find(user) != std::string::npos) return 9;  // no folders in the text report
  std::cout << "PASS: report and MiniDumpNormal dump written before the chained filter, module+offset, no folders ("
            << txt.filename().string() << ")\n";
  return 0;
}
