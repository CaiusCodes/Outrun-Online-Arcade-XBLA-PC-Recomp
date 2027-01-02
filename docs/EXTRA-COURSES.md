# Extra courses: OutRun 2, Scud Race and Daytona

GitHub issues #10 and #8. Optional: the game is complete without them. They are made from your own copies of two other games.

| Your own copy | What it adds to single player |
|---|---|
| **OutRun 2006: Coast 2 Coast**, PC or original Xbox version (one is enough) | 15 **OutRun 2** courses, the **reverse** direction for those and for the 15 original courses, and 21 songs |
| **OutRun 2** for the original Xbox | 4 **Scud Race** and 3 **Daytona** courses (those of Daytona USA 2), and 2 more songs |

Add both for everything, or just one for its part. The OutRun 2 courses come from Coast 2 Coast, not from the OutRun 2 disc.
Coast 2 Coast has this game's own 15 courses in reverse too, which is why one copy brings 30 courses in reverse. Scud Race and
Daytona have none.

### Which versions work

| Version | Works? |
|---|---|
| Coast 2 Coast for PC: the installed folder, with `Stage` and `Scripts` in it | Yes. Tested with one copy, which had fan patches; an unpatched one should work but hasn't been tried |
| Coast 2 Coast for the original Xbox: a disc image (`.iso`) | Yes. Tested with the USA/Europe disc |
| OutRun 2 for the original Xbox: a disc image (`.iso`) | Yes. Tested with the USA disc; Europe and Japan haven't been tried |
| PlayStation 2 and PSP versions | No. Setup says so and names the versions that work |
| A folder unpacked from an Xbox disc | No: choose the disc image itself |
| The PC version's setup disc or an image of it | No: install it, then choose its folder |
| Packed or compressed files (zip, 7z, rar, cso, cci, chd) | No: unpack them first |

Both kinds of Xbox disc image work: the whole disc, and the game's part only (often named `.xiso.iso`). Setup goes by the files in the
copy and their names, not by region or a checksum.

## What you need

- OutRun Online Arcade PC with your game package imported.
- For the OutRun 2 courses, the courses in reverse and the songs, one of these. About 190 MB free. All 15 OutRun 2 stages have to be
  there; Setup names the first file that is missing. A copy without the courses in reverse, or with damaged ones, still adds the
  others, and Setup says so.
  - The installed folder of OutRun 2006: Coast 2 Coast for **PC**, the one with `Stage` and `Scripts` in it.
  - A disc image (an `.iso` file) of OutRun 2006: Coast 2 Coast for the **original Xbox**.
- For Scud Race and Daytona: a disc image (an `.iso` file) of OutRun 2 for the **original Xbox**. Setup finds the files
  in it, so you don't have to unpack it. About 30 MB free.

## Adding the courses

On Linux, Steam Deck and macOS: Help & Options > **Extra Courses** in the game, or `--add-courses`; see
[LINUX-COURSES.md](LINUX-COURSES.md). On Windows:

1. Open Setup: in the game, Help & Options > **Setup**, or hold Shift while you open `OutRun Online Arcade.exe`. (Opened
   without Shift it starts the game.)
2. Under **Extra courses (optional)** click **Coast 2 Coast** or **OutRun 2**. Each says what it adds and whether it is added.
   (On the first screen they wait until the game itself has been imported.)
3. Under OutRun 2006: Coast 2 Coast click **PC folder** or **Xbox .iso**, or under OutRun 2 click **Xbox .iso**, and choose your copy.
   A copy that works is added straight away. It takes some seconds (about 20 for Coast 2 Coast on a fast PC). You can cancel until
   the last step; a cancelled or failed import changes nothing.

<img src="screenshots/extra-courses.png" alt="The Extra courses window before anything is added" width="600">

An added game shows **Added**, the name of your copy, **Change** (another copy) and **Remove**. The window says more only when
something needs you: a copy that can't be used, course files that are missing, or a copy that isn't where it was.

**Added Coast 2 Coast before there were courses in reverse?** Everything you had goes on working. Open the same window and click
**Add again**. If your copy isn't where it was, use **Change**.

The game's main menu then has the entries **OutRun 2**, **Scud Race** and **Daytona** after Single Player, one for each
that you added. The screens after it (car, transmission, mode, music) name the chosen one in their header; with Single
Player, the original courses, they look as before. Scud Race and Daytona have OutRun Mode only. Multiplayer always uses
the original courses. After a race the main menu opens on the entry you drove.

