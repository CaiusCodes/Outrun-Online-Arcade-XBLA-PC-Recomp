// Extra music (extra_music.h): how a track the game doesn't have gets into the game.
//
// The game's music: sub_820E0000(index) stops the old music and calls sub_8210CD78, which reads the file named at
// 0x825751E8[index] whole, makes a music object from it (at 0x828BE03C) and starts it in a voice slot. The game then
// decodes the XMA itself: once a game step sub_82118D00 copies decoded 16-bit PCM into a packet buffer and hands it to
// an ordinary XAudio PCM voice. So only that function has to change for an extra track: sub_8210CD78 gets a small
// placeholder file (extra_music_core.h, PlaceholderXma), the game builds object, slot and voice from it as always, and
// sub_82118D00 fills the packets from the file's decoder thread instead (extra_music_stream.h). Volume, mute, fades,
// stops and the mixer stay the game's own, and guest memory holds no more than a few packets.
//
// All of these run on the game's thread (sub_8210C278, once a step), so what is below needs no locks.
#include "generated/default/outrun_init.h"
#include "extra_courses.h"
#include "extra_music.h"
#include "extra_music_core.h"
#include "extra_music_cvm.h"
#include "extra_music_menu.h"
#include "extra_music_stream.h"
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include "win32_compat.h"
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <system_error>

REXCVAR_DEFINE_STRING(extra_c2c_folder, "", "OutRun",
                      "Your own copy of OutRun 2006: Coast 2 Coast, the PC game's folder or an image of the original Xbox "
                      "disc (.iso): its music can be chosen in the music select (written by Setup)");
