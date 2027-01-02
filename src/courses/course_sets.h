// One set of extra courses in resources/extra: its stage folders (Stage/<code>), its course file (Scripts/..., for sets
// the game has no course for) and the manifest that lists their files. The same as ExtraSet in
// setup/portable/Or2Converter.cs; the game checks the manifests in extra_courses.cpp and extra_routes.cpp.
#pragma once
#include <array>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace outrun::courses {

struct SetFiles {
  std::string_view manifest, header;
  std::string_view script;  // empty: none
  std::span<const std::string_view> codes;

  // What the set has below resources/extra: its stage folders and course file, then its manifest.
  std::vector<std::string> Parts() const;
  // "Stage/<one of the codes>/<file>" and the course file: the only paths a manifest may list.
  bool Owns(std::string_view path) const;
};

// The 15 OutRun 2 stages of Coast 2 Coast, in stage id order 0-14.
inline constexpr std::string_view kOutRun2Codes[] = {"PALM", "LAKE", "INDU", "ALPI", "SNOW", "CLOU", "CAST", "GHOS",
                                                     "FORE", "DESE", "TULI", "METR", "RUIN", "CAPE", "IMPE"};
// The same and the game's own 15 stages (ids 15-29) in reverse (ids 30-44 and 45-59): folders of their own, which the game has no
// files of. A copy without them still has the others.
inline constexpr std::string_view kOutRun2ReverseCodes[] = {"PALM_R", "LAKE_R", "INDU_R", "ALPI_R", "SNOW_R", "CLOU_R", "CAST_R", "GHOS_R",
                                                            "FORE_R", "DESE_R", "TULI_R", "METR_R", "RUIN_R", "CAPE_R", "IMPE_R"};
inline constexpr std::string_view kOriginalReverseCodes[] = {"BEAC_R", "SEQU_R", "NIAG_R", "LASV_R", "ALAS_R", "GRAN_R", "SANF_R", "AMAZ_R",
                                                             "MACH_R", "YOSE_R", "MAYA_R", "NEWY_R", "PRIN_R", "FLOR_R", "EAST_R"};
// In the order they are driven (src/extra_routes.cpp).
inline constexpr std::string_view kScudCodes[] = {"6A", "6B", "6C", "6D"}, kDaytonaCodes[] = {"7B", "7C", "7A"};
inline constexpr SetFiles kOutRun2{"or2-manifest.txt", "OutRun2 C2C import v1", "", kOutRun2Codes};
inline constexpr SetFiles kOutRun2Reverse{"or2-reverse-manifest.txt", "OutRun2 C2C reverse import v1", "", kOutRun2ReverseCodes};
inline constexpr SetFiles kOriginalReverse{"original-reverse-manifest.txt", "OutRun Online C2C reverse import v1", "", kOriginalReverseCodes};
inline constexpr SetFiles kScudRace{"scud-manifest.txt", "OutRun2 Xbox Scud Race v1", "Scripts/csc_data_scud.bin", kScudCodes};
inline constexpr SetFiles kDaytona{"daytona-manifest.txt", "OutRun2 Xbox Daytona v1", "Scripts/csc_data_daytona.bin", kDaytonaCodes};

// Upper and lower case of A-Z only, as the discs' names need it.
char Lower(char c);
std::string Lower(std::string_view text);
bool SameText(std::string_view a, std::string_view b);  // ignoring case
// "<letters, digits, _>.sz", in any case: a file of a stage folder. (Not desktop.ini or a backup copy.)
bool IsStageFile(std::string_view name);

// Writes `set`'s manifest in `extra`: the header line, then per file "<path>\t<bytes>\t<sha256>" (path relative to the
// extra folder, '/' separated; lower-case hex), sorted. Lists those of `files` that are the set's.
void WriteManifest(const SetFiles& set, const std::filesystem::path& extra, std::vector<std::string> files);

// How many files the manifest lists when every stage is in it and every file is there (by size), else -1. No checksums:
// the screens call this when they open.
int CheckInstalled(const SetFiles& set, const std::filesystem::path& extra);

}  // namespace outrun::courses
