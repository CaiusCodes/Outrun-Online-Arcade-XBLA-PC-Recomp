// The converter of the extra courses (src/courses) with made-up copies: no game, Coast 2 Coast or OutRun 2 files needed.
//   courses_convert_test [work folder]     the checks (the folder is made, and removed again)
#include "courses/convert.h"
#include "courses/disc_image.h"
#include "courses/model.h"
#include "courses/texts.h"
#include "courses_made_up.h"
#include <cstdio>
#include <fstream>
#include <set>
#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <winioctl.h>
#endif

using namespace outrun::courses;
using namespace made_up;
namespace {
int g_failed = 0;
#define CHECK(x) ((x) ? void() : (std::printf("FAILED line %d: %s\n", __LINE__, #x), void(++g_failed)))
#define CHECK_TEXT(text, part) \
  (std::string(text).find(part) != std::string::npos ? void() : (std::printf("FAILED line %d: expected \"%s\", got \"%s\"\n", __LINE__, std::string(part).c_str(), std::string(text).c_str()), void(++g_failed)))
#define THROWS(type, x) \
  [&] {                 \
    try {               \
      (void)(x);        \
    } catch (const type&) { \
      return true;      \
    }                   \
    return false;       \
  }()
const std::atomic<bool> kGo{false};

void Put(const fs::path& path, const Bytes& data) { WriteFile(path, data); }
Files Without(const Files& files, const std::function<bool(const std::string&)>& drop) {
  Files rest;
  for (const auto& [name, data] : files)
    if (!drop(name)) rest[name] = data;
  return rest;
}
// Every file below `root`, with its hash.
std::string Snapshot(const fs::path& root) {
  std::map<std::string, std::string> all;
  for (const auto& e : fs::recursive_directory_iterator(root))
    if (e.is_regular_file()) all[Utf8(e.path().lexically_relative(root))] = Sha256(ReadFile(e.path()));
  std::string text;
  for (const auto& [name, sha] : all) text += name + " " + sha + "\n";
  return text;
}
// SHA-256 of the lines "<path> <SHA-256 of the content>\n" of the Scud Race and Daytona files; .sz files count unpacked.
std::string DiscHash(const fs::path& extra) {
  std::map<std::string, std::string> all;
  for (const auto& e : fs::recursive_directory_iterator(extra)) {
    std::string name = Utf8(e.path().lexically_relative(extra));
    std::replace(name.begin(), name.end(), '\\', '/');
    if (e.is_regular_file() && (name.starts_with("Scripts/") || (name.starts_with("Stage/") && name[6] >= '0' && name[6] <= '9')))
      all[name] = Sha256(name.ends_with(".sz") ? Unzip(ReadFile(e.path())) : ReadFile(e.path()));
  }
  std::string text;
  for (const auto& [name, sha] : all) text += name + " " + sha + "\n";
  return Sha256(Text(text));
}

void Compression() {
  // Made by zlib itself (Python): stored, with the fixed codes, with codes of its own (a match of 258 at distance 1).
  const Bytes stored{0x78, 0x01, 0x01, 0x03, 0x00, 0xFC, 0xFF, 0x61, 0x62, 0x63, 0x02, 0x4D, 0x01, 0x27};
  const Bytes fixed{0x78, 0xDA, 0x4B, 0x4C, 0x4A, 0x06, 0x00, 0x02, 0x4D, 0x01, 0x27};
  CHECK(Unzip(stored) == Text("abc") && Unzip(fixed) == Text("abc"));
  CHECK(Unzip({0x78, 0xDA, 0x03, 0x00, 0x00, 0x00, 0x00, 0x01}).empty());
  Random random(11);
  std::vector<Bytes> samples{{}, {7}, Bytes(100000), Pattern(70000, 1), PcModel(), XboxModel(), XboxModel(true)};
  for (const size_t size : {2u, 3u, 257u, 258u, 259u, 32767u, 32768u, 32769u, 65535u, 65536u, 200000u}) {
    Bytes data(size);  // words from a small set: matches at every distance
    for (size_t i = 0; i < size; i += 4) {
      const auto word = uint32_t(random.Next(3) ? random.Next(9) * 77777 : random.Next());
      std::memcpy(&data[i], &word, std::min<size_t>(4, size - i));
    }
    samples.push_back(std::move(data));
  }
  for (const Bytes& data : samples) {
    const Bytes zipped = Zip(data);
    CHECK(zipped.size() >= 8 && zipped[0] == 0x78 && zipped[1] == 0xDA && Unzip(zipped) == data);
    CHECK(Unpack(zipped) == data && Unpack(GameZip(data, true)) == data);
    CHECK(zipped.size() <= data.size() + data.size() / 1000 + 64);
  }
  CHECK(Zip(Bytes(100000)).size() < 400);
  // Cut off anywhere, or with changed bits: refused, never another error.
  const Bytes data = samples[4], zipped = Zip(data), gzipped = GameZip(data, true);
  for (size_t cut = 0; cut < zipped.size(); cut += cut < 40 ? 1 : 97) CHECK(THROWS(Damaged, Unzip(First(zipped, cut))));
  for (size_t cut = 0; cut < gzipped.size(); cut += cut < 40 ? 1 : 97) CHECK(THROWS(Damaged, Unpack(First(gzipped, cut))));
  int refused = 0;
  for (int i = 0; i < 2000; ++i) {
    Bytes bad = i % 2 ? zipped : gzipped;
    bad[size_t(random.Next(int(bad.size())))] ^= uint8_t(1 << random.Next(8));
    try {
      CHECK((i % 2 ? Unzip(bad) : Unpack(bad)) == data);  // (a bit of the gzip header that nothing reads)
    } catch (const Damaged&) {
      ++refused;
    }
  }
  CHECK(refused > 1900);
  CHECK(Sha256({}) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(Sha256(Text("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(Sha256(Text("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  CHECK(Sha256(Bytes(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  std::puts("compression and SHA-256");
}

void Models() {
  CHECK(Sha256(PcModel()) == kModelSha);
  CHECK(Sha256(ConvertPcModel(PcModel())) == kConvertedSha);
  Bytes bad = PcModel();
  bad[16 + 180] = 5;
  CHECK(THROWS(Damaged, ConvertPcModel(bad)));  // five vertex streams
  bad = PcModel();
  ++bad[12];
  CHECK(THROWS(Damaged, ConvertPcModel(bad)) && THROWS(Damaged, ConvertPcModel(Bytes(20))) && THROWS(Damaged, ConvertPcModel({})));

  std::vector<int> nodes;
  CHECK(Sha256(ConvertXboxModel(XboxModel(true), nodes)) == kC2cModelSha && nodes == Ints({2, 1}));
  const Bytes model = XboxModel(), good = ConvertXboxModel(model, nodes);
  CHECK(nodes == Ints({2, 1}) && CheckModel(good) == nodes);
  // Any changed bit in a model is refused or stays harmless: never another kind of error, never an endless loop.
  const auto damage = [&](const Bytes& from, int seed, int count, auto&& convert) {
    Random random(seed);
    int refused = 0;
    uint32_t system = 0;
    std::memcpy(&system, &from[8], 4);
    for (int i = 0; i < count; ++i) {
      Bytes changed = from;
      changed[size_t(random.Next(0, 16 + int(system)))] ^= uint8_t(1 << random.Next(8));
      try {
        convert(changed);
      } catch (const Damaged&) {
        ++refused;
      }
    }
    return refused;
  };
  CHECK(damage(PcModel(), 1, 1500, [](const Bytes& m) { ConvertPcModel(m); }) > 100);
  CHECK(damage(model, 2, 1500, [](const Bytes& m) { std::vector<int> n; ConvertXboxModel(m, n); }) > 300);
  CHECK(damage(good, 3, 1500, [](const Bytes& m) { CheckModel(m); }) > 300);
  CHECK(damage(XboxModel(true), 4, 2000, [](const Bytes& m) { std::vector<int> n; ConvertXboxModel(m, n); }) > 400);
  std::puts("models match the research converters; damaged ones refused");
}

// Coast 2 Coast from the PC folder.
void PcFolder(const fs::path& root) {
  const fs::path c2c = root / FromUtf8("C2C #1 \u00e9"), out = root / "pc-out";
  MakePcFolder(c2c, "a");
  const std::string source = Snapshot(c2c);
  CHECK(CheckSource(Part::kOutRun2, c2c).empty() && LooksLikeCoast2Coast(c2c) && !LooksLikeCoast2Coast(c2c / "Stage") && !LooksLikeCoast2Coast(root / "none"));
  CHECK_TEXT(CheckSource(Part::kOutRun2, root / "none"), "can't be found");
  CHECK_TEXT(CheckSource(Part::kOutRun2, {}), "can't be found");
  CHECK_TEXT(CheckSource(Part::kOutRun2, c2c / "Stage"), "has Stage and Scripts in it");
  int last = -1, calls = 0;
  const auto result = Convert(Part::kOutRun2, c2c, out, [&](int percent, const std::string&) { CHECK(percent >= last && percent <= 100), last = percent, ++calls; }, kGo);
  CHECK(result.errors.empty() && result.written.size() == kAll && last == 100 && calls == kAll + 1 && std::is_sorted(result.written.begin(), result.written.end()));
  CHECK(Sha256(Unzip(ReadFile(out / "Stage/LAKE/cs_CS_LAKE_smt.sz"))) == kConvertedSha && !fs::exists(out / "Stage/LAKE/cs_CS_LAKE_pmt.sz"));
  CHECK(ReadFile(out / "Stage/LAKE/oso_cs_LAKE.sz") == ReadFile(c2c / "Stage/LAKE/oso_cs_LAKE.sz") && !fs::exists(out / "Stage/PALM/desktop.ini"));

  // The list: read back, and noticed when something doesn't fit it.
  const auto manifest = out / "or2-manifest.txt";
  WriteManifest(kOutRun2, out, result.written);
  CHECK(CheckInstalled(kOutRun2, out) == kNormal && CheckInstalled(kScudRace, out) == -1 && CheckInstalled(kOutRun2Reverse, out) == -1);
  const Bytes kept = ReadFile(manifest);
  const std::string list(kept.begin(), kept.end());
  CHECK(list.starts_with("OutRun2 C2C import v1\nStage/ALPI/") && list.ends_with("\n") && list.find('\r') == list.npos);
  const auto listed = [&](std::string text, std::string_view from, std::string_view to) {
    text.replace(text.find(from), from.size(), to);
    Put(manifest, Text(text));
    return CheckInstalled(kOutRun2, out);
  };
  CHECK(listed(list, "Stage/PALM/oso_cs_PALM.sz", "Stage/../../outrun.toml") == -1 && listed(list, "import v1", "import v2") == -1);
  CHECK(listed(list, "Stage/PALM/oso_cs_PALM.sz\t", "Stage/PALM/oso_cs_PALM.sz") == -1 && listed(list, "import v1\n", "import v1\r\n") == kNormal);
  Put(manifest, kept);
  fs::rename(out / "Stage/SNOW/cs_CS_SNOW_smt.sz", out / "away");
  CHECK(CheckInstalled(kOutRun2, out) == -1);

  // Names in another case, as copies on Linux can have them.
  const fs::path upper = root / "UPPER", there = root / "upper-out";
  for (const auto& e : fs::recursive_directory_iterator(c2c))
    if (e.is_regular_file()) {
      std::string name = Utf8(e.path().lexically_relative(c2c));
      for (char& c : name) c = c == '\\' ? '/' : c >= 'a' && c <= 'z' ? char(c - 32) : c;
      Put(upper / name, ReadFile(e.path()));
    }
  fs::create_directories(upper / "SCRIPTS" / "BIN");
  CHECK(CheckSource(Part::kOutRun2, upper).empty());
  const auto other = Convert(Part::kOutRun2, upper, there, nullptr, kGo);
  CHECK(other.errors.empty() && other.written.size() == kAll && 
        std::binary_search(other.written.begin(), other.written.end(), "Stage/LAKE/CS_CS_LAKE_smt.sz") &&
        Sha256(Unzip(ReadFile(Child(Child(there / "Stage", "lake"), "cs_CS_LAKE_SMT.SZ")))) == kConvertedSha);
  WriteManifest(kOutRun2, there, other.written);
  CHECK(CheckInstalled(kOutRun2, there) == kNormal);

  // A missing file is named, a damaged one too.
  const auto hole = c2c / "Stage/CAPE/oso_cs_CAPE.sz";
  fs::rename(hole, root / "away");
  CHECK(CheckSource(Part::kOutRun2, c2c) == "This isn't a complete PC copy of Coast 2 Coast. Missing: Stage/CAPE/oso_cs_CAPE.sz.");
  fs::rename(root / "away", hole);
  fs::rename(c2c / "Stage/TULI", root / "away");
  CHECK_TEXT(CheckSource(Part::kOutRun2, c2c), "Missing: Stage/TULI/cs_CS_TULI_pmt.sz and 11 more.");
  fs::rename(root / "away", c2c / "Stage/TULI");
  CHECK(Snapshot(c2c) == source);
  const auto broken = c2c / "Stage/IMPE/coli_CS_IMPE_bin.sz";
  const Bytes whole = ReadFile(broken);
  Put(broken, First(whole, whole.size() - 3));
  const auto failed = Convert(Part::kOutRun2, c2c, root / "broken-out", nullptr, kGo);
  CHECK(failed.errors.size() == 1 && failed.errors[0].path == "Stage/IMPE/coli_CS_IMPE_bin.sz" && failed.written.size() == kAll - 1);

  // Cancelled, and a folder that can't be written to.
  std::atomic<bool> stop{false};
  CHECK(THROWS(Cancelled, Convert(Part::kOutRun2, c2c, root / "stop-out", [&](int percent, const std::string&) { if (percent > 40) stop = true; }, stop)));
  Put(root / "a-file", Text("x"));
  CHECK(THROWS(DiskError, Convert(Part::kOutRun2, c2c, root / "a-file", nullptr, kGo)));
  std::puts("Coast 2 Coast from the PC folder");
}

// Writes `image` with room in front, as in a full copy of a disc; the room takes no disk space.
void PutShifted(const fs::path& path, const Bytes& image, int64_t start) {
#if defined(_WIN32)
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  DWORD done = 0;
  LARGE_INTEGER at;
  at.QuadPart = start;
  CHECK(DeviceIoControl(file, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &done, nullptr) && SetFilePointerEx(file, at, nullptr, FILE_BEGIN) &&
        WriteFile(file, image.data(), DWORD(image.size()), &done, nullptr));
  CloseHandle(file);
#else
  std::ofstream out(path, std::ios::binary);
  out.seekp(start);
  out.write(reinterpret_cast<const char*>(image.data()), std::streamsize(image.size()));
  CHECK(bool(out));
#endif
}

// Coast 2 Coast from a disc image.
void C2cDisc(const fs::path& root) {
  const Files files = C2cFiles("a");
  const Bytes image = C2cImage(files);
  const fs::path iso = root / FromUtf8("Coast 2 Coast #1 \u00e9.iso"), wrong = root / "wrong.iso", out = root / "c2c-out";
  Put(iso, image);
  for (const int64_t start : {int64_t(0), int64_t(0x18300000)}) {
    PutShifted(wrong, image, start);
    const DiscImage disc(wrong, DiscImage::Game::kCoast2Coast);
    for (const auto& [name, data] : files)
      if (name.starts_with("Stage/")) CHECK(disc.Has(Lower(name)) && disc.Whole(name) && disc.Read(name) == data);
    CHECK(!disc.Has("default.xbe") && !disc.Has("Sound/00.wma"));
  }
  CHECK(CheckSource(Part::kOutRun2, iso).empty());
  const auto result = Convert(Part::kOutRun2, iso, out, nullptr, kGo);
  CHECK(result.errors.empty() && result.written.size() == kAll && Sha256(Unzip(ReadFile(out / "Stage/LAKE/cs_CS_LAKE_smt.sz"))) == kC2cModelSha);
  CHECK(!fs::exists(out / "Stage/LAKE/obj_course_obj_bk_LAKE_smt.sz") && !fs::exists(out / "Stage/LAKE_R/obj_course_obj_sky_LAKE_R_smt.sz"));

  const auto refused = [&](const Bytes& data, std::string_view text) {
    Put(wrong, data);
    CHECK_TEXT(CheckSource(Part::kOutRun2, wrong), text);
  };
  refused({}, "isn't an Xbox disc image");
  refused(Pattern(200000, 5), "isn't an Xbox disc image");
  refused(DiscImageOf(DiscFiles("a")), "This is an OutRun 2 disc image");
  refused(C2cImage(Without(files, [](const std::string& n) { return n.starts_with("Stage/"); })), "isn't a Coast 2 Coast disc image");
  refused(C2cImage(Without(files, [](const std::string& n) { return n.ends_with("maya_spl_METR_bin.sz"); })), "Missing: Stage/METR/maya_spl_METR_bin.sz.");
  refused(C2cImage(Without(files, [](const std::string& n) { return n.starts_with("Stage/TULI/"); })), "and 11 more");
  for (const size_t part : {2u, 4u, 20u}) refused(First(image, image.size() - image.size() / part), "cut off");
  CHECK_TEXT(CheckSource(Part::kScudAndDaytona, iso), "This is a Coast 2 Coast disc image");
  std::puts("Coast 2 Coast from a disc image");
}

// The stages in reverse, from the folder and from the disc: just the files the game opens, by the names it opens them with; and
// copies that don't have them, or not all, or with damaged ones.
void InReverse(const fs::path& root) {
  const Files disc = C2cFiles("b");
  const std::string lost = "Stage/PALM_R/obj_course_obj_cs_PALM_R_pmt.sz", lost_name = "Stage/PALM_R/obj_course_obj_cs_palm_r_pmt.sz";
  const std::string none = "This copy doesn't have the courses in reverse.", some = "This copy doesn't have all courses in reverse. Missing or damaged: ";
  const fs::path folder = root / "whole", iso = root / "whole.iso", to = root / "reverse-out";
  MakePcFolder(folder, "b");
  const auto convert = [&](const fs::path& source) {
    fs::remove_all(to);
    CHECK(CheckSource(Part::kOutRun2, source).empty());
    const auto result = Convert(Part::kOutRun2, source, to, nullptr, kGo);
    CHECK(result.errors.empty());
    // (Nothing in the folder but what the result names.)
    size_t files = 0;
    for (const auto& e : fs::recursive_directory_iterator(to)) files += e.is_regular_file();
    CHECK(files == result.written.size());
    for (const SetFiles* set : result.without)
      for (const auto code : set->codes) CHECK(!fs::exists(to / "Stage" / code));
    return result;
  };
  // `change`: to the files of the disc, and the same to the folder.
  const auto changed = [&](const std::function<void(Files&)>& change, auto&& check) {
    Files files = disc;
    change(files);
    Put(iso, C2cImage(files));
    fs::remove_all(folder);
    MakePcFolder(folder, "b");
    for (const auto& [name, data] : disc)
      if (name.find("_R/") != name.npos && !files.contains(name)) fs::remove(folder / name);
      else if (name.find("_R/") != name.npos && files.at(name) != data) Put(folder / name, files.at(name));
    for (const auto& source : {folder, iso}) check(source, convert(source));
  };
  std::map<std::string, Bytes> normal;
  changed([](Files&) {}, [&](const fs::path& source, const Converted& result) {
    CHECK(result.written.size() == kAll && result.without.empty() && result.reverse_problem.empty());
    const auto reverse = ReverseIn(source);
    CHECK(reverse.sets == 2 && reverse.problem.empty());
    for (const auto* set : SetsOf(Part::kOutRun2)) WriteManifest(*set, to, result.written);
    CHECK(CheckInstalled(kOutRun2, to) == kNormal && CheckInstalled(kOutRun2Reverse, to) == kOr2Reverse && CheckInstalled(kOriginalReverse, to) == kOwnReverse);
    const auto starts = [&](const char* manifest, std::string_view text) { return First(ReadFile(to / manifest), text.size()) == Text(text); };
    CHECK(starts("or2-reverse-manifest.txt", "OutRun2 C2C reverse import v1\nStage/ALPI_R/"));
    CHECK(starts("original-reverse-manifest.txt", "OutRun Online C2C reverse import v1\nStage/ALAS_R/"));
    normal[Utf8(source)] = ReadFile(to / "or2-manifest.txt");
    for (const auto* set : {&kOutRun2Reverse, &kOriginalReverse})
      for (const auto code : set->codes) {
        std::set<std::string> names, wanted;
        for (const auto& e : fs::directory_iterator(to / "Stage" / code)) names.insert(Utf8(e.path().filename()));
        for (const std::string name : std::span(kReverseNames, set == &kOutRun2Reverse ? 11 : 10)) {
          std::string one = With(name, code);
          if (const size_t at = one.find('~'); at != one.npos) one.replace(at, 1, Lower(code));
          if (one.ends_with("_pmt")) one.replace(one.size() - 4, 4, "_smt");
          wanted.insert(one + ".sz");
        }
        CHECK(names == wanted);
      }
    CHECK(Sha256(Unzip(ReadFile(to / "Stage/EAST_R/cs_CS_EAST_R_smt.sz"))) == (source == iso ? kC2cModelSha : kConvertedSha));
    CHECK(Unzip(ReadFile(to / "Stage/LAKE_R/oso_cs_lake_r.sz")) == Text("bLAKE_Roso_cs_~"));
  });
  const auto less = [&](const std::function<void(Files&)>& change, int files, const std::string& problem, int sets) {
    changed(change, [&](const fs::path& source, const Converted& result) {
      CHECK(int(result.written.size()) == files && result.reverse_problem == problem);
      const auto reverse = ReverseIn(source);
      CHECK(reverse.sets == sets && (sets == 2 ? reverse.problem.empty() : reverse.problem == problem));
      // (The normal courses are the same byte for byte, whatever else the copy has.)
      WriteManifest(kOutRun2, to, result.written);
      CHECK(ReadFile(to / "or2-manifest.txt") == normal.at(Utf8(source)));
    });
  };
  less([](Files& f) { std::erase_if(f, [](const auto& one) { return one.first.find("_R/") != std::string::npos; }); }, kNormal, none, 0);
  less([&](Files& f) { f.erase(lost); }, kNormal + kOwnReverse, some + lost_name + ".", 1);
  less([&](Files& f) { f.erase(lost), f.erase("Stage/EAST_R/cs_CS_EAST_R_bin.sz"); }, kNormal, none, 0);
  const auto cut = [](Files& f, const std::string& name) { f.at(name) = First(f.at(name), f.at(name).size() - 5); };
  less([&](Files& f) { cut(f, "Stage/GHOS_R/coli_CS_GHOS_R_bin.sz"); }, kNormal + kOwnReverse, some + "Stage/GHOS_R/coli_CS_GHOS_R_bin.sz.", 2);
  less([&](Files& f) { cut(f, "Stage/MAYA_R/cs_ENV_MAYA_R_pmt.sz"); }, kNormal + kOr2Reverse, some + "Stage/MAYA_R/cs_ENV_MAYA_R_pmt.sz.", 2);
  less([&](Files& f) { cut(f, "Stage/EAST_R/cs_CS_EAST_R_bin.sz"), f.at("Stage/CAPE_R/scn_env_sun_CAPE_R_bin.sz") = Bytes(9); }, kNormal,
       some + "Stage/CAPE_R/scn_env_sun_CAPE_R_bin.sz.", 2);
  CHECK(ReverseIn(root / "nothing").sets == 0);
  static_assert(SizeMb(Part::kOutRun2, 0) == 65 && SizeMb(Part::kOutRun2, 1) == 130 && SizeMb(Part::kOutRun2, 2) == 190 && SizeMb(Part::kScudAndDaytona, 0) == 30);
  std::puts("courses in reverse: whole copies, and copies without them, with some and with damaged ones");
}

// What players pick by mistake, for either part: PlayStation versions, packed files, folders of other copies.
void OtherCopies(const fs::path& root) {
  const fs::path file = root / "other.iso", folder = root / "other";
  const Bytes words = Text("BOOT2 = cdrom0:\\SLES_000.00;1\r\n");
  const auto told = [&](const Bytes& data, std::string_view c2c, std::string_view outrun2) {
    Put(file, data);
    CHECK_TEXT(CheckSource(Part::kOutRun2, file), c2c);
    CHECK_TEXT(CheckSource(Part::kScudAndDaytona, file), outrun2);
  };
  const auto playstation = [&](const Bytes& data) { told(data, text::kPlayStationC2c, text::kPlayStationOutRun2); };
  const auto neither = [&](const Bytes& data) { told(data, text::kNotAC2cImage, text::kNotAnImage); };
  const Bytes ps2 = OtherDisc("PLAYSTATION", {{"SYSTEM.CNF;1", words}}), pc = OtherDisc("", {{"AUTORUN.INF;1", words}, {"SETUP.EXE;1", Zero(3000)}});
  playstation(ps2);
  playstation(OtherDisc("", {{"DATA", {}}, {"SYSTEM.CNF;1", words}}));
  playstation(OtherDisc("PSP GAME", {{"UMD_DATA.BIN;1", words}}));
  playstation(OtherDisc("", {{"PSP_GAME", {}}}));
  for (const size_t skip : {16u, 24u}) {  // (a CD image with whole sectors)
    Bytes raw(ps2.size() / 2048 * 2352);
    for (size_t i = 0; i < ps2.size() / 2048; ++i) std::copy_n(ps2.begin() + std::ptrdiff_t(i * 2048), 2048, raw.begin() + std::ptrdiff_t(i * 2352 + skip));
    playstation(raw);
  }
  for (const char* first : {"PK\x03\x04", "7z\xBC\xAF\x27\x1C", "Rar!\x1A\x07", "CISO", "ZISO", "CCIM", "MComprHD"}) {
    Bytes data = Text(first);
    Add(data, Pattern(200000, 3));
    told(data, text::kPacked, text::kPacked);
  }
  // A PC setup disc, the game's own package, and discs that are cut off or whose root folder is nonsense.
  Bytes package = Text("LIVE");
  Add(package, Pattern(200000, 4));
  neither(pc), neither(package), neither(First(pc, 17 * 2048)), neither(First(pc, 16 * 2048 + 9)), neither(Zero(3));
  uint32_t random = 4;
  for (int i = 0; i < 300; ++i) {
    Bytes bad = pc;
    for (int k = 0; k < 6; ++k) {
      random = random * 1664525 + 1013904223;
      bad[(k < 2 ? 16 * 2048 + 156 + (random >> 8) % 34 : 18 * 2048 + (random >> 8) % 200)] = uint8_t(random >> 24);
    }
    neither(bad);
  }
  fs::remove(file);
  // Folders: an unpacked Xbox disc has the PC version's folder names but other models.
  MakePcFolder(folder, "a");
  CHECK(CheckSource(Part::kOutRun2, folder).empty() && LooksLikeCoast2Coast(folder));
  Put(folder / "Default.xbe", words);
  CHECK(CheckSource(Part::kOutRun2, folder) == text::kUnpackedXbox && !LooksLikeCoast2Coast(folder));
  fs::remove_all(folder);
  Put(folder / "SYSTEM.CNF", words);
  CHECK(CheckSource(Part::kOutRun2, folder) == text::kPlayStationC2c);
  fs::remove_all(folder);
  Put(folder / "PSP_GAME/PARAM.SFO", words);
  CHECK(CheckSource(Part::kOutRun2, folder) == text::kPlayStationC2c);
  fs::remove_all(folder);
  std::puts("PlayStation versions, packed files and unpacked Xbox discs");
}

// Scud Race and Daytona from a disc image of OutRun 2.
void OutRun2Disc(const fs::path& root) {
  const Files files = DiscFiles("a");
  const Bytes image = DiscImageOf(files);
  const fs::path iso = root / FromUtf8("OutRun 2 #1 \u00e9.iso"), wrong = root / "wrong.iso", out = root / "disc-out";
  Put(iso, image);
  for (const int64_t start : {int64_t(0), int64_t(0x18300000)}) {
    PutShifted(wrong, image, start);
    const DiscImage disc(wrong, DiscImage::Game::kOutRun2);
    for (const auto& [name, data] : files) CHECK(disc.Has(Lower(name)) && disc.Whole(name) && disc.Read(name) == data);
  }
  PutShifted(wrong, image, 0x18300800);
  CHECK(THROWS(WrongSource, DiscImage(wrong, DiscImage::Game::kOutRun2)));
  CHECK(CheckSource(Part::kScudAndDaytona, iso).empty());
  const auto result = Convert(Part::kScudAndDaytona, iso, out, nullptr, kGo);
  for (const auto& e : result.errors) std::printf("  %s: %s\n", e.path.c_str(), e.message.c_str());
  CHECK(result.errors.empty() && result.written.size() == 67 && DiscHash(out) == kDiscSha);
  WriteManifest(kScudRace, out, result.written);
  WriteManifest(kDaytona, out, result.written);
  CHECK(CheckInstalled(kScudRace, out) + CheckInstalled(kDaytona, out) == 67);

  const auto refused = [&](const Bytes& data, std::string_view text) {
    Put(wrong, data);
    CHECK_TEXT(CheckSource(Part::kScudAndDaytona, wrong), text);
    CHECK(THROWS(WrongSource, Convert(Part::kScudAndDaytona, wrong, root / "never", nullptr, kGo)) && !fs::exists(root / "never"));
  };
  refused({}, "isn't an Xbox disc image");
  refused(Pattern(200000, 5), "isn't an Xbox disc image");
  refused(DiscImageOf(files, "video"), "isn't an OutRun 2 disc image");
  refused(DiscImageOf(Without(files, [](const std::string& n) { return !n.ends_with(".BIN") && n != "default.xbe"; })), "Missing: CS_CS_6A_SMT.GZ and 62 more");
  refused(DiscImageOf(Without(files, [](const std::string& n) { return n == "CS_ENV_7C_SIN.GZ"; })), "Missing: CS_ENV_7C_SIN.GZ.");
  for (const size_t part : {2u, 4u, 20u}) refused(First(image, image.size() - image.size() / part), "cut off");
  CHECK_TEXT(CheckSource(Part::kScudAndDaytona, root), "can't be found");

  // One damaged file: named, and nothing of its stage is written.
  const auto damaged = [&](const std::string& name, const Bytes& data, std::string_view text) {
    Files other = files;
    other[name] = data;
    Put(wrong, DiscImageOf(other));
    const auto to = root / "damaged-out";
    fs::remove_all(to);
    const auto r = Convert(Part::kScudAndDaytona, wrong, to, nullptr, kGo);
    CHECK(!r.errors.empty() && r.errors[0].path == name);
    if (!r.errors.empty()) CHECK_TEXT(r.errors[0].message, text);
    if (name.find("_6C_") != name.npos) CHECK(r.errors.size() == 1 && !fs::exists(to / "Stage/6C") && fs::exists(to / "Stage/6D"));
  };
  const Bytes& zipped = files.at("CS_CS_6C_SMT.GZ");
  damaged("CS_CS_6C_SMT.GZ", First(zipped, zipped.size() - 40), "");
  Bytes changed = zipped;
  changed[changed.size() - 6] ^= 1;
  damaged("CS_CS_6C_SMT.GZ", changed, "");
  changed = files.at("MAYA_SPL_6C_BIN.GZ");
  changed.back() ^= 1;
  damaged("MAYA_SPL_6C_BIN.GZ", changed, "damaged");
  damaged("CS_ENV_6C_SMT.GZ", GameZip(PcModel(), false), "");
  damaged("CS_ENV_6C_SIN.GZ", GameZip(Visibility({2}), false), "has 1 objects, the model 2");
  damaged("CS_ENV_6C_SIN.GZ", GameZip(Visibility({2, 2}), false), "names node 1 of 1");
  damaged("COLI_CS_6C_BIN.GZ", GameZip(First(Collision(), 300), false), "outside the file");
  damaged("SCRIPTDATA.BIN", Bytes(100), "is missing");
  damaged("SCRIPTDATA.BIN", Pattern(100, 1), "");
  // (The course files need three files, so an error in any of them is reported for SCRIPTDATA.BIN.)
  const auto route = [&](const std::string& name, const Bytes& data, size_t errors, std::string_view text) {
    Files other = files;
    other[name] = data;
    Put(wrong, DiscImageOf(other));
    const auto r = Convert(Part::kScudAndDaytona, wrong, root / "route-out", nullptr, kGo);
    CHECK(r.errors.size() == errors && std::all_of(r.errors.begin(), r.errors.end(), [&](const FileError& e) { return e.message.find(text) != e.message.npos; }));
  };
  route("CSCDATA.BIN", Bytes(4000), 2, "CSCDATA.BIN");
  route("default.xbe", Bytes(4000), 2, "default.xbe");
  // A start place that is no number (record 0 of CSCDATA.BIN begins behind the head and 9 offsets; word 55).
  changed = files.at("CSCDATA.BIN");
  const uint32_t nan = 0xFF910A07;
  std::memcpy(&changed[16 + 9 * 4 + 55 * 4], &nan, 4);
  route("CSCDATA.BIN", changed, 1, "not a number");
  std::puts("Scud Race and Daytona from a disc image");
}

void Texts() {
  // Every text in five languages, with the same places for values and only letters the overlay's font has.
  std::set<std::string_view> seen;
  for (const auto english : AllTexts()) {
    CHECK(seen.insert(english).second);
    for (const uint32_t language : {1u, 3u, 4u, 5u, 6u}) {
      const std::string text = SayIn(language, english);
      CHECK(!text.empty());
      for (const char* place : {"{0}", "{1}"})
        CHECK((text.find(place) != text.npos) == (english.find(place) != english.npos) && text.find(place) == text.rfind(place));
    }
  }
  SetLanguage(3);
  CHECK(Say("Cancel") == "Abbrechen" && Say("Converting {0}", {"a{0}b"}) == "a{0}b wird umgewandelt");
  SetLanguage(12);
  CHECK(Say("Cancel") == "Cancel");
  SetLanguage(1);
  CHECK(MissingTexts().empty());
  for (const auto& text : MissingTexts()) std::printf("  no translation: %s\n", text.c_str());
  std::puts("texts");
}
}  // namespace

int main(int argc, char** argv) {
  const fs::path root = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / ("outrun-courses-convert-test");
  try {
    fs::remove_all(root);
    fs::create_directories(root);
    Compression();
    Models();
    PcFolder(root);
    C2cDisc(root);
    InReverse(root);
    OutRun2Disc(root);
    OtherCopies(root);
    Texts();
    fs::remove_all(root);
  } catch (const std::exception& error) {
    std::printf("FAILED: %s\n", error.what());
    ++g_failed;
  }
  if (g_failed) std::printf("%d checks failed\n", g_failed);
  else std::puts("All checks passed.");
  return g_failed != 0;
}