In OutRun Mode, with 5 or 15 stages, the game then asks for **Normal** or **Reverse**, for Single Player and for OutRun 2. Results in
reverse aren't saved. Without the courses in reverse it doesn't ask.

These texts and the Extra courses window are in the game's language.

- None of the added courses count for achievements, and Leaderboards has the original courses only.
- OutRun 2 results are saved with the game's own best times and shown after a race. Scud Race and Daytona results aren't
  saved.

### PC or Xbox version?

Both add the same 15 courses and the same songs, so you need only one. The small differences are the games' own:

- Xbox: sharper textures on Industrial Complex, and a few on other stages. (Only in the normal direction.)
- PC: a more detailed sky on Deep Lake, in both directions.

The courses in reverse are as good from either: 8 of their 4513 textures have another size, all small ones.

If you have both you can change at any time: click **Change** and choose the other copy. It replaces the courses added
before, and the songs then play from the new copy. Best times stay.

## Music

With the OutRun 2 courses added, the music select has 21 more tracks before Random: Radiation, Night Bird, and the 1986,
1989, EuroMix, arranged, prototype and instrumental versions. They can be chosen for every single player race, on the
original courses too. Random picks from the game's own seven only.

Each game's own songs come first, and the list opens on the first of them:

| You drive | The list |
|---|---|
| The original courses | The game's own 7, then the added songs, then Random, as before |
| The OutRun 2 courses | Coast 2 Coast's 21, Last Wave Remix and Last Wave 1986, then the 7, then Random |
| Scud Race and Daytona | The OutRun 2 disc's 13, Coast 2 Coast's other 10, then the 7, then Random |

Songs you don't have are left out.

- They play straight from your Coast 2 Coast copy, the PC folder or the disc image, and are not copied, so keep it where it
  is. Without it the extra tracks are gone from the list; the courses stay.
- Your OutRun 2 disc image has 2 more songs. They play straight from the `.iso` on every system, so keep that where it is too. It also
  has 11 of the 21 songs: they play from it when there is no Coast 2 Coast copy whose songs can play. If you added the disc image with an
  earlier version you don't have to do anything: its place is saved already.
- From a Coast 2 Coast disc image they need Windows' own WMA decoder. Windows N editions don't have it until you add the Media Feature Pack
  (Windows Settings > Optional features), and Linux and macOS don't have it. Without it those songs
  aren't in the music list, apart from the ones the OutRun 2 disc image has; the courses are not affected. The PC version's songs
  play everywhere.
- A damaged file is skipped: one of the original tracks plays instead.
- The radio's display shows every song's own name, versions included ("SPLASH WAVE 1986"). The game has ready pictures for its
  seven and RANDOM only; for the added songs this version draws the same kind of dot letters itself.
- The game looks for the songs when it starts.

## Removing them

On Linux, Steam Deck and macOS: Help & Options > **Extra Courses**, or `--remove-courses`. On Windows open Setup as above, click
**Coast 2 Coast** or **OutRun 2**, then **Remove** beside the one you want to remove. This deletes their
converted files and forgets the folder or disc image. The other courses, your own copies, saves and other settings stay
as they are.

## Your files

