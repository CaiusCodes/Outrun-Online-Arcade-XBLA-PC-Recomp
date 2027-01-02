# Native Linux build (Steam Deck)

For 64-bit ARM (a cross build, tested on an Android phone) see [LINUX-ARM64.md](LINUX-ARM64.md).

Release downloads: `Outrun-Online-Arcade-XBLA-PC-Recomp-v<version>-linux-x86_64.tar.gz` (see the README in
it). Tested on the Steam Deck (SteamOS 3.8) in Desktop Mode and Game Mode. The same sources build for Windows
and Linux. On Linux the native renderer (Plume) runs on Vulkan only and the
classic Xenos renderer stays the fallback (`gpu_native = false`).

## What differs on Linux

- `src/win32_compat.h`: the few Win32 calls the hooks and menus use (key state,
  cursor, client rect, ticks, module lookups, the prompts' XInput pad read)
  mapped onto SDL3 and POSIX. `GetModuleHandleW(L"rexruntime.dll")` means
  `RTLD_NEXT` there, so a hook on an `__imp__` export finds the SDK's original
  and not itself. `src/socket_compat.h`: Winsock names on BSD sockets
  (`select` gets a real descriptor count). `src/atomic_file_posix.h`: the
  settings files' staged write (O_EXCL, fsync, rename/link).
- `src/guarded_read.h/.cpp`: the renderer's `__try` blocks become sigsetjmp
  blocks with a jump-out handler in the SDK's exception chain.
- `src/guest_memory.h`: the 0xE0000000 view's host offset is 4 KB on Windows
  (64 KB allocation granularity) and 0 on Linux; physical p sits at
  0xE0000000 + p - 0x1000 there. `gptr` and `cpu_view_of_physical` use it.
- `src/native_gpu.cpp`: Direct3D 12 code behind `OUTRUN_D3D12` (Windows only),
  Plume's Vulkan backend with `PLUME_SDL_VULKAN_ENABLED`, sharing the SDK's
  volk; DXC is `libdxcompiler.so` loaded beside the game (SPIR-V needs no dxil);
  key caps drawn with stb_truetype and a system bold font instead of GDI.
- `src/audio_barrier.cpp`: the audio engine's processor barrier (0x82476D00)
  waits with pause/yield/50 us sleeps instead of a bare load loop, which kept
  one thread at 100% of a Deck core. Windows keeps the original.
- Check for Updates (`src/update_prompt.cpp`, `src/outrun_update.h`): the check
  runs curl and looks for the release's `-linux-x86_64.tar.gz` asset; Update
  starts `OutRun Online Arcade.sh --update` and closes the game. The script runs
  `resources/outrun_update.py` (from tools/, ported from Perfect Dark's Linux
  updater): download, GitHub's SHA-256, unpack, replace only the program files
  (never assets, userdata or the player's settings), commit marker so a cut-off
  install is put back at the next start, then the game starts again. Setup is
  Windows-only; its card is Extra Courses here (docs/LINUX-COURSES.md). To import the
  game files again: "OutRun Online Arcade.sh" --setup. The restart prompt relaunches
  with posix_spawn.
- One SDL: the installed `rex::runtime` target hands the static libSDL3.a to
  the executable too, which gave the game a second, uninitialised SDL. The
  game links against the copy inside librexruntime.so (CMakeLists.txt).
- SDK: `patches/sdk-linux.patch` (see patches/README.md).

## Build (Ubuntu 24.04 container, clang 20)

The scripts are in tools/linux. They expect the sources under `~/outrun`:

1. SDK: `rexglue-sdk` = upstream v0.9.0 (3eb9b51) with submodules. OutRun's patches go on it in this order:
   `python3 tools/Apply-SdkPatches.py ~/outrun/rexglue-sdk` (those that every system has), then in the SDK's folder with
   `git apply`: `sdk-linux`, `xma-start-latency`, `sdk-deck-freeze`, `sdk-thread-start`, `sdk-timer-queue-linux`,
   `sdk-procmap-query` and `stereo-downmix` (each `patches/<name>.patch`). `build-sdk.sh`:
   Ninja, Release, clang-20/lld-20, `-march=x86-64-v2` (SSE4.2 + POPCNT, no AVX: runs on pre-Haswell
   CPUs, GitHub issue #4; `MARCH=x86-64-v3` for the old flags), `REXGLUE_USE_VULKAN=ON`,
   `REXGLUE_OUTRUN_SPATIAL_FILTERS=ON`, `-ffile-prefix-map`, installed to `~/outrun/sdk-install`.
2. Game: `game` = a clone of this repository, `generated/default` made from your own
   `default.xex` (same manifest as on Windows), Plume and XenosRecomp copied to
   `game/out/dependencies` (with their OutRun patches applied, without .git).
   `build-game.sh`: `-DOUTRUN_SDK_PREFIX=$HOME/outrun/sdk-install
   -DBUILD_TESTING=OFF -DOUTRUN_NATIVE_RENDERER=ON`, `-march=x86-64-v2`, target `outrun`
   (`build-game.sh reconfigure` after a flag change).
3. Release: `tools/make_linux_release.sh 0.9.0 ~/outrun/sdk-install/lib`
   (needs patchelf) -> out/release/Outrun-Online-Arcade-XBLA-PC-Recomp-v<version>-linux-x86_64.tar.gz.

Binaries need glibc 2.39 (Ubuntu 24.04): fine for SteamOS 3.8 and CachyOS.

0.9.1 was built with these steps at x86-64-v2 (the scripts' default). A scan of the
shipped binaries finds no AVX, AVX2, BMI2, LZCNT or MOVBE outside SDL's two AVX2 blit functions, which SDL
uses only when the CPU has AVX2.

## Testing without seeing the screen

`outrun_test_input_file = <file>`: the game reads new lines as they are
appended, one `outrun_test_script` item each with times from when the line is
read (`0:start`, `0-30:rt`, `0:shot=title`, `0:cvar=name=value`).
`shot=<name>` saves the presenter's guest output as `screenshots/<name>.bmp`
beside the executable (both platforms).
