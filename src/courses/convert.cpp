#include "convert.h"
#include "disc_image.h"
#include "files.h"
#include "model.h"
#include "stage_files.h"
#include "texts.h"
#include "zlib.h"

#include <algorithm>
#include <exception>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>

namespace outrun::courses {
namespace {
constexpr const SetFiles* kFirst[] = {&kOutRun2, &kOutRun2Reverse, &kOriginalReverse};
constexpr const SetFiles* kReverse[] = {&kOutRun2Reverse, &kOriginalReverse};
constexpr const SetFiles* kSecond[] = {&kScudRace, &kDaytona};

std::string Replace(std::string text, std::string_view from, std::string_view to) {
  if (const size_t at = text.find(from); at != text.npos) text.replace(at, from.size(), to);
  return text;
}
// `problem` with the first file that is missing, and how many more are.
std::string Missing(const char* problem, const std::vector<std::string>& files) {
  const std::string text = problem;
  return files.size() == 1 ? Say(text + " Missing: {0}.", {files[0]})
                           : Say(text + " Missing: {0} and {1} more.", {files[0], std::to_string(files.size() - 1)});
}

// Runs job(0) to job(count - 1) on up to `most` threads. The first exception stops the others and comes out here.
void InParallel(size_t count, unsigned most, const std::function<void(size_t)>& job) {
  std::atomic<size_t> next{0};
  std::exception_ptr failed;
  std::mutex mutex;
  const auto work = [&] {
    try {
      for (size_t i; (i = next++) < count;) job(i);
    } catch (...) {
      next = count;
      const std::lock_guard lock(mutex);
      if (!failed) failed = std::current_exception();
    }
  };
  std::vector<std::thread> threads;
  const unsigned wanted = std::min<unsigned>(most, unsigned(std::min<size_t>(count, 64)));
  try {
    while (threads.size() + 1 < wanted) threads.emplace_back(work);
  } catch (const std::system_error&) {  // (no more threads: this one does the work)
  }
  work();
  for (auto& thread : threads) thread.join();
  if (failed) std::rethrow_exception(failed);
}

// Shared by the jobs of one conversion.
struct Run {
  const std::filesystem::path& output;
  const Report& report;
  const std::atomic<bool>& cancel;
  size_t total = 1;
  Converted result{};
  size_t started = 0;
  std::mutex mutex{};