- Your Coast 2 Coast folder and your disc image are only read. Nothing in them is changed, moved or deleted.
- Setup converts the files on your PC. Nothing is uploaded, and the game download has no files from these games in it.
- The converted files are in `resources\extra`: the stages in `Stage` (those in reverse in folders that end in `_R`), the Scud Race
  and Daytona courses in `Scripts`, and the lists the game checks when it starts: `or2-manifest.txt`, `or2-reverse-manifest.txt`
  (the OutRun 2 stages in reverse), `original-reverse-manifest.txt` (this game's own in reverse), `scud-manifest.txt` and
  `daytona-manifest.txt`. They come from your copies: don't pass them on, and leave out `resources\extra` if you share the game's
  folder.
- Updates keep them, and so does moving from an older installation. If files are missing or have another size the game
  leaves those courses out; Setup then says they need adding again.

## Not supported

- The PlayStation 2 and PSP versions of Coast 2 Coast, or a PC disc that isn't installed.
- Reverse in Heart Attack, Time Attack and multiplayer, and for Scud Race and Daytona.
- Compressed or split disc images, or a folder of files from an Xbox disc.

## Older versions

Setup keeps the folder and the disc image you chose in `resources\pc-settings.toml` (`extra_c2c_folder` and
`extra_or2_image`, with doubled backslashes). If you go back to an older version by hand: 0.9.5 ignores those lines and
keeps them. 0.9.4 and older ignore the whole settings file because of them, so every setting is back at its default, and
saving a setting there replaces the file. Remove the courses first.

## For developers

- `setup/portable/Or2Converter.cs` converts the Coast 2 Coast files. `Or2XboxImage.cs` reads the disc image (at its start,
  or at 0x18300000 in an image of the whole disc) of either Xbox game, `Or2XboxModel.cs` converts and checks their models, and
  `Or2XboxCourses.cs` makes the stages and the two course files. `PortableGame.cs` swaps the result in (one journaled
  step, undone after a failure or a crash), `ExtraCoursesForm.cs` is the window. `src/extra_courses.cpp` and
  `src/extra_routes.cpp` use the files.
- `"OutRun Online Arcade.exe" --convert-or2 "<Coast 2 Coast folder or disc image>" "<new folder>"` and `--convert-or2-xbox "<disc image>"
  "<new folder>"` only convert; `tools/compare_or2_import.py` compares two results (`--xbox` for Scud Race and Daytona).
- `tools/Test-ExtraCourses.ps1` tests import and removal with made-up files.
- In reverse a stage has 11 files (the original ones 10, without `oso_dyn_cs`), the ones its stage record names, and uses the sky of the
  normal direction. The game's file table also names a sky of its own for each stage in reverse
  (`\Stage\<CODE>_R\obj_course_obj_sk_<code>_r_pmt.sz`): no stage record uses it, neither copy has it there, and it isn't needed.
  The two sets in reverse are checked and left out each on its own; the normal set never depends on them.
- From the real copies: 513 files (PC, 197 MB) or 495 (Xbox, 188 MB): 198 or 180 normal ones, 165 in reverse of OutRun 2, 150 in reverse
  of the original courses. 16 s with Setup, 4 s with the C++ converter.
- Linux and macOS have their own converter, in C++ (`src/courses`, [LINUX-COURSES.md](LINUX-COURSES.md)). It must make the same files:
  a change to one goes into the other too, and `tools/courses/compare.py` compares them.
- Music: `src/extra_music.cpp` puts a track into the game, `src/extra_music_stream.h` decodes it in its own thread with
  stb_vorbis (`third_party/stb`), `src/extra_music_ogg.h` checks each file first. From a disc image: `src/extra_music_disc.h`
  finds the files, `src/extra_music_asf.h` reads the WMA container, `src/extra_music_wma.cpp` decodes it with the decoder in
  Windows, so Coast 2 Coast's songs from an image play on Windows only. OutRun 2's are CRI ADX files inside the CVM volumes of its
  disc: `src/extra_music_cvm.h` finds them and `src/extra_music_adx.cpp` decodes them, our own code for every system. Which copy a
  song comes from is a row per copy in `src/extra_music_core.h`. `extra_music_test` tests all of it with made-up files.
- The music select's lists: `MusicListOf` in `src/extra_music_core.h` has the three orders, `src/extra_music_menu.cpp` puts them
  into the menu script, `tests/extra_music_menu_check.py` runs that script with every list. A row carries the song's own number,
  so the order changes nothing behind the menu. The names on the radio: `src/radio_title_art.cpp` (the dot letters; `extra_music_test
  --radio FILE` makes a picture of all of them) and `src/extra_music_radio.cpp` (into the game).
- `outrun_test_driver` (`src/test_driver.cpp`) drives a race by itself with the normal countdown, `outrun_test_sound`
  (`src/test_sound.cpp`) records the game's sound. Both are for tests, off, and in no menu.
- `tools/scud_daytona/make_set.py` and `tools/scud_routes/build_routes.py` are the reference for Scud Race and Daytona:
  Setup's files must be the same as theirs once unpacked. `tools/scud_daytona/c2c_xbox.py` is it for the Xbox version of
  Coast 2 Coast.
- Setup looks at the names of the files in a copy and checks every converted model, never at hashes, sizes or versions, so
  other releases of the games aren't refused. Tested with one PC copy (a fan-patched one) and the Xbox disc for the USA and
  Europe. Of those two's 574 stage files that aren't models 527 are the same byte for byte; the other 47 are visibility
  lists. In reverse it is the same: 225 files that aren't models, 205 the same, 20 visibility lists. An unpatched PC copy hasn't been tried.
