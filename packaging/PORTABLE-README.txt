OutRun Online Arcade PC - 0.9.6

A native Windows PC port of OutRun Online Arcade (Xbox 360 / XBLA), built with
ReXGlue static recompilation. You must provide your own copy of the game: this
ZIP contains no original game files.

FIRST START
1. Extract the whole ZIP (keep the "OutRun Online Arcade" folder together).
2. Open "OutRun Online Arcade.exe".
3. Choose your OutRun Online Arcade Xbox 360 package (title ID 58410968,
   revision 0.0.1.5) or drop it onto the window. The package is never changed.
4. Optional: fullscreen, a desktop shortcut, a steering wheel, the language and
   another folder for saves and user data (default: resources\userdata).
   The window shows a day coast, or a city at night from 7 pm to 6 am.
5. Click Play. Later starts go straight into the game. To reopen setup, use
   Help & Options > Setup in the game, or hold Shift while opening the launcher.

CONTROLS
Xbox, PlayStation, Nintendo and Steam Deck controllers work, with matching
button icons. Keyboard: W accelerate, S brake, A/D steer, Space = A,
Backspace = B, Enter = Start, Q = X, E = Y, Z = LB, C = RB. In menus Enter
selects and Esc goes back; Esc pauses a race. The mouse works in the menus
(hover, click, right click = back, wheel scrolls). Help & Options > Button
Mapping changes the keys and controller buttons for each driving action
(saved in resources\input-bindings.toml).

EXTRA COURSES AND SONGS (OPTIONAL)
The game is complete without these. If you own one or both of these other games,
you can add courses and songs from them to single player. None of their files
are in this ZIP.
- OutRun 2006: Coast 2 Coast adds 15 OutRun 2 courses, 21 songs, and courses in
  reverse: those 15 and the 15 of this game.
  Works: the PC version (its installed folder, the one with Stage and Scripts in
  it) or the original Xbox version (a disc image, .iso). You need only one.
- OutRun 2 for the original Xbox (a disc image, .iso) adds 4 Scud Race and 3
  Daytona USA 2 courses and 2 more songs. It doesn't add the OutRun 2 courses:
  those come from Coast 2 Coast. Without songs from Coast 2 Coast, 11 of those
  play from this disc image too.
The PlayStation 2 and PSP versions don't work, and neither do packed files (zip,
7z, rar, chd): unpack them first.
To add them, reopen setup (see FIRST START), click Coast 2 Coast or OutRun 2
under Extra courses and choose your copy; the courses are added straight away.
Those rows and their window are in the chosen game language. If you added Coast
2 Coast with an earlier version, click Add again there to get the courses in
reverse.
Your copies are only read. The converted courses take about 190 MB (Coast 2
Coast) and 30 MB (OutRun 2) in this folder, and Remove takes them away again.
Each one then has its own entry in the main menu, after Single Player. OutRun 2
has all five modes and its results are saved; Scud Race and Daytona have OutRun
Mode only and their results aren't. OutRun Mode, with 5 or 15 stages, asks for
Normal or Reverse on the OutRun 2 and the original courses; results in reverse
aren't saved. None of them count for achievements, and Leaderboards and
Multiplayer use the original courses.
The songs are in the music list of every single player race. They play straight
from your copies, so keep those where they are. Songs from a Coast 2 Coast disc
image play on Windows only (Windows N also needs the Media Feature Pack); the PC
version's and those of the OutRun 2 disc image also play on Linux.
Full guide: docs/EXTRA-COURSES.md on the project's GitHub page.

SETTINGS
Help & Options > Display: Display Mode, Window Resolution, Aspect Ratio (Auto,
4:3, 16:9, 16:10, 21:9, 32:9), HUD Position, Show FPS, FPS (experimental): 60
(default), 90 to 240, Unlimited or Display Refresh Rate (the game itself always
runs at 60), Vivid Colors, Contrast and Black Level.
Help & Options > Graphics: Render Scale, Image Filter (Sharpen / FSR), Texture
Filtering, Anti-Aliasing, Smooth Foliage, Smooth Picture (FXAA / SMAA),
Reflections (Original / High / Ultra), HUD (Original / Sharp / HD / Off) and
V-Sync.
Help & Options > Textures (experimental): AI-upscaled textures, texture packs
and texture dumps: Dump textures (Off / While playing) saves each texture as
the game draws it, Dump all textures saves every texture in the game's files
at once (into resources\textures\dumps, with a progress bar; choose it again
to cancel).
Help & Options > Settings: the game's own options plus Vehicle Detail (traffic
cars stay detailed and shadows reach further away) and Car Shadows (finer
shadows), each Original / High / Ultra, Bloom (On / Off, the glow in races) and
Sun Highlights (Off / On, the sun's shine on cars, wheels and chrome).
Help & Options > Button Mapping: also has Button Prompts (Automatic, Keyboard
and Mouse, Controller) and Controller Icons.
The pause menu's Settings has the game's own options plus HUD, HUD Position,
Reflections, Vehicle Detail, Car Shadows and Sun Highlights. Rows marked
"(restart)" apply after a restart, which the game offers.
The game language is chosen on the setup screen: English, German, Spanish,
French or Italian. The settings this port adds are in English in every language.
The graphics API is chosen automatically (Direct3D 12 on NVIDIA and Intel,
Vulkan on AMD, on Linux and Steam Deck); gpu = "d3d12" or "vulkan" in
resources\outrun.toml picks one. The original Xenos renderer can be used instead
of the native one with gpu_native = false in resources\outrun.toml.

MULTIPLAYER
LAN and virtual LAN (for example Radmin VPN, ZeroTier, Tailscale, Hamachi).
Everyone joins the same network, then: host with Multiplayer > Host LAN Match,
join with Multiplayer > LAN Match > Quick Match. If no lobby appears, enter the
host's IPv4 address under Multiplayer > Multiplayer Options > Host Address.
Allow the game through Windows Firewall when asked. Xbox LIVE is not used.

UPDATES
Help & Options > Check for Updates asks this project's GitHub releases for a
newer version (nothing is sent unless you choose it). Updating replaces only
the program files; your imported game files, added courses, saves and settings
are kept. You can also extract a newer release ZIP over this folder.

REPORTING A PROBLEM
Close the game and attach the latest log from resources\logs (the newest
outrun_NNN.log) to your report, with what happened and roughly where:
https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/issues

FOLDERS
OutRun Online Arcade.exe   launcher, importer and updater
resources\                 the game program and runtime
resources\assets\          your imported game files
resources\extra\           courses you added (Setup > Extra courses)
resources\userdata\        saves (unless you chose another folder)
resources\outrun.toml, pc-settings.toml, multiplayer-settings.toml   settings
resources\cache\, logs\    shader cache and logs (safe to delete)
licenses\                  third-party licences

No administrator rights, registry entries or system-wide install are used.
OutRun is a trademark of SEGA. Xbox and Xbox 360 are trademarks of Microsoft.
This is an independent fan project, not affiliated with or endorsed by them.
