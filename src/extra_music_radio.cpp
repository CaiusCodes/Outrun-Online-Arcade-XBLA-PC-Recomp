// Extra music: the names of the added songs on the radio's blue display in the music select (radio_title_art.h draws them).
//
// The display is a widget that shows a picture: 52 bytes that name a place on a texture (pc_menu.cpp, sub_820F6BD8), which
// the menu script sets for the chosen row (native 31, sub_82270EA8). For one of our ids it gets a picture of our own here, on
// a texture of our own. Place, timing and fades stay the widget's. Its size is the widget's too, whatever the picture, and a
// long name is wider: sub_82251110, which makes the corners, gets it for that one call.
#include "generated/default/outrun_init.h"
#include "extra_music.h"
#include "extra_music_menu.h"
#include "radio_title_art.h"
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <bit>
#include <cstring>

namespace outrun::extra_music {
namespace {
constexpr int kTextures = kTracks - kFirstTrack;
constexpr uint32_t kPictureSize = 52, kTextureSize = 52, kFetch = 28;  // bytes; a texture's fetch constant
constexpr int kScale = 2;  // texels a pixel of the 1280x720 canvas: sharp in a large window too
struct Shown {
  uint32_t picture = 0;      // guest address
  float wider = 1;           // than the game's pictures
  bool tried = false;
};
std::array<Shown, kTextures> g_titles;  // (the game's thread)
std::array<std::atomic<uint32_t>, kTextures> g_physical;  // where each texture's pixels are (the renderer's threads read it)

// The texture of the game's picture `like`, with our pixels: the same header apart from format, size and place.
uint32_t MakePicture(uint8_t* base, size_t which, uint32_t like) {
  auto* memory = rex::system::kernel_state()->memory();
  const auto art = DrawTitle(kTitles[which].name, kScale);
  const uint32_t pixels = memory->SystemHeapAlloc(uint32_t(art.pixels.size()), 4096, rex::memory::kSystemHeapPhysical);
  const uint32_t picture = memory->SystemHeapAlloc(kPictureSize + kTextureSize + 16);
  const uint32_t of_game = REX_LOAD_U32(like + 48);
  if (!pixels || !picture || !of_game) return 0;
  const uint32_t physical = memory->GetPhysicalAddress(pixels);
  if (!physical || physical == UINT32_MAX || (physical & 4095)) return 0;
  std::memcpy(memory->TranslatePhysical(physical), art.pixels.data(), art.pixels.size());
  g_physical[which].store(physical);

  const uint32_t texture = (picture + kPictureSize + 15) & ~15u, fetch = texture + kFetch;
  std::memcpy(base + texture, base + of_game, kTextureSize);
  const auto change = [&](int word, uint32_t mask, uint32_t value) {
    const uint32_t at = fetch + uint32_t(word) * 4;
    REX_STORE_U32(at, (REX_LOAD_U32(at) & ~mask) | value);
  };
  change(0, 0xFFC00000u, uint32_t(art.columns / 32) << 22);         // the pitch; not tiled
  change(1, 0xFFFFF0FFu, physical | 2 << 6 | 6);                    // 8888 in 32-bit words
  change(1, 1u << 10, 0);                                           // (not stacked)
  REX_STORE_U32(fetch + 8, uint32_t(art.columns - 1) | uint32_t(art.rows - 1) << 13);
  change(3, 0xFFFu << 1, (2u | 1u << 3 | 0u << 6 | 3u << 9) << 1);  // A, R, G, B
  change(4, 0xFFu << 2, 0);                                         // one level
  change(5, 0xFFFFFE00u, 1u << 9);                                  // 2D, no mips

  const auto number = [&](uint32_t at, float value) { REX_STORE_U32(picture + at, std::bit_cast<uint32_t>(value)); };
  REX_STORE_U32(picture, kTitlePicture + uint32_t(which));
  constexpr float kCorners[] = {0, 0, 1, 0, 1, 1, 0, 1};
  for (uint32_t i = 0; i < 8; ++i) number(4 + i * 4, kCorners[i]);
  REX_STORE_U32(picture + 36, uint32_t(art.columns));
  REX_STORE_U32(picture + 40, uint32_t(art.rows));
  REX_STORE_U32(picture + 44, 0);
  REX_STORE_U32(picture + 48, texture);
  g_titles[which].wider = float(art.width) / kArtWidth;
  REXLOG_INFO("Extra music: the radio's picture of {} ({}x{})", kTitles[which].name, art.columns, art.rows);
  return picture;
}
}  // namespace

uint32_t TitleInstead(uint32_t picture) {
  const uint32_t which = picture - kTitlePicture;
  if (which >= uint32_t(kTextures)) return 0;
  const int song = kTitles[which].song;
  return kSongPictures[song >= 0 ? song : kShippedTracks];
}
uint32_t TitlePicture(uint8_t* base, uint32_t picture, uint32_t instead) {
  const uint32_t which = picture - kTitlePicture;
  if (which >= uint32_t(kTextures) || !instead) return instead;
  auto& title = g_titles[which];
  if (!title.tried) {
    title.tried = true;
    title.picture = MakePicture(base, which, instead);
    if (!title.picture) REXLOG_WARN("Extra music: no memory for the radio's picture of {}", kTitles[which].name);
  }
  return title.picture ? title.picture : instead;
}
bool IsTitleTexture(uint32_t physical) {
  for (const auto& own : g_physical)
    if (physical && own.load(std::memory_order_relaxed) == physical) return true;
  return false;
}
}  // namespace outrun::extra_music

// sub_82251110(.., r4 = state, .., r6 = widget): the corners of a picture widget. state: x at +12. What the widget shows is at
// +260: its picture at +16, its size at +24 (width at +12), and the point that stays in place, from its left edge, at +44
// (all in parts of the screen).
REX_HOOK_RAW(sub_82251110) {
  using namespace outrun::extra_music;
  const uint32_t state = ctx.r4.u32, shows = REX_LOAD_U32(ctx.r6.u32 + 260);
  const uint32_t picture = shows ? REX_LOAD_U32(shows + 16) : 0, size = shows ? REX_LOAD_U32(shows + 24) : 0;
  const Shown* title = nullptr;
  if (picture && size)
    for (const auto& own : g_titles) if (own.picture == picture) title = &own;
  if (!title) return __imp__sub_82251110(ctx, base);
  const auto load = [&](uint32_t at) { return std::bit_cast<float>(REX_LOAD_U32(at)); };
  const auto store = [&](uint32_t at, float value) { REX_STORE_U32(at, std::bit_cast<uint32_t>(value)); };
  const float width = load(size + 12), pivot = load(shows + 44), x = load(state + 12);
  const float more = width * (title->wider - 1) / 2;  // at each side
  store(size + 12, width * title->wider);
  store(shows + 44, pivot + more);
  store(state + 12, x - more);
  __imp__sub_82251110(ctx, base);
  store(size + 12, width);
  store(shows + 44, pivot);
  store(state + 12, x);
}
