#include "radio_title_art.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace outrun::extra_music {
namespace {
constexpr int kRows = 7, kLetterGap = 1, kWordGap = 3;
struct Letter { char name; std::array<std::string_view, kRows> rows; };
constexpr Letter kLetters[] = {
    {'A', {".##.", "#..#", "#..#", "#..#", "####", "#..#", "#..#"}},
    {'B', {"###.", "#..#", "#..#", "###.", "#..#", "#..#", "###."}},
    {'C', {".##.", "#..#", "#...", "#...", "#...", "#..#", ".##."}},
    {'D', {"###.", "#..#", "#..#", "#..#", "#..#", "#..#", "###."}},
    {'E', {"####", "#...", "#...", "###.", "#...", "#...", "####"}},
    {'F', {"####", "#...", "#...", "###.", "#...", "#...", "#..."}},
    {'G', {".##.", "#..#", "#...", "#...", "#.##", "#..#", ".##."}},
    {'H', {"#..#", "#..#", "#..#", "#..#", "####", "#..#", "#..#"}},
    {'I', {"###", ".#.", ".#.", ".#.", ".#.", ".#.", "###"}},
    {'J', {"..##", "...#", "...#", "...#", "...#", "#..#", ".##."}},
    {'K', {"#..#", "#..#", "#.#.", "##..", "#.#.", "#..#", "#..#"}},
    {'L', {"#...", "#...", "#...", "#...", "#...", "#...", "####"}},
    {'M', {"#...#", "##.##", "#.#.#", "#...#", "#...#", "#...#", "#...#"}},
    {'N', {"#..#", "#..#", "#..#", "##.#", "#.##", "#..#", "#..#"}},
    {'O', {".##.", "#..#", "#..#", "#..#", "#..#", "#..#", ".##."}},
    {'P', {"###.", "#..#", "#..#", "#..#", "###.", "#...", "#..."}},
    {'Q', {".##.", "#..#", "#..#", "#..#", "#..#", "#.##", ".###"}},
    {'R', {"###.", "#..#", "#..#", "#..#", "###.", "#..#", "#..#"}},
    {'S', {".##.", "#..#", "#...", ".##.", "...#", "#..#", ".##."}},
    {'T', {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."}},
    {'U', {"#..#", "#..#", "#..#", "#..#", "#..#", "#..#", ".##."}},
    {'V', {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."}},
    {'W', {"#.#.#", "#.#.#", "#.#.#", "#.#.#", "#.#.#", "#.#.#", ".#.#."}},
    {'X', {"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"}},
    {'Y', {"#..#", "#..#", "#..#", "#..#", ".###", "...#", "###."}},
    {'Z', {"####", "...#", "..#.", "..#.", ".#..", "#...", "####"}},
    {'0', {".##.", "#..#", "#.##", "#.##", "##.#", "#..#", ".##."}},
    {'1', {".#.", "##.", ".#.", ".#.", ".#.", ".#.", "###"}},
    {'2', {".##.", "#..#", "...#", "..#.", ".#..", "#...", "####"}},
    {'3', {".##.", "#..#", "...#", ".##.", "...#", "#..#", ".##."}},
    {'4', {"#..#", "#..#", "#..#", "####", "...#", "...#", "...#"}},
    {'5', {"####", "#...", "###.", "...#", "...#", "#..#", ".##."}},
    {'6', {".##.", "#..#", "#...", "###.", "#..#", "#..#", ".##."}},
    {'7', {"####", "...#", "...#", "..#.", "..#.", ".#..", ".#.."}},
    {'8', {".##.", "#..#", "#..#", ".##.", "#..#", "#..#", ".##."}},
    {'9', {".##.", "#..#", "#..#", ".###", "...#", "#..#", ".##."}},
};
const Letter* Find(char c) {
  if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
  for (const auto& letter : kLetters)
    if (letter.name == c) return &letter;
  return nullptr;
}

// Measured on the game's pictures, in canvas pixels: the letters' place and dots, and how light and glow come out.
constexpr double kDot = 4, kTop = 7, kInset = 0.25;       // a stroke's light is a quarter pixel smaller than its dots
constexpr double kGlowReach = 3, kGlowSoft = 2.5, kGlowMost = 187.0 / 255;
constexpr double kMargin = 12;                            // around the letters, for the glow
constexpr double kLight[3] = {173, 206, 255};             // the strokes
constexpr double kGlowNear[3] = {19, 4, 239}, kGlowFar[3] = {22, 8, 205};
// The game's names sit a little left of their picture's middle.
constexpr double kMiddle = -3;

struct Box { double left, top, right, bottom; };
// How much of the texel (x, y), one of `scale` to a pixel, the box covers.
double Cover(const Box& box, int x, int y, double scale) {
  const double w = std::min(box.right * scale, x + 1.0) - std::max(box.left * scale, double(x));
  const double h = std::min(box.bottom * scale, y + 1.0) - std::max(box.top * scale, double(y));
  return w > 0 && h > 0 ? w * h : 0;
}
}  // namespace

TitleSize SizeOf(std::string_view name) {
  TitleSize size;
  bool letter_before = false;
  for (const char c : name) {
    const Letter* letter = Find(c);
    if (c == ' ') size.dots += kWordGap;
    else if (!letter) size.complete = false;
    else size.dots += int(letter->rows[0].size()) + (letter_before ? kLetterGap : 0);
    letter_before = letter != nullptr;
  }
  return size;
}

TitleArt DrawTitle(std::string_view name, int scale) {
  const int dots = SizeOf(name).dots;
  const double across = std::min(kDot, double(kArtWidest) / std::max(1, dots)), wide = across * dots;
  TitleArt art;
  art.columns = (int(std::ceil(std::max<double>(kArtWidth, wide + 2 * (kMargin - kMiddle)) * scale)) + 31) / 32 * 32;
  art.rows = kArtHeight * scale;
  art.width = art.columns / scale;  // (32 texels are whole pixels at scale 1, 2 and 4)
  const int columns = art.columns, rows = art.rows;

  // The dots, a grid.
  std::vector<std::array<bool, kRows>> grid(size_t(dots) + 1);
  int at = 0;
  bool letter_before = false;
  for (const char c : name) {
    const Letter* letter = Find(c);
    if (c == ' ') at += kWordGap;
    if (letter) {
      at += letter_before ? kLetterGap : 0;
      for (size_t i = 0; i < letter->rows[0].size(); ++i, ++at)
        for (int row = 0; row < kRows; ++row) grid[size_t(at)][size_t(row)] = letter->rows[size_t(row)][i] == '#';
    }
    letter_before = letter != nullptr;
  }
  const auto lit = [&](int column, int row) {
    return column >= 0 && column < dots && row >= 0 && row < kRows && grid[size_t(column)][size_t(row)];
  };

  const size_t texels = size_t(columns) * size_t(rows);
  std::vector<float> light(texels), solid(texels), glow(texels);
  const double left = (art.width - wide) / 2 + kMiddle;
  for (int column = 0; column < dots; ++column) {
    for (int row = 0; row < kRows; ++row) {
      if (!lit(column, row)) continue;
      const Box dot{left + column * across, kTop + row * kDot, left + (column + 1) * across, kTop + (row + 1) * kDot};
      const Box inner{dot.left + (lit(column - 1, row) ? 0 : kInset), dot.top + (lit(column, row - 1) ? 0 : kInset),
                      dot.right - (lit(column + 1, row) ? 0 : kInset), dot.bottom - (lit(column, row + 1) ? 0 : kInset)};
      const int first_x = std::max(0, int((dot.left - kGlowReach) * scale) - 1);
      const int last_x = std::min(columns - 1, int((dot.right + kGlowReach) * scale) + 1);
      const int first_y = std::max(0, int((dot.top - kGlowReach) * scale) - 1);
      const int last_y = std::min(rows - 1, int((dot.bottom + kGlowReach) * scale) + 1);
      for (int y = first_y; y <= last_y; ++y) {
        for (int x = first_x; x <= last_x; ++x) {
          const size_t i = size_t(y) * size_t(columns) + size_t(x);
          solid[i] += float(Cover(dot, x, y, scale));
          light[i] += float(Cover(inner, x, y, scale));
          const double cx = (x + 0.5) / scale, cy = (y + 0.5) / scale;
          const double dx = std::max({dot.left - cx, cx - dot.right, 0.0}), dy = std::max({dot.top - cy, cy - dot.bottom, 0.0});
          if (dx * dx + dy * dy <= kGlowReach * kGlowReach) glow[i] = 1;
        }
      }
    }
  }
  // The glow, softened in both directions.
  const double soft = kGlowSoft * scale;
  const int reach = int(3 * soft) + 1;
  std::vector<float> kernel(size_t(reach) * 2 + 1);
  double sum = 0;
  for (int i = -reach; i <= reach; ++i) sum += std::exp(-i * i / (2 * soft * soft));
  for (int i = -reach; i <= reach; ++i) kernel[size_t(i + reach)] = float(std::exp(-i * i / (2 * soft * soft)) / sum);
  std::vector<float> half(texels);
  for (int y = 0; y < rows; ++y)
    for (int x = 0; x < columns; ++x) {
      if (glow[size_t(y) * size_t(columns) + size_t(x)] == 0) continue;
      for (int i = std::max(-reach, -x); i <= std::min(reach, columns - 1 - x); ++i)
        half[size_t(y) * size_t(columns) + size_t(x + i)] += kernel[size_t(i + reach)];
    }
  std::fill(glow.begin(), glow.end(), 0.0f);
  for (int y = 0; y < rows; ++y)
    for (int i = std::max(-reach, -y); i <= std::min(reach, rows - 1 - y); ++i) {
      const float part = kernel[size_t(i + reach)];
      const float* from = &half[size_t(y + i) * size_t(columns)];
      float* to = &glow[size_t(y) * size_t(columns)];
      for (int x = 0; x < columns; ++x) to[x] += part * from[x];
    }

  art.pixels.resize(texels * 4);
  for (size_t i = 0; i < texels; ++i) {
    const double near = std::min(double(glow[i]), kGlowMost), dot = std::min(1.0, double(solid[i]));
    const double lit_part = std::min(1.0, double(light[i]));
    uint8_t* out = &art.pixels[i * 4];
    out[0] = uint8_t(std::lround(255 * (near + (1 - near) * dot)));
    for (int c = 0; c < 3; ++c) {
      const double behind = kGlowFar[c] + (kGlowNear[c] - kGlowFar[c]) * near / kGlowMost;
      out[c + 1] = uint8_t(std::lround(behind + (kLight[c] - behind) * lit_part));
    }
  }
  return art;
}
}  // namespace outrun::extra_music
