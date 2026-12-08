# Troubleshooting

## Setup won't accept my package

Only the supported OutRun Online Arcade XBLA build can be imported: Title ID `58410968`, revision (title update) `0.0.1.5`. Other builds and DLC packages are refused. Your package is never changed, so you can try again with another copy.

On Linux:

- Importing needs Python 3 (`python3`).
- To import a specific file, run `OutRun Online Arcade.sh --package <your package>`.
- If you already have the extracted game files (for example the Windows version's `resources/assets` folder), run `OutRun Online Arcade.sh --assets <folder>`.

## The game says the processor is too old

The game needs an x86-64 CPU with SSE4.2 and POPCNT (Intel Core i3/i5/i7 from 2008 on, AMD FX, Ryzen or newer). Older processors aren't supported.

## Graphics problems

On Windows the game picks the graphics API itself: Direct3D 12 on NVIDIA cards, Vulkan on others. To try the other one, close the game and set `gpu = "d3d12"` or `gpu = "vulkan"` in `resources\outrun.toml` (`gpu = "auto"` picks it automatically again). A `gpu` line in `resources\pc-settings.toml` wins over `outrun.toml` (the game saves your pick there when you accept a settings change), so change or delete that line too.

If the native renderer still has problems, you can switch to the original Xenos renderer: close the game and set `gpu_native = false` in `resources\outrun.toml` on Windows or `resources/outrun.toml` on Linux. Set it back to `true` to return to the native renderer.

## Windows SmartScreen warning

The executable isn't signed, so SmartScreen may warn about it. Choose **More info → Run anyway**.

## Multiplayer

- Everyone needs to be on the same network: the same LAN, or the same Radmin VPN, ZeroTier, Tailscale or Hamachi network.
- Host with **Multiplayer → Host LAN Match** and join with **Multiplayer → LAN Match → Quick Match**.
- If no lobby appears, enter the host's IPv4 address under **Multiplayer → Multiplayer Options → Host Address**.
- Allow the game through Windows Firewall when asked.

## Updates

If an update doesn't work, the game starts as it was. On Linux the details are in `resources/logs/update.log`. You can always download the latest release and extract it over your game folder; your imported game files, saves and settings are kept.

## Steam Deck

See [Steam Deck setup](steam-deck.md). On the Steam Deck OLED, set the refresh rate to 60 Hz for the smoothest motion.

## Still stuck?

[Open a GitHub Issue](https://github.com/CaiusCodes/Outrun-Online-Arcade-XBLA-PC-Recomp/issues) and attach the newest log from `resources/logs` (and the `crash-*.txt` file if the game crashed on Windows).
