// Extra music without the game: file names, loop points, sample rates, the buffer, the decoding thread, the files in a
// disc image and in a CRI volume on it, WMA and ADX files, the placeholder file and the refusal of unknown menu scripts.
// All with made-up data.
//   extra_music_test                          the checks
//   extra_music_test --patch IN OUT TRACK...  the music select script with rows for these tracks (extra_music_menu_check.py)
//   extra_music_test --radio FILE [SCALE]     the radio's picture of every added song, one under the other, as a .tga
//   extra_music_test --ogg FILE               decodes one file: length, loop, time taken
//   extra_music_test --check FILE...          the look at each file before the decoder gets it (needs no decoder)
//   extra_music_test --disc IMAGE [FOLDER]    the songs in an OutRun 2 disc image, decoded; FOLDER: as WAV files there
#include "extra_music_asf.h"
#include "extra_music_core.h"
#include "extra_music_cvm.h"
#include "extra_music_menu.h"
#include "extra_music_ogg.h"
#include "extra_music_stream.h"
#include "radio_title_art.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <random>
#include <set>
#include <span>
#include <thread>

using namespace outrun::extra_music;
namespace {
int g_failed = 0;
#define CHECK(x) ((x) ? void() : (std::printf("FAILED line %d: %s\n", __LINE__, #x), void(++g_failed)))

// A file whose frame i holds i (left) and its complement (right).
class Counter final : public Decoder {
 public:
  Counter(int rate, int64_t length, std::vector<std::string> comments = {}, int64_t gives = -1)
      : rate_(rate), length_(length), gives_(gives < 0 ? length : gives), comments_(std::move(comments)) {}
  int Rate() const override { return rate_; }
  int64_t Length() const override { return length_; }
  std::vector<std::string> Comments() const override { return comments_; }
  size_t Read(int16_t* frames, size_t count) override {
    count = size_t(std::min<int64_t>(int64_t(std::min<size_t>(count, 1000)), std::max<int64_t>(0, gives_ - at_)));
    for (size_t i = 0; i < count; ++i, ++at_) {
      frames[i * 2] = int16_t(uint16_t(at_));
      frames[i * 2 + 1] = int16_t(uint16_t(~at_));
    }
    return count;
  }
  bool Seek(int64_t frame) override { at_ = frame; return true; }

