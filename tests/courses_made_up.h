// Made-up copies of the games the extra courses come from, for the tests: small models in the layouts of the PC and the Xbox
// editions, the files beside them, and disc images. The same bytes as setup/portable/ExtraCoursesTests.cs makes, so that its
// SHA-256 values count here too. They come from the research converters in Python (pmt2smt.py, tools/scud_daytona).
#pragma once
#include "courses/bytes.h"
#include "courses/course_sets.h"
#include "courses/files.h"
#include "courses/sha256.h"
#include "courses/zlib.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace made_up {
using outrun::courses::Bytes;
namespace fs = std::filesystem;

inline constexpr const char *kModelSha = "01ff0672c3d8ae5db71810119e01b9c4c8b244e4caa6f3e08c3f37897c49eef9",
                            *kConvertedSha = "08f7f45eabb0844f2709365e942479a67f5f1ba1418513881688eafe281a1042",
                            *kC2cModelSha = "a4440f67e67a7b3df571d5af783753abde372faa1e9436b2e2f64bacf21a3510",
                            *kDiscSha = "31d4c364a9c0c36d9cd62ff4f1f45acc7264de420d97703bcb93999c13d93bd7";
// The files of a stage folder of Coast 2 Coast ('#' = the stage), without ".sz".
inline constexpr const char* kNames[] = {"cs_CS_#_pmt", "cs_CS_#_bin", "cs_ENV_#_pmt", "cs_ENV_#_bin", "coli_CS_#_bin", "maya_spl_#_bin",
                                         "obj_course_obj_cs_#_pmt", "obj_course_obj_sky_#_pmt", "oso_cs_#", "oso_dyn_cs_#_bin",
                                         "scn_env_fog_#_bin", "scn_env_sun_#_bin"};

// The files of a stage in reverse as the game's stage table spells them ('#' = PALM_R, '~' = palm_r); the last one is the OutRun 2
// stages' only. The made-up copies have '#' for both.
inline constexpr const char* kReverseNames[] = {"cs_CS_#_pmt", "cs_CS_#_bin", "cs_ENV_#_pmt", "cs_ENV_#_bin", "coli_CS_#_bin", "maya_spl_#_bin",
                                                "obj_course_obj_cs_~_pmt", "oso_cs_~", "scn_env_fog_#_bin", "scn_env_sun_#_bin", "oso_dyn_cs_~_bin"};
inline constexpr int kAll = 495, kNormal = 180, kOr2Reverse = 165, kOwnReverse = 150;  // files of a whole copy, and of its three sets

// Values one after the other: numbers in their own size, texts, bytes and lists of these.
inline void Add(Bytes& to, const Bytes& bytes) { to.insert(to.end(), bytes.begin(), bytes.end()); }
inline void Add(Bytes& to, std::string_view text) { to.insert(to.end(), text.begin(), text.end()); }
inline void Add(Bytes& to, const char* text) { Add(to, std::string_view(text)); }
template <class T>
  requires std::is_arithmetic_v<T>
void Add(Bytes& to, T value) {
  const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
  to.insert(to.end(), bytes, bytes + sizeof value);
}
template <class T>
void Add(Bytes& to, const std::vector<T>& list) {
  for (const auto& one : list) Add(to, one);
}
template <class... T>
Bytes Pack(const T&... values) {
  Bytes bytes;
  (Add(bytes, values), ...);
  return bytes;
}
inline Bytes Zero(size_t count) { return Bytes(count); }
using Ints = std::vector<int>;
inline Bytes Text(std::string_view text) { return Bytes(text.begin(), text.end()); }
inline Bytes Fill(Bytes data, size_t step) {
  data.resize((data.size() + step - 1) / step * step);
  return data;
}
inline Bytes First(const Bytes& data, size_t count) { return Bytes(data.begin(), data.begin() + std::ptrdiff_t(count)); }