REXCVAR_DECLARE(std::string, extra_or2_image);  // (extra_routes.cpp: the OutRun 2 disc image; Setup writes it too)
REXCVAR_DEFINE_INT32(outrun_test_music_track, 0, "OutRun",
                     "Test: every race plays this extra track, numbered as its file is (8-28; 29 Last Wave Remix, "
                     "30 Last Wave 1986; 0 = off)")
    .range(0, 30)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace outrun::extra_music {
namespace {
constexpr uint32_t kSoundOn = 0x828BE039, kMusicObject = 0x828BE03C;  // byte; the playing music's object
constexpr uint32_t kFileCache = 0x82810D10;       // per index: a file already read, address and size
constexpr uint32_t kSlots = 0x82814800;           // pointer to the voice slots, 68 bytes each
constexpr uint32_t kPackets = 0x82814808, kPacketsUsedMost = 0x828BF7B8;  // {in use, buffer} of the packet buffers
constexpr uint32_t kPacketCount = 1280, kPacketFrames = 18432 / 4;
constexpr uint32_t kRaceTrack = 0x82893892;       // byte: the next race's music
constexpr uint32_t kPreviewCall = 0x82195BA4;     // the return address of the music select's sub_820E0000
constexpr int64_t kPreviewSeconds = 20;           // of a whole track, when it has no SEL_ file

std::filesystem::path Utf8Path(const std::string& text) { return std::filesystem::path(std::u8string(text.begin(), text.end())); }
std::string FileName(const std::filesystem::path& path) {
  const auto name = path.filename().u8string();
  return std::string(name.begin(), name.end());
}

// One of the player's files: an OGG in the PC game's folder, a WMA in Coast 2 Coast's disc image or an ADX in OutRun 2's.
struct Source {
  enum class Kind { kOgg, kWma, kAdx } kind;
  std::string name;
  std::filesystem::path path;  // the file itself, or the image
  uint64_t at = 0, size = 0;   // the place in the image; size 0 = not in one
  int louder = 1;
  bool broken = false;         // couldn't be played: not tried again this session
};
struct Library {
  std::array<std::vector<Source>, kIndexes> files;  // the player's files per table index, the best first
  std::array<bool, kIndexes> shipped{};  // the game has its own (somebody added the XMA to assets\Sound)

  // Behind the other copies' file for this index.
  void Add(int index, Source source) {
    auto& known = files[size_t(index)];
    if (known.empty() || known.back().kind != source.kind) known.push_back(std::move(source));
    else if (source.name < known.back().name) known.back() = std::move(source);  // (two with one number: always the same)
  }
  int Count(Source::Kind kind, bool previews) const {
    int count = 0;
    for (int track = kFirstTrack; track < kTracks; ++track)
      for (const auto& source : files[size_t(previews ? IndexOfPreview(track) : IndexOfTrack(track))]) count += source.kind == kind;
    return count;
  }
};

// `parent`'s folder "Sound", in any case, or nothing.
std::filesystem::path SoundFolder(const std::filesystem::path& parent) {
  std::error_code error;
  for (std::filesystem::directory_iterator i(parent, error), end; !error && i != end; i.increment(error)) {
    auto name = FileName(i->path());
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::error_code kind;
    if (name == "sound" && i->is_directory(kind)) return i->path();
  }
  return {};
}
template <class Found> void ReadFolder(const std::filesystem::path& folder, std::string_view extension, Found found) {
  if (folder.empty()) return;
  std::error_code error;
  for (std::filesystem::directory_iterator i(folder, error), end; !error && i != end; i.increment(error)) {
    std::error_code kind;
    const auto index = IndexOfFile(FileName(i->path()), extension);
    if (index && i->is_regular_file(kind)) found(*index, i->path());
  }
}

// A disc image on disk. It uses `in` from then on.
DiscImage ImageOf(std::ifstream& in) {
  DiscImage image;
  image.size = in ? uint64_t(std::streamoff(in.tellg())) : 0;
  image.read = [&in](uint64_t at, uint8_t* to, size_t size) {
    in.clear();
    in.seekg(std::streamoff(at));
    return bool(in.read(reinterpret_cast<char*>(to), std::streamsize(size)));
  };
  return image;
}
// The songs in Coast 2 Coast's disc image: their places in its folder Sound.
void ReadCoastImage(const std::filesystem::path& path, Library& library) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  const auto image = ImageOf(in);
  std::vector<DiscFile> files;
  int outside = 0;
  if (const auto problem = ReadDiscFolder(image, "Sound", files, outside)) {
    REXLOG_WARN("Extra music: {}: {}", FileName(path), *problem);
    return;
  }
  if (outside) REXLOG_WARN("Extra music: {} is cut off, {} files are missing", FileName(path), outside);
  for (const auto& file : files)
    if (const auto index = IndexOfFile(file.name, ".wma"); index && file.size)
      library.Add(*index, {Source::Kind::kWma, file.name, path, file.at, file.size});
}
// The songs in OutRun 2's disc image: their places in its volume data1.cvm.
void ReadOutRun2Image(const std::filesystem::path& path, Library& library) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  const auto image = ImageOf(in);
  std::vector<DiscFile> files;
  int outside = 0;
  auto problem = in ? ReadDiscFolder(image, "media", files, outside) : std::optional<std::string>("it can't be opened");
  if (!problem) {
    const auto volume = std::find_if(files.begin(), files.end(), [](const DiscFile& file) {
      constexpr std::string_view kName = "data1.cvm";
      return std::equal(file.name.begin(), file.name.end(), kName.begin(), kName.end(),
                        [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; });
    });
    if (volume == files.end()) problem = outside ? "it is cut off" : "it isn't OutRun 2's";
    else problem = ReadCriVolume(image, DiscFile(*volume), files, outside);
  }
  if (problem) {
    REXLOG_WARN("Extra music: {}: {}", FileName(path), *problem);
    return;
  }
  if (outside) REXLOG_WARN("Extra music: {} is cut off, {} files are missing", FileName(path), outside);
  for (const auto& file : files) {
    const auto [song, preview] = UseOfDiscFile(file.name);
    if (song && file.size)
      library.Add(preview ? IndexOfPreview(song->track) : IndexOfTrack(song->track),
                  {Source::Kind::kAdx, file.name, path, file.at, file.size, song->louder});
  }
}
// The songs of a Coast 2 Coast copy.
void ReadCoast(const std::filesystem::path& place, Library& library) {
  std::error_code kind;
  const bool image = std::filesystem::is_regular_file(place, kind);
  if (!(image ? CanDecodeWma() : CanDecodeVorbis())) {
    REXLOG_WARN("Extra music: none of Coast 2 Coast's, {}", image ? kNoWmaDecoder : "this build has no OGG decoder");
    return;
  }
  if (image)
    ReadCoastImage(place, library);
  else
    ReadFolder(SoundFolder(place), ".ogg", [&](int index, const std::filesystem::path& file) {
      library.Add(index, {Source::Kind::kOgg, FileName(file), file});
    });
  const auto files = image ? Source::Kind::kWma : Source::Kind::kOgg;
  REXLOG_INFO("Extra music: {} of {} tracks and {} previews in the player's {}", library.Count(files, false),
              kGameTracks - kFirstTrack, library.Count(files, true), image ? "disc image" : "Sound folder");
}

