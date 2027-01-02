#pragma once
// Extra music: the music select's list. The menu script singleplayer_music gets a row per extra track; extra_music.cpp
// installs it. This file only edits the script.
#include "extra_music_core.h"
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace outrun::extra_music {
inline constexpr uint32_t kMusicSelectHash = 0xA6BD9709;
inline constexpr size_t kMusicSelectSize = 2796;
// Text ids of the titles: from kTitleText on the tracks 7-27, from kDiscTitleText on the ones behind them.
inline constexpr uint32_t kTitleText = 0xFE504520, kDiscTitleText = 0xFE5045A0;
constexpr uint32_t TitleTextOf(int track) {
  return track < kGameTracks ? kTitleText + uint32_t(track - kFirstTrack) : kDiscTitleText + uint32_t(track - kGameTracks);
}
// The pictures on the radio's display: the game's for its seven songs and RANDOM, our own for an extra track
// (extra_music_radio.cpp).
inline constexpr uint32_t kSongPictures[kShippedTracks + 1] = {0x61A5AE13, 0x4531834E, 0x4E63F78C, 0x64B787C3,
                                                              0x0A270D79, 0x6C8CFF2A, 0xF1E542C9, 0x7C31D84E};
inline constexpr uint32_t kTitlePicture = 0xFE5045C0;
constexpr uint32_t TitlePictureOf(int track) { return kTitlePicture + uint32_t(track - kFirstTrack); }
// The getter's id (native 63): which of AddMusicRows' lists the select shows, read each time it opens.
inline constexpr uint32_t kMusicListSetting = 1124;
// `original` with the songs of `lists`: each one the numbers of its rows from the top, the game's tracks 0-6 and extra ones
// (7-29); Random comes last in all. Every list has the game's seven. The first one is there from the start. Each extra row
// sends the game a code (extra_music_core.h, CodeOf) for its preview and for the race. Throws on any other script or track.
std::vector<uint8_t> AddMusicRows(std::span<const uint8_t> original, std::span<const std::vector<int>> lists);
}  // namespace outrun::extra_music
