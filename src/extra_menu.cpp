#include "extra_menu.h"
#include "frontend_patch.h"
#include "smos_editor.h"
#include <rex/crypto/sha256.h>
#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <string_view>

namespace outrun::extra_menu {
namespace {
using namespace outrun::smos;
// main_menu offsets (the original's; removing Achievements moves nothing). The menu is a seven-field
// descriptor (global 4: selected card, its place on screen, ..., cards, headings, descriptions) built twice,
// for the trial (global 0) and the full game (global 1). Each list starts with Single Player: `after` is
// the instruction behind that entry, `array` the op_22 that closes the list, `count` its length.
struct List { size_t after, array; uint32_t count; };
constexpr List kTrialCards{0x6F, 0xC8, 5}, kTrialHeadings{0xD4, 0xF2, 6}, kTrialDescriptions{0xFE, 0x11C, 6};
constexpr List kFullCards{0x14C, 0x190, 4}, kFullHeadings{0x19C, 0x1B0, 4}, kFullDescriptions{0x1BC, 0x1D0, 4};
// Where the selected card (global 4, field 0) picks its action id (global 2) or its script (global 3):
// `57 <2|3>  57 04 51 00 23  23`. The shown card becomes the original one between the two index
// instructions: a table goes under the load of global 4, and one more op_23 after its field 0.
constexpr size_t kLookups[] = {0x584, 0x60E, 0x62B, 0x808};
// On A, once the entry may start (past the sign-in and trial checks).
constexpr size_t kStart = 0x7E0;
// Where the menu opens anew, after a race or from the title: `51 00 | 51 00 28 01 00 04`, global 4's selected card = 0,
// then the same for its place on screen (field 1). An added set's card is always one of the four places.
constexpr size_t kFirstCard[] = {0x389, 0x391};
constexpr uint32_t kOriginalEntries = 5;  // Single Player, Multiplayer, Leaderboards, Help & Options, Unlock (trial)

void Append(std::vector<uint8_t>& to, const std::vector<uint8_t>& from) { to.insert(to.end(), from.begin(), from.end()); }
// One small number per shown card, as an array.
std::vector<uint8_t> Table(const std::vector<uint8_t>& values) {
  std::vector<uint8_t> b;
  for (auto value : values) b.insert(b.end(), {0x51, value});
  Array(b, uint32_t(values.size()));
  return b;
}
}  // namespace

std::vector<uint8_t> AddCourseSets(std::span<const uint8_t> script, std::span<const int> sets, bool send) {
  if (script.size() != outrun::frontend::kMainMenuSize)
    throw std::invalid_argument("Unrecognized main menu script; no course set entries");
  if (sets.empty() && !send) return {script.begin(), script.end()};
  std::vector<uint8_t> cards, headings, descriptions;
  std::vector<uint8_t> originals{0}, courseSets{0};  // by shown card: the original card, the course set
  for (const int set : sets) {
    const auto entry = std::find_if(std::begin(kEntries), std::end(kEntries), [&](const Entry& e) { return e.set == set; });
    if (entry == std::end(kEntries)) throw std::invalid_argument("Unknown course set");
    Append(cards, Push({entry->text, entry->icon}));
    Array(cards, 2);
    Append(headings, Push({entry->text}));
    Append(descriptions, Push({entry->description}));
    originals.push_back(0);  // Single Player's action and script
    courseSets.push_back(uint8_t(set));
  }
  for (uint8_t i = 1; i < kOriginalEntries; ++i) { originals.push_back(i); courseSets.push_back(0); }

  std::vector<Insertion> insertions;
  for (const auto& list : {kTrialCards, kFullCards}) insertions.push_back({list.after, cards});
  for (const auto& list : {kTrialHeadings, kFullHeadings}) insertions.push_back({list.after, headings});
  for (const auto& list : {kTrialDescriptions, kFullDescriptions}) insertions.push_back({list.after, descriptions});
  constexpr uint8_t lookup[] = {0x57, 0x04, 0x51, 0x00, 0x23, 0x23};
  for (const size_t at : kLookups) {
    if (script[at] != 0x57 || (script[at+1] != 2 && script[at+1] != 3) ||
        !std::equal(std::begin(lookup), std::end(lookup), script.begin()+at+2))
      throw std::invalid_argument("Main menu selection code not recognized");
    insertions.push_back({at+2, Table(originals)});
    insertions.push_back({at+7, {0x23}});
  }
  // The card of the set just driven instead of Single Player: native 63(kFirstCardSetting) in place of the 0.
  constexpr uint8_t store[] = {0x28, 0x01, 0x00, 0x04};
  for (const size_t at : kFirstCard) {
    if (script[at-2] != 0x51 || script[at-1] != 0 || script[at] != 0x51 || script[at+1] != (at == kFirstCard[0] ? 0 : 1) ||
        !std::equal(std::begin(store), std::end(store), script.begin()+at+2))
      throw std::invalid_argument("Main menu first card not recognized");
    insertions.push_back({at, {0x18, 0x52, uint8_t(kFirstCardSetting >> 8), uint8_t(kFirstCardSetting & 0xFF),
                               0x32, 1, 0x00, 0x3F, 0, 0, 0x01, 0x87}});
  }
  // native 64(kCourseSetSetting, the shown card's course set, 1), result dropped.
  std::vector<uint8_t> start{0x52, uint8_t(kCourseSetSetting >> 8), uint8_t(kCourseSetSetting & 0xFF)};
  Append(start, Table(courseSets));
  start.insert(start.end(), {0x57, 0x04, 0x51, 0x00, 0x23, 0x23, 0x51, 0x01,
                             0x32, 3, 0x00, 0x40, 0, 0, 0x02, 0x4A, 0x18});
  // The tables after the code stay word aligned: balanced push/pops.
  size_t added = start.size();
  for (const auto& insertion : insertions) added += insertion.bytes.size();
  for (; added % 4; added += 3) start.insert(start.end(), {0x51, 0, 0x18});
  insertions.push_back({kStart, start});

  Relocation relocation(script, std::move(insertions));
  auto result = relocation.Build();
  for (const auto& list : {kTrialCards, kTrialHeadings, kTrialDescriptions, kFullCards, kFullHeadings, kFullDescriptions}) {
    const auto at = relocation.Map(list.array);
    if (result[at] != 0x22 || Read(result, at+3) != list.count) throw std::invalid_argument("Main menu lists not recognized");
    Write(result, at+3, list.count+uint32_t(sets.size()));
  }
  return result;
}

namespace {
// Native calls as the scripts make them (the last two bytes are the script's source line, for the game's own messages).
std::vector<uint8_t> Native(uint8_t index, uint8_t arguments) { return {0x32, arguments, 0, index, 0, 0, 0, 1}; }
std::vector<uint8_t> Setting(uint32_t id) { return {0x52, uint8_t(id >> 8), uint8_t(id)}; }
std::vector<uint8_t> Ask(uint32_t id) {  // native 63(id)
  auto code = Setting(id);
  Append(code, Native(63, 1));
  return code;
}
std::vector<uint8_t> Send(uint32_t id, const std::vector<uint8_t>& value) {  // native 64(id, value, 1), result dropped
  auto code = Setting(id);
  Append(code, value);
  code.insert(code.end(), {0x51, 1});
  Append(code, Native(64, 3));
  code.push_back(0x18);
  return code;
}
std::vector<uint8_t> Jump(uint8_t op, size_t over) { return {op, uint8_t(over >> 8), uint8_t(over)}; }
constexpr uint8_t kIfFalse = 0x14, kAlways = 0x15;
// Balanced push/pops until the tables after the code stay word aligned.
void Align(std::vector<Insertion>& insertions) {
  size_t added = 0;
  for (const auto& insertion : insertions) added += insertion.bytes.size()-insertion.removed;
  for (auto& last = insertions.back().bytes; added % 4; added += 3) last.insert(last.end(), {0x51, 0, 0x18});
}
void Check(std::span<const uint8_t> script, size_t size, std::string_view sha256, const char* what) {
  if (script.size() != size ||
      rex::crypto::sha256(std::string_view(reinterpret_cast<const char*>(script.data()), script.size())) != sha256)
    throw std::invalid_argument(what);
}
}  // namespace

// Global 0 is the mode select's descriptor, made once; field 4 holds its cards. Each time the screen opens from the
// transmission select (where it puts the selection back on the first card) it now gets the cards anew: all five, or
// OutRun Mode alone. The menu manager and the selection's right end go by the list's length.
std::vector<uint8_t> ChangeModeSelect(std::span<const uint8_t> script, bool limit, bool direction) {
  constexpr size_t kCards = 0x5E, kSecondCard = 0x6F, kCardsEnd = 0xC2, kOpened = 0x1A3;
  // On A: `<card 2 or 4, the Time Attack modes>  branch if false`, to the music select, else to the car setting.
  constexpr size_t kNext = 0x657;
  Check(script, kModeSelectSize, "cf2f22562d6c8d6d29a000de0722a3c55a81e51b8eee188038e1df2c96e82176",
        "Unrecognized mode select script; the game's own stays");
  std::vector<Insertion> insertions;
  if (limit) {
    std::vector<uint8_t> all(script.begin()+kCards, script.begin()+kCardsEnd), one(script.begin()+kCards, script.begin()+kSecondCard);
    Array(one, 1);
    auto code = Ask(kOneModeSetting);
    Append(code, Jump(kIfFalse, one.size()+3));  // 0: all of them
    Append(code, one);
    Append(code, Jump(kAlways, all.size()));
    Append(code, all);
    code.insert(code.end(), {0x51, 0x04, 0x28, 0x01, 0x00, 0x00});  // global 0 [4] =
    insertions.push_back({kOpened, code});
  }
  if (direction) {
    // ... or (the direction is asked and this is not the trial, global 4)
    auto code = Send(kAskDirectionSetting, {0x57, 0x00, 0x51, 0x00, 0x23});  // global 0 [0], the chosen card
    Append(code, Ask(kAskDirectionSetting));
    code.insert(code.end(), {0x57, 0x04, 0x3D, 0x4F, 0x50});
    insertions.push_back({kNext, code});
  }
  if (insertions.empty()) return {script.begin(), script.end()};
  Align(insertions);
  return Relocation(script, std::move(insertions)).Build();
}

// The box has two cards, global 2 the chosen one. Global 3, its two cards' widgets, gets two more fields: whether it asks for
// the direction (read each time it opens), and the two directions as the other screens ask for them, [name, 0, card colour].
std::vector<uint8_t> AddDirection(std::span<const uint8_t> script) {
  constexpr size_t kWidgets = 0x81;           // op_22 that closes global 3's list of two
  constexpr size_t kTextsSet = 0x38D;         // opened: every text is set, next the chosen card is lit
  constexpr size_t kVoice = 0x6D5, kVoiceEnd = 0x6E5;  // on A: the announcer's "Normal" or "Tuned" (command 87)
  constexpr size_t kIndexRead = 0x799, kCardRead = 0x7A4;  // the two functions other screens call, at their return
  constexpr uint32_t kGreenCard = 0x4BDE5BC7, kRedCard = 0xBF1A549A;
  Check(script, kCarSettingSize, "f2554b03492e585ed7ad9dc1d02953a40270a3493de7a530397a494fea2f8219",
        "Unrecognized car setting script; the game's own stays, without the direction");
  const std::vector<uint8_t> asks{0x57, 3, 0x51, 2, 0x23};  // global 3 [2]
  // Only where this is the direction.
  const auto only = [&](const std::vector<uint8_t>& code) {
    auto all = asks;
    Append(all, Jump(kIfFalse, code.size()));
    Append(all, code);
    return all;
  };
  std::vector<uint8_t> fields{0x51, 0};
  for (const auto& [name, colour] : {std::pair{kNormalText, kGreenCard}, std::pair{kReverseText, kRedCard}}) {
    Append(fields, Push({name}));
    fields.insert(fields.end(), {0x51, 0});
    Append(fields, Push({colour}));
    Array(fields, 3);
  }
  Array(fields, 2);
  Array(fields, 4);

  // The car's name, its top speeds and the tab "Time Attack Mode" are one group, which the transmission select hides too.
  std::vector<uint8_t> texts = Send(kDirectionSetting, {0x51, 0});
  const auto call = [&](uint8_t native, std::initializer_list<uint32_t> arguments) {
    Append(texts, Push(arguments));
    Append(texts, Native(native, uint8_t(arguments.size())));
    texts.push_back(0x18);
  };
  call(28, {0x38EF8682});
  for (const uint32_t header : {0x391C184Eu, 0x3523ECF1u}) call(30, {header, kSelectDirectionText});
  for (const uint32_t right : {0x4AEAE4D4u, 0xE2FC5499u, 0x55B6357Fu, 0xDFD7FCBDu, 0x1DD3F583u, 0xCFBF1D03u})
    call(30, {right, kReverseText});
  for (const uint32_t line : {0xF6132EE6u, 0x4143FDE9u, 0xCB53AD31u, 0x908B49A3u, 0xDFC204E4u, 0x1505C8D0u})
    call(30, {line, kReverseAboutText});  // (shown under the cards, while the right one is chosen)
  // The car as its own screen gives it is under the setting's id: [name, picture, card colour].
  Append(texts, Send(kMirrorSetting, {0x07, 2, 0x51, 1, 0x23, 0x3C}));
  call(31, {0xEBC16BEF, kMirroredPicture});
  auto opened = Ask(kAskDirectionSetting);
  opened.insert(opened.end(), {0x51, 2, 0x28, 1, 0, 3});  // global 3 [2] =
  Append(opened, only(texts));

  auto chosen = Send(kDirectionSetting, {0x57, 2});
  Append(chosen, Jump(kAlways, kVoiceEnd-kVoice));
  std::vector<Insertion> insertions{
      {kWidgets, fields, 7},
      {kTextsSet, opened},
      {kVoice, only(chosen)},
      {kIndexRead, only({0x18, 0x51, 0})},  // (the race's car setting: Normal)
      {kCardRead, only({0x18, 0x57, 3, 0x51, 3, 0x23, 0x57, 2, 0x23})}};
  Align(insertions);
  return Relocation(script, std::move(insertions)).Build();
}
}