// System.Random of .NET with a seed: the C# tests' numbers.
class Random {
 public:
  explicit Random(int seed) {
    int mj = 161803398 - seed, mk = 1;
    table_[55] = mj;
    for (int i = 1; i < 55; ++i) {
      const int at = 21 * i % 55;
      table_[size_t(at)] = mk;
      if ((mk = mj - mk) < 0) mk += kMax;
      mj = table_[size_t(at)];
    }
    for (int k = 1; k < 5; ++k)
      for (size_t i = 1; i < 56; ++i) {
        table_[i] = int(uint32_t(table_[i]) - uint32_t(table_[1 + (i + 30) % 55]));
        if (table_[i] < 0) table_[i] += kMax;
      }
  }
  int Next() {
    if (++a_ >= 56) a_ = 1;
    if (++b_ >= 56) b_ = 1;
    int value = table_[a_] - table_[b_];
    if (value == kMax) --value;
    if (value < 0) value += kMax;
    return table_[a_] = value;
  }
  int Next(int below) { return int(Next() * (1.0 / kMax) * below); }
  int Next(int from, int below) { return from + Next(below - from); }

 private:
  static constexpr int kMax = 2147483647;
  std::array<int, 56> table_{};
  size_t a_ = 0, b_ = 21;
};
// An ISO 9660 image with these files in its root (a name without an extension: a folder), as PlayStation 2, PSP and PC discs are.
inline Bytes OtherDisc(std::string system, const std::vector<std::pair<std::string, Bytes>>& files) {
  const auto both = [](Bytes& data, size_t at, uint32_t value) {
    for (int i = 0; i < 4; ++i) data[at + size_t(i)] = uint8_t(value >> (8 * i)), data[at + 7 - size_t(i)] = uint8_t(value >> (8 * i));
  };
  const auto record = [&](const std::string& name, uint32_t at, size_t size, bool folder) {
    Bytes data(33 + name.size() + (33 + name.size()) % 2);
    data[0] = uint8_t(data.size()), data[25] = folder ? 2 : 0, data[32] = uint8_t(name.size());
    both(data, 2, at), both(data, 10, uint32_t(size));
    std::copy(name.begin(), name.end(), data.begin() + 33);
    return data;
  };
  const auto add = [](Bytes& to, const Bytes& more) { to.insert(to.end(), more.begin(), more.end()); };
  Bytes root = record(std::string(1, '\0'), 18, 2048, true), body;
  add(root, record("\x01", 18, 2048, true));
  for (const auto& [name, data] : files) {
    const bool folder = name.find('.') == name.npos;
    add(root, record(name, uint32_t(19 + body.size() / 2048), folder ? 2048 : data.size(), folder));
    add(body, data);
    body.resize((body.size() / 2048 + 1) * 2048);
  }
  root.resize(2048);
  Bytes head(2 * 2048), image(16 * 2048);
  const std::string_view mark = "\x01"
                                "CD001\x01";
  std::copy(mark.begin(), mark.end(), head.begin());
  system.resize(32, ' ');
  std::copy(system.begin(), system.end(), head.begin() + 8);
  const Bytes self = record(std::string(1, '\0'), 18, 2048, true);
  std::copy(self.begin(), self.end(), head.begin() + 156);
  for (const Bytes* part : std::initializer_list<const Bytes*>{&head, &root, &body}) add(image, *part);
  image.resize(image.size() + 40 * 2048);
  return image;
}
inline Bytes Pattern(size_t size, int seed) {
  Random random(seed);
  Bytes bytes(size);
  for (auto& b : bytes) b = uint8_t(random.Next() % 256);
  return bytes;
}

inline std::string With(std::string name, std::string_view code) {
  if (const size_t at = name.find('#'); at != name.npos) name.replace(at, 1, code);
  return name;
}