  void Next(const std::string& file) {
    if (cancel) throw Cancelled();
    const std::lock_guard lock(mutex);
    if (report) report(int(started * 100 / total), file);
    ++started;
  }
  void Write(const std::string& file, const Bytes& data) {
    WriteFile(output / FromUtf8(file), data);
    const std::lock_guard lock(mutex);
    result.written.push_back(file);
  }
  // Runs `work` on a file of the copy; what is wrong with that file is noted, anything else comes out.
  void Try(const std::function<const std::string&()>& name, const std::function<void()>& work) {
    std::string problem;
    try {
      return work();
    } catch (const Damaged& error) {
      problem = error.what();
    } catch (const WrongSource& error) {
      problem = error.what();
    } catch (const std::bad_alloc&) {
      problem = "not enough memory";
    }
    const std::lock_guard lock(mutex);
    result.errors.push_back({name(), problem});
  }
  Converted Finish() {
    std::sort(result.written.begin(), result.written.end());
    std::sort(result.errors.begin(), result.errors.end(), [](const FileError& a, const FileError& b) { return a.path < b.path; });
    if (report) report(100, "");
    return std::move(result);
  }
};

// ---- the 15 OutRun 2 stages from Coast 2 Coast
// The files every one of the 15 stage folders has, on the PC and on the Xbox ('#' = the stage's code). A folder without one
// of these is not a complete copy. (Stages have one to four more, which the game never opens: backgrounds, a second spline.)
constexpr const char* kStageFiles[] = {
    "cs_CS_#_pmt.sz", "cs_CS_#_bin.sz", "cs_ENV_#_pmt.sz", "cs_ENV_#_bin.sz", "coli_CS_#_bin.sz", "maya_spl_#_bin.sz",
    "obj_course_obj_cs_#_pmt.sz", "obj_course_obj_sky_#_pmt.sz", "oso_cs_#.sz", "oso_dyn_cs_#_bin.sz", "scn_env_fog_#_bin.sz",
    "scn_env_sun_#_bin.sz"};

// The files the game opens for a stage in reverse, as its stage table spells them ('#' = PALM_R, '~' = palm_r; the two copies
// differ in upper and lower case). The sky is the normal stage's. Its folder has one to six more that are never opened.
constexpr const char* kReverseFiles[] = {
    "cs_CS_#_pmt.sz", "cs_CS_#_bin.sz", "cs_ENV_#_pmt.sz", "cs_ENV_#_bin.sz", "coli_CS_#_bin.sz", "maya_spl_#_bin.sz",
    "obj_course_obj_cs_~_pmt.sz", "oso_cs_~.sz", "scn_env_fog_#_bin.sz", "scn_env_sun_#_bin.sz",
    "oso_dyn_cs_~_bin.sz"};  // (the last one: the OutRun 2 stages' only)

struct SourceFile {
  std::string name;  // "Stage/PALM/<name>", the folder in upper case
  std::filesystem::path path;  // in a PC folder
  const SetFiles* set = &kOutRun2;
};
std::vector<std::string> ReverseNames(const SetFiles& set) {
  std::vector<std::string> names;
  const size_t files = std::size(kReverseFiles) - (&set == &kOutRun2Reverse ? 0 : 1);
  for (const auto code : set.codes)
    for (const char* file : std::span(kReverseFiles, files))
      names.push_back("Stage/" + std::string(code) + "/" + Replace(Replace(file, "#", code), "~", Lower(code)));
  return names;
}
// What to tell the player about a copy without `sets` of the two in reverse. `missing`: the first file that is missing or damaged.
std::string WithoutReverse(size_t sets, bool damaged, const std::string& missing) {
  if (!sets) return {};
  if (sets == std::size(kReverse) && !damaged) return Say("This copy doesn't have the courses in reverse.");
  return Say("This copy doesn't have all courses in reverse. Missing or damaged: {0}.", {missing});
}
// The game files of the PC folder's stage `code`, by name; each name once, whatever its case.
std::vector<SourceFile> StageFolder(const std::filesystem::path& stages, std::string_view code) {
  std::vector<SourceFile> files;
  const auto folder = Child(stages, code);
  if (folder.empty()) return files;
  std::error_code error;
  for (std::filesystem::directory_iterator i(folder, error), end; !error && i != end; i.increment(error)) {
    const std::string name = Utf8(i->path().filename());
    std::error_code kind;
    if (IsStageFile(name) && i->is_regular_file(kind)) files.push_back({"Stage/" + std::string(code) + "/" + name, i->path()});
  }
  if (error) throw DiskError(Utf8(folder) + ": " + error.message());
  std::sort(files.begin(), files.end(), [](const SourceFile& a, const SourceFile& b) {
    const std::string x = Lower(a.name), y = Lower(b.name);
    return x != y ? x < y : a.name < b.name;
  });
  files.erase(std::unique(files.begin(), files.end(), [](const SourceFile& a, const SourceFile& b) { return SameText(a.name, b.name); }), files.end());
  return files;
}
// Which of kStageFiles `has` doesn't know, for all 15 stages.
std::vector<std::string> MissingStageFiles(const std::function<bool(const std::string&)>& has) {
  std::vector<std::string> missing;
  for (const auto code : kOutRun2.codes)
    for (const char* file : kStageFiles)
      if (std::string name = "Stage/" + std::string(code) + "/" + Replace(file, "#", code); !has(name)) missing.push_back(std::move(name));
  return missing;
}

std::string CheckPcFolder(const std::filesystem::path& root) {
  std::error_code error;
  if (root.empty() || !std::filesystem::is_directory(root, error)) return Say("This folder can't be found.");
  // (An unpacked Xbox disc has the PC version's folders and names, but models of its own kind.)
  if (!Child(root, "default.xbe").empty()) return Say(text::kUnpackedXbox);
  if (!Child(root, "SYSTEM.CNF").empty() || !Child(root, "PSP_GAME").empty()) return Say(text::kPlayStationC2c);
  if (!LooksLikeCoast2Coast(root))
    return Say("This isn't an OutRun 2006: Coast 2 Coast PC folder. Choose the folder that has Stage and Scripts in it.");
  std::vector<std::string> names;
  for (const auto code : kOutRun2.codes)
    for (const auto& file : StageFolder(Child(root, "Stage"), code)) names.push_back(Lower(file.name));
  std::sort(names.begin(), names.end());
  const auto missing = MissingStageFiles([&](const std::string& name) { return std::binary_search(names.begin(), names.end(), Lower(name)); });
  return missing.empty() ? "" : Missing("This isn't a complete PC copy of Coast 2 Coast.", missing);
}
// The files of the disc that the game opens, by stage.
std::vector<SourceFile> NeededFiles(const DiscImage& image) {
  std::vector<SourceFile> files;
  const auto names = image.Names();
  for (const auto code : kOutRun2.codes)
    for (const auto& name : names)
      if (std::any_of(std::begin(kStageFiles), std::end(kStageFiles),
                      [&](const char* file) { return SameText(name, "Stage/" + std::string(code) + "/" + Replace(file, "#", code)); }))
        files.push_back({"Stage/" + std::string(code) + name.substr(name.rfind('/')), {}});
  return files;
}
std::string CheckC2cImage(const std::filesystem::path& path) {
  const DiscImage image(path, DiscImage::Game::kCoast2Coast);
  const auto missing = MissingStageFiles([&](const std::string& name) { return image.Has(name); });
  if (!missing.empty()) return Missing("This disc image doesn't have all OutRun 2 courses.", missing);
  const auto files = NeededFiles(image);
  return std::all_of(files.begin(), files.end(), [&](const SourceFile& f) { return image.Whole(f.name); }) ? "" : Say(text::kCutOff);
}

// The files of the copy's sets in reverse, those it has whole. `image`: null for a PC folder.
struct Reverse {
  std::vector<SourceFile> files;
  std::vector<const SetFiles*> without;
  std::string missing;  // the first file it doesn't have
};
Reverse FindReverse(const std::filesystem::path& source, const DiscImage* image) {
  Reverse found;
  const auto stages = image ? std::filesystem::path() : Child(source, "Stage");
  for (const SetFiles* set : kReverse) {
    std::vector<SourceFile> files, there;
    std::string folder;  // of `there`
    for (const auto& name : ReverseNames(*set)) {
      SourceFile file{name, {}, set};
      if (image) {
        if (!image->Has(name) || !image->Whole(name)) break;
      } else {
        if (std::string code = name.substr(6, name.rfind('/') - 6); code != folder) there = StageFolder(stages, code), folder = std::move(code);
        const auto one = std::find_if(there.begin(), there.end(), [&](const SourceFile& f) { return SameText(f.name, name); });
        if (one == there.end()) break;
        file.path = one->path;
      }
      files.push_back(std::move(file));
    }
    const auto names = ReverseNames(*set);
    if (files.size() == names.size()) {
      std::move(files.begin(), files.end(), std::back_inserter(found.files));
      continue;
    }
    found.without.push_back(set);
    if (found.missing.empty()) found.missing = names[files.size()];
  }
  return found;
}

Converted ConvertCoast2Coast(const std::filesystem::path& source, Run& run) {
  std::vector<SourceFile> files;
  std::unique_ptr<DiscImage> image;
  std::error_code error;
  if (std::filesystem::is_directory(source, error)) {
    for (const auto code : kOutRun2.codes)
      for (auto& file : StageFolder(Child(source, "Stage"), code)) files.push_back(std::move(file));
  } else {
    image = std::make_unique<DiscImage>(source, DiscImage::Game::kCoast2Coast);
    files = NeededFiles(*image);
  }
  Reverse reverse = FindReverse(source, image.get());
  auto& without = reverse.without;
  std::move(reverse.files.begin(), reverse.files.end(), std::back_inserter(files));
  size_t damaged = files.size();  // the first file in reverse that is
  std::mutex mutex;
  const auto left_out = [&](const SetFiles* set) { return std::find(without.begin(), without.end(), set) != without.end(); };
  run.total = std::max<size_t>(files.size(), 1);
  // Four at a time: the largest models have a few MB.
  InParallel(files.size(), std::clamp(std::thread::hardware_concurrency() / 2, 1u, 4u), [&](size_t i) {
    const SourceFile& file = files[i];
    const bool extra = file.set != &kOutRun2;
    if (extra) {
      const std::lock_guard lock(mutex);
      if (left_out(file.set)) return;  // (one of its files was damaged)
    }
    std::string target = file.name;
    const bool model = target.size() > 7 && SameText(std::string_view(target).substr(target.size() - 7), "_pmt.sz");
    if (model) target.replace(target.size() - 7, 7, "_smt.sz");
    run.Next(target);
    const auto convert = [&] {
      // (Unpacked even when copied as it is: a damaged file is found here, not in a race.)
      Bytes data = image ? image->Read(file.name) : ReadFile(file.path);
      const Bytes plain = Unzip(data);
      std::vector<int> nodes;
      if (model) data = Zip(image ? ConvertXboxModel(plain, nodes) : ConvertPcModel(plain));
      return data;
    };
    if (!extra) return run.Try([&]() -> const std::string& { return target; }, [&] { run.Write(target, convert()); });
    Bytes data;
    try {
      data = convert();
    } catch (const std::exception&) {  // (damaged, or it can't be read)
      const std::lock_guard lock(mutex);
      damaged = std::min(damaged, i);
      if (!left_out(file.set)) without.push_back(file.set);
      return;
    }
    run.Write(target, data);
  });
  if (damaged < files.size() && reverse.missing.empty()) reverse.missing = files[damaged].name;
  for (const SetFiles* set : without) {
    std::erase_if(run.result.written, [&](const std::string& name) { return set->Owns(name); });
    for (const auto code : set->codes) std::filesystem::remove_all(run.output / "Stage" / code, error);
  }
  run.result.without = without;
  run.result.reverse_problem = WithoutReverse(without.size(), damaged < files.size(), reverse.missing);
  return run.Finish();
}

// ---- the Scud Race and Daytona stages from OutRun 2. The game has no stage numbers for them, so each borrows the one of an
// OutRun 2 stage while its route runs (src/extra_routes.cpp): its folder Stage/6A has the files under the borrowed stage's
// names (cs_CS_LAKE_smt.sz).
enum class Kind { kModel, kVisibility, kCollision, kTable };
struct DiscFile {
  const char *source, *target;  // name on the disc ('#' = the stage), name in the game ('#' = the borrowed stage)
  Kind kind;
  bool needed = true;
};
// (A visibility file follows its model.)
constexpr DiscFile kDiscFiles[] = {
    {"CS_CS_#_SMT.GZ", "cs_CS_#_smt.sz", Kind::kModel},
    {"CS_ENV_#_SMT.GZ", "cs_ENV_#_smt.sz", Kind::kModel},
    {"OBJ_COURSE_OBJ_SKY_#_SMT.GZ", "obj_course_obj_sky_#_smt.sz", Kind::kModel},
    {"OBJ_COURSE_OBJ_CS_#_SMT.GZ", "obj_course_obj_cs_#_smt.sz", Kind::kModel, false},  // (only 6A and 7B have it)
    {"CS_CS_#_SIN.GZ", "cs_CS_#_bin.sz", Kind::kVisibility},
    {"CS_ENV_#_SIN.GZ", "cs_ENV_#_bin.sz", Kind::kVisibility},
    {"COLI_CS_#_BIN.GZ", "coli_CS_#_bin.sz", Kind::kCollision},
    {"MAYA_SPL_#_BIN.GZ", "maya_spl_#_bin.sz", Kind::kTable},
    {"SCN_ENV_FOG_#_BIN.GZ", "scn_env_fog_#_bin.sz", Kind::kTable},
    {"SCN_ENV_SUN_#_BIN.GZ", "scn_env_sun_#_bin.sz", Kind::kTable}};
constexpr const char* kCourseSources[] = {"SCRIPTDATA.BIN", "CSCDATA.BIN", "default.xbe"};
// Stage -> the OutRun 2 stage it borrows its number and file names from (src/extra_routes.cpp).
struct Borrowed {
  std::string_view code, from;
};
constexpr Borrowed kBorrowed[] = {{"6A", "LAKE"}, {"6B", "INDU"}, {"6C", "ALPI"}, {"6D", "SNOW"}, {"7B", "CLOU"}, {"7C", "CAST"}, {"7A", "FORE"}};

std::string CheckOutRun2(const DiscImage& image) {
  std::vector<std::string> needed(std::begin(kCourseSources), std::end(kCourseSources)), missing;
  for (const auto& stage : kBorrowed)
    for (const auto& file : kDiscFiles)
      if (file.needed) needed.push_back(Replace(file.source, "#", stage.code));
  for (const auto& name : needed)
    if (!image.Has(name)) missing.push_back(name);
  if (missing.size() == needed.size() - 1) return Say(text::kNotOutRun2);  // (every disc has default.xbe)
  if (!missing.empty()) return Missing("This OutRun 2 disc image doesn't have all Scud Race and Daytona files.", missing);
  return std::all_of(needed.begin(), needed.end(), [&](const std::string& name) { return image.Whole(name); }) ? "" : Say(text::kCutOff);
}

Converted ConvertOutRun2(const std::filesystem::path& path, Run& run) {
  const DiscImage image(path, DiscImage::Game::kOutRun2);
  if (const std::string problem = CheckOutRun2(image); !problem.empty()) throw WrongSource(problem);
  run.total = std::size(kBorrowed) * std::size(kDiscFiles);
  for (const SetFiles* set : SetsOf(Part::kScudAndDaytona)) {
    std::string current = "SCRIPTDATA.BIN";
    run.Try([&]() -> const std::string& { return current; }, [&] {
      const Bytes course = BuildRoute(*set, image.Read("SCRIPTDATA.BIN"), image.Read("CSCDATA.BIN"), image.Read("default.xbe"));
      current = set->script;
      run.Write(current, course);
    });
  }
  // Two stages at a time: the largest models have 26 MB, and each is in memory a few times over while it is converted.
  // Nothing of a stage is written before all its files are converted and checked.
  InParallel(std::size(kBorrowed), 2, [&](size_t i) {
    const Borrowed& stage = kBorrowed[i];
    std::string current(stage.code);
    run.Try([&]() -> const std::string& { return current; }, [&] {
      std::vector<std::pair<std::string, Bytes>> files;
      std::vector<std::pair<std::string, std::vector<int>>> models;  // nodes of each model's objects
      int sections = -1;
      for (const DiscFile& file : kDiscFiles) {
        current = Replace(file.source, "#", stage.code);
        run.Next(current);
        if (!file.needed && !image.Has(current)) continue;
        Bytes data = Unpack(image.Read(current));
        int found = -1;
        if (file.kind == Kind::kModel) {
          std::vector<int> nodes;
          data = ConvertXboxModel(data, nodes);
          models.emplace_back(file.target, std::move(nodes));
        } else if (file.kind == Kind::kVisibility) {
          const std::string model = Replace(file.target, "_bin.sz", "_smt.sz");
          found = CheckVisibility(data, std::find_if(models.begin(), models.end(), [&](const auto& m) { return m.first == model; })->second);
        } else {
          if (file.kind == Kind::kCollision) data = ConvertCollision(data), found = CheckCollision(data);
          data = WithSize(data);
        }
        if (found >= 0 && sections >= 0 && found != sections) throw Damaged("the stage's files disagree about the number of course sections");
        if (found >= 0) sections = found;
        files.emplace_back("Stage/" + std::string(stage.code) + "/" + Replace(file.target, "#", stage.from), Zip(data));
      }
      for (const auto& [name, data] : files) run.Write(name, data);
    });
  });
  return run.Finish();
}
}  // namespace

std::span<const SetFiles* const> SetsOf(Part part) {
  if (part == Part::kOutRun2) return kFirst;
  return kSecond;
}

bool LooksLikeCoast2Coast(const std::filesystem::path& folder) {
  const auto scripts = Child(folder, "Scripts"), stages = Child(folder, "Stage");
  return !scripts.empty() && !stages.empty() && !Child(scripts, "bin").empty() && Child(folder, "default.xbe").empty() &&
         std::any_of(kOutRun2.codes.begin(), kOutRun2.codes.end(), [&](std::string_view code) { return !Child(stages, code).empty(); });
}

ReverseSets ReverseIn(const std::filesystem::path& source) {
  Reverse found;
  try {
    std::error_code error;
    if (std::filesystem::is_directory(source, error)) {
      found = FindReverse(source, nullptr);
    } else {
      const DiscImage image(source, DiscImage::Game::kCoast2Coast);
      found = FindReverse(source, &image);
    }
  } catch (const std::exception&) {  // (then it isn't there for the courses either)
    found.without.assign(std::begin(kReverse), std::end(kReverse));
  }
  return {int(std::size(kReverse) - found.without.size()), WithoutReverse(found.without.size(), false, found.missing)};
}

std::string CheckSource(Part part, const std::filesystem::path& source) {
  try {
    std::error_code error;
    const bool file = std::filesystem::is_regular_file(source, error);
    if (part == Part::kOutRun2) return file ? CheckC2cImage(source) : CheckPcFolder(source);
    return file ? CheckOutRun2(DiscImage(source, DiscImage::Game::kOutRun2)) : Say("This file can't be found.");
  } catch (const WrongSource& error) {
    return error.what();
  } catch (const std::exception& error) {
    return Say("This file can't be read. {0}", {error.what()});
  }
}

Converted Convert(Part part, const std::filesystem::path& source, const std::filesystem::path& output, const Report& report,
                  const std::atomic<bool>& cancel) {
  Run run{output, report, cancel};
  return part == Part::kOutRun2 ? ConvertCoast2Coast(source, run) : ConvertOutRun2(source, run);
}

}  // namespace outrun::courses
