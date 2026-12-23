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
- `patches/sdk-arm64-barriers.patch`: the code generator wrote nothing for the PowerPC barriers (`sync`, `lwsync`,
  `eieio`), which is right on x86 and not on ARM, where memory order is weaker. They are now host fences.
  Apply it to the SDK that generates the code. The macOS (Apple Silicon) build generates its code without
  these fences too; whether it needs them was not looked at.

Game:

- `OUTRUN_DXC_LIB` (CMake): the ARM64 `libdxcompiler.so`, as XenosRecomp ships the x86-64 one only.
- **Render Scale** offers 25%, 50% and 75% below 1x (all platforms; the default stays 1x). Saved as
  `outrun_render_percent` in `pc-settings.toml`; files with 1x to 3x are written as before.
- Options for slow CPUs, all off by default: `outrun_big_little`, `gpu_native_trust_static` and
  `outrun_reflection_every`. `tools/linux-arm64/phone.toml` turns them on.

## Build (Ubuntu 24.04 on an x86-64 PC, clang 20)

The scripts are in `tools/linux-arm64` and use the folders of [LINUX.md](LINUX.md) under `~/outrun` (another place:
`OUTRUN_ROOT`). `JOBS` sets the number of parallel jobs.

1. `sysroot.sh` (as root): an Ubuntu 24.04 ARM64 root in `/opt/arm64` (another place: `ARM64_SYSROOT`).
2. Sources and patches as in LINUX.md, then the two patches above.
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

## Measured (Galaxy A70, V-Sync off, `phone.toml`)

The phone ran the development build of these changes: same options, plus a profile-guided build and extra texture
mip levels (`gpu_native_all_mips`). The code in this repository is the cleaned-up version: it was built with these steps and started under qemu at 50% and 1x, not yet run on the phone.

| Render Scale | Result |
|---|---|
| 1x | the graphics chip needed 59 ms a frame at the start line: not playable |
| 50% | 56 FPS on average over a two-minute race on Palm Beach, mostly 52 to 60; lowest two-second average 42 |
| 25% | about 60 FPS in a short automatic run over the same start |

Menus hold 60 FPS. Below 1x the processor sets the limit: one thread does all the drawing.

## Known problems

- At 37.5 % and 40 % the tyre smoke comes out as rectangular blocks; at 25 %, 50 % and 100 % it is right. The cause
  was not found, so the menu keeps to quarters. `outrun_render_percent` still accepts any value from 25 to 100.
- A stutter of about 0.12 s now and then on Palm Beach.
- Multiplayer was not tested.
