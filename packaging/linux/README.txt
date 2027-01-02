OutRun Online Arcade PC - @VERSION@ for Linux (x86-64)

A native Linux build of the OutRun Online Arcade (Xbox 360 / XBLA) PC port,
made with ReXGlue static recompilation. No Wine or Proton is needed. You must
provide your own copy of the game: this download contains no original game
files. Needs glibc 2.39 or newer (SteamOS 3.6+, current Arch/CachyOS, Fedora
40+, Ubuntu 24.04+), a Vulkan 1.2 GPU driver and Python 3 for the import.

FIRST START
1. Extract the whole archive (keep the "OutRun Online Arcade" folder together).
2. Run "OutRun Online Arcade.sh" (double-click it, or from a terminal).
3. Select your OutRun Online Arcade Xbox 360 package (title ID 58410968,
   title update 0.0.1.5) when asked. It is found automatically when it sits
   next to the folder, in Downloads, on the Desktop or in your home folder.
   The package is never changed; its files are copied into resources/assets.
   If you already have the files extracted (for example the Windows version's
   resources/assets folder), use:  "./OutRun Online Arcade.sh" --assets <folder>
4. Later starts go straight into the game. To import again:
   "./OutRun Online Arcade.sh" --setup

STEAM DECK
- In Desktop Mode, add "OutRun Online Arcade.sh" to Steam as a non-Steam game
  (Steam > Games > Add a Non-Steam Game). Do not set a Proton version: it is
  a native Linux game. Then start it from Game Mode as usual.
- The game runs at 60 fps. On the Steam Deck OLED (90 Hz screen) set the
  refresh rate to 60 Hz in the performance overlay (... button > Performance >
  Refresh Rate) for the smoothest motion.
- The controller works as an Xbox pad. Start the game once in Desktop Mode
  first if you want to import with the file chooser there.

EXTRA COURSES (OPTIONAL)
The game is complete without these. If you own one or both of these other games,
you can add courses and songs from them. None of their files are included.
- OutRun 2006: Coast 2 Coast adds 15 OutRun 2 courses, 21 songs, and courses in
  reverse: those 15 and the 15 of this game.
  Works: the PC version (its installed folder, the one with Stage and Scripts in
  it) or the original Xbox version (a disc image, .iso). You need only one; the
  songs play on Linux from the PC version only.
- OutRun 2 for the original Xbox (a disc image, .iso) adds 4 Scud Race and 3
  Daytona USA 2 courses and 2 more songs. It doesn't add the OutRun 2 courses:
  those come from Coast 2 Coast. Without songs from the PC version, 11 of the
  Coast 2 Coast songs play from this disc image too.
The PlayStation 2 and PSP versions don't work, and neither do packed files (zip,
7z, rar, chd): unpack them first.
In the game: Help & Options > Extra Courses, also in Game Mode with the
controller. Copies in your home folder, Downloads, Desktop, Games or on a memory
card are found; anywhere else choose the folder or file. Or from a terminal:
   "./OutRun Online Arcade.sh" --add-courses <folder or .iso>
   "./OutRun Online Arcade.sh" --remove-courses outrun2   (or scud-daytona, all)
Your copies are only read. Keep them where they are: the songs play from there.
Updates keep the added courses. If you added Coast 2 Coast with an earlier
version, choose Add again to get the courses in reverse.
The converted courses take about 190 MB (Coast 2 Coast) and 30 MB (OutRun 2).

CONTROLS
A controller is recommended. Keyboard: W accelerate, S brake, A/D steer,
Space = A, Backspace = B, Enter = Start, Q = X, E = Y, Z = LB, C = RB.
In menus Enter selects and Esc goes back; Esc pauses a race. The mouse works
in the menus.

FILES
Everything stays in this folder: resources/assets (the imported game files),
resources/userdata (saves), resources/outrun.toml and pc-settings.toml
(settings), resources/logs (logs for bug reports), resources/cache (shader
cache). To move the game, move the whole folder.

DIFFERENCES FROM THE WINDOWS VERSION
- The graphics API is always Vulkan. The native renderer translates the
  game's shaders on your PC with DXC (libdxcompiler.so, included).
- Help & Options > Check for Updates asks GitHub for a newer release. Update
  closes the game, downloads the Linux release, checks it, replaces the program
  files and starts the game again. Your game files, saves and settings are kept.
  (Needs curl and Python 3; from a terminal: "./OutRun Online Arcade.sh" --update.)
- Help & Options has Extra Courses where Windows has Setup. To import the game
  files again: "./OutRun Online Arcade.sh" --setup
- Songs from an Xbox disc image of Coast 2 Coast only play on Windows. The PC
  version's songs and those of the OutRun 2 disc image play here too.

LICENCES
See the licenses folder. OutRun is a trademark of SEGA. This project is not
affiliated with or endorsed by SEGA or Microsoft.
