#pragma once
#include <filesystem>
#include <string>
namespace rex::filesystem {
class VirtualFileSystem;
}
namespace outrun::extra::voices {
// Heart Attack on the OutRun 2 courses: the voices of the special requests, made in the cache folder (extra_voices.cpp).
// `game`: the name of the game's device.
void Startup(rex::filesystem::VirtualFileSystem* files, const std::string& game, const std::filesystem::path& cache);
}  // namespace outrun::extra::voices
