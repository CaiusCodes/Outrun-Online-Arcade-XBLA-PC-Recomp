<div align="center">

# OutRun Online Arcade XBLA PC Recomp

<img src="docs/screenshots/title.jpg" alt="OutRun Online Arcade title screen" width="100%">

A native Windows and Linux PC port of **OutRun Online Arcade**, SEGA's 2009 Xbox 360 arcade racer.

Up to 4K and **60 FPS**, an HD HUD, keyboard, mouse and controller support, and LAN multiplayer.

### [Download&nbsp;for&nbsp;Windows](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/releases/latest) &nbsp;·&nbsp; [Download&nbsp;for&nbsp;Linux](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/releases/latest)

<em>Requires your own copy of OutRun Online Arcade (XBLA).<br>No original game files or assets are included.</em>

Free and open-source.

[![Support me on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/caiuscodes)

</div>

## Features

### Graphics & Performance

- **Native renderer:** Plume on Direct3D 12 or Vulkan (Vulkan on Linux), with the original Xenos renderer as a fallback
- **Resolution:** windowed or fullscreen at 720p, 1080p, 1440p or 4K
- **Frame rate:** 60 FPS with V-Sync and an optional FPS counter
- **Frame Smoothing:** Off, Auto, 2x or 4x blended in-between frames for high refresh rate screens, at the game's normal speed
- **Render Scale:** 1x, 2x or 3x
- **Anti-aliasing and texture filtering:** up to 8x MSAA (4x by default) and up to 16x anisotropic filtering
- **Image filters:** AMD FSR or sharpening
- **Aspect ratio:** 16:9 or 4:3
- **HUD:** Original, Sharp, HD (redrawn at high resolution) or Off, also from the pause menu
- **Picture settings:** vivid colours, contrast and black level
- **Shader cache:** shaders are prepared once on your PC, so races start smoothly

### Controls & Quality of Life

- **Controller support:** Xbox controllers with the original console controls
- **Keyboard support:** play the whole game on a keyboard
- **Mouse in every menu:** hover, click, right-click to go back, wheel to scroll and clickable prompts
- **Button prompts:** show your keyboard keys when no controller is connected
- **PC settings:** Settings, Graphics, Audio Options and Controls in **Help & Options**, with a restart prompt where needed
- **High-score initials:** entered directly in the ranking table with a controller or keyboard
- **Exit Game:** quit from the main menu
- **Built-in updater:** **Help & Options → Check for Updates** on Windows and Linux
- **Portable installation:** game files, saves and settings stay in the game folder

### Multiplayer

- **LAN multiplayer:** host and join races on your local network
- **Online play over a virtual LAN:** works with Radmin VPN, ZeroTier, Tailscale and Hamachi
- **Lobby discovery:** lobbies are found automatically, with a manual host address as a fallback
- **Online name and ping:** set in **Multiplayer → Multiplayer Options**

### Improvements & Fixes

- **Faithful rendering:** matches the original look across all 15 stages and the endings
- **No Xbox LIVE:** LIVE-only menus, achievements and "Connecting" panels removed, with LAN in place of LIVE matchmaking
- **Audio fixes:** clicks, loops, engine pops, start volume and cut-off announcer lines
- **Smooth frame pacing:** no regular hitch every few seconds

## Screenshots

<table>
  <tr>
    <td colspan="2"><img src="docs/screenshots/palm-beach.jpg" alt="Palm Beach" width="100%"></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/screenshots/gameplay.jpg" alt="Floral Village at 1080p"></td>
    <td width="50%"><img src="docs/screenshots/graphics-settings.jpg" alt="Help & Options, Graphics"></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/screenshots/multiplayer.jpg" alt="Multiplayer menu"></td>
    <td width="50%"><img src="docs/screenshots/lan-lobby.jpg" alt="LAN lobby"></td>
  </tr>
</table>

## Download & Installation

1. Download the [Windows](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/releases/latest) or [Linux](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/releases/latest) release and extract the **OutRun Online Arcade** folder anywhere you can write to (not Program Files).
2. Run `OutRun Online Arcade.exe` on Windows or `OutRun Online Arcade.sh` on Linux.
3. Select your OutRun Online Arcade XBLA package. On Linux it's found automatically next to the game folder, in Downloads, on the Desktop or in your home folder.
4. Choose your options and click **Play** (on Linux the game starts after the import; all options are in **Help & Options**).

The first launch imports the game files from your package and only happens once. Your package is never changed and isn't needed afterwards.

**To reopen setup:** on Windows, choose **Help & Options → Setup** in the game, or hold **Shift** while launching `OutRun Online Arcade.exe`. On Linux, run `OutRun Online Arcade.sh --setup` to import the game again.

Playing on a Steam Deck? See [Steam Deck setup](docs/steam-deck.md).

### System Requirements

- **Windows:** Windows 10 or 11 (64-bit) with a Direct3D 12 or Vulkan compatible graphics card
- **Linux:** 64-bit (x86-64) with Vulkan 1.2 drivers, glibc 2.39 or newer, and Python 3 and curl for importing and updates
- **CPU:** x86-64 with SSE4.2 and POPCNT (Intel Core i3/i5/i7 from 2008 on, AMD FX, Ryzen or newer); AVX isn't needed
- Your own **OutRun Online Arcade** XBLA package (Title ID `58410968`, revision `0.0.1.5`). DLC isn't imported

## Controls

Open **Help & Options** from the main menu or the pause menu to change settings. Keys can't be rebound in the game yet, but you can change them in `resources/outrun.toml` (the `keybind_` lines) while the game is closed. An Xbox controller is recommended and uses the original console controls.

<details>
<summary><b>Default keyboard and mouse controls</b></summary>

<br>

| Key | Action |
|---|---|
| W | Accelerate |
| S | Brake |
| A, D | Steer |
| Space | A / Select |
| Backspace | B / Back |
| Enter | Start / Select |
| Esc | Pause (in a race) / Back (in menus) |
| Q, E | X, Y |
| Z, C | LB, RB |
| Mouse | Menus: hover, click, right-click to go back, wheel to scroll |

</details>

## Updates

Use **Help & Options → Check for Updates**. On Windows and Linux, **Update** closes the game, installs the new version and starts it again, keeping your imported game files, saves and settings. For detailed changes, see the [releases](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/releases).

## Known Limitations

- The Linux version has mostly been tested on the Steam Deck.
- Mostly tested on NVIDIA graphics; AMD and Intel GPUs have had less testing.
- LAN play between different PCs has had limited testing.
- Windows SmartScreen may warn about the unsigned executable.
- Windows Firewall may ask for permission for multiplayer.

## Reporting Issues

Close the game, then [open a GitHub Issue](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/issues):

- Attach the newest log from `resources/logs` (the highest `outrun_NNN.log`). If the game crashed on Windows, attach the `crash-*.txt` file there too.
- Say what happened, roughly when, and where (stage or menu).

The log already lists your system, graphics card, driver and settings. Setup won't accept your package, or something else isn't working? See [Troubleshooting](docs/troubleshooting.md).

## Building from Source

**Windows:** you'll need Visual Studio 2022 or later with the C++ tools, LLVM/Clang, CMake 3.25+, Ninja, Python 3 and your own copy of the game. The steps are in [docs/BUILDING.md](docs/BUILDING.md).

**Linux:** see [docs/LINUX.md](docs/LINUX.md) (clang 20 in an Ubuntu 24.04 container, `tools/linux` and `tools/make_linux_release.sh`).

## Development & Credits

- [ReXGlue](https://github.com/rexglue/rexglue-sdk) by Tom Clay and contributors – Static recompilation framework (with Xenia-derived code).
- [Plume](https://github.com/zolaware/plume) and [XenosRecomp](https://github.com/hedge-dev/XenosRecomp) – Native rendering and shader translation.
- [SDL3](https://www.libsdl.org/), [libmspack](https://github.com/kyz/libmspack), [Tracy](https://github.com/wolfpld/tracy), AMD FidelityFX FSR/CAS and Microsoft's DirectX Shader Compiler.
- Extract-STFS / Velocity – Xbox 360 package (STFS) layout used by the importer.
- [darkuni/outrun-arcade-recomp](https://github.com/darkuni/outrun-arcade-recomp) (MIT) – Fixes for a startup crash, sound start latency and cut-off sounds.

The project's own game-port code is released under [The Unlicense](LICENSE). Third-party components keep their own licences; see [packaging/licenses](packaging/licenses).

---

*OutRun and SEGA are trademarks or registered trademarks of SEGA Corporation. Xbox and Xbox 360 are trademarks of Microsoft. This is an independent fan project and is not affiliated with or endorsed by the rights holders.*
