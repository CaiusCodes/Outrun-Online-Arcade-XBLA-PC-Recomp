<div align="center">

# OutRun Online Arcade XBLA PC Recomp

<img src="docs/screenshots/title.jpg" alt="OutRun Online Arcade title screen" width="100%">

A native Windows and Linux PC port of **OutRun Online Arcade**, SEGA's 2009 Xbox 360 arcade racer.

Play at up to 4K and **60 FPS**, on ultrawide screens, with an HD HUD, controller, keyboard, mouse or steering wheel, and LAN multiplayer.

New in 0.9.6: add the **OutRun 2, Scud Race and Daytona courses** from your own copies of those games, and drive courses in reverse.

### [Download&nbsp;for&nbsp;Windows](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/releases/latest) &nbsp;·&nbsp; [Download&nbsp;for&nbsp;Linux](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/releases/latest)

<em>Requires your own copy of OutRun Online Arcade (XBLA).<br>No original game files or assets are included.</em>

Free and open-source.

[![Support me on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/caiuscodes)

</div>

## Features

### Graphics

- **Up to 4K**, windowed or fullscreen, at 60 FPS
- **Render Scale** from 25% to 3x: draw the game sharper than your screen, or lighter for a weak graphics chip
- **Smoother edges:** Anti-Aliasing up to 8x, plus **Smooth Foliage** for leaves and fences and **Smooth Picture** (FXAA or SMAA)
- **HD HUD**, redrawn at high resolution for every car and language; or choose Original, Sharp or Off
- **Ultrawide screens** (21:9 and 32:9) show more of the road, with the HUD at the screen edges or in the centre
- **Vehicle Detail:** traffic cars keep their detail and shadows further down the road
- **Car Shadows:** sharper, smoother shadows for traffic and rival cars
- **Reflections:** Original, High or Ultra reflections on your car
- **Bloom:** turn the soft glow around bright lights on or off
- **Sun Highlights:** sunlight shines on cars, wheels and chrome (off by default)
- **Textures (experimental):** sharper textures upscaled by AI on your own PC, or your own texture packs, with a dump of all the game's textures to start from
- **FPS (experimental):** 90 to 240 FPS, Unlimited or your screen's refresh rate
- Texture filtering, AMD FSR or sharpening, V-Sync, and colour, contrast and black level settings

Change these in **Help & Options** from the main menu. Most are in the pause menu too.

### Extra courses and songs (optional)

Add courses and songs from your own copies of two other games. None of their files are in the download, and the game is complete without them.

| Your own copy | Adds to single player |
|---|---|
| **OutRun 2006: Coast 2 Coast**, PC or original Xbox version | 15 **OutRun 2** courses, 21 songs, and the **reverse** direction for those courses and the original 15 |
| **OutRun 2** for the original Xbox | 4 **Scud Race** and 3 **Daytona USA 2** courses, and 2 more songs |

Add both for everything, or just one for its part. The PlayStation 2 and PSP versions don't work, and songs from the Xbox disc image of Coast 2 Coast play on Windows only. See [Extra courses](docs/EXTRA-COURSES.md).

### Controls

- **Controllers:** Xbox, PlayStation, Nintendo and Steam Deck, with button icons that match yours
- **Keyboard and mouse:** play the whole game on a keyboard, and use the mouse in every menu
- **Button Mapping:** choose your own keys and buttons for driving
- **Steering wheel (Windows):** Thrustmaster T598 with force feedback and the TH8A shifter, turned on in setup

### Everything else

- **Five languages:** English, German, Spanish, French and Italian
- **LAN multiplayer (Windows):** race on your local network, or online over a virtual LAN such as Radmin VPN, ZeroTier, Tailscale or Hamachi
- **RecompLauncher:** install and start the game from RecompLauncher, with support for its achievements
- **Built-in updates:** Help & Options → Check for Updates
- **Portable:** game files, saves and settings stay in the game folder

## Screenshots

<table>
  <tr>
    <td colspan="2" align="center"><img src="docs/screenshots/palm-beach.jpg" alt="A race on Sunny Beach" width="100%"><br><sub>Sunny Beach</sub></td>
  </tr>
  <tr>
    <td width="50%" align="center"><img src="docs/screenshots/outrun2-course.jpg" alt="A race on an added OutRun 2 course"><br><sub>Extra course: OutRun 2</sub></td>
    <td width="50%" align="center"><img src="docs/screenshots/scud-race.jpg" alt="A race on an added Scud Race course"><br><sub>Extra course: Scud Race</sub></td>
  </tr>
  <tr>
    <td width="50%" align="center"><img src="docs/screenshots/gameplay.jpg" alt="A race through National Park"><br><sub>National Park</sub></td>
    <td width="50%" align="center"><img src="docs/screenshots/course-menu.jpg" alt="Main menu with OutRun 2, Scud Race and Daytona"><br><sub>Main menu with the extra courses added</sub></td>
  </tr>
  <tr>
    <td width="50%" align="center"><img src="docs/screenshots/setup.png" alt="Setup by day"><br><sub>Setup by day</sub></td>
    <td width="50%" align="center"><img src="docs/screenshots/setup-night.png" alt="Setup at night"><br><sub>Setup at night</sub></td>
  </tr>
  <tr>
    <td width="50%" align="center"><img src="docs/screenshots/graphics-settings.jpg" alt="Help &amp; Options, Graphics"><br><sub>Help &amp; Options → Graphics</sub></td>
    <td width="50%" align="center"><img src="docs/screenshots/lan-lobby.jpg" alt="LAN lobby"><br><sub>LAN lobby</sub></td>
  </tr>
</table>

## Installation

1. Download the [Windows](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/releases/latest) or [Linux](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/releases/latest) release and extract the **OutRun Online Arcade** folder anywhere you can write to (not Program Files).
2. Run `OutRun Online Arcade.exe` on Windows or `OutRun Online Arcade.sh` on Linux.
3. Select your OutRun Online Arcade XBLA package, choose your options and click **Play**. On Linux, the package is found automatically next to the game folder, in Downloads, on the Desktop or in your home folder, and the game starts after the import.

The game files are imported from your package once. Your package isn't changed and isn't needed afterwards.

- **Steam Deck:** see [Steam Deck setup](docs/steam-deck.md).
- **Extra courses:** on Windows, open setup and click **Coast 2 Coast** or **OutRun 2**. On Linux, choose **Help & Options → Extra Courses** in the game.
- **Change setup later:** Help & Options → Setup in the game on Windows, or `OutRun Online Arcade.sh --setup` on Linux.

### Updating

Open **Help & Options → Check for Updates** and choose **Update**. Your saves, settings, button mappings, texture packs, added courses and imported game files are kept. You can also download the new release and extract it over your old folder. See [what's new](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/releases).

### System Requirements

- **Windows:** Windows 10 or 11 (64-bit) with a Direct3D 12 or Vulkan graphics card
- **Linux:** 64-bit (x86-64), Vulkan 1.2, glibc 2.39 or newer, Python 3 and curl
- **CPU:** x86-64 with SSE4.2 and POPCNT (Intel Core i3/i5/i7 from 2008 on, AMD FX, Ryzen or newer)
- Your own **OutRun Online Arcade** XBLA package (Title ID `58410968`, revision `0.0.1.5`). DLC isn't imported

## Controls

Controllers use the original console controls. To change the driving controls, open **Help & Options → Button Mapping**, which takes up to two keys or buttons for each action. **Button Prompts** and **Controller Icons** are there too.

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

## Troubleshooting

- **Black screen or graphics problems:** the game picks Direct3D 12 or Vulkan for you. To try the other one, see [Troubleshooting](docs/troubleshooting.md).
- **Slow on an older PC:** lower **Render Scale** to 75% or 50% and turn Anti-Aliasing down.
- **LAN multiplayer on Linux and Steam Deck** doesn't work yet: other games are found, but joining fails.
- **Windows warnings:** SmartScreen may warn about the unsigned program, and Windows Firewall may ask about multiplayer.

Most testing was on NVIDIA graphics and the Steam Deck. AMD and Intel graphics, the steering wheel and LAN play between PCs have had less.

## Reporting Issues

Close the game, then [open a GitHub Issue](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/issues) with:

- the newest log from the `resources/logs` folder, and any `crash-*.txt` file there
- what happened, and where (stage or menu)

## Building from Source

See [Windows](docs/BUILDING.md), [Linux](docs/LINUX.md), [Linux on ARM64](docs/LINUX-ARM64.md), or [macOS](docs/MACOS.md) (in progress, not released yet).

## Credits

- [ReXGlue](https://github.com/rexglue/rexglue-sdk) by Tom Clay and contributors: static recompilation (with Xenia-derived code)
- [Plume](https://github.com/zolaware/plume) and [XenosRecomp](https://github.com/hedge-dev/XenosRecomp): rendering and shader translation
- [darkuni/outrun-arcade-recomp](https://github.com/darkuni/outrun-arcade-recomp): fixes for a startup crash and sound
- [igorgump/outrun-t598-wheel](https://github.com/igorgump/outrun-t598-wheel): Thrustmaster wheel support
- [ArthurReboulSalze](https://github.com/ArthurReboulSalze): Render Scale below 1x and the ARM64 build
- [ARM-ed2097](https://github.com/ARM-ed2097): waterfall and sound freeze fixes for ARM64 Linux
- [naymapl](https://github.com/naymapl): the macOS port
- [Kenney's Input Prompts](https://kenney.nl/assets/input-prompts) (CC0): button icons
- [SMAA](https://github.com/iryoku/smaa) and AMD FidelityFX FSR/CAS: anti-aliasing and image filters
- [ncnn](https://github.com/Tencent/ncnn), [stb](https://github.com/nothings/stb) and [PBRify](https://github.com/Kim2091/PBRify_Remix) by Kim2091: AI texture upscaling and texture packs
- [Recomp Achievements](https://github.com/elripalda/RecompAchievements) by Ripalda, and rcheevos: RecompLauncher achievements
- [SDL3](https://www.libsdl.org/), [libmspack](https://github.com/kyz/libmspack), [FFmpeg](https://ffmpeg.org), [Tracy](https://github.com/wolfpld/tracy), Microsoft's DirectX Shader Compiler and Extract-STFS / Velocity

The project's own code is released under [The Unlicense](LICENSE). Third-party parts keep their own licences: see [packaging/licenses](packaging/licenses).

---

*OutRun and SEGA are trademarks or registered trademarks of SEGA Corporation. Xbox and Xbox 360 are trademarks of Microsoft. This is an independent fan project and is not affiliated with or endorsed by the rights holders.*