 private:
  int rate_;
  int64_t length_, gives_, at_ = 0;
  std::vector<std::string> comments_;
};

void Names() {
  CHECK(IndexOf(6).track == -1 && IndexOf(28).track == -1 && IndexOf(-1).track == -1 && IndexOf(39).track == -1);
  CHECK(IndexOf(7).track == 7 && !IndexOf(7).preview && IndexOf(27).track == 27);
  CHECK(IndexOf(40).track == 7 && IndexOf(40).preview && IndexOf(60).track == 27 && IndexOf(61).track == -1);
  for (int index = 28; index < 40; ++index) CHECK(IndexOf(index).track == -1);  // (LAST_WAVE to SEL_07)
  CHECK(IndexOf(66).track == -1 && IndexOf(kIndexes).track == -1 && kIndexes <= 128);  // (a signed byte)
  CHECK(IndexOf(67).track == 28 && !IndexOf(67).preview && IndexOf(kIndexes - 1).track == kTracks - 1 && IndexOf(kIndexes - 1).preview);
  std::set<int> indexes;
  for (int track = kFirstTrack; track < kTracks; ++track)
    for (const bool preview : {false, true}) {
      const int index = preview ? IndexOfPreview(track) : IndexOfTrack(track);
      CHECK(IndexOf(index).track == track && IndexOf(index).preview == preview && indexes.insert(index).second);
    }
  std::set<int> codes;
  for (int track = kFirstTrack; track < kTracks; ++track) {
    CHECK(ShippedInstead(track) >= 0 && ShippedInstead(track) < kShippedTracks);
    CHECK(TrackOfCode(uint32_t(CodeOf(track))) == track && CodeOf(track) < 128);  // (pushed as a signed byte)
    CHECK(!TitleOf(track).name.empty());
    codes.insert(CodeOf(track));
  }
  CHECK(codes.size() == 23 && *codes.begin() > 15);
  for (const uint32_t code : {0u, 7u, 15u, 64u, 70u, 94u, 0xFFFFFFFFu}) CHECK(TrackOfCode(code) == -1);

  CHECK(IndexOfFile("08_Radiation.ogg", ".ogg") == 7);
  CHECK(IndexOfFile("28_x.OGG", ".ogg") == 27 && IndexOfFile("01_x.ogg", ".ogg") == 0);
  CHECK(IndexOfFile("24_Keep_your_Heart_ ARRANGED.ogg", ".ogg") == 23);
  CHECK(IndexOfFile("SEL_14_Rush_a_Difficulty.ogg", ".ogg") == 46 && IndexOfFile("sel_08_a.ogg", ".ogg") == 40);
  CHECK(IndexOfFile("08_Radiation.xma", ".xma") == 7);
  for (const char* name : {"title_01.ogg", "or2ed1.ogg", "Beach_wave.ogg", "00_x.ogg", "29_x.ogg", "8_x.ogg", "08x.ogg",
                           "08.ogg", "SEL_.ogg", "SEL_8_x.ogg", ".ogg", "", "08_Radiation.xma", "08_Radiation.ogg.bak"})
    CHECK(!IndexOfFile(name, ".ogg"));

  std::set<int> on_disc;
  for (const auto& song : kDiscSongs) {
    CHECK(IsExtraTrack(song.track) && on_disc.insert(song.track).second && song.louder >= 1);
    CHECK(UseOfDiscFile(song.file).song == &song && !UseOfDiscFile(song.file).preview);
    if (!song.preview.empty()) CHECK(UseOfDiscFile(song.preview).song == &song && UseOfDiscFile(song.preview).preview);
  }
  for (int track = kGameTracks; track < kTracks; ++track) CHECK(on_disc.contains(track));
  CHECK(UseOfDiscFile("last_wave_remix.adx").song && UseOfDiscFile("Sel_Last_Wave_Remix.adx").preview);
  for (const char* name : {"", "LAST_WAVE_REMIX", "08LAST_WAVE.ADX", "01SPLASH_WAVE.ADX", "LAST_WAVE_REMIX.ADX2", "SEL_01SPLASH_W.ADX"})
    CHECK(!UseOfDiscFile(name).song);
}

void Loops() {
  const auto is = [](Loop loop, int64_t start, int64_t end) { return loop.start == start && loop.end == end; };
  const int64_t length = 1000000;
  CHECK(is(LoopOf({}, length), 0, length));
  CHECK(is(LoopOf({"TITLE=x", "LOOPSTART=1000", "LOOPLENGTH=500000"}, length), 1000, 501000));
  CHECK(is(LoopOf({"loopstart=1000", "LoopEnd=900000"}, length), 1000, 900000));
  CHECK(is(LoopOf({"LOOPSTART=0", "LOOPLENGTH=1000000"}, length), 0, length));
  CHECK(is(LoopOf({"LOOPSTART=1000"}, length), 0, length));                        // half a loop
  CHECK(is(LoopOf({"LOOPSTART=1000", "LOOPLENGTH=1000000"}, length), 0, length));  // past the end
  CHECK(is(LoopOf({"LOOPSTART=1000", "LOOPLENGTH=10"}, length), 0, length));       // a buzz
  CHECK(is(LoopOf({"LOOPSTART=5000", "LOOPEND=4000"}, length), 0, length));
  CHECK(is(LoopOf({"LOOPSTART=abc", "LOOPLENGTH=5000"}, length), 0, length));
  CHECK(is(LoopOf({"LOOPSTART=99999999999999999999", "LOOPLENGTH=5000"}, length), 0, length));
}

void Rates() {
  std::vector<int16_t> in(2 * 48000), out;
  for (size_t i = 0; i < in.size(); ++i) in[i] = int16_t(i * 7);
  Resampler same(kRate);
  same.Add(in.data(), 1000, out);
  CHECK(out.size() == 2000 && std::equal(out.begin(), out.end(), in.begin()));

  for (const int rate : {48000, 32000, 22050, 96000}) {
    in.resize(size_t(rate) * 2);
    for (int i = 0; i < rate; ++i) {
      in[size_t(i) * 2] = int16_t(std::lround(20000 * std::sin(6.283185307179586 * 500 * i / rate)));
      in[size_t(i) * 2 + 1] = int16_t(-in[size_t(i) * 2]);
    }
    out.clear();
    Resampler whole(rate);
    whole.Add(in.data(), size_t(rate), out);
    CHECK(std::abs(int(out.size() / 2) - kRate) <= 2);  // a second stays a second
    // A 500 Hz tone stays one (two source frames late).
    double worst = 1e9;
    for (int delay = 0; delay <= 8; ++delay) {
      const double shift = delay * 0.25 / rate;
      double most = 0;
      for (int i = 1000; i < 40000; ++i)
        most = std::max(most, std::abs(out[size_t(i) * 2] -
                                       20000 * std::sin(6.283185307179586 * 500 * (double(i) / kRate - shift))));
      worst = std::min(worst, most);
    }
    CHECK(worst < 100);
    bool mirrored = true;
    for (size_t i = 0; i < out.size(); i += 2) mirrored = mirrored && std::abs(out[i] + out[i + 1]) <= 1;
    CHECK(mirrored);
    // In pieces: the same frames, never more than announced.
    Resampler pieces(rate);
    std::vector<int16_t> joined;
    for (size_t at = 0; at < size_t(rate);) {
      const size_t count = std::min<size_t>(size_t(rate) - at, 777), before = joined.size() / 2;
      pieces.Add(in.data() + at * 2, count, joined);
      CHECK(joined.size() / 2 - before <= pieces.MostFrom(count));
      at += count;
    }
    CHECK(joined == out);
  }
  Resampler loud(48000);  // full scale steps don't wrap around
  const int16_t step[] = {-32768, 32767, -32768, 32767, 32767, -32768, 32767, -32768, 32767, -32768};
  out.clear();
  loud.Add(step, 5, out);
  bool up = false;  // left goes from -32768 to 32767 once
  for (size_t i = 0; i + 1 < out.size(); i += 2) {
    CHECK(out[i] > 0 || !up);
    up = up || out[i] > 0;
    CHECK(std::abs(int(out[i]) + int(out[i + 1]) + 1) <= 1);
  }
  CHECK(up);
}

void Buffer() {
  Ring ring(1000);
  std::vector<int16_t> block(1400), got(2000);
  CHECK(ring.Read(got.data(), 10) == 0 && ring.Free() == 1000);
  std::thread writer([&] {
    int16_t next = 0;
    for (int64_t written = 0; written < 300000;) {
      const size_t count = std::min<size_t>(ring.Free(), 700);
      for (size_t i = 0; i < count; ++i, ++next) { block[i * 2] = next; block[i * 2 + 1] = int16_t(~next); }
      ring.Write(block.data(), count);
      written += int64_t(count);
      if (!count) std::this_thread::yield();
    }
  });
  int16_t next = 0;
  bool good = true;
  for (int64_t read = 0; read < 300000;) {
    const size_t count = ring.Read(got.data(), 333);
    for (size_t i = 0; i < count; ++i, ++next) good = good && got[i * 2] == next && got[i * 2 + 1] == int16_t(~next);
    read += int64_t(count);
    if (!count) std::this_thread::yield();
  }
  writer.join();
  CHECK(good);
}

// The first `count` frames a stream gives, or what it gave when it failed or took over ten seconds.
std::vector<int16_t> Take(Stream& stream, size_t count) {
  std::vector<int16_t> all, block(2 * 4608);
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (all.size() < count * 2 && std::chrono::steady_clock::now() < until) {
    const bool failed = stream.Failed();
    const size_t got = stream.Read(block.data(), std::min<size_t>(4608, count - all.size() / 2));
    all.insert(all.end(), block.begin(), block.begin() + std::ptrdiff_t(got * 2));
    if (!got && failed) break;
    if (!got) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return all;
}
void Streams() {
  const auto counter = [](auto... values) {
    return [=](std::string&) -> std::unique_ptr<Decoder> { return std::make_unique<Counter>(values...); };
  };
  const auto follows = [](const std::vector<int16_t>& frames, int64_t start, int64_t end) {
    int64_t at = 0;
    for (size_t i = 0; i < frames.size(); i += 2) {
      if (frames[i] != int16_t(uint16_t(at)) || frames[i + 1] != int16_t(uint16_t(~at))) return false;
      if (++at == end) at = start;
    }
    return true;
  };
  {
    Stream stream(counter(kRate, int64_t(200000), std::vector<std::string>{"LOOPSTART=50000", "LOOPLENGTH=100000"}));
    const auto frames = Take(stream, 600000);
    CHECK(frames.size() == 1200000 && follows(frames, 50000, 150000) && stream.Wrapped() && !stream.Failed());
  }
  {
    Stream stream(counter(kRate, int64_t(30000)));
    const auto frames = Take(stream, 100000);
    CHECK(frames.size() == 200000 && follows(frames, 0, 30000));
  }
  {  // a preview: two seconds of a longer file, its loop tags not used
    Stream stream(counter(kRate, int64_t(500000), std::vector<std::string>{"LOOPSTART=50000", "LOOPLENGTH=100000"}), 2);
    const auto frames = Take(stream, 200000);
    CHECK(frames.size() == 400000 && follows(frames, 0, 2 * kRate));
  }
  {  // damaged after 40000 frames: it goes on from the start
    Stream stream(counter(kRate, int64_t(200000), std::vector<std::string>{}, int64_t(40000)));
    const auto frames = Take(stream, 100000);
    CHECK(frames.size() == 200000 && follows(frames, 0, 40000));
  }
  {  // nothing in it
    Stream stream(counter(kRate, int64_t(200000), std::vector<std::string>{}, int64_t(0)));
    CHECK(Take(stream, 1000).empty() && stream.Failed() && !stream.Error().empty());
  }
  {
    Stream stream([](std::string& error) -> std::unique_ptr<Decoder> { error = "gone"; return nullptr; });
    CHECK(Take(stream, 1000).empty() && stream.Failed() && stream.Error() == "gone");
  }
  {
    Stream stream([](std::string&) -> std::unique_ptr<Decoder> { throw std::runtime_error("thrown"); });
    CHECK(Take(stream, 1000).empty() && stream.Error() == "thrown");
  }
  {
    Stream stream(counter(48000, int64_t(48000)));
    CHECK(Take(stream, 88200).size() == 176400);
  }
  // Ending one never waits for its thread, even while that opens a file.
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < 20; ++i)
    Stream stream([](std::string&) -> std::unique_ptr<Decoder> {
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      return std::make_unique<Counter>(kRate, 1000000);
    });
  CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
  std::this_thread::sleep_for(std::chrono::milliseconds(400));
}

// OGG files the decoder must not get: damaged, cut short, or with a codebook that has no codes in use.
void OggFiles() {
  struct Bits {
    std::vector<uint8_t> bytes;
    int used = 0;
    void Put(uint32_t value, int count) {
      for (int i = 0; i < count; ++i, ++used) {
        if (used % 8 == 0) bytes.push_back(0);
        bytes.back() |= uint8_t((value >> i & 1) << (used % 8));
      }
    }
  };
  const auto setup = [](bool codes) {  // one sparse codebook: 1 dimension, 8 entries, two in use or none
    Bits bits;
    for (const char c : std::string("\5vorbis")) bits.Put(uint8_t(c), 8);
    bits.Put(0, 8);
    bits.Put(0x564342, 24), bits.Put(1, 16), bits.Put(8, 24), bits.Put(0, 1), bits.Put(1, 1);
    for (int i = 0; i < 8; ++i) {
      const bool used = codes && i < 2;
      bits.Put(used, 1);
      if (used) bits.Put(0, 5);
    }
    bits.Put(0, 4);
    return bits.bytes;
  };
  const auto page = [](std::vector<std::vector<uint8_t>> packets, uint8_t flags) {
    std::vector<uint8_t> out(27);
    std::memcpy(out.data(), "OggS", 4);
    out[5] = flags;
    for (const auto& packet : packets) {
      for (size_t left = packet.size();; left -= 255) {
        out.push_back(uint8_t(std::min<size_t>(left, 255)));
        if (left < 255) break;
      }
    }
    out[26] = uint8_t(out.size() - 27);
    for (const auto& packet : packets) out.insert(out.end(), packet.begin(), packet.end());
    const uint32_t sum = OggChecksum(out);
    for (int i = 0; i < 4; ++i) out[size_t(22 + i)] = uint8_t(sum >> i * 8);
    return out;
  };
  // The comment packet: who made the encoder, how many comments, one comment and the room it says it takes.
  const auto comments = [](uint32_t vendor, uint32_t count, uint32_t length) {
    std::vector<uint8_t> out;
    for (const char c : std::string("\3vorbis")) out.push_back(uint8_t(c));
    const auto word = [&](uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(uint8_t(v >> i * 8)); };
    word(vendor), out.insert(out.end(), 4, 'v'), word(count), word(length), out.insert(out.end(), 580, 'c');
    out.push_back(1);
    return out;
  };
  const auto file = [&](bool codes, std::vector<uint8_t> second = {}) {
    if (second.empty()) second = comments(4, 1, 580);
    auto out = page({std::vector<uint8_t>(30, 1)}, 2);
    for (const auto& more : {page({second, setup(codes)}, 0), page({std::vector<uint8_t>(255, 9)}, 4)})
      out.insert(out.end(), more.begin(), more.end());
    return out;
  };
  const auto good = file(true);
  CHECK(!OggProblem(good));
  CHECK(OggProblem(file(false)) == "a codebook without codes");
  CHECK(!OggProblem(file(true, comments(4, 0, 0))));
  for (const auto& bad : {comments(0x7FFFFF00, 1, 580), comments(4, 0x0FFFFFFF, 580), comments(4, 1, 0x7FFFFF00), comments(4, 2, 580)})
    CHECK(OggProblem(file(true, bad)) == "damaged comments");
  for (size_t i = 0; i < good.size(); ++i) {  // any one byte changed, or the file cut anywhere
    auto bad = good;
    bad[i] ^= 0x10;
    CHECK(OggProblem(bad).has_value());
    // (Cut between the second and the third page it is a shorter file, but a whole one.)
    const bool whole = i > 100 && i + 4 <= good.size() && std::memcmp(good.data() + i, "OggS", 4) == 0;
    CHECK(OggProblem(std::span(good).first(i)).has_value() != whole);
  }
  auto tagged = good;
  tagged.insert(tagged.end(), 40, 'T');
  CHECK(!OggProblem(tagged));
}

// Numbers and text of a made-up file, little-endian.
struct Writer {
  std::vector<uint8_t> all;
  Writer& Number(uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) all.push_back(uint8_t(value >> 8 * i));
    return *this;
  }
  Writer& Text(std::string_view text) { all.insert(all.end(), text.begin(), text.end()); return *this; }
  Writer& Add(const std::vector<uint8_t>& bytes) { all.insert(all.end(), bytes.begin(), bytes.end()); return *this; }
};