// ---- Coast 2 Coast for the PC: one object with one mesh and one 64x64 DXT1 texture with 7 mips.
inline Bytes PcModel() {
  Bytes system(280), video(2888);
  const auto put = [&](size_t at, uint32_t value) { std::memcpy(&system[at], &value, 4); };
  put(4, 1), put(8, 1), put(28, 224), put(32, 232), put(44, 128), put(72, 180);
  std::memcpy(&system[92], "XPR0", 4);
  put(104, 0x00040001), put(116, (0x0Cu << 8) | (7u << 16) | (6u << 20) | (6u << 24)), put(164, 1), put(180, 1), put(204, 8), put(208, 16);
  put(224, 248), put(232, 260), put(252, 272), put(264, 2872);
  for (size_t i = 0; i < 8; ++i) system[272 + i] = uint8_t(i + 1);
  std::memcpy(video.data(), "DDS ", 4);
  for (size_t i = 0; i < 2744; ++i) video[128 + i] = uint8_t(i * 7 + (i >> 8) * 13);
  for (size_t i = 0; i < 16; ++i) video[2872 + i] = uint8_t(0xA0 + i);
  return Pack(6, 1, 280, 2888, system, video);
}
// A PC folder of Coast 2 Coast. `salt`: other contents.
// The files in reverse of a made-up copy ("Stage/PALM_R/<name>"), and some more that the game doesn't open, as the real ones.
inline std::map<std::string, Bytes> ReverseFiles(const std::string& salt, const Bytes& model) {
  std::map<std::string, Bytes> files;
  for (const auto* set : {&outrun::courses::kOutRun2Reverse, &outrun::courses::kOriginalReverse})
    for (const auto one : set->codes) {
      const std::string code(one), folder = "Stage/" + code + "/";
      for (const std::string name : std::span(kReverseNames, set == &outrun::courses::kOutRun2Reverse ? 11 : 10)) {
        std::string there = name;
        std::replace(there.begin(), there.end(), '~', '#');
        files[folder + With(there.c_str(), code) + ".sz"] = name.ends_with("_pmt") ? model : outrun::courses::Zip(Text(salt + code + name));
      }
      files[folder + "obj_course_obj_sky_" + code + "_pmt.sz"] = Pattern(50, 8);
    }
  files["Stage/BEAC_R/oso_dyn_cs_BEAC_R_bin.sz"] = files["Stage/PALM_R/oso_cs_PALM_R_test.sz"] = Pattern(50, 9);
  return files;
}
inline void MakePcFolder(const fs::path& root, const std::string& salt, bool reverse = true) {
  fs::create_directories(root / "Scripts" / "bin");
  const Bytes model = outrun::courses::Zip(PcModel());
  for (const auto code : outrun::courses::kOutRun2.codes)
    for (const char* name : kNames)
      outrun::courses::WriteFile(root / "Stage" / std::string(code) / (With(name, code) + ".sz"),
                                 std::string_view(name).ends_with("_pmt") ? model : outrun::courses::Zip(Text(salt + std::string(code) + name)));
  if (reverse)
    for (const auto& [name, data] : ReverseFiles(salt, model)) outrun::courses::WriteFile(root / name, data);
  outrun::courses::WriteFile(root / "Stage" / "PALM" / "desktop.ini", Text("not a game file"));
}

