using System;
using System.Collections.Generic;

// The texts of Setup > Extra courses, and of its two rows on the launcher, in the game's five languages (docs/LANGUAGE.md). The code has the English text; Say() gives
// the player's: ExtraCoursesForm sets Language while it is open, everything else stays English, as the rest of Setup is.
// Not here: the technical reason a single file could not be converted (Or2FileError), meant for a bug report.
// The words and the informal address are the game's own. Buttons are named in the texts exactly as they are labelled.
namespace Outrun.Setup {
    internal static class ExtraTexts {
        internal static int Language=1;  // PortableGame.LanguageIds
        internal static readonly HashSet<string> Missing=new HashSet<string>();  // asked for, but not in the table (ExtraCoursesTests)
        internal static string Say(string english,params object[] values){return In(Language,english,values);}
        internal static string In(int language,string english,params object[] values) {
            string[] row;int column=Array.IndexOf(Columns,language);string text=english;
            if(!Table.TryGetValue(english,out row))lock(Missing)Missing.Add(english);
            else if(column>=0&&!String.IsNullOrEmpty(row[column]))text=row[column];
            return values.Length==0?text:String.Format(text,values);
        }
        internal static readonly int[] Columns={3,5,4,6};  // German, Spanish, French, Italian
        internal static readonly Dictionary<string,string[]> Table=new Dictionary<string,string[]> {
            {"Extra courses",new[]{
                "Zusatzstrecken",
                "Recorridos extra",
                "Parcours supplémentaires",
                "Percorsi extra"}},
            {"Optional. Add courses from your own copy of either game.",new[]{
                "Optional. Füge Strecken aus deiner eigenen Kopie dieser Spiele hinzu.",
                "Opcional. Añade recorridos desde tu propia copia de estos juegos.",
                "Facultatif. Ajoute des parcours depuis ta propre copie de ces jeux.",
                "Facoltativo. Aggiungi percorsi dalla tua copia di questi giochi."}},
            {"Songs play from your copy, so keep it where it is.\nPlayStation 2 and PSP versions aren't supported.",new[]{
                "Die Songs werden von deiner Kopie abgespielt, also lass sie, wo sie ist.\nVersionen für PlayStation 2 und PSP werden nicht unterstützt.",
                "Las canciones se reproducen desde tu copia, así que déjala donde está.\nLas versiones de PlayStation 2 y PSP no son compatibles.",
                "Les musiques sont lues depuis ta copie, alors laisse-la où elle est.\nLes versions PlayStation 2 et PSP ne sont pas prises en charge.",
                "I brani vengono letti dalla tua copia, quindi lasciala dov'è.\nLe versioni PlayStation 2 e PSP non sono supportate."}},
            {"15 OutRun 2 courses, reverse courses and 21 songs",new[]{
                "15 OutRun-2-Strecken, Strecken in Gegenrichtung und 21 Songs",
                "15 recorridos de OutRun 2, recorridos en sentido inverso y 21 canciones",
                "15 parcours d'OutRun 2, parcours en sens inverse et 21 musiques",
                "15 percorsi di OutRun 2, percorsi in senso inverso e 21 brani"}},
            {"Change",new[]{
                "Ändern",
                "Cambiar",
                "Modifier",
                "Cambia"}},
            {"Add again",new[]{
                "Neu hinzufügen",
                "Añadir de nuevo",
                "Ajouter de nouveau",
                "Aggiungi di nuovo"}},
            {"Adding courses",new[]{
                "Strecken werden hinzugefügt",
                "Añadiendo recorridos",
                "Ajout des parcours",
                "Aggiunta dei percorsi"}},
            {"Removing courses",new[]{
                "Strecken werden entfernt",
                "Quitando recorridos",
                "Suppression des parcours",
                "Rimozione dei percorsi"}},
            {"Cancelling",new[]{
                "Wird abgebrochen",
                "Cancelando",
                "Annulation en cours",
                "Annullamento in corso"}},
            {"Remove the {0} courses and songs from this game? Your own copy isn't touched.",new[]{
                "Die Strecken und Songs aus {0} aus diesem Spiel entfernen? Deine eigene Kopie bleibt unberührt.",
                "¿Quitar de este juego los recorridos y las canciones de {0}? Tu copia no se toca.",
                "Supprimer de ce jeu les parcours et les musiques ({0})\u00A0? Ta copie reste intacte.",
                "Rimuovere da questo gioco i percorsi e i brani di {0}? La tua copia non viene toccata."}},
            {"Some course files are missing or have changed. Add them again, or remove them.",new[]{
                "Einige Streckendateien fehlen oder wurden verändert. Füge sie neu hinzu oder entferne sie.",
                "Faltan archivos de los recorridos o han cambiado. Vuelve a añadirlos o quítalos.",
                "Des fichiers de parcours manquent ou ont changé. Ajoute-les de nouveau ou supprime-les.",
                "Alcuni file dei percorsi mancano o sono cambiati. Aggiungili di nuovo o rimuovili."}},
            {"Your copy isn't where it was, so its songs don't play. Use Change to choose it again.",new[]{
                "Deine Kopie ist nicht mehr dort, wo sie war, deshalb fehlen ihre Songs. Wähle sie mit „Ändern“ neu aus.",
                "Tu copia ya no está donde estaba, así que sus canciones no suenan. Vuelve a elegirla con «Cambiar».",
                "Ta copie n'est plus au même endroit, donc ses musiques manquent. Choisis-la de nouveau avec «\u00A0Modifier\u00A0».",
                "La tua copia non è più dov'era, quindi i suoi brani non si sentono. Sceglila di nuovo con “Cambia”."}},
            {"Extra courses (optional)",new[]{
                "Zusatzstrecken (optional)",
                "Recorridos extra (opcional)",
                "Parcours supplémentaires (facultatif)",
                "Percorsi extra (facoltativo)"}},
            {"15 OutRun 2 courses, 30 in reverse, 21 songs",new[]{
                "15 OutRun-2-Strecken, 30 umgekehrt, 21 Songs",
                "15 recorridos OutRun 2, 30 inversos, 21 canciones",
                "15 parcours d'OutRun 2, 30 inversés, 21 musiques",
                "15 percorsi di OutRun 2, 30 inversi, 21 brani"}},
            {"4 Scud Race and 3 Daytona courses, 2 songs",new[]{
                "4 Strecken Scud Race, 3 Daytona, 2 Songs",
                "4 recorridos Scud Race, 3 Daytona, 2 canciones",
                "4 parcours Scud Race, 3 Daytona, 2 musiques",
                "4 percorsi Scud Race, 3 Daytona, 2 brani"}},
            {"Not added",new[]{
                "Nicht hinzugefügt",
                "Sin añadir",
                "Non ajouté",
                "Non aggiunto"}},
            {"Added",new[]{
                "Hinzugefügt",
                "Añadido",
                "Ajouté",
                "Aggiunto"}},
            {"PC folder",new[]{
                "PC-Ordner",
                "Carpeta de PC",
                "Dossier PC",
                "Cartella PC"}},
            {"Remove",new[]{
                "Entfernen",
                "Quitar",
                "Supprimer",
                "Rimuovi"}},
            {"Close",new[]{
                "Schließen",
                "Cerrar",
                "Fermer",
                "Chiudi"}},
            {"Cancel",new[]{
                "Abbrechen",
                "Cancelar",
                "Annuler",
                "Annulla"}},
            {"This copy doesn't have the courses in reverse.",new[]{
                "Diese Kopie hat die Strecken in Gegenrichtung nicht.",
                "Esta copia no tiene los recorridos en sentido inverso.",
                "Cette copie n'a pas les parcours en sens inverse.",
                "Questa copia non ha i percorsi in senso inverso."}},
            {"This copy doesn't have all courses in reverse. Missing or damaged: {0}.",new[]{
                "Diese Kopie hat nicht alle Strecken in Gegenrichtung. Es fehlt oder ist beschädigt: {0}.",
                "Esta copia no tiene todos los recorridos en sentido inverso. Falta o está dañado: {0}.",
                "Cette copie n'a pas tous les parcours en sens inverse. Manquant ou endommagé\u00A0: {0}.",
                "Questa copia non ha tutti i percorsi in senso inverso. Manca o è danneggiato: {0}."}},
            {"Add your copy again to get the courses in reverse.",new[]{
                "Füge deine Kopie noch einmal hinzu, um die Strecken in Gegenrichtung zu bekommen.",
                "Vuelve a añadir tu copia para tener los recorridos en sentido inverso.",
                "Ajoute de nouveau ta copie pour avoir les parcours en sens inverse.",
                "Aggiungi di nuovo la tua copia per avere i percorsi in senso inverso."}},
            {"Choose your OutRun 2006: Coast 2 Coast PC folder (the one with Stage and Scripts)",new[]{
                "Wähle deinen PC-Ordner von OutRun 2006: Coast 2 Coast (den mit Stage und Scripts)",
                "Elige tu carpeta de PC de OutRun 2006: Coast 2 Coast (la que tiene Stage y Scripts)",
                "Choisis ton dossier PC d'OutRun 2006: Coast 2 Coast (celui qui contient Stage et Scripts)",
                "Scegli la tua cartella PC di OutRun 2006: Coast 2 Coast (quella con Stage e Scripts)"}},
            {"Choose the disc image of your own copy of {0} for the original Xbox",new[]{
                "Wähle das Disc-Image deiner eigenen Kopie von {0} für die erste Xbox",
                "Elige la imagen de disco de tu propia copia de {0} para la Xbox original",
                "Choisis l'image disque de ta propre copie d'{0} pour la première Xbox",
                "Scegli l'immagine disco della tua copia di {0} per la prima Xbox"}},
            {"Disc image",new[]{
                "Disc-Image",
                "Imagen de disco",
                "Image disque",
                "Immagine disco"}},
            {"All files",new[]{
                "Alle Dateien",
                "Todos los archivos",
                "Tous les fichiers",
                "Tutti i file"}},
            {"Converting {0}",new[]{
                "{0} wird umgewandelt",
                "Convirtiendo {0}",
                "Conversion\u00A0: {0}",
                "Conversione di {0}"}},
            {"Writing the course list",new[]{
                "Streckenliste wird geschrieben",
                "Escribiendo la lista de recorridos",
                "Écriture de la liste des parcours",
                "Scrittura dell'elenco dei percorsi"}},
            {"Finishing",new[]{
                "Wird abgeschlossen",
                "Terminando",
                "Finalisation",
                "Completamento"}},
            {"Cancelled",new[]{
                "Abgebrochen",
                "Cancelado",
                "Annulé",
                "Annullato"}},
            {"Nothing was changed.",new[]{
                "Es wurde nichts geändert.",
                "No se ha cambiado nada.",
                "Rien n'a été modifié.",
                "Non è stato modificato nulla."}},
            {"Couldn't finish",new[]{
                "Vorgang konnte nicht abgeschlossen werden",
                "No se ha podido terminar",
                "L'opération n'a pas abouti",
                "Operazione non riuscita"}},
            {"Choose another file",new[]{
                "Wähle eine andere Datei",
                "Elige otro archivo",
                "Choisis un autre fichier",
                "Scegli un altro file"}},
            {"Choose another folder",new[]{
                "Wähle einen anderen Ordner",
                "Elige otra carpeta",
                "Choisis un autre dossier",
                "Scegli un'altra cartella"}},
            {"This folder can't be found.",new[]{
                "Dieser Ordner wurde nicht gefunden.",
                "No se encuentra esta carpeta.",
                "Ce dossier est introuvable.",
                "Questa cartella non è stata trovata."}},
            {"This file can't be found.",new[]{
                "Diese Datei wurde nicht gefunden.",
                "No se encuentra este archivo.",
                "Ce fichier est introuvable.",
                "Questo file non è stato trovato."}},
            {"This file can't be read. {0}",new[]{
                "Diese Datei kann nicht gelesen werden. {0}",
                "No se puede leer este archivo. {0}",
                "Ce fichier ne peut pas être lu. {0}",
                "Impossibile leggere questo file. {0}"}},
            {"This isn't an OutRun 2006: Coast 2 Coast PC folder. Choose the folder that has Stage and Scripts in it.",new[]{
                "Das ist kein PC-Ordner von OutRun 2006: Coast 2 Coast. Wähle den Ordner, in dem Stage und Scripts liegen.",
                "Esto no es una carpeta de PC de OutRun 2006: Coast 2 Coast. Elige la carpeta que contiene Stage y Scripts.",
                "Ce n'est pas un dossier PC d'OutRun 2006: Coast 2 Coast. Choisis le dossier qui contient Stage et Scripts.",
                "Questa non è una cartella PC di OutRun 2006: Coast 2 Coast. Scegli la cartella che contiene Stage e Scripts."}},
            {"This isn't a complete PC copy of Coast 2 Coast. Missing: {0}.",new[]{
                "Diese PC-Kopie von Coast 2 Coast ist nicht vollständig. Es fehlt: {0}.",
                "Esta copia de PC de Coast 2 Coast no está completa. Falta: {0}.",
                "Cette copie PC de Coast 2 Coast n'est pas complète. Il manque\u00A0: {0}.",
                "Questa copia PC di Coast 2 Coast non è completa. Manca: {0}."}},
            {"This isn't a complete PC copy of Coast 2 Coast. Missing: {0} and {1} more.",new[]{
                "Diese PC-Kopie von Coast 2 Coast ist nicht vollständig. Es fehlen: {0} und {1} weitere.",
                "Esta copia de PC de Coast 2 Coast no está completa. Faltan: {0} y {1} más.",
                "Cette copie PC de Coast 2 Coast n'est pas complète. Il manque\u00A0: {0} et {1} de plus.",
                "Questa copia PC di Coast 2 Coast non è completa. Mancano: {0} (altri: {1})."}},
            {"This disc image doesn't have all OutRun 2 courses. Missing: {0}.",new[]{
                "Dieses Disc-Image enthält nicht alle OutRun-2-Strecken. Es fehlt: {0}.",
                "Esta imagen de disco no tiene todos los recorridos de OutRun 2. Falta: {0}.",
                "Cette image disque ne contient pas tous les parcours d'OutRun 2. Il manque\u00A0: {0}.",
                "Questa immagine disco non contiene tutti i percorsi di OutRun 2. Manca: {0}."}},
            {"This disc image doesn't have all OutRun 2 courses. Missing: {0} and {1} more.",new[]{
                "Dieses Disc-Image enthält nicht alle OutRun-2-Strecken. Es fehlen: {0} und {1} weitere.",
                "Esta imagen de disco no tiene todos los recorridos de OutRun 2. Faltan: {0} y {1} más.",
                "Cette image disque ne contient pas tous les parcours d'OutRun 2. Il manque\u00A0: {0} et {1} de plus.",
                "Questa immagine disco non contiene tutti i percorsi di OutRun 2. Mancano: {0} (altri: {1})."}},
            {"This OutRun 2 disc image doesn't have all Scud Race and Daytona files. Missing: {0}.",new[]{
                "Dieses Disc-Image von OutRun 2 enthält nicht alle Dateien für Scud Race und Daytona. Es fehlt: {0}.",
                "Esta imagen de disco de OutRun 2 no tiene todos los archivos de Scud Race y Daytona. Falta: {0}.",
                "Cette image disque d'OutRun 2 ne contient pas tous les fichiers de Scud Race et de Daytona. Il manque\u00A0: {0}.",
                "Questa immagine disco di OutRun 2 non contiene tutti i file di Scud Race e Daytona. Manca: {0}."}},
            {"This OutRun 2 disc image doesn't have all Scud Race and Daytona files. Missing: {0} and {1} more.",new[]{
                "Dieses Disc-Image von OutRun 2 enthält nicht alle Dateien für Scud Race und Daytona. Es fehlen: {0} und {1} weitere.",
                "Esta imagen de disco de OutRun 2 no tiene todos los archivos de Scud Race y Daytona. Faltan: {0} y {1} más.",
                "Cette image disque d'OutRun 2 ne contient pas tous les fichiers de Scud Race et de Daytona. Il manque\u00A0: {0} et {1} de plus.",
                "Questa immagine disco di OutRun 2 non contiene tutti i file di Scud Race e Daytona. Mancano: {0} (altri: {1})."}},
            {"This isn't an Xbox disc image. Choose the image of your own OutRun 2 disc for the original Xbox (an .iso file).",new[]{
                "Das ist kein Xbox-Disc-Image. Wähle das Image deiner eigenen OutRun-2-Disc für die erste Xbox (eine .iso-Datei).",
                "Esto no es una imagen de disco de Xbox. Elige la imagen de tu propio disco de OutRun 2 para la Xbox original (un archivo .iso).",
                "Ce n'est pas une image disque Xbox. Choisis l'image de ton propre disque d'OutRun 2 pour la première Xbox (un fichier .iso).",
                "Questa non è un'immagine disco Xbox. Scegli l'immagine del tuo disco di OutRun 2 per la prima Xbox (un file .iso)."}},
            {"This isn't an OutRun 2 disc image. Choose the image of your own OutRun 2 disc for the original Xbox.",new[]{
                "Das ist kein Disc-Image von OutRun 2. Wähle das Image deiner eigenen OutRun-2-Disc für die erste Xbox.",
                "Esto no es una imagen de disco de OutRun 2. Elige la imagen de tu propio disco de OutRun 2 para la Xbox original.",
                "Ce n'est pas une image disque d'OutRun 2. Choisis l'image de ton propre disque d'OutRun 2 pour la première Xbox.",
                "Questa non è un'immagine disco di OutRun 2. Scegli l'immagine del tuo disco di OutRun 2 per la prima Xbox."}},
            {"This isn't an Xbox disc image. Choose the image of your own Coast 2 Coast disc for the original Xbox (an .iso file), or the folder of the installed PC version.",new[]{
                "Das ist kein Xbox-Disc-Image. Wähle das Image deiner eigenen Coast-2-Coast-Disc für die erste Xbox (eine .iso-Datei) oder den Ordner der installierten PC-Version.",
                "Esto no es una imagen de disco de Xbox. Elige la imagen de tu propio disco de Coast 2 Coast para la Xbox original (un archivo .iso) o la carpeta de la versión de PC instalada.",
                "Ce n'est pas une image disque Xbox. Choisis l'image de ton propre disque de Coast 2 Coast pour la première Xbox (un fichier .iso) ou le dossier de la version PC installée.",
                "Questa non è un'immagine disco Xbox. Scegli l'immagine del tuo disco di Coast 2 Coast per la prima Xbox (un file .iso) o la cartella della versione PC installata."}},
            {"This is a PlayStation 2 or PSP version, and those don't work. Choose Coast 2 Coast for the original Xbox (an .iso file), or the folder of the PC version.",new[]{
                "Das ist eine Version für PlayStation 2 oder PSP, und die funktioniert hier nicht. Wähle Coast 2 Coast für die erste Xbox (eine .iso-Datei) oder den Ordner der PC-Version.",
                "Esta es una versión de PlayStation 2 o PSP, y esas no sirven. Elige Coast 2 Coast para la Xbox original (un archivo .iso) o la carpeta de la versión de PC.",
                "C'est une version PlayStation 2 ou PSP, et celles-là ne conviennent pas. Choisis Coast 2 Coast pour la première Xbox (un fichier .iso) ou le dossier de la version PC.",
                "Questa è una versione per PlayStation 2 o PSP, e quelle non funzionano. Scegli Coast 2 Coast per la prima Xbox (un file .iso) o la cartella della versione PC."}},
            {"This is a PlayStation 2 or PSP version, and those don't work. Choose OutRun 2 for the original Xbox (an .iso file).",new[]{
                "Das ist eine Version für PlayStation 2 oder PSP, und die funktioniert hier nicht. Wähle OutRun 2 für die erste Xbox (eine .iso-Datei).",
                "Esta es una versión de PlayStation 2 o PSP, y esas no sirven. Elige OutRun 2 para la Xbox original (un archivo .iso).",
                "C'est une version PlayStation 2 ou PSP, et celles-là ne conviennent pas. Choisis OutRun 2 pour la première Xbox (un fichier .iso).",
                "Questa è una versione per PlayStation 2 o PSP, e quelle non funzionano. Scegli OutRun 2 per la prima Xbox (un file .iso)."}},
            {"This file is packed or compressed (such as zip, 7z, rar or chd). Unpack it first, then choose what was in it.",new[]{
                "Diese Datei ist gepackt oder komprimiert (zum Beispiel zip, 7z, rar oder chd). Entpacke sie zuerst und wähle dann aus, was darin war.",
                "Este archivo está comprimido (por ejemplo, zip, 7z, rar o chd). Descomprímelo primero y luego elige lo que contenía.",
                "Ce fichier est compressé (par exemple zip, 7z, rar ou chd). Décompresse-le d'abord, puis choisis ce qu'il contenait.",
                "Questo file è compresso (per esempio zip, 7z, rar o chd). Prima estrailo, poi scegli ciò che conteneva."}},
            {"This folder was unpacked from an Xbox disc. Choose the disc image itself (the .iso file), or the folder of the PC version.",new[]{
                "Dieser Ordner wurde aus einer Xbox-Disc entpackt. Wähle das Disc-Image selbst (die .iso-Datei) oder den Ordner der PC-Version.",
                "Esta carpeta se ha extraído de un disco de Xbox. Elige la propia imagen de disco (el archivo .iso) o la carpeta de la versión de PC.",
                "Ce dossier a été extrait d'un disque Xbox. Choisis l'image disque elle-même (le fichier .iso) ou le dossier de la version PC.",
                "Questa cartella è stata estratta da un disco Xbox. Scegli l'immagine disco stessa (il file .iso) o la cartella della versione PC."}},
            {"This isn't a Coast 2 Coast disc image. Choose the image of your own Coast 2 Coast disc for the original Xbox, or the folder of the PC version.",new[]{
                "Das ist kein Disc-Image von Coast 2 Coast. Wähle das Image deiner eigenen Coast-2-Coast-Disc für die erste Xbox oder wähle den Ordner der PC-Version.",
                "Esto no es una imagen de disco de Coast 2 Coast. Elige la imagen de tu propio disco de Coast 2 Coast para la Xbox original, o bien la carpeta de la versión de PC.",
                "Ce n'est pas une image disque de Coast 2 Coast. Choisis l'image de ton propre disque de Coast 2 Coast pour la première Xbox, ou le dossier de la version PC.",
                "Questa non è un'immagine disco di Coast 2 Coast. Scegli l'immagine del tuo disco di Coast 2 Coast per la prima Xbox, oppure la cartella della versione PC."}},
            {"This is a Coast 2 Coast disc image. Choose it above, for the OutRun 2 courses.",new[]{
                "Das ist ein Disc-Image von Coast 2 Coast. Wähle es oben aus, für die OutRun-2-Strecken.",
                "Esta es una imagen de disco de Coast 2 Coast. Elígela arriba, para los recorridos de OutRun 2.",
                "C'est une image disque de Coast 2 Coast. Choisis-la plus haut, pour les parcours d'OutRun 2.",
                "Questa è un'immagine disco di Coast 2 Coast. Sceglila qui sopra, per i percorsi di OutRun 2."}},
            {"This is an OutRun 2 disc image. Choose it below, for Scud Race and Daytona. The OutRun 2 courses need Coast 2 Coast.",new[]{
                "Das ist ein Disc-Image von OutRun 2. Wähle es unten aus, für Scud Race und Daytona. Für die OutRun-2-Strecken brauchst du Coast 2 Coast.",
                "Esta es una imagen de disco de OutRun 2. Elígela abajo, para Scud Race y Daytona. Para los recorridos de OutRun 2 hace falta Coast 2 Coast.",
                "C'est une image disque d'OutRun 2. Choisis-la plus bas, pour Scud Race et Daytona. Pour les parcours d'OutRun 2, il faut Coast 2 Coast.",
                "Questa è un'immagine disco di OutRun 2. Sceglila qui sotto, per Scud Race e Daytona. Per i percorsi di OutRun 2 serve Coast 2 Coast."}},
            {"This disc image is cut off or damaged. Make the image again from your disc.",new[]{
                "Dieses Disc-Image ist unvollständig oder beschädigt. Erstelle das Image noch einmal von deiner Disc.",
                "Esta imagen de disco está incompleta o dañada. Vuelve a crear la imagen a partir de tu disco.",
                "Cette image disque est incomplète ou endommagée. Recrée l'image à partir de ton disque.",
                "Questa immagine disco è incompleta o danneggiata. Crea di nuovo l'immagine dal tuo disco."}},
            {"This disc image is damaged: a folder in it can't be read. Make the image again from your disc.",new[]{
                "Dieses Disc-Image ist beschädigt: Ein Ordner darin kann nicht gelesen werden. Erstelle das Image noch einmal von deiner Disc.",
                "Esta imagen de disco está dañada: no se puede leer una de sus carpetas. Vuelve a crear la imagen a partir de tu disco.",
                "Cette image disque est endommagée\u00A0: un de ses dossiers ne peut pas être lu. Recrée l'image à partir de ton disque.",
                "Questa immagine disco è danneggiata: una delle sue cartelle non può essere letta. Crea di nuovo l'immagine dal tuo disco."}},
            {"The disc image can't be read to its end.",new[]{
                "Das Disc-Image kann nicht bis zum Ende gelesen werden.",
                "No se puede leer la imagen de disco hasta el final.",
                "L'image disque ne peut pas être lue jusqu'à la fin.",
                "Impossibile leggere l'immagine disco fino alla fine."}},
            {"This folder's path is too long. Move Coast 2 Coast to a shorter path.",new[]{
                "Der Pfad dieses Ordners ist zu lang. Verschiebe Coast 2 Coast an einen Ort mit kürzerem Pfad.",
                "La ruta de esta carpeta es demasiado larga. Mueve Coast 2 Coast a una ubicación con una ruta más corta.",
                "Le chemin de ce dossier est trop long. Déplace Coast 2 Coast vers un emplacement au chemin plus court.",
                "Il percorso di questa cartella è troppo lungo. Sposta Coast 2 Coast in una posizione con un percorso più breve."}},
            {"This file's path is too long. Move the disc image to a shorter path.",new[]{
                "Der Pfad dieser Datei ist zu lang. Verschiebe das Disc-Image an einen Ort mit kürzerem Pfad.",
                "La ruta de este archivo es demasiado larga. Mueve la imagen de disco a una ubicación con una ruta más corta.",
                "Le chemin de ce fichier est trop long. Déplace l'image disque vers un emplacement au chemin plus court.",
                "Il percorso di questo file è troppo lungo. Sposta l'immagine disco in una posizione con un percorso più breve."}},
            {"Import the game before adding extra courses.",new[]{
                "Importiere das Spiel, bevor du Zusatzstrecken hinzufügst.",
                "Importa el juego antes de añadir recorridos extra.",
                "Importe le jeu avant d'ajouter des parcours supplémentaires.",
                "Importa il gioco prima di aggiungere percorsi extra."}},
            {"Choose your own copy of Coast 2 Coast, not this game's own folder.",new[]{
                "Wähle deine eigene Kopie von Coast 2 Coast, nicht den Ordner dieses Spiels.",
                "Elige tu propia copia de Coast 2 Coast, no la carpeta de este juego.",
                "Choisis ta propre copie de Coast 2 Coast, pas le dossier de ce jeu.",
                "Scegli la tua copia di Coast 2 Coast, non la cartella di questo gioco."}},
            {"{0} file could not be converted, so nothing was changed. First: {1}",new[]{
                "{0} Datei konnte nicht umgewandelt werden, daher wurde nichts geändert. Erste Datei: {1}",
                "No se ha podido convertir {0} archivo, así que no se ha cambiado nada. Primer archivo: {1}",
                "{0} fichier n'a pas pu être converti, donc rien n'a été modifié. Premier fichier\u00A0: {1}",
                "Impossibile convertire {0} file, quindi non è stato modificato nulla. Primo file: {1}"}},
            {"{0} files could not be converted, so nothing was changed. First: {1}",new[]{
                "{0} Dateien konnten nicht umgewandelt werden, daher wurde nichts geändert. Erste Datei: {1}",
                "No se han podido convertir {0} archivos, así que no se ha cambiado nada. Primer archivo: {1}",
                "{0} fichiers n'ont pas pu être convertis, donc rien n'a été modifié. Premier fichier\u00A0: {1}",
                "Impossibile convertire {0} file, quindi non è stato modificato nulla. Primo file: {1}"}},
            {"Close this OutRun copy before changing game files.",new[]{
                "Schließe diese Kopie von OutRun, bevor du Spieldateien änderst.",
                "Cierra esta copia de OutRun antes de modificar los archivos del juego.",
                "Ferme cette copie d'OutRun avant de modifier les fichiers du jeu.",
                "Chiudi questa copia di OutRun prima di modificare i file del gioco."}},
            {"Close OutRun before importing or changing settings.",new[]{
                "Schließe OutRun, bevor du etwas importierst oder Einstellungen änderst.",
                "Cierra OutRun antes de importar algo o de cambiar ajustes.",
                "Ferme OutRun avant d'importer quelque chose ou de modifier des réglages.",
                "Chiudi OutRun prima di importare qualcosa o di cambiare le impostazioni."}},
        };
    }
}
