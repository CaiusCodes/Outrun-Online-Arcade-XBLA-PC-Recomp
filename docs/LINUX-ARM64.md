# Linux ARM64 build (tested on an Android phone)

The Linux port, cross-built for 64-bit ARM. Tested on one device: a rooted Samsung Galaxy A70 (Snapdragon 675,
Adreno 612, Android 15, Linux 4.14), where races are playable with the 3D picture at 50 % of the game's own
size. It is not an Android app: the Linux program runs in a small glibc root on the phone and shows its picture
through an X server. Other ARM64 Linux machines should work and are untested.

As everywhere in this project, the game's code is generated from your own `default.xex` and no game file is
included.

## What differs from Linux x86-64

SDK, on top of the Linux patches in [LINUX.md](LINUX.md), in this order:

- `patches/sdk-old-kernel.patch`: kernels before 4.17 ignore `MAP_FIXED_NOREPLACE`, so committing reserved memory
  succeeded at another address and the range asked for stayed inaccessible. On the phone, Exit Game froze: a new
  thread's stack faulted for ever. Not specific to ARM.
- `patches/sdk-commit-without-maps.patch`: committing reserved memory read all of `/proc/self/maps` each time, on
  every kernel. The game commits memory several times for one sound effect: on the phone each hit against a barrier
  froze the picture for 0.1 to 0.25 s. `mprotect` alone does the job. Not specific to ARM, and it also applies
  without the patch above.
- `patches/sdk-arm64-barriers.patch`: the code generator wrote nothing for the PowerPC barriers (`sync`, `lwsync`,
  `eieio`), which is right on x86 and not on ARM, where memory order is weaker. They are now host fences.
  Apply it to the SDK that generates the code. The macOS (Apple Silicon) build generates its code without
  these fences too; whether it needs them was not looked at.

Game:

- The second normal of blended shapes moves from vertex location 29 to 14 (`src/vertex_locations.h`, Vulkan only).
  Vulkan promises 16 vertex inputs and the Adreno 610 and 612 have no more: the waterfalls of stage Water Falls
  flickered black there. 30 of the game's vertex shaders use this input.
- `OUTRUN_DXC_LIB` (CMake): the ARM64 `libdxcompiler.so`, as XenosRecomp ships the x86-64 one only.
- **Render Scale** offers 25%, 50% and 75% below 1x (all platforms; the default stays 1x). Saved as
  `outrun_render_percent` in `pc-settings.toml`; files with 1x to 3x are written as before.
- Options for slow CPUs, all off by default: `outrun_big_little`, `gpu_native_trust_static` and
  `outrun_reflection_every`. `tools/linux-arm64/phone.toml` turns them on.

## Build (Ubuntu 24.04 on an x86-64 PC, clang 20)

The scripts are in `tools/linux-arm64` and use the folders of [LINUX.md](LINUX.md) under `~/outrun` (another place:
`OUTRUN_ROOT`). `JOBS` sets the number of parallel jobs.

1. `sysroot.sh` (as root): an Ubuntu 24.04 ARM64 root in `/opt/arm64` (another place: `ARM64_SYSROOT`).
2. Sources and patches as in LINUX.md, then the three patches above.
3. `build-sdk.sh host`, then in the game's folder generate the code from your `default.xex` with the `rexglue`
   it built: `rexglue codegen outrun_manifest.toml`.
4. `build-sdk.sh`, `build-dxc.sh`, `build-game.sh`.

The default CPU is ARMv8.2 with crypto, fp16 and dotprod; `ARM64_FLAGS` sets another. The game needs glibc 2.39,
like the x86-64 build.

## On the phone

What the test used, all as root:

- a folder with glibc and the game's libraries, entered with `chroot`, with `/dev/kgsl-3d0` and `/dev/input` inside;
- Turnip (Mesa 26.3.3, `-Dvulkan-drivers=freedreno -Dfreedreno-kmds=kgsl -Dplatforms=x11`), the open Vulkan driver
  for Adreno. `TU_DEBUG=sysmem` was 13 % faster than its default here;
- Termux:X11 for the picture and Termux's PulseAudio for the sound;
- windowed mode: Fullscreen cut the picture.

## Measured (Galaxy A70, `phone.toml`)

**Correction, 24 December 2026.** This page first said 56 FPS at 50 %. That was the game's own counter, which counts
the pictures it hands over, not the ones the screen shows. Android's display statistics (`dumpsys SurfaceFlinger
--timestats`) and the X server's log show fewer.

| Render Scale | Game's counter, races on Sunny Beach | On the screen, through Termux:X11 |
|---|---|---|
| 1x | the graphics chip needed 59 ms a frame at the start line: not playable | |
| 50% | 51 to 53 FPS on average | about 31 FPS, measured on the title screen and main menu (counter: 60) |
| 25% | 57 FPS on average | not measured separately |

So the X server path is the limit, not the game. Without DRI3 the Vulkan driver sends each picture over the X socket
from uncached memory. The 31 FPS also need every thread of the game except the drawing one kept on the slow cores
(`taskset`, from outside the game); without that the screen got 1 to 20 FPS, in bursts. `outrun_big_little` alone
does not do this.

The same game code in a private Android build, which draws straight to the Android window, shows 49.5 FPS on the
screen in a race at 50 %, with no gap over 33 ms; the graphics chip is then 99 % busy at its full clock. That build
is where the commit patch and the waterfall fix were checked on the phone. For this Linux build they were compiled
and started under qemu only.

## Known problems

- At 37.5 % and 40 % the tyre smoke comes out as rectangular blocks; at 25 %, 50 % and 100 % it is right. The cause
  was not found, so the menu keeps to quarters. `outrun_render_percent` still accepts any value from 25 to 100.
- Multiplayer was not tested.