// ---- the original Xbox
// A model with two objects: roads (a quad list, a triangle list and a strip; the last one transparent; two nodes, a matrix)
// and water (bump-mapped, two vertex streams). Four textures: DXT1 with holes, 32-bit in Morton order with three levels, a
// DXT5 cube map with two levels, 32-bit 8x2. `c2c`: the same in the layout of Coast 2 Coast: strips only, a detail level,
// whole numbers for the sharpness, a cube map with one level, longer parts, primitives and colours. The second object's
// header counts from itself, as in one old file of the disc.
inline Bytes XboxModel(bool c2c = false) {
  using Shorts = std::vector<uint16_t>;
  Bytes video, records, cube;
  for (int f = 0; f < 6; ++f) Add(cube, Fill(Pattern(c2c ? 64 : 64 + 16, 30 + f), 128));
  Bytes holes;
  for (int i = 0; i < 4; ++i) Add(holes, Pack(uint16_t(0), uint16_t(1), 0xFFFFFFFFu));
  const std::pair<int, Bytes> textures[] = {{0x0331002A | 0x0C00, holes},
                                            {0x0233002A | 0x0600, Pattern(84 * 4, 1)},
                                            {(c2c ? 0x0331002E : 0x0332002E) | 0x0F00, cube},
                                            {0x0131002A | 0x0700, Pattern(64, 2)}};
  for (const auto& [format, data] : textures) {
    Add(records, Pack(0x40001, int(video.size()), 0, format, 0));
    Add(video, Fill(data, 128));
  }
  Bytes system = Pack(0, 2, 4, 0, 0, 0, Ints(30), 0, Ints(4), "XPR0", 0, 0, records, 0);
  for (int o = 0; o < 2; ++o) {
    const bool water = o == 1;
    const int stride = water ? 44 : 24, count = 12, streams = water ? 2 : 1;
    Ints vertexAt(4);
    const Shorts indices = water ? Shorts{0, 1, 4, 5} : c2c ? Shorts{0, 1, 4, 5, 1, 2, 5, 6, 0, 1, 2, 3} : Shorts{0, 1, 5, 4, 0, 1, 5, 5, 6, 0, 9, 10, 8, 0, 1, 2, 3};
    for (int k = 0; k < streams; ++k) {
      vertexAt[size_t(k)] = int(video.size());
      for (int i = 0; i < count; ++i) {
        const float n = float(i);
        Add(video, Pack(float(i % 4) + float(k), float(i / 4), 0.3f * n, 0x12345678u * uint32_t(i + 1), n / 12.f, 0.25f));
        if (water) Add(video, Pack(0.5f, n / 3.f, 1.f, 0.f, 0.1f * n));
      }
    }
    const int header = int(system.size()), at = header + (c2c ? 52 : 48);
    std::map<std::string, int> place;
    Bytes blocks;
    const auto here = [&] { return at + int(blocks.size()); };
    const auto add = [&](const char* name, const Bytes& data) { place[name] = here(), Add(blocks, data); };
    add("nodes", water ? Pack(2, 1.5f, 1.f, 0.5f, 2.f, 0, 0, -1, -1, -1, 0, -1, -1, -1)
                       : Pack(1, 1.5f, 1.f, 0.5f, 2.f, 0, 0, -1, 1, -1, 0, c2c ? 1 : -1, -1, -1,  //
                              0x22, 1.5f, 1.f, 0.5f, 2.f, 0, 3, 0, -1, -1, 1, -1, -1, -1));
    add("matrices", water ? Bytes() : Pack(1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 5.f, 6.f, 7.f, 1.f));
    add("lists", water ? Pack(0, 1) : Pack(0, 1, 1, 1));
    add("groups", water ? Pack(0, 0, -1, 1, 0) : Pack(0, 0, -1, 2, 0, 0, -1, 2, 0, 1));
    if (c2c) {
      const Bytes box = Pack(1.f, 2.f, 3.f, 4.f);
      add("parts", water ? Pack(4, 0, 0, 1, box) : Pack(0, 0, 0, 1, box, 1, 1, 1, 1, box, 8, 0, 2, 1, box));
      add("primitives", water ? Pack(6, 0, 2, 4) : Pack(6, 0, 2, 4, 6, 4, 2, 4, 6, 8, 2, 4));
    } else {
      add("parts", water ? Pack(4, 0, 0, 1) : Pack(0, 0, 0, 1, 1, 1, 1, 1, 8, 0, 2, 1));
      add("primitives", water ? Pack(6, 0, 2, 1) : Pack(8, 0, 1, 2, 5, 4, 3, 1, 6, 13, 2, 1));
    }
    add("formats", Pack(streams, Ints(5), int(indices.size()) * 2, count * stride, water ? 0 : 0x112, stride, water ? 3 : 0));
    const Bytes unused = Pack(c2c ? 0x22400 : 0, 0, 0, 0, -1);
    if (c2c)
      add("materials", Pack(0, 0x5400, 0x26400, 0, -3, 0, 0, 0x22400, 7, 2, 0, 2, unused, unused,  //
                            0, 0x5401, 0x24C00, 0, 0, 0, 1, 0x22400, 0, 0, 0, 3, unused, unused));
    else
      add("materials", Pack(0, 0x5401, 0x489000, 0, -2.5f, 0, 0, 0x4AD000, 7, 1.9f, 0, 2, unused, unused,  //
                            0, 0x5401, 0x92000, 0, 0.f, 0, 1, 0x10C89000, 0, 0.f, 0, 3, unused, unused));
    add("colours", Pack(Pattern(68, 3 + o), Zero(c2c ? 4 : 0)));
    add("runtime", Zero(2 * 20));
    int table = here();
    Bytes vertices;
    for (int i = 0; i < 4; ++i) Add(vertices, table + 16 + i * 12);
    for (int i = 0; i < 4; ++i) Add(vertices, Pack(0, vertexAt[size_t(i)], 0));
    add("vertices", vertices);
    table = here();
    add("indices", Pack(table + 4, 0, table + 16, 0, indices));
    const Bytes record = Pack(0, place["indices"], place["vertices"], place["runtime"], place["matrices"], header, header, place["nodes"], place["lists"],
                              place["groups"], place["parts"], place["primitives"], place["formats"], place["materials"], place["colours"]);
    std::copy(record.begin(), record.end(), system.begin() + 24 + o * 60);
    if (c2c) {
      const int from = water ? header : 0;
      for (const char* name : {"nodes", "matrices", "lists", "groups", "parts", "primitives", "formats", "materials", "colours"}) Add(system, place[name] - from);
      Add(system, Pack(1, water ? 1 : 3, 2, 1));
    } else {
      Add(system, Pack(0x30, Ints(8), 1, 2, 1));
    }
    Add(system, Fill(blocks, 4));
  }
  return Pack(2, 4, int(system.size()), int(video.size()), system, video);
}
// Three course sections; `nodes` of each object of the model.
inline Bytes Visibility(const Ints& nodes) {
  Bytes body = Pack(0, 0);
  for (size_t i = 0; i < nodes.size(); ++i) Add(body, int(8 + nodes.size() * 4 + i * 20));
  for (const int n : nodes) Add(body, Pack(12, 16, 12, int16_t(0), int16_t(-1), int16_t(n - 1), int16_t(-1)));
  return Pack(int(body.size()), body);
}
inline Bytes Collision() {
  Bytes sections, places, all;
  for (int i = 0; i < 3; ++i) Add(sections, Pack(std::vector<float>(16, float(i)), 1.f, 0.5489f, 0.f, 0.999999f));
  for (const Bytes& block : {Zero(64), Zero(32), Zero(16), sections, Zero(144), Zero(16), Fill(Pack(uint16_t(0), uint16_t(1), uint16_t(2)), 16), Zero(16)})
    Add(places, int(64 + all.size())), Add(all, block);
  return Pack("COLI0105", 3, 0, places, Zero(16), all);
}
inline uint32_t Crc(const Bytes& data) {
  uint32_t crc = ~0u;
  for (const uint8_t b : data) {
    crc ^= b;
    for (int k = 0; k < 8; ++k) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
  }
  return ~crc;
}
// As the original Xbox game has its files: gzip behind "or2 <size> ", or zlib.
inline Bytes GameZip(const Bytes& data, bool gzip) {
  const Bytes zlib = outrun::courses::Zip(data);
  if (!gzip) return zlib;
  return Pack("or2 " + std::to_string(data.size()) + " ", uint8_t(0x1F), uint8_t(0x8B), uint8_t(8), Zero(6), uint8_t(255),
              Bytes(zlib.begin() + 2, zlib.end() - 4), Crc(data), uint32_t(data.size()));
}

