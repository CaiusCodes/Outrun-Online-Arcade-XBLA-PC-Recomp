#pragma once
// Extra music: a song's name as the radio's blue display shows it in the music select. The game has ready pictures for its
// seven songs and RANDOM only; this draws the same kind for any other name, with a dot letter font of our own.
#include <cstdint>
#include <string_view>
#include <vector>

namespace outrun::extra_music {
// The game's pictures, in pixels of the menus' 1280x720 canvas.
inline constexpr int kArtWidth = 404, kArtHeight = 43;
// The widest name in the display, letters only. A wider one gets narrower dots.
inline constexpr int kArtWidest = 488;

struct TitleArt {
  int width = 0;                // on the canvas; the height is kArtHeight
  int columns = 0, rows = 0;    // texels
  std::vector<uint8_t> pixels;  // A, R, G, B
};
// `name` in capitals, in the middle; letters the font doesn't have are left out. `scale` texels for each pixel, `columns` a
// multiple of 32.
TitleArt DrawTitle(std::string_view name, int scale);
// The name's width in dots (four pixels each), and whether the font has all its letters.
struct TitleSize { int dots = 0; bool complete = true; };
TitleSize SizeOf(std::string_view name);
}  // namespace outrun::extra_music
