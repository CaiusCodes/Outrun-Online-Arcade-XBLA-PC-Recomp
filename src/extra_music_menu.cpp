#include "extra_music_menu.h"
#include "extra_music_core.h"
#include "smos_editor.h"
#include <rex/crypto/sha256.h>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string_view>

namespace outrun::extra_music {
namespace {
using namespace outrun::smos;
// Offsets in the original script (hash checked). Global 0 is the list the menu manager draws: field 0 the chosen row,
// field 4 the rows, each [title, icon, 1 = locked in the trial]; the last one is Random. The menu manager takes a list
// of any length, and doesn't look at the fields we put behind its seven.
constexpr size_t kRowsAt[] = {0x5A, 0x6B, 0x7E, 0x91, 0xA4, 0xB7, 0xCA, 0xDD, 0xF0};  // the seven, Random, the end
constexpr size_t kRowsArray = 0xF0, kListArray = 0xF9;
constexpr uint32_t kListFields = 7, kRowIcon = 0x1C64663C;
constexpr uint8_t kCodes = 7, kPictures = 8, kAnnouncements = 9;  // our fields: one value per row
constexpr int kRandom = 7;  // the original code of the last row
// Opened from the screen before it, where the choice goes back to the first row.
constexpr size_t kOpened = 0x1AE;
// `57 00  51 00  23`, the chosen row, where it is a number for the game or the picture table:
constexpr size_t kPreviewOpen = 0x1F5, kPreviewMove = 0x8BB;   // cmd 84: the preview
constexpr size_t kPictureOpen = 0x4BE, kPictureMove = 0x8CE;   // `58 01` in front, the eight pictures (constant 1)
constexpr size_t kRace = 0x726;                                // cmd 81: the race's music
constexpr uint8_t kChosenRow[] = {0x57, 0x00, 0x51, 0x00, 0x23};
// On A: cmd 87 (43 + row), the announcer's title, and the drop of its result. The game's table has eight of them from
// 43 on; an extra track says the title of the song it is a version of, or nothing.
constexpr size_t kAnnounce = 0x7A1, kAnnounceEnd = 0x7B4;
constexpr int kFirstAnnouncement = 43;

void Append(std::vector<uint8_t>& to, const std::vector<uint8_t>& code) { to.insert(to.end(), code.begin(), code.end()); }
std::vector<uint8_t> Table(const std::vector<uint8_t>& values) {
  std::vector<uint8_t> b;
  for (const auto value : values) b.insert(b.end(), {0x51, value});
  Array(b, uint32_t(values.size()));
  return b;
}
// The chosen row's value of one of our fields, and nothing else on the stack.
std::vector<uint8_t> Chosen(uint8_t field) { return {0x57, 0, 0x51, field, 0x23, 0x57, 0, 0x51, 0, 0x23, 0x23}; }

// The code that makes one list's four arrays.
struct List { std::vector<uint8_t> rows, codes, pictures, announcements; };
List MakeList(std::span<const uint8_t> original, const std::vector<int>& songs) {
  std::set<int> seen;
  for (const int track : songs)
    if ((track < 0 || track >= kShippedTracks) && !IsExtraTrack(track)) throw std::invalid_argument("Not a music track");
    else if (!seen.insert(track).second) throw std::invalid_argument("A song twice in the music select");
  for (int track = 0; track < kShippedTracks; ++track)
    if (!seen.contains(track)) throw std::invalid_argument("One of the game's songs isn't in the music select");

  List list;
  std::vector<uint8_t> codes, announcements;
  const auto own = [&](int row) {
    list.rows.insert(list.rows.end(), original.begin() + kRowsAt[row], original.begin() + kRowsAt[row + 1]);
    codes.push_back(uint8_t(row));
    Append(list.pictures, Push({kSongPictures[row]}));
    announcements.push_back(uint8_t(kFirstAnnouncement + row));
  };
  for (const int track : songs) {
    if (track < kShippedTracks) {
      own(track);
      continue;
    }
    Append(list.rows, Push({TitleTextOf(track), kRowIcon}));
    list.rows.insert(list.rows.end(), {0x51, 1});
    Array(list.rows, 3);
    codes.push_back(uint8_t(CodeOf(track)));
    Append(list.pictures, Push({TitlePictureOf(track)}));
    const int song = TitleOf(track).song;
    announcements.push_back(uint8_t(song >= 0 ? kFirstAnnouncement + song : 0));
  }
  own(kRandom);
  Array(list.rows, uint32_t(codes.size()));
  Array(list.pictures, uint32_t(codes.size()));
  list.codes = Table(codes);
  list.announcements = Table(announcements);
  return list;
}
}  // namespace

std::vector<uint8_t> AddMusicRows(std::span<const uint8_t> original, std::span<const std::vector<int>> lists) {
  if (original.size() != kMusicSelectSize ||
      rex::crypto::sha256(std::string_view(reinterpret_cast<const char*>(original.data()), original.size())) !=
          "582a0e4d04a48e6d0b134327ec0ed077e91c5990e43613b2c6be8e9a14d08a38")
    throw std::invalid_argument("Unrecognized music select script; no extra music in the list");
  if (lists.empty() || lists.size() > 100) throw std::invalid_argument("No lists for the music select");
  std::vector<List> made;
  for (const auto& songs : lists) made.push_back(MakeList(original, songs));

  std::vector<uint8_t> fields = made[0].codes;
  Append(fields, made[0].pictures);
  Append(fields, made[0].announcements);
  Array(fields, kListFields + 3);
  std::vector<Insertion> insertions{{kRowsAt[0], made[0].rows, kRowsArray + 7 - kRowsAt[0]}, {kListArray, fields, 7}};

  // Each time it opens: the list for what is played now.
  if (made.size() > 1) {
    std::vector<uint8_t> code;
    for (size_t i = made.size(); i-- > 0;) {  // (from the last one on, each with the jump over the ones behind it)
      std::vector<uint8_t> one;
      for (const auto& [field, array] : {std::pair{uint8_t(4), &made[i].rows}, {kCodes, &made[i].codes},
                                         {kPictures, &made[i].pictures}, {kAnnouncements, &made[i].announcements}}) {
        Append(one, *array);
        one.insert(one.end(), {0x51, field, 0x28, 1, 0, 0});  // global 0 [field] =
      }
      if (code.empty()) {
        code = one;
        continue;
      }
      if (code.size() > 32000) throw std::invalid_argument("Too many music rows");
      one.insert(one.end(), {0x15, uint8_t(code.size() >> 8), uint8_t(code.size())});
      std::vector<uint8_t> all{0x52, uint8_t(kMusicListSetting >> 8), uint8_t(kMusicListSetting),
                               0x32, 1, 0, 63, 0, 0, 0, 1,                       // native 63(setting)
                               0x51, uint8_t(i), 0x4A,                           // == this one
                               0x14, uint8_t(one.size() >> 8), uint8_t(one.size())};
      Append(all, one);
      Append(all, code);
      code = std::move(all);
    }
    insertions.push_back({kOpened, code});
  }

  const auto chosen = [&](size_t at, uint8_t field, std::initializer_list<uint8_t> before = {}) {
    if (!std::equal(before.begin(), before.end(), original.begin() + at) ||
        !std::equal(std::begin(kChosenRow), std::end(kChosenRow), original.begin() + at + before.size()) ||
        (before.size() && original[at + before.size() + std::size(kChosenRow)] != 0x23))
      throw std::invalid_argument("Music select code not recognized");
    insertions.push_back({at, Chosen(field), before.size() + std::size(kChosenRow) + (before.size() ? 1 : 0)});
  };
  chosen(kPreviewOpen, kCodes);
  chosen(kPreviewMove, kCodes);
  chosen(kRace, kCodes);
  chosen(kPictureOpen, kPictures, {0x58, 0x01});
  chosen(kPictureMove, kPictures, {0x58, 0x01});

  auto announce = Chosen(kAnnouncements);
  announce.insert(announce.end(), {0x07, 1, 0x14, 0, 13,                            // 0: past the call
                                   0x51, 87, 0x07, 2, 0x32, 2, 0, 0x42, 0, 0, 0, 0xC4, 0x18,  // cmd 87, result dropped
                                   0x18});                                          // the row's value
  // The tables after the code stay word aligned: balanced push/drops.
  int64_t added = int64_t(announce.size()) - int64_t(kAnnounceEnd - kAnnounce);
  for (const auto& i : insertions) added += int64_t(i.bytes.size()) - int64_t(i.removed);
  for (; added % 4; added += 3) announce.insert(announce.end(), {0x51, 0, 0x18});
  insertions.push_back({kAnnounce, announce, kAnnounceEnd - kAnnounce});
  return Relocation(original, std::move(insertions)).Build();
}
}  // namespace outrun::extra_music
