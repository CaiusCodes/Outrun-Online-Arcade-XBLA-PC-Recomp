#pragma once
// Extra music: the 21 tracks of OutRun 2006: Coast 2 Coast this game doesn't ship, played from the player's own copy
// (extra_c2c_folder in pc-settings.toml): the PC game's Sound folder, NN_*.ogg and SEL_NN_*.ogg, or an image of the
// original Xbox disc, whose folder Sound has the same files as .wma; and songs of OutRun 2 from an image of its original
// Xbox disc (extra_or2_image), which has them as .adx. Nothing changes without one.
#include <cstdint>

namespace outrun::extra_music {
// Whether track 7-29 (extra_music_core.h: 7-27 as in the game's music table, file number - 1; 28 and 29 only on OutRun 2's
// disc) can be played. The folder and the images are read once, at the first question.
bool Available(int track);
// For pc_menu.cpp, at the game's menu scripts (sub_821DC338, before the original runs; `package` = its r3): gives the
// music select a row for each available track.
void InstallMusicSelect(uint8_t* base, uint32_t package);
// For pc_menu.cpp, at the game's text lookup (sub_8226E8D0): the guest address of one of those rows' titles, or 0.
uint32_t MenuText(uint32_t id);
// For pc_menu.cpp, at the menus' getter (sub_82192DA0, kMusicListSetting): the list the music select shows now. On added
// courses it starts with their own game's songs.
uint32_t MusicList();
// For pc_menu.cpp, at the menus' pictures (sub_820F6BD8): the game's picture to look up instead of the name `picture` on the
// radio's display (0: not one of ours), and then ours, or `instead`, the one found, if there is none.
uint32_t TitleInstead(uint32_t picture);
uint32_t TitlePicture(uint8_t* base, uint32_t picture, uint32_t instead);
// For native_gpu.cpp: whether these pixels (a physical address) are one of them, and no texture of the game's. Any thread.
bool IsTitleTexture(uint32_t physical);
}  // namespace outrun::extra_music