// A disc image with its root folder in sector 40 and the folder "SOUND" in 41; the file system starts at `start`.
struct Disc {
  struct Item { std::string name; uint32_t sector, size; bool folder = false; uint16_t left = 0, right = 0; };
  uint64_t start = 0;
  std::vector<uint8_t> part = std::vector<uint8_t>(60 * 2048);  // from there on
  explicit Disc(uint64_t at = 0) : start(at) {
    std::memcpy(&part[0x10000], "MICROSOFT*XBOX*MEDIA", 20), std::memcpy(&part[0x10000 + 2028], "MICROSOFT*XBOX*MEDIA", 20);
    part[0x10000 + 20] = 40, part[0x10000 + 24] = 200;
    std::fill(part.begin() + 40 * 2048, part.begin() + 42 * 2048, uint8_t(0xFF));
    Put(40, 0, {"default.xbe", 50, 3000, false, 10, 20});
    Put(40, 10, {"Common", 42, 0, true});
    Put(40, 20, {"SOUND", 41, 300, true});
    Put(41, 0, {"08_Radiation.wma", 45, 5000, false, 10, 30});
    Put(41, 10, {"01_Splash_wave.wma", 48, 2048});
    Put(41, 30, {"SEL_08_Radiation.wma", 49, 1, false, 0, 40});
    Put(41, 40, {"more", 42, 0, true});
  }
  // An entry `word` words into the folder in `sector`.
  void Put(uint32_t sector, uint32_t word, const Item& item) {
    Writer w;
    w.Number(item.left, 2).Number(item.right, 2).Number(item.sector, 4).Number(item.size, 4);
    w.Number(item.folder ? 0x10 : 0x80, 1).Number(item.name.size(), 1).Text(item.name);
    std::copy(w.all.begin(), w.all.end(), part.begin() + ptrdiff_t(sector * 2048 + word * 4));
  }
  // What is wrong with it, without its last `cut` bytes.
  std::string Read(std::vector<DiscFile>& files, int& outside, uint64_t cut = 0) const {
    DiscImage image;
    image.size = start + part.size() - cut;
    image.read = [&](uint64_t at, uint8_t* to, size_t size) {
      const bool inside = at <= image.size && size <= image.size - at;
      CHECK(inside);
      for (size_t i = 0; inside && i < size; ++i) to[i] = at + i < start ? uint8_t(0) : part[size_t(at + i - start)];
      return inside;
    };
    return ReadDiscFolder(image, "Sound", files, outside).value_or("");
  }
};
void Discs() {
  const std::string none = "it isn't an original Xbox disc image", damaged = "it is cut off or damaged", no_folder = "it has no folder Sound";
  std::vector<DiscFile> files;
  int outside = 0;
  for (const uint64_t start : {uint64_t(0), uint64_t(0x18300000)}) {
    CHECK(Disc(start).Read(files, outside).empty() && files.size() == 3 && outside == 0);
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.at < b.at; });
    CHECK(files[0].name == "08_Radiation.wma" && files[0].at == start + 45 * 2048 && files[0].size == 5000);
    CHECK(files[1].name == "01_Splash_wave.wma" && files[2].name == "SEL_08_Radiation.wma" && files[2].size == 1);
  }
  CHECK(Disc(0x1000).Read(files, outside) == none);  // (it starts nowhere known)
  for (const uint64_t left : {0, 100, 0x10000, 0x10400}) CHECK(Disc().Read(files, outside, 60 * 2048 - left) == none);
  Disc half;
  half.part[0x10000 + 2030] = 0;
  CHECK(half.Read(files, outside) == none);
  // Cut off in the folders: nothing can be read. Behind them: the files that lie there are missing.
  CHECK(Disc().Read(files, outside, 60 * 2048 - 41 * 2048 - 100) == damaged);
  CHECK(Disc().Read(files, outside, 60 * 2048 - 45 * 2048).empty() && files.empty() && outside == 3);
  CHECK(Disc().Read(files, outside, 60 * 2048 - 49 * 2048).empty() && files.size() == 2 && outside == 1);
  const auto changed = [&](auto change) {
    Disc disc;
    change(disc);
    return disc.Read(files, outside);
  };
  CHECK(changed([](Disc& d) { d.Put(40, 20, {"Sounds", 41, 300, true}); }) == no_folder);
  CHECK(changed([](Disc& d) { d.Put(40, 20, {"Sound", 41, 300}); }) == no_folder);     // (a file)
  CHECK(changed([](Disc& d) { d.part[0x10000 + 24] = 0; }) == no_folder);              // (an empty root)
  CHECK(changed([](Disc& d) { d.Put(40, 20, {"Sound", 41, 0, true}); }).empty() && files.empty());
  // Folders that end inside an entry, are too large or lie elsewhere; branches and names that leave them.
  for (const auto& bad : {Disc::Item{"Sound", 41, 125, true}, Disc::Item{"Sound", 41, 29, true}, Disc::Item{"Sound", 41, 13, true},
                          Disc::Item{"Sound", 41, 0x7FFFFFFF, true}, Disc::Item{"Sound", 0xFFFFFFFF, 300, true}})
    CHECK(changed([&](Disc& d) { d.Put(40, 20, bad); }) == damaged);
  CHECK(changed([](Disc& d) { d.Put(41, 0, {"08_Radiation.wma", 45, 5000, false, 10, 0xFFF0}); }) == damaged);
  CHECK(changed([](Disc& d) { d.part[41 * 2048 + 40 * 4 + 13] = 255; }) == damaged);
  // A tree that leads back into itself ends; a file in an impossible place is only counted.
  CHECK(changed([](Disc& d) { d.Put(41, 10, {"01_Splash_wave.wma", 48, 2048, false, 30, 10}); }).empty() && files.size() == 3);
  CHECK(changed([](Disc& d) { d.Put(41, 10, {"01_Splash_wave.wma", 0xFFFFFFFF, 0xFFFFFFFF}); }).empty() && files.size() == 2 && outside == 1);
  // Any bytes in the folders: no read outside (checked in Read), no endless walk.
  std::mt19937 random(2);
  for (int n = 0; n < 3000; ++n) {
    Disc disc;
    for (int i = 0, changes = 1 + int(random() % 6); i < changes; ++i)
      disc.part[(random() % 2 ? 40 : 41) * 2048 + random() % 200] = uint8_t(random());
    disc.Read(files, outside);
    for (const auto& file : files) CHECK(file.at <= disc.part.size() && file.size <= disc.part.size() - file.at);
  }
}

