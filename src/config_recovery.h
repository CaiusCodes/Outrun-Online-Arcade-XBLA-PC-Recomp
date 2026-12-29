#pragma once
// outrun.toml that the SDK's TOML reader refused as a whole. The SDK reads it before the log exists and, for one
// repeated key or broken line, keeps none of it: the game started on built-in defaults (no keyboard mode, no PC
// settings menu, no LAN addresses) and the log still said "Loaded config: outrun.toml" (found 27 Dec 2026).
// Check (ReXApp::OnPostInitLogging, once the log is up) reads the file again; if it can't be read as a whole, it
// logs why and loads the lines that can be read, the last of a repeated key counting.
#include <filesystem>

namespace outrun::config_recovery {
void Check(const std::filesystem::path& path);
}
