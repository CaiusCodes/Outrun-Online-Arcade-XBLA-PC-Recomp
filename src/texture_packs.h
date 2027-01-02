#pragma once
// outrun patch (j, 2026-12-17): texture dumps, texture packs and AI upscaled textures (Help & Options > Textures),
// brought over from the Breakdown port (sdk/runtime/gpu/texturedumper.cpp there) for Plume (native_gpu.cpp).
//
// A game texture is named by its key: a hash of its level 0 as Plume uploads it (untiled and byte swapped) with its
// Xenos format, size and form. textures\dumps\ gets each texture once as a PNG or DDS file named by its key;
// an image in textures\replacement\ (or the chosen pack's folder in it) with that key in its name is drawn in its
// place at any size; with AI textures on, the game's own textures (a list compiled in, ai_textures.inc) are upscaled
// on this PC the first time each is drawn and kept in textures\ai\<2x|4x>\ for the next time.
//
// Plume asks on texture preparation (game thread or texture worker): Key, then Dump, then Take. Everything but
// Update is safe on any thread.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace outrun::texture_packs {

// Plume's upload formats an image can be in
enum class Fmt : uint8_t { RGBA8, BC1, BC2, BC3, BC7 };

// rows tightly packed (block rows for the BC formats)
struct Level {
  std::vector<uint8_t> px;
  uint32_t pitch = 0;
};

// level 0 first
struct Image {
  Fmt format = Fmt::RGBA8;
  uint32_t width = 0, height = 0;
  std::vector<Level> levels;
  // sampling needs the whole chain (a pack or AI image): the sampler may use mips the console's texture lacked
  bool full_chain = false;
};

// A game texture's level 0 as Plume made it ready: DXT blocks untiled and swapped to little endian (Fmt BC1-3), or
// texels decoded to RGBA8 with the fetch swizzle applied (Fmt RGBA8). pitch: bytes between rows of the data.
struct Source {
  uint32_t xenos_format = 0;  // fetch constant dword 1 bits 0-5 (18 DXT1, 19 DXT2/3, 20 DXT4/5, 6 8888...)
  uint32_t width = 0, height = 0;
  Fmt format = Fmt::RGBA8;
  const uint8_t* data = nullptr;
  uint32_t pitch = 0;
};

struct Settings {
  uint32_t ai = 0;            // 0 off, 2 or 4 times each way
  bool dump = false;          // Dump textures
  uint32_t dump_format = 0;   // 0 PNG, 1 DDS
  bool packs = false;         // texture packs on
  std::string pack;           // one pack's folder in textures\replacement (UTF-8), empty: all of it
  bool ai_all = false;        // test: upscale every texture of 32 x 32 or more, not just the list's
  bool operator==(const Settings&) const = default;
};

enum class Lookup { None, Loading, Ready };

// textures\ beside the game (once, before Update)
void Init(const std::filesystem::path& root);
const std::filesystem::path& Root();

// The render thread, once a frame: latches the settings and lists the pack again once its files changed. true: images
// handed out before are stale (the texture's key and image are looked up again: Generation changed).
bool Update(const Settings& s);
uint32_t Generation();
// anything to do: dumping, a pack with images, or AI textures
bool Active();

// The texture's key (always the same for the same texture, on every PC); never 0.
uint64_t SourceKey(const Source& s);
// The name to draw the texture by: its key, or for a texture AI upscales its AI key. 0 while nothing is Active.
uint64_t Key(const Source& s);
// once per key while dumping: PNG of level 0, or DDS of level 0 in the form Plume uploads
void Dump(uint64_t key, const Source& s);
// Ready moves the image into out; the first ask starts loading (or upscaling) it off the calling thread.
// None: no image for this key (no pack image, or its file did not load, or the upscaler failed)
Lookup Take(uint64_t key, Image& out);

// the folders in textures\replacement (UTF-8 names), sorted, for the pack choice
std::vector<std::string> Packs();
// opens a folder in the system's file browser (made first)
void OpenFolder(const std::filesystem::path& dir);

// Dump all textures (texture_dump_all.h): the file name a dump of the texture gets (as Dump names it), a zlib stream
// inflated (false if it is damaged), and one texture written as Dump writes it, into <name>.part first and then renamed,
// so that a crash or a full disk never leaves a half file under the real name.
std::string DumpFileName(uint64_t key, const Source& s, bool dds);
bool Inflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out);
bool WriteDumpFile(const std::filesystem::path& path, const Source& s, bool dds);

// counts for the log and tests
struct Stats {
  uint32_t ai_made = 0, ai_loaded = 0, ai_failed = 0, pack_loaded = 0, dumped = 0;
};
Stats GetStats();

// Helpers shared with the tests and the offline scanner's checks
bool ReadImage(const std::filesystem::path& path, Image& img);  // DDS or PNG
bool WriteDds(const std::filesystem::path& path, const Image& img);
bool WritePng(const std::filesystem::path& path, const Image& img);  // level 0, RGBA8 or BC1-3 decoded
std::vector<uint8_t> DecodeRgba(Fmt f, const uint8_t* data, uint32_t pitch, uint32_t w, uint32_t h);
// AI textures' steps, for the offline review
void AddGrain(std::vector<uint8_t>& px, uint32_t w, uint32_t h, const uint8_t* src, uint32_t sw, uint32_t sh);
bool MakeAiImage(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h, uint32_t scale, Image& out);

}  // namespace outrun::texture_packs