// A WMA file: two packets with one payload each, or in pieces with a second stream's between them. Its music isn't any.
struct Asf {
  uint32_t packet = 200, block = 64, packets = 2, format_size = 28, codec = 0x161, channels = 2, rate = 44100;
  uint32_t flags = 1, spread = 1, extra = 10;
  bool pieces = false, silence = false;
  static std::vector<uint8_t> Name(const char* hex) {
    std::vector<uint8_t> name;
    for (int i = 0; i < 16; ++i) name.push_back(uint8_t(std::strtol(std::string(hex + i * 2, 2).c_str(), nullptr, 16)));
    return name;
  }
  static std::vector<uint8_t> Object(const char* name, const Writer& inside) {
    return Writer().Add(Name(name)).Number(inside.all.size() + 24, 8).Add(inside.all).all;
  }
  static std::vector<uint8_t> Music(int which) {
    std::vector<uint8_t> music(64);
    for (int i = 0; i < 64; ++i) music[size_t(i)] = uint8_t(which * 64 + i + 1);
    return music;
  }
  std::vector<uint8_t> File() const {
    Writer about, stream, header, data;
    about.Add(std::vector<uint8_t>(32)).Number(packets, 8).Add(std::vector<uint8_t>(28)).Number(packet, 4).Number(packet, 4).Number(0, 4);
    stream.Add(Name("409E69F84D5BCF11A8FD00805F5C442B")).Add(Name("50CDC3BF8F61CF118BB200AA00B4E220")).Number(0, 8);
    stream.Number(format_size, 4).Number(8, 4).Number(flags, 2).Number(0, 4);
    stream.Number(codec, 2).Number(channels, 2).Number(rate, 4).Number(16000, 4).Number(block, 2).Number(16, 2).Number(extra, 2);
    stream.Number(0x8800, 4).Number(0xF, 2).Number(0, 4);
    stream.Number(spread, 1).Number(block, 2).Number(block, 2).Number(1, 2).Number(0, 1);
    header.Number(3, 4).Number(0x0201, 2).Add(Object("00000000000000000000000000000001", Writer().Number(7, 3)));
    header.Add(Object("A1DCAB8C47A9CF118EE400C00C205365", about)).Add(Object("9107DCB7B7A9CF118EE600C00C205365", stream));
    data.Add(std::vector<uint8_t>(26));
    for (int i = 0; i < 2; ++i) {
      auto music = Music(i);
      if (silence) music.assign(64, 0), music[0] = uint8_t(i * 16 + 6);  // (a number, 6 pieces of music, all without sound)
      Writer p;
      const auto payload = [&](uint32_t from, int at, int size) {
        p.Number(from, 1).Number(uint64_t(i), 1).Number(uint64_t(at), 4).Number(8, 1).Number(64, 4).Number(0, 4);
        if (pieces) p.Number(uint64_t(size), 2);
        p.Add({music.begin() + at, music.begin() + at + size});
      };
      p.Number(0x82, 1).Number(0, 2).Number(pieces ? 9 : 8, 1).Number(0x5D, 1).Number(0, 1).Number(0, 6);
      if (pieces) p.Number(0x83, 1), payload(0x81, 0, 40), payload(2, 0, 9), payload(0x81, 40, 24);
      else payload(0x81, 0, 64);
      p.all[5] = uint8_t(200 - p.all.size());  // (how much of the packet isn't used)
      p.all.resize(200);
      data.Add(p.all);
    }
    return Writer().Add(Object("3026B2758E66CF11A6D900AA0062CE6C", header)).Add(Object("3626B2758E66CF11A6D900AA0062CE6C", data)).all;
  }
};
void AsfFiles() {
  auto music = Asf::Music(0);
  const auto second = Asf::Music(1);
  music.insert(music.end(), second.begin(), second.end());
  for (const bool pieces : {false, true}) {
    Asf asf;
    asf.pieces = pieces;
    AsfAudio audio;
    const auto good = asf.File();
    CHECK(!ReadAsf(good, audio) && audio.blocks == music && audio.block == 64 && audio.channels == 2 && audio.rate == 44100);
    CHECK(audio.bits_a_second == 128000 && audio.extra.size() == 10 && audio.extra[4] == 0xF);
    auto longer = good;  // (something behind the music)
    longer.insert(longer.end(), 50, 'x');
    CHECK(!ReadAsf(longer, audio) && audio.blocks == music);
    // Cut anywhere: refused. (Each a copy of just that size, for a memory checker to see a read behind it.)
    for (size_t size = 0; size < good.size(); ++size)
      CHECK(ReadAsf(std::vector<uint8_t>(good.begin(), good.begin() + ptrdiff_t(size)), audio).has_value());
    // Every byte with a few other values, then several at once: an answer, never more music than there is, and a decoder
    // that gets such a file gives something or nothing, but ends.
    std::mt19937 random(3);
    const size_t each = good.size() * 5;
    for (size_t i = 0; i < each + 20000; ++i) {
      auto bad = good;
      if (i < each) bad[i / 5] = std::array<uint8_t, 5>{0, 1, 0x7F, 0x80, 0xFF}[i % 5];
      else for (int k = 0; k < 4; ++k) bad[random() % bad.size()] = uint8_t(random());
      AsfAudio out;
      const bool read = !ReadAsf(bad, out);
      CHECK(!read || (out.block && out.blocks.size() % out.block == 0 && out.blocks.size() < bad.size() && out.extra.size() >= 6));
      std::string error;
      const auto decoder = i % 4 ? nullptr : OpenWma(std::move(bad), error);
      int16_t frames[512];
      for (int k = 0; decoder && k < 100 && decoder->Read(frames, 256); ++k) {}
    }
  }
  const auto with = [](auto change) {
    Asf asf;
    change(asf);
    AsfAudio audio;
    return ReadAsf(asf.File(), audio).value_or("");
  };
  CHECK(with([](Asf& a) { a.codec = 0x162; }) == "not an ordinary WMA file");
  CHECK(with([](Asf& a) { a.flags = 0x8001; }) == "a protected file");
  CHECK(with([](Asf& a) { a.spread = 2; }) == "its music is stored in another order");
  CHECK(with([](Asf& a) { a.flags = 5; }) == "no music in it");  // (the packets are another stream's)
  CHECK(with([](Asf& a) { a.block = 50; }) == "a part of its music is missing");
  CHECK(with([](Asf& a) { a.packets = 3; }) == "cut short");
  CHECK(with([](Asf& a) { a.packets = 0; }) == "no music in it");
  for (const auto change : {+[](Asf& a) { a.format_size = 20; }, +[](Asf& a) { a.format_size = 1000; }, +[](Asf& a) { a.extra = 11; }})
    CHECK(with(change) == "a damaged header");
  for (const auto change : {+[](Asf& a) { a.channels = 6; }, +[](Asf& a) { a.channels = 0; }, +[](Asf& a) { a.rate = 96000; },
                            +[](Asf& a) { a.block = 0; }, +[](Asf& a) { a.block = 40000; }, +[](Asf& a) { a.extra = 4; }})
    CHECK(with(change) == "an unusable format");
  for (const uint32_t size : {0u, 15u, 0x200000u}) CHECK(with([&](Asf& a) { a.packet = size; }) == "unusable packets");
  // The decoder gives as much as Length says, again after a jump back, and the rest after one into the middle.
  std::string error;
  Asf silent;
  silent.silence = true;
  if (const auto decoder = CanDecodeWma() ? OpenWma(silent.File(), error) : nullptr) {
    CHECK(decoder->Rate() == 44100 && decoder->Length() == 10 * 2048);
    std::vector<int16_t> frames(2 * 30000);
    for (const int64_t from : {0, 0, 5000, 10 * 2048}) {
      std::fill(frames.begin(), frames.end(), int16_t(1));
      CHECK(decoder->Seek(from) && decoder->Read(frames.data(), 30000) == size_t(10 * 2048 - from));
      CHECK(std::count(frames.begin(), frames.end(), int16_t(0)) == 2 * (10 * 2048 - from) && decoder->Read(frames.data(), 1) == 0);
    }
    CHECK(!decoder->Seek(-1) && !decoder->Seek(10 * 2048 + 1));
  } else {
    CHECK(!CanDecodeWma());
  }
  CHECK(!OpenWma(std::vector<uint8_t>(5000, 0x55), error) && error == (CanDecodeWma() ? "not a Windows Media file" : kNoWmaDecoder));
}

