# macOS build (Apple Silicon) — work in progress

A macOS port built from the Linux port. Target: macOS 26 or newer on Apple
Silicon (arm64), Vulkan through MoltenVK. The game starts as `OutRun.app`,
renders through MoltenVK and takes keyboard input; see "Known problems".

## What differs from Linux

SDK (`patches/sdk-macos.patch`, applied after the Windows and Linux layers):

- CMake: an Apple branch (`mac-arm64`), `@loader_path` rpaths, `arm64` accepted
  as ARM64 (macOS reports `arm64`, not `aarch64`: FFmpeg's NEON files were left
  out), no `librt`, Cocoa/Metal/QuartzCore, SDL built with Vulkan and Metal,
  `_XOPEN_SOURCE=700` + `_DARWIN_C_SOURCE` for the SDK's own sources (fibers use
  makecontext/swapcontext).
- Window and presenter: `MetalLayerSurface` (an SDL Metal view's CAMetalLayer),
  `VK_EXT_metal_surface`, the Vulkan loader looked for beside the executable, in
  the app bundle's Frameworks, then MoltenVK, then Homebrew. Portability
  enumeration/subset handling was already in the SDK.
- Memory (`memory_posix.cpp`): `mach_vm_region` instead of `/proc/self/maps`,
  hinted `mmap` instead of `MAP_FIXED_NOREPLACE`, short POSIX shm names (31
  characters at most on macOS), and protection changes rounded to 16 KB host
  pages (see "Known problems").
- Signals (`exception_handler_posix.cpp`): Darwin's `__darwin_mcontext64`
  (`__ss`/`__ns`/`__es`), and SIGBUS as well as SIGSEGV.
- Threads (`threading_posix.cpp`): SIGUSR1/SIGUSR2 instead of real-time signals,
  Mach semaphores instead of `sem_init`, `pthread_threadid_np`, names set only on
  the calling thread, no affinity, default scheduling policy.
- `std::chrono::clock_cast` polyfill (`clock_cast_compat.h`): Apple's libc++ has
  none. `from_chars` for floats needs macOS 26 (deployment target 26.0).
- Codegen template (`init_h.inja`): Mach-O has no symbol aliases, so each
  overridable guest function is a weak stub that tail-calls (`musttail`) its
  `__imp__` body; a hook's strong definition still replaces it. Re-run
  `rexglue codegen` after applying the patch.
- 16 KB pages: the 0xE0000000 view's host offset is 0x1000 as on Windows. The
  heap decides it at run time from the allocation granularity, but
  `xmemory.h` (`PhysicalHostOffset`) and the codegen templates
  (`REX_PHYS_HOST_OFFSET`) hard-coded it for Windows only; on macOS the
  mismatch made guest code and the kernel see different bytes (the first
  launch hung on a critical section). Re-run codegen after this change.
- GPU plugin file name `librexgpu-<name>.dylib`.
- `main` changes to the executable's folder first: Finder and `open` start apps
  with `/` as the working directory, and logging aborted creating `/logs`.
- SPIR-V translator, rectangle-list vertex loop (the path used without
  geometry shaders): the early `continue` left a second branch in the same
  block (invalid SPIR-V; drivers on Linux/Windows let it pass), and the local
  copies of the outputs used the `gl_PerVertex` block type, which SPIRV-Cross
  does not declare in MSL. Now an unreachable block follows the branch and the
  copies use a plain struct, filled member by member. Before this every
  rectangle-list draw (UI, 2D) failed to build a pipeline on MoltenVK.
- Clock (`clock_posix.cpp`): the host tick frequency is fixed at 1 GHz, as the
  tick count is in nanoseconds. It was `1e9 / clock_getres()`, which is 1 GHz
  on Linux but about 24 MHz on macOS (42 ns), so guest time ran 42 times too
  fast and every race ended a few seconds after the start.
- Small fixes: socket enum names that are numeric macros on macOS, `select`,
  `clock_nanosleep`, 64-bit file API names, RenderDoc off.

Game:

- `src/posix_platform.h`: executable path (`_NSGetExecutablePath`), arguments
  (`_NSGetArgv`), monotonic sleep and the spin hint (YIELD on ARM64), used where
  Linux read `/proc/self/exe`, `/proc/self/cmdline` or called `clock_nanosleep`.
- `librexgpu-xenos.dylib`, macOS system fonts for the overlay.
- Native Plume renderer (the default, `gpu_native = true`): built as on Linux
  (Plume's Vulkan backend on MoltenVK, XenosRecomp, DXC), plus Plume's
  `plume_apple.mm` (Cocoa, QuartzCore, Metal, IOKit), the macOS
  `libdxcompiler.dylib` XenosRecomp ships in `dxc-bin/lib/arm64`, macOS fonts
  for the key glyphs, and `nanosleep` with a 2 ms spin in the frame pacer (no
  `clock_nanosleep`; macOS coalesces sleeps). Fetch Plume and XenosRecomp as
  `tools/Get-NativeRendererDeps.ps1` does (same commits and patches).
- SDK: the guest address range is reserved with `mach_vm_allocate` before the
  views are mapped with `MAP_FIXED`, so they cannot replace live heap pages
  (startup crash on an M1; fix from FernoArcade's fork).
- SDK: the vsync thread runs with `THREAD_TIME_CONSTRAINT_POLICY` (ordinary
  sleeps woke up to 3 ms late: SD 1.6 ms → 0.01 ms), and
  `vulkan_require_geometry_shader` defaults to false on macOS.
- CMake: no `libatomic`, the project root as `-iquote` only (the file systems
  are case-insensitive, so `VERSION` stood in for `<version>`).

## Build

```
brew install llvm cmake ninja molten-vk vulkan-loader
tools/macos/build-sdk.sh
out/dependencies/rexglue-sdk/out/mac-arm64/rexglue codegen outrun_manifest.toml
tools/macos/build-game.sh
```

The SDK checkout is prepared as on Linux (`docs/LINUX.md`), plus
`git apply patches/sdk-macos.patch` last. `rexglue codegen` needs your own
`default.xex` in `private/assets` (`tools/extract_stfs.py <package> private/assets`).

## App bundle and running

```
tools/macos/make-app.sh <folder>      # makes <folder>/OutRun.app
```

With `COPY_ASSETS=1` the game data is copied into the bundle instead of
linked, for a self-contained app you can move to `/Applications`. It then holds
data from your own game package: keep it for yourself, never share it.

It copies the game, the SDK libraries and Homebrew's MoltenVK into
`OutRun.app/Contents/MacOS`, with `tools/macos/outrun.toml` and
`defaults.toml` (kept if already there), and links `assets` to
`private/assets`. The game keeps its data, saves and logs next to its
executable, so the bundle is not sealed with a signature (writing into a sealed
bundle stops it from opening); the linker's ad-hoc signature on each binary is
enough to run it locally. Start it from Finder or with `open`: run as a bare
executable from a terminal, macOS gives the window neither focus nor keys.

`tools/macos/outrun.toml` (the first-install settings) matches the Windows and
Linux defaults (`packaging/outrun.toml`): the Xbox 360 original's picture
(`resolution_scale = 1`, `gpu_native_msaa = 4`, no extra texture filtering,
`outrun_present_filter = 0`) and the same keyboard layout (W/S accelerate and
brake, A/D steer, Return = Start, Space = A, Backspace = B). It differs only in
what macOS needs:

- `gpu = "vulkan"` (MoltenVK is the only GPU back end), with `gpu_native = true`
  (Plume) and `vsync = true` as elsewhere, `outrun_frame_rate = 60`;
- `vulkan_require_geometry_shader = false` (Metal has none; the renderer
  already has fallback paths).

Suggested settings for faster Macs (Help & Options > Graphics, or
`pc-settings.toml`): `resolution_scale = 3` (3840x2160 scene),
`gpu_native_texture_filtering = 2` (4x anisotropic), `outrun_present_filter = 1`
(AMD CAS sharpening; 2 = FSR1, useful only when the window is larger than the
scene). Measured on Apple Silicon: a steady 60 FPS in a race at 4K (present SD
under 1 ms). The Xenos renderer (`gpu_native = false`) emulates the eDRAM in
compute and managed about 30 FPS at 1440p and 14 at 4K on MoltenVK.

Testing without focus: `outrun_test_script` (see `src/test_script.h`) drives
the keyboard slot from a script, e.g.
`outrun_test_script = "6:a,9:a,12:a,15:a,18:a,21:a,24:a,27:a,30:a,33:a,60+:rt"`
reaches a race. While it is set the real keyboard is ignored, so remove it
before playing.

## Known problems / next stages

- "Metal does not support disabling primitive restart" warnings.

- 16 KB pages: narrowing protection on a 4 KB guest page narrows its 16 KB host
  page too (write watches, MMIO). Expect false faults until the handlers learn
  to tolerate them.
- A first race can still hitch once or twice while new pipelines compile
  (cached afterwards).
- Features MoltenVK lacks (geometry shaders, some formats) may break the Xenos
  renderer.
- Icon: `tools/macos/icon.png` (1024x1024) becomes `OutRun.icns` in the bundle.
- No updater, launcher/importer, Developer ID signing or notarisation yet;
  data inside the bundle should move to `~/Library/Application Support`. In the
  game, Check for Updates only reports a newer version, and the Setup card is
  Extra Courses, as on Linux (docs/LINUX-COURSES.md, not tried on a Mac yet).

## Credits

The macOS port is by Dariusz Okoń ([naymapl](https://github.com/naymapl)), with
the guest memory reservation fix from FernoArcade's fork.
