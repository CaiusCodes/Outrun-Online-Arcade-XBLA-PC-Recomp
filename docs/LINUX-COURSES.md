# Extra courses on Linux, Steam Deck and macOS

New in 0.9.6. Tested on Windows and on the Steam Deck. **Not built or run on macOS yet.** What the courses are, and how to add them on
Windows: [EXTRA-COURSES.md](EXTRA-COURSES.md).

## What a player does

A copy is the same as on Windows: the installed folder of OutRun 2006: Coast 2 Coast for PC (the one with `Stage` and `Scripts` in
it) or an original Xbox disc image of it for the OutRun 2 courses and the 30 courses in reverse, and an original Xbox disc image of
OutRun 2 for Scud Race and Daytona. The PlayStation 2 and PSP versions, packed files and folders unpacked from an Xbox disc don't work; the game says which it is. The game has to be imported first. The copies are only read, and nothing is uploaded.

**In the game (all systems, controller, keyboard or mouse).** Help & Options > **Extra Courses**. It is the card that is Setup on
Windows.

1. Choose **OutRun 2006: Coast 2 Coast** or **OutRun 2**. Each says whether it is added.
2. The game looks for copies in the usual places and lists them. Choose one, or **Choose a folder or file** to go through the
   folders yourself. A copy that works is added straight away; a bar shows how far it is, and Cancel stops it.
3. **Restart now**. The main menu then has the new entries.

A game that is added has **Change** (another copy) and **Remove**. **Add again** is there when it is needed: for the courses in reverse,
after an import that didn't have them yet, or when course files are missing.

The texts are as short as Setup's on Windows (2 January 2027; j: "I think the setup is a bit much when selecting extra courses"). What isn't on
the screen is in [EXTRA-COURSES.md](EXTRA-COURSES.md).

**Steam Deck.** The same in Game Mode. Put the copy in the home folder, Downloads or on the memory card in Desktop Mode first.

**Linux in a terminal or from the desktop.**

    "./OutRun Online Arcade.sh" --add-courses "/home/me/OutRun2006 Coast 2 Coast"
    "./OutRun Online Arcade.sh" --add-courses "/home/me/OutRun 2.iso"
    "./OutRun Online Arcade.sh" --add-courses                    (asks for the copy: kdialog or zenity)
    "./OutRun Online Arcade.sh" --list-courses
    "./OutRun Online Arcade.sh" --remove-courses outrun2         (or scud-daytona, or all)

An image says itself which courses it is for. The start script's other options, `--prepare` and `--play` (RecompLauncher) too, are as
they were.

**macOS.** In the game, or `OutRun.app/Contents/MacOS/outrun --add-courses "<copy>"`. Building the app again with make-app.sh keeps
the added courses.

## The choice

| | One converter for all | Nothing new to install or ship | Game Mode with a controller | Windows Setup unchanged |
|---|---|---|---|---|
| **C++ inside the game program (chosen)** | can be: Setup could call it later | yes | yes | yes |
| Separate small program | can be | one more file to build and check in every package | needs a screen in the game as well | yes |
| Python script beside the .sh | no | Linux has it for the import; macOS players would need it. Slow | no | yes |
| Windows Setup's C# under Mono | yes | no: a runtime of its own | no | yes |

The converter is src/courses, written after setup/portable's: 14 small parts without any Windows call and without new third-party
code (its own zlib and SHA-256). Until Windows uses it too there are two converters. What keeps them from drifting apart: the tests
have the hashes of what the C# and Python converters made from the same made-up copies, and tools/courses/compare.py compares both
on real ones.

**Windows later.** Setup could start the converter instead of its own once the comparison has passed on all three copies and one
release has shown no trouble. It would gain nothing for Windows players, and Setup's import is tested and works, so 0.9.6 leaves it
alone. The Windows game program contains none of this code.

## How it works

- `src/courses_main.cpp` is `main` on Linux and macOS: with a course command it does that and ends, without a window or display;
  otherwise it calls the SDK's own `main`, which is built under another name.
- `src/courses/find`: the usual places are the game's folder and the two around it, Downloads, Desktop, Games and home, and drives
  and memory cards in /run/media, /media, /mnt and /Volumes. It looks two folders deep and at images from 50 MB.
- `src/courses/convert`: checks the names, converts on several threads, checks every model it wrote.
- `src/courses/install`: puts the result in place (below).
- `src/courses/screen` has the pages, `src/courses_prompt.cpp` draws them. Only the second needs the game.
- `src/courses/texts`: Setup's own texts, taken over by tools/courses/make_texts.py (a test says when they differ), and 19 more for
  the screen and the command. All in English, German, French, Spanish and Italian, following `user_language`. The card itself is
  English in every language, like the others in Help & Options.

### In place, whatever happens

The new files are made in `resources/extra/.<part>.work`. When every one is there and written to disk, the folder becomes
`resources/extra/.<part>.next` with a file `plan`, written last. From then on the change is certain: what is left are renames and one
line of pc-settings.toml, and each step can be done again. Before that nothing of the old courses has been touched.

- **Cancelled, a power cut or a crash before `plan`:** everything is as it was. The next start deletes the `.work` folder.
- **After `plan`:** the next start of the game finishes it, before it reads its settings. `plan` also names the parts the copy doesn't
  have (a copy without the courses in reverse), so that those of an earlier import go.
- **While a game runs** the change waits for the next start: the game reads the course files as it drives. In the game that is
  always so, hence Restart now. The command does it at once when no game runs in that folder.