Library& Files() {
  static Library library = [] {
    Library found;
#if defined(_WIN32)
    // The copies may be on a card reader or disc drive that is empty now. Windows then asks for the disk in a box and waits
    // for the answer, which a game in full screen hides. Without the box the file just can't be opened.
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS);
#endif
    try {
      wchar_t exe[32768] = {};
      GetModuleFileNameW(nullptr, exe, 32768);
      ReadFolder(SoundFolder(std::filesystem::path(exe).parent_path() / "assets"), ".xma",
                 [&](int index, const std::filesystem::path&) { found.shipped[size_t(index)] = true; });
      // A song that several copies have plays from the first of them.
      if (const std::string place = REXCVAR_GET(extra_c2c_folder); !place.empty()) ReadCoast(Utf8Path(place), found);
    } catch (const std::exception&) {
      REXLOG_WARN("Extra music: the music folder can't be read");
    }
    try {
      if (const std::string place = REXCVAR_GET(extra_or2_image); !place.empty()) {
        ReadOutRun2Image(Utf8Path(place), found);
        REXLOG_INFO("Extra music: {} of {} songs and {} previews in the player's OutRun 2 disc image",
                    found.Count(Source::Kind::kAdx, false), std::size(kDiscSongs), found.Count(Source::Kind::kAdx, true));
      }
    } catch (const std::exception&) {
      REXLOG_WARN("Extra music: the OutRun 2 disc image can't be read");
    }
    return found;
  }();
  return library;
}

// The player's file to play for a table index: a preview may come from the whole track.
struct Choice { Source* file = nullptr; int64_t only_seconds = 0; };
Choice ChoiceFor(int index) {
  const auto first = [](int i) -> Source* {
    for (auto& file : Files().files[size_t(i)])
      if (!file.broken) return &file;
    return nullptr;
  };
  const auto [track, preview] = IndexOf(index);
  if (track < 0) return {};
  if (preview)
    if (Source* file = first(index)) return {file, 0};
  return {first(IndexOfTrack(track)), preview ? kPreviewSeconds : 0};
}

