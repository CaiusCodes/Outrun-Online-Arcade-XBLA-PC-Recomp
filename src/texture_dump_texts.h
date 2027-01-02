#pragma once
#include "extra_menu_lang.h"

// outrun patch (j, 2027-01-01): the texts of Dump all textures in the game's five languages (docs/LANGUAGE.md), UTF-8.
// The menu ones (Help & Options > Textures) use only letters the game's menu fonts have in that language (no Spanish
// ü or Ñ, no French œ, ù, À or Ç: extra_menu_lang.h); the panel ones are drawn with the overlay font (letters up to
// U+00FF). {n}, {t} and {mb} are filled in by texture_dump_panel.cpp. The rest of the Textures card is English.
namespace outrun::texture_dump_texts {
using outrun::extra_menu::Translated;
// Menu: the Dump textures row's On, the new row and its value.
inline constexpr Translated kWhilePlaying = {"While playing", "Beim Spielen", "En jouant", "Al jugar", "Durante il gioco"};
inline constexpr Translated kDumpAll = {"Dump all textures", "Alle Texturen speichern", "Extraire toutes les textures",
                                        "Extraer todas las texturas", "Estrai tutte le texture"};
inline constexpr Translated kStart = {"Start", "Starten", "Lancer", "Iniciar", "Avvia"};
// Panel.
inline constexpr Translated kCounting = {"Counting textures...", "Texturen werden gezählt...", "Comptage des textures...",
                                         "Contando texturas...", "Conteggio texture..."};
inline constexpr Translated kDumping = {"Dumping textures {n} / {t}", "Texturen werden gespeichert {n} / {t}",
                                        "Extraction des textures {n} / {t}", "Extrayendo texturas {n} / {t}",
                                        "Estrazione texture {n} / {t}"};
inline constexpr Translated kCancelHint = {"Choose Dump all textures again to cancel.",
                                           "Zum Abbrechen noch einmal wählen.", "Choisis à nouveau pour annuler.",
                                           "Elige de nuevo para cancelar.", "Scegli di nuovo per annullare."};
inline constexpr Translated kDone = {"Textures dumped: {n} new in textures\\dumps",
                                     "Texturen gespeichert: {n} neu in textures\\dumps",
                                     "Textures extraites : {n} nouvelles dans textures\\dumps",
                                     "Texturas extraídas: {n} nuevas en textures\\dumps",
                                     "Texture estratte: {n} nuove in textures\\dumps"};
inline constexpr Translated kCancelled = {"Texture dump cancelled: {n} new", "Speichern abgebrochen: {n} neu",
                                          "Extraction annulée : {n} nouvelles", "Extracción cancelada: {n} nuevas",
                                          "Estrazione annullata: {n} nuove"};
inline constexpr Translated kNoSpace = {"Not enough disk space: about {mb} MB needed",
                                        "Nicht genug Speicherplatz: etwa {mb} MB nötig",
                                        "Espace disque insuffisant : environ {mb} Mo requis",
                                        "No hay espacio suficiente: se necesitan unos {mb} MB",
                                        "Spazio su disco insufficiente: servono circa {mb} MB"};
inline constexpr Translated kDiskFull = {"Disk full: texture dump stopped ({n} new)",
                                         "Datenträger voll: Speichern gestoppt ({n} neu)",
                                         "Disque plein : extraction arrêtée ({n} nouvelles)",
                                         "Disco lleno: extracción detenida ({n} nuevas)",
                                         "Disco pieno: estrazione interrotta ({n} nuove)"};
inline constexpr Translated kNoFiles = {"No game textures found", "Keine Spieltexturen gefunden",
                                        "Aucune texture du jeu trouvée", "No se encontraron texturas del juego",
                                        "Nessuna texture del gioco trovata"};
}  // namespace outrun::texture_dump_texts
