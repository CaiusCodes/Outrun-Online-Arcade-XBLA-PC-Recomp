// The menu texts that name an added course set (src/extra_menu_texts.h) and the set entries themselves.
#include "extra_menu.h"
#include "extra_menu_texts.h"
#include <algorithm>
#include <cstdio>
#include <set>
#include <string>

namespace menu = outrun::extra_menu;
int failures = 0;
void Check(bool good, const char* what) {
  if (!good) { ++failures; std::printf("FAIL: %s\n", what); }
}

int main() {
  constexpr uint32_t kCar = 0xAB42D0AE, kTransmission = 0xF79FB438, kMode = 0x3D6C92A6;
  constexpr uint32_t kGoal = 0x84DEFDCC, kOnePlayer = 0xE2D674AB;
  const auto with = [](uint32_t id, std::string_view own, std::string_view set, bool saved = false, uint32_t language = 1) {
    return menu::WithCourseSet(id, own, set, saved, language).value_or("-");
  };
  // Headers: with the set's name; with the original courses, or a text that isn't one of these, nothing changes.
  Check(with(kCar, "Select your car", "OutRun 2", true) == "OutRun 2: Select your car", "car header");
  Check(with(kTransmission, "Select Transmission", "Scud Race") == "Scud Race: Select Transmission", "longest English header");
  Check(with(kMode, "Sélectionne le mode de jeu", "Scud Race", false, 4) == "Scud Race", "a header that would be too long is the name alone");
  // Characters count, not bytes: 30 fit, 31 would reach the stripes at the bar's end.
  Check(with(kMode, "Elegir modo de juego", "OutRun 2", true, 5) == "OutRun 2: Elegir modo de juego" &&
            with(kMode, "Elegir modo de juego", "Scud Race", false, 5) == "Scud Race" &&
            with(kMode, "ÄÖÜäöüßéèàñ wählen ab", "Daytona", false, 3) == "Daytona: ÄÖÜäöüßéèàñ wählen ab" &&
            menu::Characters("für ñ É") == 7, "header length");
  Check(with(kCar, "Select your car", "") == "-", "original courses: the game's own header");
  Check(with(0x12345678, "Select your car", "OutRun 2") == "-" && !menu::HasAddition(0x12345678), "other texts");
  for (const auto& entry : menu::kEntries)
    for (const auto own : {"Select your car", "Select Transmission", "Select Game Mode", "Select car setting", "Select your music"})
      Check(with(kCar, own, entry.name) == std::string(entry.name) + ": " + own, "every English header fits");
  // Reverse: in every header after it is chosen, after the set's name; one that would be too long loses the game's own words.
  constexpr uint32_t kMusic = 0xC05EFA42;
  const auto reversed = [](uint32_t id, std::string_view own, std::string_view set, uint32_t language = 1) {
    return menu::WithCourseSet(id, own, set, true, language, true).value_or("-");
  };
  Check(reversed(kMusic, "Select your music", "") == "Reverse: Select your music" &&
            reversed(kMusic, "Musik wählen", "", 3) == "Umgekehrt: Musik wählen" &&
            reversed(kMusic, "Select your music", "OutRun 2") == "OutRun 2: Reverse" &&
            reversed(kMusic, "Sélectionne la musique", "OutRun 2", 4) == "OutRun 2: Inverse", "reverse headers");
  Check(with(menu::kSelectDirectionText, "Select Direction", "OutRun 2", true) == "OutRun 2: Select Direction" &&
            with(menu::kSelectDirectionText, "Select Direction", "") == "-", "the direction's own header");
  Check(reversed(kGoal, "Try.", "") == "-" && reversed(0x12345678, "Try.", "OutRun 2") == "-", "reverse changes headers only");
  for (const auto language : menu::kLanguages)
    Check(menu::Characters("OutRun 2: " + std::string(menu::kSelectDirection.In(language))) <= menu::kHeaderLength,
          "the question is asked in full for OutRun 2");
  static_assert(menu::ModeHasReverse(0) && menu::ModeHasReverse(3));
  // Results: said only where they aren't saved.
  Check(with(kGoal, "Try.", "Daytona") == "Try.\nResults aren't saved.", "not saved");
  Check(with(kGoal, "Try.", "OutRun 2", true) == "-" && with(kGoal, "Try.", "") == "-", "saved");
  // Single Player, whatever was chosen last.
  for (const auto set : {"", "Scud Race"}) {
    Check(with(kOnePlayer, "OutRun™ Online Arcade for 1 player!", set) ==
              "OutRun™ Online Arcade for 1 player!\nThe original courses.", "single player");
    Check(with(kOnePlayer, "OutRun™ Online Arcade für 1 Spieler!", set, false, 3) ==
              "OutRun™ Online Arcade für 1 Spieler!\nDie Originalstrecken.", "single player, German");
  }
  Check(with(0xAC6681A9, "View Single Player Leaderboards.", "") == "View Single Player Leaderboards.\nOriginal courses only." &&
            with(0x22A494D4, "View the OutRun Mode Leaderboards.", "OutRun 2") ==
                "View the OutRun Mode Leaderboards.\nOriginal courses only." &&
            with(0xAC6681A9, "Ver Marcadores para un jugador.", "", false, 5) ==
                "Ver Marcadores para un jugador.\nSolo recorridos originales.", "leaderboards");
  // Every text in all five languages: there, different from the English one, and only letters the menu fonts have there.
  struct Language { uint32_t id; const char* letters; };
  constexpr Language kFontLetters[] = {
      {1, ""}, {3, "ÄÖÜßäöü"}, {4, "ÈÉÊÎÛàçèéêîïôû"}, {5, "¡¿ÁÉÍÓÚáéíñóú"}, {6, "ÀÈÌàèéìòù"}};
  static_assert(std::size(kFontLetters) == std::size(menu::kLanguages));
  for (const auto* text : {&menu::kOutRun2About, &menu::kScudRaceAbout, &menu::kDaytonaAbout, &menu::kTheOriginals,
                           &menu::kOriginalsOnly, &menu::kNotSaved, &menu::kSelectDirection, &menu::kReverse,
                           &menu::kReverseAbout}) {
    for (const auto& [id, letters] : kFontLetters) {
      const auto shown = text->In(id);
      Check(!shown.empty() && (id == 1) == (shown == text->english), "a text in every language");
      for (size_t i = 0; i < shown.size(); ++i) {
        if (static_cast<unsigned char>(shown[i]) < 0x80) continue;
        Check(i+1 < shown.size() && std::string_view(letters).find(shown.substr(i, 2)) != std::string_view::npos, "a letter the menu fonts don't have");
        ++i;
      }
    }
    Check(text->In(2) == text->english && text->In(0) == text->english, "any other language id is English, as in the game");
  }
  constexpr menu::Translated kPartly{"English", "", "Français", "", ""};
  static_assert(kPartly.In(3) == "English" && kPartly.In(4) == "Français");
  // The entries: a picture each, and texts that fit the description box (five lines of up to about 29 characters;
  // tools/Test-ExtraTexts.py measures them with the player's own menu fonts).
  std::set<uint32_t> ids, icons;
  for (const auto& entry : menu::kEntries) {
    ids.insert({entry.text, entry.description});
    icons.insert(entry.icon);
    for (const auto language : menu::kLanguages) {
      const auto about = entry.about.In(language);
      size_t lines = 0, longest = 0;
      for (size_t from = 0; from <= about.size(); ++lines) {
        const auto end = std::min(about.find('\n', from), about.size());
        longest = std::max(longest, menu::Characters(about.substr(from, end-from)));
        from = end+1;
      }
      Check(lines <= 5 && longest <= 29, "the description's lines fit as they are");
      constexpr menu::Translated kNone{"No achievements.", "Erfolge deaktiviert.", "Succès désactivés.", "Sin logros.", "Obiettivi disattivati."};
      Check(about.ends_with(kNone.In(language)), "achievements");
      Check((about.find(menu::kNotSaved.In(language)) != about.npos) == (entry.set != 1), "results");
      Check(about.find(entry.name) != about.npos, "the set's name");  // ("Daytona" in "Daytona USA 2")
    }
  }
  for (const auto& [id, text] : menu::kDirectionTexts) Check(ids.insert(id).second, "the direction's ids are its own");
  Check(ids.size() == 2*std::size(menu::kEntries)+std::size(menu::kDirectionTexts) && icons.size() == std::size(menu::kEntries), "different ids and pictures");
  if (!failures) std::puts("PASS: added course sets named on every menu screen; original texts otherwise");
  return failures != 0;
}