std::unique_ptr<Stream> OpenFile(const Source& source, int64_t only_seconds) {
  return std::make_unique<Stream>([source](std::string& error) -> std::unique_ptr<Decoder> {
    // Whole, so nothing needs the file any more once it plays.
    std::ifstream in(source.path, std::ios::binary | std::ios::ate);
    const auto size = !in ? std::streamoff(-1) : source.size ? std::streamoff(source.size) : std::streamoff(in.tellg());
    if (size < 0) {
      error = "the file can't be opened";
      return nullptr;
    }
    if (size > (std::streamoff(256) << 20)) {
      error = "the file is too large";
      return nullptr;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    in.seekg(std::streamoff(source.at));
    if (!in.read(reinterpret_cast<char*>(bytes.data()), size)) {
      error = "the file can't be read";
      return nullptr;
    }
    switch (source.kind) {
      case Source::Kind::kOgg: return OpenVorbis(std::move(bytes), error);
      case Source::Kind::kWma: return OpenWma(std::move(bytes), error);
      case Source::Kind::kAdx: break;
    }
    return OpenAdx(std::move(bytes), error, source.louder);
  }, only_seconds);
}

// The extra track playing now.
struct Playing {
  uint32_t object = 0;  // the game's music object; 0 = none
  int asked = -1;       // the table index the game asked for
  Source* file = nullptr;  // what plays for it
  std::unique_ptr<Stream> stream;
} g_playing;

uint32_t Placeholder(uint8_t* base, uint32_t& size) {
  static const auto file = PlaceholderXma();
  static const uint32_t address = [&] {
    const auto at = rex::system::kernel_state()->memory()->SystemHeapAlloc(uint32_t(file.size()));
    if (at) std::memcpy(base + at, file.data(), file.size());
    return at;
  }();
  size = uint32_t(file.size());
  return address;
}

// sub_8210CD78(index): new music (-1: none). `original` ends the old one first, which clears g_playing (Destroyed).
void Play(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  const int index = ctx.r3.s32;
  const auto [track, preview] = IndexOf(index);
  if (track < 0 || !REX_LOAD_U8(kSoundOn) || Files().shipped[size_t(index)]) {
    original(ctx, base);
    return;
  }
  const auto choice = ChoiceFor(index);
  uint32_t size = 0;
  const uint32_t file = choice.file ? Placeholder(base, size) : 0;
  if (!file) {  // (the game would crash on the file it doesn't have)
    const int instead = ShippedInstead(track) + (preview ? kPreviews : 0);
    REXLOG_WARN("Extra music: track {:02} can't be played, {:02} instead", track + 1, ShippedInstead(track) + 1);
    ctx.r3.s64 = instead;
    original(ctx, base);
    return;
  }
  // The original only takes the file's address and size from its cache. It has no place there for an index behind the
  // table: that one borrows another's.
  const int carrier = index < kGameIndexes ? index : kGameTracks - 1;
  const uint32_t cached = kFileCache + uint32_t(carrier) * 8;
  const uint32_t old_file = REX_LOAD_U32(cached), old_size = REX_LOAD_U32(cached + 4);
  REX_STORE_U32(cached, file);
  REX_STORE_U32(cached + 4, size);
  ctx.r3.s64 = carrier;
  original(ctx, base);
  REX_STORE_U32(cached, old_file);
  REX_STORE_U32(cached + 4, old_size);
  g_playing = {REX_LOAD_U32(kMusicObject), index, choice.file, nullptr};
  if (!g_playing.object) return;
  g_playing.stream = OpenFile(*choice.file, choice.only_seconds);
  REXLOG_INFO("Extra music: {}{}", choice.file->name, choice.only_seconds ? " (its first seconds, as a preview)" : "");
}

// sub_82118D00(object, slot): one game step of a playing sound. For the extra track: one packet of its frames when the
// voice has room, as the game does with its own.
void Feed(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  if (!g_playing.stream || ctx.r3.u32 != g_playing.object) {
    original(ctx, base);
    return;
  }
  const uint32_t object = ctx.r3.u32, slot = REX_LOAD_U32(kSlots) + ctx.r4.u32 * 68;
  const uint32_t voices = REX_LOAD_U32(slot + 12), voice = voices ? REX_LOAD_U32(voices) : 0;
  if (!voice) return;
  auto& stream = *g_playing.stream;

  // A stack frame of our own for what the game's functions read and write.
  const uint32_t stack = ctx.r1.u32;
  const uint64_t link = ctx.lr;
  ctx.r1.u64 = stack - 256;
  REX_STORE_U32(ctx.r1.u32, stack);
  const uint32_t state = ctx.r1.u32 + 80, packet = ctx.r1.u32 + 96;

  REX_STORE_U8(state, 0);
  ctx.r3.u64 = voice;
  ctx.r4.u64 = state;
  sub_824755D0(ctx, base);  // the voice's state: 1 = packets to play, 0x20 = takes another
  const uint8_t flags = REX_LOAD_U8(state);

  if (!REX_LOAD_U8(object + 268)) {  // not looped (any more): ends when what the voice has is played
    if (!(flags & 1)) {
      REX_STORE_U8(slot + 57, 0);
      REX_STORE_U8(slot + 20, 0);
      ctx.r3.u64 = slot;
      sub_821192D8(ctx, base);
    }
    REX_STORE_U8(object + 240, 1);
  } else if ((flags & 0x20) && stream.Ready() >= (stream.Failed() ? 1 : kPacketFrames)) {
    uint32_t entry = 0;
    for (uint32_t i = 0; i < kPacketCount && !entry; ++i) {
      if (REX_LOAD_U8(kPackets + i * 8)) continue;
      entry = kPackets + i * 8;
      REX_STORE_U8(entry, 1);  // (the game's callback clears it when the packet has played)
      if (int32_t(i) > int32_t(REX_LOAD_U32(kPacketsUsedMost))) REX_STORE_U32(kPacketsUsedMost, i);
    }
    if (entry) {
      static int16_t frames[kPacketFrames * 2];
      const size_t count = stream.Read(frames, kPacketFrames);
      const uint32_t buffer = REX_LOAD_U32(entry + 4);
      for (size_t i = 0; i < count; ++i)
        REX_STORE_U32(buffer + uint32_t(i) * 4, uint32_t(uint16_t(frames[i * 2])) << 16 | uint16_t(frames[i * 2 + 1]));
      for (uint32_t i = 0; i < 88; i += 4) REX_STORE_U32(packet + i, 0);
      REX_STORE_U32(packet, buffer);
      REX_STORE_U32(packet + 4, uint32_t(count) * 4);
      REX_STORE_U32(packet + 84, entry);
      ctx.r3.u64 = voice;
      ctx.r4.u64 = packet;
      ctx.r5.u64 = 0;
      sub_82475628(ctx, base);
      if (ctx.r3.s32 < 0) REX_STORE_U8(entry, 0);
    }
    if (stream.Wrapped()) REX_STORE_U8(object + 240, 1);  // the game's "played to the end once"
  }
  ctx.r1.u64 = stack;
  ctx.lr = link;
}

// sub_821185F8: an object is taken apart; its address may be the next one's.
void Destroyed(uint32_t object) {
  if (g_playing.object && g_playing.object == object) g_playing = {};
}

// After sub_82117600, a step of every voice slot: a file that can't be played gives way to the track's next file or to a
// shipped track (Play), here because music can't be replaced while the slots are gone through.
void AfterStep(PPCContext& ctx, uint8_t* base) {
  if (!g_playing.stream || !g_playing.stream->Failed() || g_playing.stream->Ready()) return;
  REXLOG_WARN("Extra music: {}: {}", g_playing.file->name, g_playing.stream->Error());
  g_playing.file->broken = true;
  const uint64_t result = ctx.r3.u64, link = ctx.lr;
  ctx.r3.s64 = g_playing.asked;
  ctx.lr = 0;
  sub_820E0000(ctx, base);
  ctx.r3.u64 = result;
  ctx.lr = link;
}

// sub_82188D18(choices of a race): writes the race's track from the music select's row. An extra row's code goes
// through as a shipped row; the track is written after.
void ChooseRace(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  const uint32_t row = ctx.r3.u32 + 32;
  const uint8_t code = REX_LOAD_U8(row);
  int track = TrackOfCode(code);
  if (track >= 0) REX_STORE_U8(row, uint8_t(ShippedInstead(track)));
  original(ctx, base);
  if (track >= 0) REX_STORE_U8(row, code);
  const int test = REXCVAR_GET(outrun_test_music_track) - 1;
  if (IsExtraTrack(test)) track = test;
  if (track < 0) return;
  REX_STORE_U8(kRaceTrack, uint8_t(IndexOfTrack(track)));
  REXLOG_INFO("Extra music: the race's track is {:02} {}{}", track + 1, TitleOf(track).name,
              track == test ? " (outrun_test_music_track)" : "");
}

std::array<uint32_t, kTracks - kFirstTrack> g_titles{};  // guest addresses, once the music select has the rows
}  // namespace