// An ADX file with any scales and numbers, and what it must sound like by the format's rules, worked out step by step.
struct AdxFile {
  int version = 4, channels = 2, rate = 44100, cutoff = 500, encoding = 3, flags = 0, block = 18, bits = 4;
  uint32_t length = 100000, loop = 0, loop_start = 0, loop_end = 0, sound = 2048;
  uint32_t blocks = (length + 31) / 32;
  uint32_t end_after = 0xFFFFFFFF;  // blocks a channel: the end's mark there
  static void Big(std::vector<uint8_t>& to, size_t at, uint32_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) to[at + size_t(i)] = uint8_t(value >> 8 * (bytes - 1 - i));
  }
  std::vector<uint8_t> File(std::vector<int16_t>* sounds = nullptr) const {
    std::vector<uint8_t> out(sound);
    Big(out, 0, 0x8000, 2), Big(out, 2, sound - 4, 2), Big(out, 4, uint32_t(encoding), 1), Big(out, 5, uint32_t(block), 1);
    Big(out, 6, uint32_t(bits), 1), Big(out, 7, uint32_t(channels), 1), Big(out, 8, uint32_t(rate), 4), Big(out, 12, length, 4);
    Big(out, 16, uint32_t(cutoff), 2), Big(out, 18, uint32_t(version), 1), Big(out, 19, uint32_t(flags), 1);
    const size_t at = version == 3 ? 0x18 : 0x24;
    if (sound >= at + 26) Big(out, at, loop, 4), Big(out, at + 4, loop_start, 4), Big(out, at + 12, loop_end, 4);
    std::memcpy(&out[sound - 6], "(c)CRI", 6);
    const double z = std::cos(6.283185307179586 * cutoff / rate), a = std::sqrt(2.0) - z, b = std::sqrt(2.0) - 1;
    const double c = (a - std::sqrt((a + b) * (a - b))) / b;
    const int64_t first = std::llround(c * 8192), second = std::llround(c * c * -4096);
    std::mt19937 random(7);
    int64_t last[3] = {}, older[3] = {};
    for (uint32_t n = 0; n < blocks; ++n) {
      const size_t from = sounds ? sounds->size() : 0;
      if (sounds) sounds->resize(from + 64);
      for (int channel = 0; channel < channels; ++channel) {
        const uint32_t scale = n % 50 == 49 ? random() % 4096 : random() % 200;  // (loud now and then)
        out.push_back(uint8_t(scale >> 8 | (n >= end_after ? 0x80 : 0))), out.push_back(uint8_t(scale));
        for (int i = 0; i < 32; ++i) {
          const int number = int(random() % 16) - 8;
          if (i % 2) out.back() |= uint8_t(number & 15);
          else out.push_back(uint8_t((number & 15) << 4));
          const int64_t guess = first * last[channel] + second * older[channel];
          const int64_t sample = std::clamp<int64_t>(int64_t(number) * (scale + 1) + int64_t(std::floor(double(guess) / 4096)), -32768, 32767);
          older[channel] = last[channel], last[channel] = sample;
          if (!sounds) continue;
          (*sounds)[from + size_t(i) * 2 + size_t(channel)] = int16_t(sample);
          if (channels == 1) (*sounds)[from + size_t(i) * 2 + 1] = int16_t(sample);
        }
      }
    }
    if (sounds) sounds->resize(std::min<size_t>(sounds->size(), std::min<size_t>(length, size_t(end_after) * 32) * 2));
    return out;
  }
};
// The next `count` frames, asked for in pieces of odd sizes.
std::vector<int16_t> Frames(Decoder& decoder, size_t count) {
  std::vector<int16_t> all, piece(2 * 1000);
  for (size_t size = 1; all.size() < count * 2; size = size * 7 % 997 + 1) {
    const size_t got = decoder.Read(piece.data(), std::min(size, count - all.size() / 2));
    if (!got) break;
    all.insert(all.end(), piece.begin(), piece.begin() + ptrdiff_t(got * 2));
  }
  return all;
}
void AdxFiles() {
  std::string error;
  {  // by hand: the factors at 44100 and 500 Hz are 7334 and -3283
    AdxFile short_one;
    short_one.channels = 1, short_one.length = 5, short_one.blocks = 1;
    auto file = short_one.File();
    const uint8_t block[] = {0, 99, 0x3E, 0x08, 0x70};  // 100 * 3, -2, 0, -8, 7
    std::copy(std::begin(block), std::end(block), file.begin() + 2048);
    const auto decoder = OpenAdx(file, error);
    CHECK(decoder && decoder->Length() == 5 && decoder->Rate() == 44100 && decoder->Comments().empty());
    const auto frames = decoder ? Frames(*decoder, 10) : std::vector<int16_t>();
    CHECK(frames == std::vector<int16_t>({300, 300, 337, 337, 362, 362, -422, -422, -346, -346}));
  }
  for (const int version : {3, 4})
    for (const int channels : {1, 2}) {
      AdxFile adx;
      adx.version = version, adx.channels = channels, adx.length = 99999;
      adx.loop = 1, adx.loop_start = 50001, adx.loop_end = 99990;
      std::vector<int16_t> sounds;
      const auto file = adx.File(&sounds);
      const auto decoder = OpenAdx(file, error);
      CHECK(decoder && decoder->Length() == 99999);
      if (!decoder) continue;
      CHECK(Frames(*decoder, 200000) == sounds && decoder->Read(sounds.data(), 1) == 0);
      // Jumps to anywhere, also before anything is decoded, and past the end.
      const auto fresh = OpenAdx(file, error);
      std::mt19937 random(5);
      for (int n = 0; n < 300; ++n) {
        const int64_t to = n == 0 ? 90000 : n == 1 ? 99999 : n == 2 ? 0 : n == 3 ? 32768 : int64_t(random() % 100000);
        const size_t count = std::min<size_t>(random() % 3000, size_t(99999 - to));
        CHECK(fresh->Seek(to));
        const auto got = Frames(*fresh, count);
        CHECK(got.size() == count * 2 && std::equal(got.begin(), got.end(), sounds.begin() + ptrdiff_t(to * 2)));
      }
      CHECK(!fresh->Seek(-1) && !fresh->Seek(100000));
      // The loop, as the game gets it: behind its last sample comes its first, without one too many or too few.
      const auto loop = LoopOf(decoder->Comments(), decoder->Length());
      CHECK(loop.start == 50001 && loop.end == 99990);
      Stream stream([&](std::string& why) { return OpenAdx(file, why); });
      auto wanted = std::vector<int16_t>(sounds.begin(), sounds.begin() + 99990 * 2);
      for (int i = 0; i < 2; ++i) wanted.insert(wanted.end(), sounds.begin() + 50001 * 2, sounds.begin() + 99990 * 2);
      CHECK(Take(stream, wanted.size() / 2) == wanted && stream.Wrapped() && !stream.Failed());
    }
  {  // without a loop, or with one that can't be: all of it
    AdxFile adx;
    CHECK(OpenAdx(adx.File(), error)->Comments().empty());
    adx.loop = 1, adx.loop_start = 50000, adx.loop_end = 100001;
    const auto decoder = OpenAdx(adx.File(), error);
    const auto loop = LoopOf(decoder->Comments(), decoder->Length());
    CHECK(loop.start == 0 && loop.end == 100000);
    adx.sound = 36;  // (a header with no room for one)
    CHECK(OpenAdx(adx.File(), error) && OpenAdx(adx.File(), error)->Comments().empty());
  }
  {  // louder, without turning over
    AdxFile adx;
    std::vector<int16_t> sounds;
    const auto decoder = OpenAdx(adx.File(&sounds), error, 2);
    for (auto& sample : sounds) sample = int16_t(std::clamp(sample * 2, -32768, 32767));
    CHECK(decoder && Frames(*decoder, 200000) == sounds);
  }
  {  // the end's mark before the length the header gives: that much, and the stream starts again from there
    AdxFile adx;
    adx.end_after = 1500;
    std::vector<int16_t> sounds;
    const auto file = adx.File(&sounds);
    const auto decoder = OpenAdx(file, error);
    CHECK(decoder && sounds.size() == 96000 && Frames(*decoder, 200000) == sounds && !decoder->Seek(60000) && decoder->Seek(5));
    Stream stream([&](std::string& why) { return OpenAdx(file, why); });
    auto wanted = sounds;
    wanted.insert(wanted.end(), sounds.begin(), sounds.end());
    CHECK(Take(stream, 96000) == wanted);
    adx.end_after = 0;
    Stream none([&](std::string& why) { return OpenAdx(adx.File(), why); });
    CHECK(Take(none, 1000).empty() && none.Failed() && none.Error() == "no sound in the file");
  }
  const auto with = [&](auto change) {
    AdxFile adx;
    adx.length = 3000, adx.blocks = 94;
    change(adx);
    error.clear();
    return OpenAdx(adx.File(), error) ? std::string() : error;
  };
  CHECK(with([](AdxFile&) {}).empty());
  for (const int flags : {8, 9}) CHECK(with([&](AdxFile& a) { a.flags = flags; }) == "an encrypted file");
  for (const int encoding : {2, 4, 0x10, 0x11}) CHECK(with([&](AdxFile& a) { a.encoding = encoding; }) == "another kind of ADX file");
  for (const int version : {0, 2, 5, 6}) CHECK(with([&](AdxFile& a) { a.version = version; }) == "another kind of ADX file");
  for (const auto change : {+[](AdxFile& a) { a.channels = 0; }, +[](AdxFile& a) { a.channels = 3; }, +[](AdxFile& a) { a.rate = 0; },
                            +[](AdxFile& a) { a.rate = 96000; }, +[](AdxFile& a) { a.rate = -1; }, +[](AdxFile& a) { a.cutoff = 22050; },
                            +[](AdxFile& a) { a.block = 17; }, +[](AdxFile& a) { a.bits = 5; }})
    CHECK(with(change) == "an unusable format");
  CHECK(with([](AdxFile& a) { a.length = 0; }) == "no music in it");
  for (const uint32_t length : {3009u, 0xFFFFFFFFu}) CHECK(with([&](AdxFile& a) { a.length = length; }) == "cut short");
  // Cut anywhere, and any bytes changed: an answer, never more than the length, never a read outside (for a memory checker).
  AdxFile small;
  small.length = 3000, small.blocks = 94, small.loop = 1, small.loop_end = 3000;
  const auto good = small.File();
  for (size_t size = 0; size < good.size(); ++size)
    CHECK(!OpenAdx(std::vector<uint8_t>(good.begin(), good.begin() + ptrdiff_t(size)), error) && !error.empty());
  std::mt19937 random(4);
  std::vector<int16_t> frames(2 * 4000);
  for (int n = 0; n < 20000; ++n) {
    auto bad = good;
    for (int i = 0, changes = 1 + int(random() % 4); i < changes; ++i)
      bad[random() % 2 ? random() % 64 : random() % bad.size()] = uint8_t(random());
    const auto decoder = OpenAdx(std::move(bad), error);
    if (!decoder) continue;
    CHECK(decoder->Length() > 0 && decoder->Length() <= 94 * 32 * 2);
    size_t all = 0;
    while (const size_t got = decoder->Read(frames.data(), 4000)) all += got;
    CHECK(int64_t(all) <= decoder->Length());
    decoder->Seek(int64_t(random() % 5000)), decoder->Read(frames.data(), 100);
  }
}

