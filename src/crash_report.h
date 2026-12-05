#pragma once
// Last-chance crash report: logs\crash-<date>-<time>.txt (exception, faulting
// module+offset, registers, stack values that point into loaded modules, module
// list; module file names only) and a MiniDumpNormal crash-<date>-<time>.dmp
// beside it. Installed by a static initializer before the runtime and SDL
// start; decode outrun.exe offsets with the build's outrun.map.
namespace outrun::crash_report {
// Puts the report filter back on top if something replaced it since (call
// after the runtime, SDL and the player log have set theirs); the filter it
// replaces is called after the report is written.
void Reassert();
// File name (no folder) of the report written in this process, "" if none.
const char* ReportName();
}  // namespace outrun::crash_report
