#pragma once
#include <array>
#include <cstdint>
#include <string_view>

// The menu texts of the extra course sets in the game's five languages (docs/LANGUAGE.md), UTF-8 as the game's own. They use
// the game's words (course = Strecke, recorrido, parcours, percorso) and its informal address, and only letters its
// menu fonts have in that language: no Spanish ü or Ñ, no French « », œ, ù, À or Ç. The card's box takes five lines of about 28
// characters, and breaks a longer one (tools/Test-ExtraTexts.py measures them in the player's own menu files). Set names and song titles stay as they are.
namespace outrun::extra_menu {
struct Translated {
  std::string_view english, german, french, spanish, italian;
  // `language`: user_language's ids. A language or text there is none for: English.
  constexpr std::string_view In(uint32_t language) const {
    const auto text = language == 3 ? german : language == 4 ? french : language == 5 ? spanish : language == 6 ? italian : english;
    return text.empty() ? english : text;
  }
};
inline constexpr uint32_t kLanguages[] = {1, 3, 4, 5, 6};
// Under the sets' entries in the main menu: at most five lines.
inline constexpr Translated kOutRun2About = {
    "15 added courses from\nOutRun 2, for 1 player.\nNo achievements.",
    "15 Zusatzstrecken aus\nOutRun 2 für 1 Spieler.\nErfolge deaktiviert.",
    "15 parcours supplémentaires\nd'OutRun 2, pour un joueur.\nSuccès désactivés.",
    "15 recorridos extra de\nOutRun 2, para un jugador.\nSin logros.",
    "15 percorsi extra di OutRun 2\nper giocatore singolo.\nObiettivi disattivati."};
inline constexpr Translated kScudRaceAbout = {
    "4 added courses from\nScud Race, for 1 player.\nResults aren't saved.\nNo achievements.",
    "4 Zusatzstrecken aus\nScud Race für 1 Spieler.\nErgebnisse werden nicht\ngespeichert.\nErfolge deaktiviert.",
    "4 parcours supplémentaires\nde Scud Race,\npour un joueur.\nRésultats non sauvegardés.\nSuccès désactivés.",
    "4 recorridos extra de\nScud Race, para un jugador.\nNo se guardan resultados.\nSin logros.",
    "4 percorsi extra di Scud Race\nper giocatore singolo.\nRisultati non salvati.\nObiettivi disattivati."};
inline constexpr Translated kDaytonaAbout = {
    "3 added courses from\nDaytona USA 2, for 1 player.\nResults aren't saved.\nNo achievements.",
    "3 Zusatzstrecken aus\nDaytona USA 2 für 1 Spieler.\nErgebnisse werden nicht\ngespeichert.\nErfolge deaktiviert.",
    "3 parcours supplémentaires\nde Daytona USA 2,\npour un joueur.\nRésultats non sauvegardés.\nSuccès désactivés.",
    "3 recorridos extra de\nDaytona USA 2,\npara un jugador.\nNo se guardan resultados.\nSin logros.",
    "3 percorsi extra di\nDaytona USA 2\nper giocatore singolo.\nRisultati non salvati.\nObiettivi disattivati."};
// Under Single Player.
inline constexpr Translated kTheOriginals = {
    "The original courses.",
    "Die Originalstrecken.",
    "Les parcours originaux.",
    "Los recorridos originales.",
    "I percorsi originali."};
// Under the leaderboards.
inline constexpr Translated kOriginalsOnly = {
    "Original courses only.",
    "Nur Originalstrecken.",
    "Parcours originaux seulement.",
    "Solo recorridos originales.",
    "Solo percorsi originali."};
// Under OutRun Mode, for Scud Race and Daytona.
inline constexpr Translated kNotSaved = {
    "Results aren't saved.",
    "Ergebnisse werden nicht\ngespeichert.",
    "Résultats non sauvegardés.",
    "No se guardan resultados.",
    "Risultati non salvati."};
// Normal or Reverse (extra_menu.h): the box's header, the right card, and the line under it while it is chosen. The left card
// is the game's own "Normal" (French "Normale": hence "la direction").
inline constexpr Translated kSelectDirection = {
    "Select Direction",
    "Fahrtrichtung wählen",
    "Choisis la direction",
    "Elige el sentido",
    "Scegli la direzione"};
inline constexpr Translated kReverse = {
    "Reverse",
    "Umgekehrt",
    "Inverse",
    "Inverso",
    "Inversa"};
inline constexpr Translated kReverseAbout = {
    "Results aren't saved. No achievements.",
    "Ergebnisse werden nicht gespeichert. Erfolge deaktiviert.",
    "Résultats non sauvegardés. Succès désactivés.",
    "No se guardan resultados. Sin logros.",
    "Risultati non salvati. Obiettivi disattivati."};
}  // namespace outrun::extra_menu
