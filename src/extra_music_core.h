#pragma once
// Extra music, the rules that need no game (extra_music.h): which files are which track, loop points, sample rate
// conversion and the buffer between the decoder's thread and the game's.
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace outrun::extra_music {
// The game's music table (67 file names at 0x825751E8) is OutRun 2006's: 0-27 are the tracks 01-28, 33-60 their
// previews for the music select (SEL_01-SEL_28). This game ships 0-6 and 33-39; the rest are the "extra" ones. OutRun 2's
// disc has songs that aren't in that table: the tracks 28 and up, with the indexes behind it, first the tracks, then
// their previews. (The game takes a race's music from a signed byte, so an index stays below 128.)
inline constexpr int kGameIndexes = 67, kPreviews = 33, kFirstTrack = 7, kGameTracks = 28, kTracks = 30;
inline constexpr int kIndexes = kGameIndexes + 2 * (kTracks - kGameTracks);
inline constexpr int kShippedTracks = kFirstTrack;

struct Title {
  std::string_view name;  // as the music select shows it
  int song;               // the shipped track (0-6) it is another version of, or -1: its announcement
};
inline constexpr std::array<Title, kTracks - kFirstTrack> kTitles = {{
    {"Radiation", -1},
    {"Night Bird", -1},
    {"Splash Wave 1986", 0},
    {"Magical Sound Shower 1986", 1},
    {"Passing Breeze 1986", 2},
    {"Shake the Street 1989", -1},
    {"Rush a Difficulty 1989", -1},
    {"Who are You 1989", -1},
    {"Keep Your Heart 1989", -1},
    {"Splash Wave EuroMix", 0},
    {"Magical Sound Shower EuroMix", 1},
    {"Passing Breeze EuroMix", 2},
    {"Risky Ride Guitar Mix", 3},
    {"Shake the Street Arranged", -1},
    {"Who are You Arranged", -1},
    {"Rush a Difficulty Arranged", -1},
    {"Keep Your Heart Arranged", -1},
    {"Shiny World Prototype", 4},
    {"Night Flight Prototype", 5},
    {"Life was a Bore Instrumental", 6},
    {"Night Flight Instrumental", 5},
    {"Last Wave Remix", -1},
    {"Last Wave 1986", -1},
}};
constexpr bool IsExtraTrack(int track) { return track >= kFirstTrack && track < kTracks; }
constexpr const Title& TitleOf(int track) { return kTitles[size_t(track - kFirstTrack)]; }

// The music table index of a track and of its preview.
constexpr int IndexOfTrack(int track) { return track < kGameTracks ? track : kGameIndexes + track - kGameTracks; }
constexpr int IndexOfPreview(int track) {
  return track < kGameTracks ? kPreviews + track : kGameIndexes + kTracks - kGameTracks + track - kGameTracks;
}
// The extra track a music table index stands for (itself or its preview), or -1 for the game's own.
struct Index { int track = -1; bool preview = false; };
constexpr Index IndexOf(int index) {
  for (int track = kFirstTrack; track < kTracks; ++track) {
    if (index == IndexOfTrack(track)) return {track, false};
    if (index == IndexOfPreview(track)) return {track, true};
  }
  return {};
}
// What plays instead when an extra track can't: the shipped version of the same song, else one of the seven.
constexpr int ShippedInstead(int track) {
  const int song = TitleOf(track).song;
  return song >= 0 ? song : track % kShippedTracks;
}

// The music select sends the game a small number per row: 0-6 its own tracks, 7 Random (and up to 15: the older
// game's second page). Extra tracks are kTrackCode + track, which no original code uses.
inline constexpr int kTrackCode = 64;
constexpr int CodeOf(int track) { return kTrackCode + track; }
constexpr int TrackOfCode(uint32_t code) {
  return code >= uint32_t(kTrackCode + kFirstTrack) && code < uint32_t(kTrackCode + kTracks) ? int(code) - kTrackCode : -1;
}

// The music table index a file is for: "08_Radiation.ogg" 7, "SEL_08_Radiation.ogg" 40; nothing for others. Only the
// number counts (the names differ in case and spelling between releases). `extension` with its dot, lower case.
inline std::optional<int> IndexOfFile(std::string_view name, std::string_view extension) {
  std::string text(name);
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  if (text.size() <= extension.size() || std::string_view(text).substr(text.size() - extension.size()) != extension) return {};
  const bool preview = text.starts_with("sel_");
  const size_t at = preview ? 4 : 0;
  const auto digit = [&](size_t i) { return i < text.size() && text[i] >= '0' && text[i] <= '9'; };
  if (!digit(at) || !digit(at + 1) || at + 2 >= text.size() || text[at + 2] != '_') return {};
  const int number = (text[at] - '0') * 10 + (text[at + 1] - '0');
  if (number < 1 || number > kGameTracks) return {};
  return number - 1 + (preview ? kPreviews : 0);
}

// The songs of OutRun 2's disc (ADX files in its volume media\data1.cvm) that the music select can have.
struct DiscSong {
  std::string_view file, preview;  // no preview: the song's first seconds
  int track;
  int louder = 1;                  // times as loud, for a recording that is much quieter than all others
};
inline constexpr DiscSong kDiscSongs[] = {
    {"LAST_WAVE_REMIX.ADX", "SEL_LAST_WAVE_REMIX.ADX", 28},
    {"OUTRUN_A5.ADX", "", 29, 2},  // (the arcade's Last Wave, for the arcade OutRun that is hidden in OutRun 2)
    // Songs Coast 2 Coast has too, for players without a copy of it that plays here. Only these lines are about them.
    {"OUTRUN2_82.ADX", "SEL_OUTRUN_82.ADX", 9},  // (longer recordings of the arcade's three than Coast 2 Coast's;
    {"OUTRUN2_85.ADX", "SEL_OUTRUN_85.ADX", 10},  // OUTRUN_8x.ADX are the same, but much quieter than all other songs)
    {"OUTRUN2_81.ADX", "SEL_OUTRUN_81.ADX", 11},
    {"SPLASH_WAVE_REMIX.ADX", "SEL_SPLASH_WAVE_REMIX.ADX", 16},
    {"SOUND_SHOWER_REMIX.ADX", "SEL_SOUND_SHOWER_REMIX.ADX", 17},
    {"PASSING_BREEZE_REMIX.ADX", "SEL_PASSING_BREEZE_REMIX.ADX", 18},
    {"04RISKY_RIDE_ARR.ADX", "SEL_04RISKY_R_ARR.ADX", 19},
    {"05SHINY_WORLD_PRO.ADX", "SEL_05SHINY_W_PRO.ADX", 24},
    {"06NIGHT_FLIGHT_PRO.ADX", "SEL_06NIGHT_F_PRO.ADX", 25},
    {"07LIFE_WAS_A_BORE_INS.ADX", "SEL_07LIFE_WAS_INS.ADX", 26},
    {"06NIGHT_FLIGHT_INS.ADX", "SEL_06NIGHT_F_INS.ADX", 27},
};
// The song a file is, in any case, and whether as its preview; nothing for others.
struct DiscFileUse { const DiscSong* song = nullptr; bool preview = false; };
inline DiscFileUse UseOfDiscFile(std::string_view name) {
  const auto same = [&](std::string_view other) {
    return std::equal(name.begin(), name.end(), other.begin(), other.end(), [](char a, char b) {
      return std::toupper(static_cast<unsigned char>(a)) == b;
    });
  };
  for (const auto& song : kDiscSongs) {
    if (same(song.file)) return {&song, false};
    if (!song.preview.empty() && same(song.preview)) return {&song, true};
  }
  return {};
}

// The music select's lists, in the order of the numbers MusicList (extra_music.h) gives: `extra`, the extra tracks the player
// has, in order, and the game's seven. Random follows in all of them.
//   0  the game's own courses: the seven, then the extra ones.
//   1  OutRun 2's courses, which come from Coast 2 Coast: its songs first, then the two of OutRun 2's disc, then the seven.
//   2  Scud Race and Daytona, which come from OutRun 2's disc: the songs of that disc, then the other ones, then the seven.
inline constexpr int kMusicLists = 3;
inline std::vector<int> MusicListOf(int list, const std::vector<int>& extra) {
  std::vector<int> songs;
  const auto add = [&](auto wanted) {
    for (const int track : extra)
      if (std::find(songs.begin(), songs.end(), track) == songs.end() && wanted(track)) songs.push_back(track);
  };
  const auto seven = [&] { for (int track = 0; track < kShippedTracks; ++track) songs.push_back(track); };
  if (list == 0) seven();
  if (list == 2)
    for (const auto& song : kDiscSongs) add([&](int track) { return track == song.track; });
  add([](int) { return true; });
  if (list != 0) seven();
  return songs;
}

// Loop points in frames: after `end` the music goes on at `start`.
struct Loop { int64_t start = 0, end = 0; };
// From the file's comments (LOOPSTART with LOOPLENGTH or LOOPEND, as many game rips carry them); without them, or when
// they don't fit the file, the whole file, as the game loops its own music.
inline Loop LoopOf(const std::vector<std::string>& comments, int64_t length) {
  const auto value = [&](std::string_view key) -> std::optional<int64_t> {
    for (const auto& comment : comments) {
      if (comment.size() <= key.size() || comment[key.size()] != '=') continue;
      bool same = true;
      for (size_t i = 0; same && i < key.size(); ++i) same = std::toupper(static_cast<unsigned char>(comment[i])) == key[i];
      if (!same) continue;
      int64_t number = 0;
      size_t i = key.size() + 1;
      const size_t first = i;
      for (; i < comment.size() && comment[i] >= '0' && comment[i] <= '9' && i - first < 15; ++i)
        number = number * 10 + (comment[i] - '0');
      if (i == first || i != comment.size()) return {};
      return number;
    }
    return {};
  };
  const Loop whole{0, length};
  const auto start = value("LOOPSTART"), size = value("LOOPLENGTH"), end = value("LOOPEND");
  if (!start || (!size && !end)) return whole;
  const Loop loop{*start, size ? *start + *size : *end};
  // A loop of under a tenth of a second is a broken tag, not music.
  if (loop.end > length || loop.end - loop.start < 4410) return whole;
  return loop;
}

inline constexpr int kRate = 44100;  // what the game's own music is, and what its voice is made for

// 16-bit stereo from any sample rate to kRate (cubic, continuous over calls). At kRate it copies.
class Resampler {
 public:
  explicit Resampler(int from) : step_(double(from) / kRate), copy_(from == kRate) {}
  void Add(const int16_t* frames, size_t count, std::vector<int16_t>& out) {
    if (copy_) {
      out.insert(out.end(), frames, frames + count * 2);
      return;
    }
    for (size_t i = 0; i < count; ++i) {
      for (int c = 0; c < 2; ++c) {
        for (int k = 0; k < 3; ++k) last_[c][k] = last_[c][k + 1];
        last_[c][3] = frames[i * 2 + c];
      }
      if (!started_) {  // the first frame also stands for the ones before it
        for (auto& channel : last_) channel[0] = channel[1] = channel[2] = channel[3];
        started_ = true;
      }
      for (; at_ < 1.0; at_ += step_) {
        for (const auto& s : last_) out.push_back(Between(s, float(at_)));
      }
      at_ -= 1.0;
    }
  }
  // The most frames Add makes of `count`.
  size_t MostFrom(size_t count) const { return copy_ ? count : size_t(std::ceil(double(count) / step_)) + 1; }

 private:
  static int16_t Between(const float (&s)[4], float t) {  // Catmull-Rom, between s[1] and s[2]
    const float a = 0.5f * (3 * (s[1] - s[2]) + s[3] - s[0]), b = s[0] - 2.5f * s[1] + 2 * s[2] - 0.5f * s[3],
                c = 0.5f * (s[2] - s[0]);
    return int16_t(std::lround(std::clamp(((a * t + b) * t + c) * t + s[1], -32768.0f, 32767.0f)));
  }
  double step_, at_ = 0;
  bool copy_, started_ = false;
  float last_[2][4] = {};
};

// Stereo frames from one thread to one other, without locks.
class Ring {
 public:
  explicit Ring(size_t frames) : size_(frames), data_(std::make_unique<int16_t[]>(frames * 2)) {}
  size_t Used() const { return size_t(written_.load(std::memory_order_acquire) - read_.load(std::memory_order_acquire)); }
  size_t Free() const { return size_ - Used(); }
  // The writer's side; `count` must be free.
  void Write(const int16_t* frames, size_t count) {
    const uint64_t at = written_.load(std::memory_order_relaxed);
    for (size_t i = 0; i < count; ++i) {
      const size_t p = size_t((at + i) % size_) * 2;
      data_[p] = frames[i * 2];
      data_[p + 1] = frames[i * 2 + 1];
    }
    written_.store(at + count, std::memory_order_release);
  }
  // The reader's side: how many it got, at most `count`.
  size_t Read(int16_t* frames, size_t count) {
    const uint64_t at = read_.load(std::memory_order_relaxed);
    count = std::min(count, size_t(written_.load(std::memory_order_acquire) - at));
    for (size_t i = 0; i < count; ++i) {
      const size_t p = size_t((at + i) % size_) * 2;
      frames[i * 2] = data_[p];
      frames[i * 2 + 1] = data_[p + 1];
    }
    read_.store(at + count, std::memory_order_release);
    return count;
  }

 private:
  const size_t size_;
  std::unique_ptr<int16_t[]> data_;
  std::atomic<uint64_t> written_{0}, read_{0};
};

// A music file the game's own code accepts: XMA, one stream, stereo, 44.1 kHz, with next to no data. The game makes
// its music object, XMA player and voice from it; the voice then gets the decoded frames (extra_music.cpp).
inline std::vector<uint8_t> PlaceholderXma() {
  std::vector<uint8_t> b;
  const auto text = [&](std::string_view s) { b.insert(b.end(), s.begin(), s.end()); };
  const auto word = [&](uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i))); };
  const auto half = [&](uint16_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); };
  constexpr uint32_t kFormat = 32, kData = 2048, kSeek = 8;
  text("RIFF"); word(4 + 8 + kFormat + 8 + kData + 8 + kSeek);
  text("WAVE");
  text("fmt "); word(kFormat);
  half(0x0165); half(16);           // XMA, 16 bits
  half(0x10D6); half(0); half(1);   // encoder options, skip, one stream
  b.push_back(0); b.push_back(2);   // loops, version
  word(20000); word(kRate);         // about the bytes a second; the sample rate
  word(0); word(0);                 // loop start and end
  b.push_back(0); b.push_back(2);   // subframe; channels
  half(0x0201);                     // left and right
  text("data"); word(kData); b.resize(b.size() + kData);
  text("seek"); word(kSeek); b.resize(b.size() + kSeek);
  return b;
}
}  // namespace outrun::extra_music
