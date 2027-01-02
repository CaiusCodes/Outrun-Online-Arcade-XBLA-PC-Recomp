#pragma once
// outrun patch (j, 2027-01-01): Help & Options > Textures > Dump all textures. Saves every texture in the game's files
// into textures\dumps at once, in the chosen Dump format, under the same names a while-playing dump gives them
// (texture_packs.h: the key of level 0 as Plume prepares it). It reads the files the game loads its textures from:
//   - resources\assets: the *_smt.sz models and Sprite\*xst.sz sprite sheets (zlib), and the PL_XB\Projects .dat
//     PTEX pages with their data in the .gpz (docs/TEXTURE-FORMATS.md);
//   - resources\extra: the extra courses the player added (OutRun 2, Scud Race, Daytona; the same model files).
// It untiles and decodes each level 0 as native_gpu.cpp's prepare_bc / prepare_rgba do (the same steps as
// tools/texture_keys.py, which checks the keys offline). Cube maps are skipped, as Plume never keys them. Textures the
// port draws itself (radio names, the Sharp/HD HUD, key caps) are not in these files, so they are never dumped.
//
// One worker thread at the lowest priority. Start again while it runs cancels it. Files go through <name>.part and are
// renamed when whole; the free space is checked before starting (an estimate) and before each file.
#include "texture_packs.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace outrun::texture_dump_all {

enum class State { Idle, Counting, Dumping, Done, Cancelled, NoSpace, DiskFull, NoFiles };

struct Progress {
  State state = State::Idle;
  uint32_t checked = 0, total = 0;  // texture records read / in all the files (duplicates included)
  uint32_t written = 0;             // new files in textures\dumps
  uint32_t existing = 0;            // already there (skipped)
  uint64_t need_mb = 0;             // the estimate (NoSpace)
  double since = 0;                 // seconds since the state began (for the panel's closing message)
};

// resources: the folder with assets, extra and textures. Starts a dump, or cancels the one running (true: started).
bool Toggle(const std::filesystem::path& resources, bool dds);
void Cancel();
bool Running();
Progress Get();
// Called by the worker when the progress changes (at most 4 times a second), on its thread. Nothing uses it now:
// rewriting the menu row's text live cost frames (pc_menu.cpp StartDumpAll).
void SetOnChange(std::function<void()> f);
// Cancels and waits for the worker (at exit).
void Shutdown();

// The texture records of one file, for the worker and the tests: each gives the keyed Source (or nothing: a cube map,
// an unknown format, a size Plume never keys).
struct Found {
  uint64_t key = 0;
  texture_packs::Source source;
  std::vector<uint8_t> data;  // what source.data points at
};
enum class Kind { Model, Sprites, Pages };
// Every file to read, with its kind, under resources\assets and resources\extra (sorted).
std::vector<std::pair<std::filesystem::path, Kind>> ListFiles(const std::filesystem::path& resources);
// Calls `each` for every keyed texture of the file; returns the number of texture records in it (keyed or not), or
// -1 if the file could not be read.
int ReadFile(const std::filesystem::path& path, Kind kind, const std::function<void(Found&)>& each,
             uint64_t* raw_bytes = nullptr);

}  // namespace outrun::texture_dump_all