// A CRI volume with a few files in an ISO 9660 file system, somewhere in an image.
struct Volume {
  static constexpr size_t kIso = 0x1800, kAt = 5 * 2048;  // in the volume; in the image
  std::vector<uint8_t> all = std::vector<uint8_t>(kIso + 30 * 2048);
  uint32_t folder = 200;
  Volume() {
    std::memcpy(all.data(), "CVMH", 4);
    uint8_t* const about = &all[kIso + 16 * 2048];
    about[0] = 1, std::memcpy(about + 1, "CD001", 5);
    Little(about + 158, 20), Little(about + 166, folder + 2048);
    size_t at = kIso + 20 * 2048;
    at = Put(at, "", 20, 2048, true), at = Put(at, "\1", 20, 2048, true), at = Put(at, "LAST_WAVE_REMIX.ADX;1", 22, 3000);
    Put(at, "MORE", 20, 2048, true);
    Put(kIso + 21 * 2048, "SEL_01SPLASH_W.ADX;1", 24, 4);  // (the folder's second sector: a record never crosses one)
  }
  static void Little(uint8_t* to, uint32_t value) { for (int i = 0; i < 4; ++i) to[i] = uint8_t(value >> 8 * i); }
  size_t Put(size_t at, std::string_view name, uint32_t sector, uint32_t size, bool is_folder = false) {
    const size_t length = (33 + std::max<size_t>(name.size(), 1) + 1) / 2 * 2;
    std::fill_n(&all[at], length, uint8_t(0));
    all[at] = uint8_t(length), all[at + 25] = is_folder ? 2 : 0, all[at + 32] = uint8_t(std::max<size_t>(name.size(), 1));
    Little(&all[at + 2], sector), Little(&all[at + 10], size);
    std::copy(name.begin(), name.end(), all.begin() + ptrdiff_t(at + 33));
    return at + length;
  }
  std::string Read(std::vector<DiscFile>& files, int& outside, uint64_t cut = 0) const {
    DiscImage image;
    image.size = kAt + all.size() - cut;
    image.read = [&](uint64_t at, uint8_t* to, size_t size) {
      const bool inside = at >= kAt && at <= image.size && size <= image.size - at;
      CHECK(inside);
      if (inside) std::copy_n(all.begin() + ptrdiff_t(at - kAt), size, to);
      return inside;
    };
    return ReadCriVolume(image, {"data1.cvm", kAt, all.size() - cut}, files, outside).value_or("");
  }
};
void Volumes() {
  const std::string none = "it has no file system that can be read", damaged = "it is cut off or damaged";
  constexpr size_t kAbout = Volume::kIso + 16 * 2048, kFolder = Volume::kIso + 20 * 2048;
  std::vector<DiscFile> files;
  int outside = 0;
  CHECK(Volume().Read(files, outside).empty() && files.size() == 2 && outside == 0);
  CHECK(files[0].name == "LAST_WAVE_REMIX.ADX" && files[0].size == 3000 && files[0].at == Volume::kAt + Volume::kIso + 22 * 2048);
  CHECK(files[1].name == "SEL_01SPLASH_W.ADX" && files[1].size == 4);
  // Cut: behind the folder the files are missing, before it there is nothing to read.
  CHECK(Volume().Read(files, outside, 8 * 2048).empty() && files.empty() && outside == 2);
  CHECK(Volume().Read(files, outside, 7 * 2048).empty() && files.empty() && outside == 2);
  CHECK(Volume().Read(files, outside, 6 * 2048).empty() && files.size() == 1 && outside == 1);
  CHECK(Volume().Read(files, outside, 9 * 2048) == damaged && Volume().Read(files, outside, 14 * 2048) == none);
  const auto changed = [&](auto change) {
    Volume volume;
    change(volume);
    return volume.Read(files, outside);
  };
  CHECK(changed([](Volume& v) { v.all[0] = 'X'; }) == "it isn't a CRI volume");
  CHECK(changed([](Volume& v) { for (size_t i = kAbout; i < v.all.size(); ++i) v.all[i] ^= 0x5A; }) == none);  // (encrypted)
  CHECK(changed([](Volume& v) { Volume::Little(&v.all[kAbout + 158], 0xFFFFFFFF); }) == damaged);
  CHECK(changed([](Volume& v) { Volume::Little(&v.all[kAbout + 166], 0xFFFFFFFF); }) == damaged);
  CHECK(changed([](Volume& v) { Volume::Little(&v.all[kAbout + 166], 0); }).empty() && files.empty());
  CHECK(changed([](Volume& v) { v.all[kFolder] = 20; }) == damaged);         // a record that is too short
  CHECK(changed([](Volume& v) { v.all[kFolder + 32] = 200; }) == damaged);   // a name longer than its record
  CHECK(changed([](Volume& v) { Volume::Little(&v.all[kAbout + 166], 100); }) == damaged);  // a folder that ends in one
  CHECK(changed([](Volume& v) { v.Put(Volume::kIso + 21 * 2048, "SEL_01SPLASH_F.ADX;1", 0xFFFFFFFF, 0xFFFFFFFF); }).empty() && files.size() == 1 && outside == 1);
  {  // one that says it is larger than the image
    DiscImage image;
    image.size = 1000;
    image.read = [](uint64_t, uint8_t*, size_t) { CHECK(false); return false; };
    CHECK(ReadCriVolume(image, {"x", 0, 1001}, files, outside) == damaged && ReadCriVolume(image, {"x", 2000, 1}, files, outside) == damaged);
    CHECK(ReadCriVolume(image, {"x", 0, 1000}, files, outside) == none);
    image.size = 1 << 20;
    image.read = [](uint64_t, uint8_t*, size_t) { return false; };
    CHECK(ReadCriVolume(image, {"x", 0, 1 << 20}, files, outside) == damaged);
  }
  std::mt19937 random(6);
  for (int n = 0; n < 5000; ++n) {
    Volume volume;
    for (int i = 0, changes = 1 + int(random() % 6); i < changes; ++i) {
      const size_t where = random() % 3;
      volume.all[where == 0 ? kAbout + random() % 200 : where == 1 ? kFolder + random() % 250 : random() % volume.all.size()] = uint8_t(random());
    }
    volume.Read(files, outside);
    for (const auto& file : files)
      CHECK(file.at >= Volume::kAt && file.at <= Volume::kAt + volume.all.size() && file.size <= Volume::kAt + volume.all.size() - file.at);
  }
}