bool Available(int track) {
  return IsExtraTrack(track) && (Files().shipped[size_t(IndexOfTrack(track))] || ChoiceFor(IndexOfTrack(track)).file);
}

uint32_t MenuText(uint32_t id) {
  constexpr uint32_t kOfGame = uint32_t(kGameTracks - kFirstTrack), kOfDisc = uint32_t(kTracks - kGameTracks);
  if (id - kTitleText < kOfGame) return g_titles[id - kTitleText];
  return id - kDiscTitleText < kOfDisc ? g_titles[kOfGame + id - kDiscTitleText] : 0;
}

uint32_t MusicList() {
  using outrun::extra::CourseSet;
  const auto set = outrun::extra::GetCourseSet();
  return set == CourseSet::kOriginal ? 0 : set == CourseSet::kOutRun2 ? 1 : 2;
}

void InstallMusicSelect(uint8_t* base, uint32_t package) {
  if (REXCVAR_GET(extra_c2c_folder).empty() && REXCVAR_GET(extra_or2_image).empty()) return;  // (nothing added)
  if (std::memcmp(base + package, "smospkg2", 8) != 0 || REX_LOAD_U32(package + 8) != 0x20) return;
  uint32_t row = 0;
  for (uint32_t i = 0, count = std::min(REX_LOAD_U32(package + 12), 256u); i < count && !row; ++i)
    if (REX_LOAD_U32(package + 0x28 + i * 32 + 16) == kMusicSelectHash) row = package + 0x28 + i * 32 + 28;
  if (!row) return;
  const uint32_t original = row + REX_LOAD_U32(row);
  if (REX_LOAD_U32(original + 8) != kMusicSelectSize) return;  // (another version, or this one's already)
  std::vector<int> tracks;
  for (int track = kFirstTrack; track < kTracks; ++track)
    if (Available(track)) tracks.push_back(track);
  if (tracks.empty()) return;
  try {
    static uint32_t installed = 0;  // (made once: the list doesn't change in a session)
    if (!installed) {
      std::vector<std::vector<int>> lists;
      for (int list = 0; list < kMusicLists; ++list) lists.push_back(MusicListOf(list, tracks));
      const auto script = AddMusicRows({base + original, kMusicSelectSize}, lists);
      auto* memory = rex::system::kernel_state()->memory();
      for (const int track : tracks) {
        const auto name = TitleOf(track).name;
        const uint32_t text = memory->SystemHeapAlloc(uint32_t(name.size() + 1));
        if (!text) throw std::runtime_error("no memory for the titles");
        std::memcpy(base + text, name.data(), name.size());
        base[text + name.size()] = 0;
        g_titles[size_t(track - kFirstTrack)] = text;
      }
      const uint32_t address = memory->SystemHeapAlloc(uint32_t(script.size()));
      if (!address) throw std::runtime_error("no memory for the menu script");
      std::memcpy(base + address, script.data(), script.size());
      installed = address;
    }
    REX_STORE_U32(row, installed - row);
    REXLOG_INFO("Extra music: {} more tracks in the music select", tracks.size());
  } catch (const std::exception& e) {
    REXLOG_ERROR("Extra music: not in the music select: {}", e.what());
  }
}
}  // namespace outrun::extra_music

REX_HOOK_RAW(sub_8210CD78) { outrun::extra_music::Play(ctx, base, __imp__sub_8210CD78); }
REX_HOOK_RAW(sub_82118D00) { outrun::extra_music::Feed(ctx, base, __imp__sub_82118D00); }
REX_HOOK_RAW(sub_821185F8) {
  const uint32_t object = ctx.r3.u32;
  __imp__sub_821185F8(ctx, base);
  outrun::extra_music::Destroyed(object);
}
REX_HOOK_RAW(sub_82117600) {
  __imp__sub_82117600(ctx, base);
  outrun::extra_music::AfterStep(ctx, base);
}
REX_HOOK_RAW(sub_82188D18) { outrun::extra_music::ChooseRace(ctx, base, __imp__sub_82188D18); }
REX_HOOK_RAW(sub_820E0000) {
  using namespace outrun::extra_music;
  if (ctx.lr == kPreviewCall) {  // the music select's preview of a row (native 66, command 84)
    const int track = TrackOfCode(REX_LOAD_U32(REX_LOAD_U32(ctx.r31.u32 + 12) + 4));
    if (track >= 0) ctx.r3.s64 = IndexOfPreview(track);
  }
  __imp__sub_820E0000(ctx, base);
}