- **Two at once:** the second one is refused (a lock on `extra/.import-lock`, free again when its program ends, however it ends).

The installed files, manifests and settings lines are the same as Windows Setup's, so a game folder can move between systems. The
saved path is then wrong, and only the songs are missing until the copy is added again.

### Names, paths and images

- **Upper and lower case.** Linux and many Mac drives tell `Stage` from `stage`. Names in a copy are found in any case; a name
  written exactly right wins if there are two. The files keep the copy's upper and lower case, as with Setup; the game
  finds them in any case (raced on the Deck from a copy with all names in lower case).
- **Paths outside the game's folder** work, also with letters like é or 日, through links, on other drives and memory cards. A
  relative path is saved as a full one. A path with `"`, `\` or a control character can't be saved in the settings file and is
  refused with that reason.
- **On a memory card** that is not in when the game starts the songs are missing for that time; the courses stay.
- **Disc images:** plain `.iso` files, the game's part alone or the whole disc (it starts at 0x18300000 then). They are read in
  place and never unpacked. Compressed or split images are refused.

### When it doesn't work

Each of these changes nothing and says why:

| Case | What the player reads |
|---|---|
| The game isn't imported | Import the game before adding extra courses. |
| No copy in the usual places | No copy was found in the usual places. Choose where it is. |
| The path isn't there | This file can't be found. |
| Not a copy, the wrong game, or this game's own folder | what it is instead, or what to choose |
| A stage is missing | the first missing file's name |
| The image is cut off, split or compressed | that it isn't a whole disc image |
| Files damaged or not understood | how many, and the first one's name and reason |
| Too little space (about 240 MB needed for Coast 2 Coast, 38 for OutRun 2) | how much is needed and how much is free |
| The game's folder can't be written to | the system's reason |
| A folder can't be opened | the system's reason |
| Another import is running | Courses are already being added or removed. |
| Cancelled | Cancelled. Nothing was changed. |

A copy without the courses in reverse, or with a missing or damaged file among them, is no such case: the others are added, and the
page says that this copy doesn't have them, or which file it was.

The command ends with 0 when done, 1 when not, 2 for wrong use, 130 when cancelled. With no graphical file picker and no path the
script says how to name the copy.

### Updates

`--update` and the in-game update keep `resources/extra` and pc-settings.toml, and never touch names in resources that start with a
dot (tools/outrun_update.py). Unpacking a new tarball over the old folder keeps them too.

## Songs

- **PC version:** its OGG files play on every system, with the decoder the game already has.
- **Xbox disc:** its songs are WMA version 2 files. Windows decodes them with its own decoder; on Linux and macOS they aren't in the
  music list. The courses are not affected.
- **OutRun 2's disc:** its 2 songs, and 11 of Coast 2 Coast's when no copy of that can play them here, play straight from the `.iso` on every
  system, with a decoder of our own. The `.iso` has to stay where it is.

**Could FFmpeg play them?** Looked at, not built:

- The runtime (librexruntime) has FFmpeg 4.4 in it. The Linux x86-64 one that 0.9.5 ships already contains the WMA version 2 decoder:
  it is switched on in config_linux_x86_64.h, and its name is in the released file.
- The game can't reach it: the file exports no FFmpeg function. It would take a small function added to the SDK, exported from the
  runtime, and a new runtime build. The part that reads the WMA files (src/extra_music_asf.h) is ours and works everywhere.
- For macOS and ARM64 Linux the decoder is switched off in FFmpeg's configuration files (config_macos_*, config_linux_aarch64.h) and would
  have to be switched on, one line each.
- Nothing new to ship. The licence duties stay the same kind: FFmpeg stays LGPL 2.1 or later, its text and notice are in
  the package since 0.9.6. The changed SDK files would have to be public with the release, as the ones today are, and the notice would
  name the new change.
- Not known yet: whether it decodes these 21 songs without faults. That takes a test with real files. A runtime change touches every
  sound in the game, so this is work for after 0.9.6.

## Tests

`courses_convert`, `courses_install`, `courses_screen` and `courses_texts` (ctest) use made-up copies only: the converter's results
against the hashes of the C# and Python ones, damaged and cut-off files, an import stopped before each single step and finished by
the next start, the pages and the commands. With the whole game, Windows, 1 January: 54 of 54 tests pass; the three real copies give the
same 445 files as Setup's converter; every page of the screen was looked at in a Windows test build, five languages at 16:9 and 4:3, German
and French at 21:9, and all texts fit. The OutRun 2 courses were added from the Xbox disc image with Help & Options > Extra Courses, Restart now
started the game again, and a race on them reached goal C (LRLR, normal countdown, 5:00.82) at 60 fps without errors. On the Steam Deck, 1 January: the whole
game builds, 35 of 35 tests that exist for Linux pass, the converter makes the same 449 files, and the screen works with a controller. The same evening again
with the courses in reverse and the OutRun 2 disc's songs: 37 of 37 tests, 513 + 495 + 67 files the same as on Windows.

## Not tested yet

- It has never been compiled for macOS or ARM64 Linux. If it doesn't build or start there, the game there doesn't either: `main` changes.
- On the Deck the screen was used with a virtual Xbox pad in desktop mode, not with the Deck's own buttons and not in Game Mode.
- File and folder names in other scripts (Japanese, Cyrillic) show as replacement signs in the folder list: the overlay's font has Latin
  letters only. By the code such a row still opens its folder (by its path); not tried.