void Placeholders() {
  const auto file = PlaceholderXma();
  const auto word = [&](size_t p) { return uint32_t(file[p]) | uint32_t(file[p + 1]) << 8 | uint32_t(file[p + 2]) << 16 | uint32_t(file[p + 3]) << 24; };
  CHECK(std::memcmp(file.data(), "RIFF", 4) == 0 && word(4) == file.size() - 8 && std::memcmp(file.data() + 8, "WAVE", 4) == 0);
  // The chunks the game's reader asks for, by its own walk: id, size, next at +8 + size.
  std::vector<std::string> found;
  size_t at = 12;
  for (; at + 8 <= file.size(); at += 8 + word(at + 4)) found.emplace_back(file.begin() + std::ptrdiff_t(at), file.begin() + std::ptrdiff_t(at) + 4);
  CHECK(at == file.size() && found == std::vector<std::string>({"fmt ", "data", "seek"}));
  CHECK(file[20] == 0x65 && file[21] == 0x01 && file[28] == 1 && word(36) == uint32_t(kRate) && file[49] == 2);
}

void Menus() {
  const std::vector<uint8_t> other(kMusicSelectSize, 0);
  const std::vector<std::vector<int>> one{MusicListOf(0, {7})};
  bool refused = false;
  try { AddMusicRows(other, one); } catch (const std::exception&) { refused = true; }
  CHECK(refused);
}

// The music select's three lists: whatever the player has, every song once.
void Lists() {
  using List = std::vector<int>;
  const List seven{0, 1, 2, 3, 4, 5, 6};
  for (int list = 0; list < kMusicLists; ++list) CHECK(MusicListOf(list, {}) == seven);
  CHECK(MusicListOf(0, {7, 28}) == List({0, 1, 2, 3, 4, 5, 6, 7, 28}));
  CHECK(MusicListOf(1, {7, 28}) == List({7, 28, 0, 1, 2, 3, 4, 5, 6}));
  CHECK(MusicListOf(2, {7, 28}) == List({28, 7, 0, 1, 2, 3, 4, 5, 6}));
  List every;
  for (int track = kFirstTrack; track < kTracks; ++track) every.push_back(track);
  const auto outrun2 = MusicListOf(1, every), others = MusicListOf(2, every);
  CHECK(outrun2.size() == 30 && outrun2[0] == 7 && outrun2[20] == 27 && outrun2[21] == 28 && outrun2[22] == 29 && outrun2[23] == 0);
  CHECK(others.size() == 30 && others[23] == 0 && others[29] == 6);
  for (size_t i = 0; i < std::size(kDiscSongs); ++i) CHECK(others[i] == kDiscSongs[i].track);
  CHECK(std::set<int>(outrun2.begin(), outrun2.end()).size() == 30 && std::set<int>(others.begin(), others.end()).size() == 30);
}

// The radio's pictures: every added song has one of its own, it fits, and it looks as the game's do.
void Radio() {
  std::set<std::vector<uint8_t>> different;
  std::set<uint32_t> ids;
  for (int track = kFirstTrack; track < kTracks; ++track) {
    const auto name = TitleOf(track).name;
    CHECK(SizeOf(name).complete && SizeOf(name).dots > 0);
    CHECK(ids.insert(TitlePictureOf(track)).second && TitlePictureOf(track) - kTitlePicture < uint32_t(kTracks - kFirstTrack));
    for (const int scale : {1, 2}) {
      const auto art = DrawTitle(name, scale);
      CHECK(art.columns % 32 == 0 && art.width * scale == art.columns && art.rows == kArtHeight * scale);
      CHECK(art.width >= kArtWidth && art.width < kArtWidest + 64 && art.pixels.size() == size_t(art.columns) * size_t(art.rows) * 4);
      const auto alpha = [&](int x, int y) { return int(art.pixels[(size_t(y) * size_t(art.columns) + size_t(x)) * 4]); };
      int light = 0;
      for (int y = 0; y < art.rows; ++y) {
        CHECK(alpha(0, y) <= 20 && alpha(art.columns - 1, y) <= 20);  // (the glow ends inside)
        for (int x = 0; x < art.columns; ++x) {
          const uint8_t* p = &art.pixels[(size_t(y) * size_t(art.columns) + size_t(x)) * 4];
          if (p[0] == 255 && p[1] == 173 && p[2] == 206 && p[3] == 255) {
            ++light;
            CHECK(y >= 7 * scale && y < 35 * scale);
          }
        }
      }
      CHECK(light > 500 * scale * scale);
      if (scale == 2) CHECK(different.insert(art.pixels).second);
    }
  }
  CHECK(SizeOf("I").dots == 3 && SizeOf("II").dots == 7 && SizeOf("I I").dots == 9 && SizeOf("").dots == 0);
  CHECK(SizeOf("Random 0123456789 JQXZ").complete && !SizeOf("A-B").complete && !SizeOf("\xC3\xA9").complete);
  CHECK(DrawTitle("", 2).width >= kArtWidth);
}
int RadioSheet(const char* path, int scale) {
  const int width = 560 * scale, height = (kArtHeight + 7) * scale;
  const int count = kTracks - kFirstTrack;
  std::vector<uint8_t> sheet(size_t(width) * size_t(height) * size_t(count) * 3);
  constexpr int kBack[] = {116, 39, 0};  // the display's blue, as a .tga has it: B, G, R
  for (size_t i = 0; i < sheet.size(); ++i) sheet[i] = uint8_t(kBack[i % 3]);
  for (int track = kFirstTrack; track < kTracks; ++track) {
    const auto art = DrawTitle(TitleOf(track).name, scale);
    for (int y = 0; y < art.rows; ++y)
      for (int x = 0; x < art.columns; ++x) {
        const uint8_t* from = &art.pixels[(size_t(y) * size_t(art.columns) + size_t(x)) * 4];
        uint8_t* to = &sheet[(size_t((track - kFirstTrack) * height + y) * size_t(width) + size_t((width - art.columns) / 2 + x)) * 3];
        for (int c = 0; c < 3; ++c) to[c] = uint8_t((from[3 - c] * from[0] + to[c] * (255 - from[0])) / 255);
      }
  }
  uint8_t header[18] = {0, 0, 2};
  header[12] = uint8_t(width), header[13] = uint8_t(width >> 8);
  header[14] = uint8_t(height * count), header[15] = uint8_t((height * count) >> 8), header[16] = 24, header[17] = 0x20;
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(header), sizeof(header));
  out.write(reinterpret_cast<const char*>(sheet.data()), std::streamsize(sheet.size()));
  return out.good() ? 0 : 1;
}