using Files = std::map<std::string, Bytes>;
// The files of the made-up OutRun 2 disc, by name.
inline Files DiscFiles(const std::string& salt) {
  Files files;
  const Bytes model = GameZip(XboxModel(), true), model2 = GameZip(XboxModel(), false);
  const std::string codes[] = {"6A", "6B", "6C", "6D", "7A", "7B", "7C"};
  for (const auto& c : codes) {
    files["CS_CS_" + c + "_SMT.GZ"] = files["CS_ENV_" + c + "_SMT.GZ"] = model;
    files["OBJ_COURSE_OBJ_SKY_" + c + "_SMT.GZ"] = model2;
    if (c == "6A" || c == "7B") files["OBJ_COURSE_OBJ_CS_" + c + "_SMT.GZ"] = model2;
    files["CS_CS_" + c + "_SIN.GZ"] = GameZip(Visibility({2, 1}), false);
    files["CS_ENV_" + c + "_SIN.GZ"] = GameZip(Visibility({2, 1}), true);
    files["COLI_CS_" + c + "_BIN.GZ"] = GameZip(Collision(), c == "6B");
    for (const std::string t : {"MAYA_SPL_", "SCN_ENV_FOG_", "SCN_ENV_SUN_"}) files[t + c + "_BIN.GZ"] = GameZip(Text(salt + t + c), false);
  }
  // CSCDATA.BIN: seven stages (their numbers are 20-26) and two forks, the second a goal area.
  Bytes data;
  Ints at;
  for (int i = 0; i < 9; ++i) {
    const bool fork = i >= 7, goal = i == 8;
    const std::string name = fork ? "coli_BK_1N" : "coli_CS_" + codes[i];
    Ints w(61);
    w[0] = 20 + i, w[1] = goal ? 99 : 5, w[3] = 61 * 4, w[4] = 99, w[14] = fork || i % 2 == 1 ? 99 : 3, w[17] = 6, w[27] = 0x00640010 + i, w[29] = 4;
    w[46] = 61 * 4 + 16, w[48] = 0x70000 + (fork ? 244 : 100 + i * 10);
    for (int k = 49; k < 61; ++k) {
      const float value = float(k) * 1.5f + float(i);
      std::memcpy(&w[size_t(k)], &value, 4);
    }
    at.push_back(int(16 + 9 * 4 + data.size()));
    Add(data, Pack(w, name, Zero(16 - name.size()), uint16_t(0), uint16_t(4), 3.6f, 0, uint16_t(20 + i), uint16_t(3), 4.1f, 0, uint16_t(0xFFFF), uint16_t(0), 0.f, 0));
  }
  files["CSCDATA.BIN"] = Pack(16, 7, 16 + 7 * 4, 2, at, data);
  // default.xbe: the table of section ranges somewhere in it. (A stage with one range fixes where a row starts.)
  Bytes ranges, noise = Pattern(5000, 9);
  for (int i = 0; i < 7; ++i) Add(ranges, Fill(i == 3 ? Pack(int16_t(0), int16_t(50), -1) : Pack(int16_t(5), int16_t(20), int16_t(30), int16_t(90 + i), -1), 64));
  for (auto& b : noise) b &= 0x7F;
  files["default.xbe"] = Pack("XBEH", noise, ranges, Zero(900));
  // SCRIPTDATA.BIN: the two courses and their times.
  const auto course = [](const Ints& stages) {
    Bytes rows;
    for (int i = 0, n = int(stages.size()); i < n; ++i) {
      const bool last = i == n - 1;
      Add(rows, Pack(Ints(4), stages[size_t(i)], last ? 1 : 0, !last && n == 4 ? i + 1 : -1, !last && n == 3 ? i + 1 : -1, Ints(5)));
    }
    return rows;
  };
  const std::tuple<std::string, int, Bytes> script[] = {{"ScudCourse", 4, course({0, 1, 2, 3})},
                                                        {"OutrunTimes_SCUD", 4, Pack(80, 48, 55, 52)},
                                                        {"DaytonaCourse", 3, course({5, 6, 4})},
                                                        {"OutrunTimes_DAYTONA", 3, Pack(84, 130, 25)}};
  Bytes head = Pack(4, 0), body;
  for (const auto& [name, count, block] : script) {
    uint32_t hash = 0;
    for (const char c : name) hash = hash * 131 + uint32_t(c >= 'a' && c <= 'z' ? c - 32 : c);
    Add(head, Pack(hash, count, int(8 + 4 * 12 + body.size())));
    Add(body, block);
  }
  files["SCRIPTDATA.BIN"] = Pack(head, body);
  return files;
}
inline constexpr const char* kDiscMagic = "MICROSOFT*XBOX*MEDIA";
// A disc image as an Xbox reads it: XDVDFS with default.xbe and media\data1.cvm and data2.cvm (ISO 9660 behind a header).
inline Bytes DiscImageOf(const Files& files, const std::string& media = "media") {
  const auto volume = [&](auto&& wanted) {
    const int folder = 4 * 2048, sector = 18 + 4;
    Bytes body, entries;
    const auto entry = [&](const Bytes& name, int where, size_t size, uint8_t flags) {
      const size_t length = (33 + name.size() + 1) / 2 * 2;
      if (entries.size() % 2048 + length > 2048) entries = Fill(entries, 2048);
      Add(entries, Pack(uint8_t(length), uint8_t(0), where, 0, int(size), 0, Zero(7), flags, Zero(6), uint8_t(name.size()), name, Zero(length - 33 - name.size())));
    };
    entry({0}, 18, size_t(folder), 2), entry({1}, 18, size_t(folder), 2);
    const Bytes self = First(entries, 34);
    for (const auto& [name, data] : files)
      if (wanted(name)) entry(Text(name + ";1"), sector + int(body.size() / 2048), data.size(), 0), Add(body, Fill(data, 2048));
    if (entries.size() > size_t(folder)) std::abort();  // (too many files)
    entries.resize(size_t(folder));
    return Fill(Pack("CVMH", Zero(3 * 2048 - 4), Zero(16 * 2048), uint8_t(1), "CD001", Zero(150), self, Zero(2048 - 156 - 34), Zero(2048), entries, body), 2048);
  };
  const auto one = volume([](const std::string& name) { return name == "SCRIPTDATA.BIN"; });
  const auto two = volume([](const std::string& name) { return name != "SCRIPTDATA.BIN" && name != "default.xbe"; });
  const Bytes& exe = files.at("default.xbe");
  const auto node = [](int right, size_t sector, size_t size, int flags, const std::string& name) {
    return Fill(Pack(uint16_t(0), uint16_t(right), int(sector), int(size), uint8_t(flags), uint8_t(name.size()), name), 4);
  };
  const size_t exeAt = 35, oneAt = exeAt + (exe.size() + 2047) / 2048, twoAt = oneAt + one.size() / 2048;
  return Pack(Zero(32 * 2048), kDiscMagic, 33, 2048, Zero(2048 - 20 - 8 - 20), kDiscMagic,
              Fill(Pack(node(7, exeAt, exe.size(), 0, "default.xbe"), node(0, 34, 2048, 16, media)), 2048),
              Fill(Pack(node(6, oneAt, one.size(), 0, "data1.cvm"), node(0, twoAt, two.size(), 0, "data2.cvm")), 2048), Fill(exe, 2048), one, two);
}
// The files of the made-up Coast 2 Coast disc, by path, and its image: XDVDFS with plain folders (as chains of names).
inline Files C2cFiles(const std::string& salt) {
  Files files{{"default.xbe", Pattern(3000, 4)}, {"Sound/00.wma", Pattern(100, 5)}};
  const Bytes model = outrun::courses::Zip(XboxModel(true));
  for (const auto one : outrun::courses::kOutRun2.codes) {
    const std::string code(one);
    for (const char* name : kNames)
      files["Stage/" + code + "/" + With(name, code) + ".sz"] = std::string_view(name).ends_with("_pmt") ? model : outrun::courses::Zip(Text(salt + code + name));
    files["Stage/" + code + "/obj_course_obj_bk_" + code + "_pmt.sz"] = Pattern(50, 6);  // (not used: never read)
  }
  files.merge(ReverseFiles(salt, model));
  return files;
}
inline Bytes C2cImage(const Files& files) {
  struct Entry {
    std::string name;
    int sector;
    size_t size;
    bool folder;
  };
  Bytes body;
  const auto table = [](const std::vector<Entry>& entries) {
    const auto start = [](size_t at, const Entry& e) { return at % 2048 + (14 + e.name.size() + 3) / 4 * 4 > 2048 ? (at / 2048 + 1) * 2048 : at; };
    Bytes data;
    for (size_t i = 0; i < entries.size(); ++i) {
      const Entry& e = entries[i];
      data.resize(start(data.size(), e), 0xFF);
      const size_t follow = i + 1 < entries.size() ? start(data.size() + (14 + e.name.size() + 3) / 4 * 4, entries[i + 1]) : 0;
      Add(data, Fill(Pack(uint16_t(0), uint16_t(follow / 4), e.sector, int(e.size), uint8_t(e.folder ? 16 : 0), uint8_t(e.name.size()), e.name), 4));
    }
    return Fill(data, 2048);
  };
  const std::function<Bytes(const std::string&)> folder = [&](const std::string& path) {
    std::map<std::string, bool> names;
    for (const auto& [file, data] : files)
      if (file.starts_with(path)) {
        const std::string rest = file.substr(path.size());
        names[rest.substr(0, rest.find('/'))] = rest.find('/') != rest.npos;
      }
    std::vector<Entry> entries;
    for (const auto& [name, inner] : names) {
      const Bytes data = inner ? folder(path + name + "/") : files.at(path + name);
      entries.push_back({name, 34 + int(body.size() / 2048), data.size(), inner});
      Add(body, Fill(data, 2048));
    }
    return table(entries);
  };
  const Bytes root = folder("");
  return Pack(Zero(32 * 2048), kDiscMagic, 33, 2048, Zero(2048 - 20 - 8 - 20), kDiscMagic, root, body);
}
}  // namespace made_up