std::vector<uint8_t> Bytes(const char* path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("the file can't be opened");
  return {std::istreambuf_iterator<char>(in), {}};
}
int Patch(int argc, char** argv) {
  std::vector<int> tracks;
  for (int i = 4; i < argc; ++i) tracks.push_back(std::atoi(argv[i]));
  std::vector<std::vector<int>> lists;
  for (int list = 0; list < kMusicLists; ++list) lists.push_back(MusicListOf(list, tracks));
  const auto script = AddMusicRows(Bytes(argv[2]), lists);
  std::ofstream out(argv[3], std::ios::binary);
  out.write(reinterpret_cast<const char*>(script.data()), std::streamsize(script.size()));
  return out.good() ? 0 : 1;
}
int Ogg(const char* path) {
  std::string error;
  const auto start = std::chrono::steady_clock::now();
  const auto decoder = OpenVorbis(Bytes(path), error);
  if (!decoder) { std::printf("not decoded: %s\n", error.c_str()); return 1; }
  const auto loop = LoopOf(decoder->Comments(), decoder->Length());
  std::vector<int16_t> block(4096 * 2);
  int64_t frames = 0;
  int peak = 0;
  while (const size_t got = decoder->Read(block.data(), 4096)) {
    for (size_t i = 0; i < got * 2; ++i) peak = std::max(peak, std::abs(int(block[i])));
    frames += int64_t(got);
  }
  const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  std::printf("%d Hz, %lld frames of %lld (%.2f s), loop %lld-%lld, peak %d, decoded in %.2f s\n", decoder->Rate(),
              static_cast<long long>(frames), static_cast<long long>(decoder->Length()), double(frames) / decoder->Rate(),
              static_cast<long long>(loop.start), static_cast<long long>(loop.end), peak, took);
  return frames == decoder->Length() && decoder->Seek(loop.start) && decoder->Read(block.data(), 4096) ? 0 : 1;
}
// The decoded music as a WAV file, to compare a recording of the game with (test_sound.h).
int WriteWav(Decoder* decoder, const char* to) {
  std::FILE* out = decoder ? std::fopen(to, "wb") : nullptr;
  if (!out) return 1;
  const auto word = [&](uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) std::fputc(int(v >> (8 * i) & 255), out); };
  const uint32_t data = uint32_t(decoder->Length() * 4), rate = uint32_t(decoder->Rate());
  std::fputs("RIFF", out), word(data + 36, 4), std::fputs("WAVEfmt ", out), word(16, 4), word(1, 2), word(2, 2);
  word(rate, 4), word(rate * 4, 4), word(4, 2), word(16, 2), std::fputs("data", out), word(data, 4);
  std::vector<int16_t> block(4096 * 2);
  while (const size_t got = decoder->Read(block.data(), 4096)) std::fwrite(block.data(), 4, got, out);
  return std::fclose(out);
}
int Wav(const char* path, const char* to) {
  std::string error;
  return WriteWav(OpenVorbis(Bytes(path), error).get(), to);
}
// The songs of a real OutRun 2 disc image: found, whole, and how long they take.
int DiscSongs(const char* path, const char* to) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  DiscImage image;
  image.size = in ? uint64_t(std::streamoff(in.tellg())) : 0;
  image.read = [&](uint64_t at, uint8_t* bytes, size_t size) {
    in.clear(), in.seekg(std::streamoff(at));
    return bool(in.read(reinterpret_cast<char*>(bytes), std::streamsize(size)));
  };
  std::vector<DiscFile> files;
  int outside = 0, found = 0;
  auto problem = ReadDiscFolder(image, "media", files, outside);
  if (!problem) {
    std::erase_if(files, [](const DiscFile& file) { return file.name != "data1.cvm"; });
    problem = files.empty() ? "no volume" : ReadCriVolume(image, DiscFile(files[0]), files, outside);
  }
  if (problem) return std::printf("%s\n", problem->c_str()), 1;
  for (const auto& file : files) {
    const auto [song, preview] = UseOfDiscFile(file.name);
    if (!song) continue;
    auto start = std::chrono::steady_clock::now();
    const auto took = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); };
    std::vector<uint8_t> bytes(file.size);
    if (!image.read(file.at, bytes.data(), bytes.size())) return std::printf("%s can't be read\n", file.name.c_str()), 1;
    const double read = took();
    start = std::chrono::steady_clock::now();
    std::string error;
    const auto decoder = OpenAdx(std::move(bytes), error, song->louder);
    if (!decoder) return std::printf("%s: %s\n", file.name.c_str(), error.c_str()), 1;
    const auto loop = LoopOf(decoder->Comments(), decoder->Length());
    std::vector<int16_t> block(4096 * 2);
    int64_t frames = 0;
    int peak = 0;
    while (const size_t got = decoder->Read(block.data(), 4096)) {
      for (size_t i = 0; i < got * 2; ++i) peak = std::max(peak, std::abs(int(block[i])));
      frames += int64_t(got);
    }
    std::printf("%-30s track %d%s, %.1f MB read in %.0f ms, %lld frames of %lld (%.2f s) decoded in %.0f ms, loop %lld-%lld, peak %d\n",
                file.name.c_str(), song->track + 1, preview ? " preview" : "", double(file.size) / (1 << 20), read,
                static_cast<long long>(frames), static_cast<long long>(decoder->Length()), double(frames) / decoder->Rate(), took(),
                static_cast<long long>(loop.start), static_cast<long long>(loop.end), peak);
    if (frames != decoder->Length()) return 1;
    if (to && (!decoder->Seek(0) || WriteWav(decoder.get(), (std::string(to) + "/" + file.name + ".wav").c_str()))) return 1;
    ++found;
  }
  size_t wanted = 0;
  for (const auto& song : kDiscSongs) wanted += song.preview.empty() ? 1 : 2;
  std::printf("%d of %d files\n", found, int(wanted));
  return size_t(found) != wanted;
}

// `count` damaged copies of a real file whose pages say they are whole (new checksums), each opened and decoded: none may
// crash or hang the decoder.
int Fuzz(const char* path, int count) {
  const auto good = Bytes(path);
  std::vector<size_t> pages;
  for (size_t at = 0; at + 27 <= good.size() && std::memcmp(&good[at], "OggS", 4) == 0;) {
    pages.push_back(at);
    size_t size = 27u + good[at + 26];
    for (size_t i = 0; i < good[at + 26]; ++i) size += good[at + 27 + i];
    at += size;
  }
  const size_t some = std::min<size_t>(pages.size() - 1, 40);  // (the headers and the first seconds: a short file)
  std::mt19937 random(1);
  int refused = 0, opened = 0;
  double longest = 0;
  for (int n = 0; n < count; ++n) {
    std::vector<uint8_t> bad(good.begin(), good.begin() + ptrdiff_t(pages[some]));
    for (int i = 0, changes = 1 + int(random() % 8); i < changes; ++i) {
      // Half of them in the headers, the rest anywhere behind them; never a page's own header.
      const size_t page = random() % 2 ? 1 + random() % 2 : random() % some;
      const size_t first = pages[page] + 27 + good[pages[page] + 26], size = pages[page + 1] - first;
      if (size) bad[first + random() % size] = uint8_t(random());
    }
    for (size_t p = 0; p < some; ++p) {
      const uint32_t sum = OggChecksum(std::span(bad).subspan(pages[p], pages[p + 1] - pages[p]));
      for (int i = 0; i < 4; ++i) bad[pages[p] + size_t(22 + i)] = uint8_t(sum >> i * 8);
    }
    if (n == count - 1) std::printf("last one reached\n");
    const auto start = std::chrono::steady_clock::now();
    std::string error;
    if (const auto decoder = OpenVorbis(std::move(bad), error)) {
      ++opened;
      std::vector<int16_t> block(4096 * 2);
      while (decoder->Read(block.data(), 4096)) {}
      decoder->Seek(0), decoder->Read(block.data(), 4096);
    } else {
      ++refused;
    }
    longest = std::max(longest, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
  }
  std::printf("%d damaged files: %d refused, %d played, longest %.2f s\n", count, refused, opened, longest);
  return 0;
}
}  // namespace

int main(int argc, char** argv) try {
  if (argc >= 4 && !std::strcmp(argv[1], "--patch")) return Patch(argc, argv);
  if (argc >= 3 && !std::strcmp(argv[1], "--radio")) return RadioSheet(argv[2], argc > 3 ? std::atoi(argv[3]) : 2);
  if (argc == 3 && !std::strcmp(argv[1], "--ogg")) return Ogg(argv[2]);
  if (argc == 4 && !std::strcmp(argv[1], "--wav")) return Wav(argv[2], argv[3]);
  if (argc == 4 && !std::strcmp(argv[1], "--fuzz")) return Fuzz(argv[2], std::atoi(argv[3]));
  if ((argc == 3 || argc == 4) && !std::strcmp(argv[1], "--disc")) return DiscSongs(argv[2], argc == 4 ? argv[3] : nullptr);
  if (argc >= 3 && !std::strcmp(argv[1], "--check")) {
    int refused = 0;
    for (int i = 2; i < argc; ++i) {
      std::ifstream in(argv[i], std::ios::binary);
      const std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)), {});
      const auto problem = OggProblem(file);
      if (problem) std::printf("%s: %s\n", argv[i], problem->c_str());
      refused += problem.has_value();
    }
    std::printf("%d files, %d refused\n", argc - 2, refused);
    return refused != 0;
  }
  Names();
  Loops();
  Rates();
  Buffer();
  Streams();
  OggFiles();
  Discs();
  AsfFiles();
  AdxFiles();
  Volumes();
  Placeholders();
  Menus();
  Lists();
  Radio();
  std::string error;
  CHECK(!OpenVorbis(std::vector<uint8_t>(5000, 0x55), error) && !error.empty());
  if (g_failed) return 1;
  std::printf("PASS: extra music names, codes, loop points, sample rates, buffer, decoding thread, disc images, CRI volumes, "
              "WMA files, ADX files, placeholder file, music lists, radio names%s%s\n", CanDecodeVorbis() ? "" : " (no OGG decoder in this build)",
              CanDecodeWma() ? "" : " (no WMA decoder here)");
  return 0;
} catch (const std::exception& e) {
  std::printf("FAILED: %s\n", e.what());
  return 1;
}
