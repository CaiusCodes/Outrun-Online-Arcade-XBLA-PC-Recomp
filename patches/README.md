# Outrun SDK source patches

`xma-start-latency.patch` (28 November 2026) adds the runtime cvar
`xma_start_latency_us` (default 6000, 0 = old behaviour). On an Xbox 360 a
freshly cleared XMA context gives its first audio a few milliseconds late.
OutRun starts some voices loud and turns them down a frame later, so with
instant decode that first loud frame is heard as a small pop (passing
traffic, PASS, voice starts). `XmaContext::ClearLocked` records a hold-until
time per context, `XmaContext::Work` skips a holding context (it stays
enabled), and the decoder thread waits on its work event with a 1 ms timeout
while any context holds instead of forever. Idea from
darkuni/outrun-arcade-recomp (MIT); the code is our own (the SDK patches in
darkuni/rexglue-sdk-builds carry no licence and were not used).
`tools/Build-XmaLatencyRuntime.py` builds it as an isolated relink of the
tested 4:3 runtime (out/aspect-probe-20261029, which scrubbed is the shipped
0.9.0 rexruntime.dll 6F59A305...): it first proves the unmodified sources
rebuild to the linked objects (identical apart from the COFF time stamp),
then replaces only xma_context.cpp.obj and xma_decoder.cpp.obj, keeps the
wmapro_flush raw-XMA decoder object and checks the new DLL's decoder still
points at wmapro_flush. Output out/xma-latency-runtime-20261128.

`ffmpeg-xmaframes-reset.patch` registers the missing raw-XMA codec reset
callback in the pinned FFmpeg submodule. The runtime already requests a
decoder flush, but without this callback its overlap buffer survives reuse.
The corrected private probe reproduces corrupted sound beginnings with the
old DLL in 15 bank/sample cases; all 60 interrupted Clear/Release comparisons
pass after the fix, with clean decodes unchanged. See
`docs/AUDIO-DECODER-RESET-20261019.md`. In-game confirmation remains pending.
`Apply-SdkPatches.py` includes this layer and resolves its original file from
the FFmpeg submodule's HEAD before validating/writing. Private captures and
extracted samples are not part of the patch or a release payload.

`audio-context-consumer-read.patch` is an audio investigation patch applied
after the SDK snapshot below. It prevents the decoder's old snapshot from
rewinding the guest-owned output read position. `git apply --check` succeeds
against OutRun's local SDK snapshot. A direct probe of the shipped runtime
reproduces read position 7 becoming 3; the isolated compatibility-DLL test
preserves 7 while retaining producer/flag/config updates. This is a confirmed
state-merge bug, but the October 14 listening test produced no audible improvement to the
reported steering sound. It is not a demonstrated steering-audio fix.

`tools/Patch-AudioContextRead.py` creates a separate Windows test DLL from the
exact pinned September cohort, guarded by SHA-256 and an instruction signature.
It removes only the 19-byte stale-read assignment, preserving the original
prologue, unwind metadata, import table, function size and the rest of the DLL.
It refuses to overwrite the original or an existing output. This keeps the
working graphics/runtime cohort intact during diagnosis; use the source patch
for a future SDK rebuild after regression testing. No patched DLL is currently
part of the release payload.

The SDK starts at upstream ReXGlue `v0.9.0`, commit
`3eb9b511b4140d2769e27be63eae57d41bfa2afa`.

`sdk-snapshot.patch` captures the SDK source cohort used during Outrun
development. It is the difference between upstream v0.9.0 and the local
`sdk-snapshot-2026-10-08` commit. It includes shared work for other XBLA
ports; this is a reproducibility baseline, not a claim that every change is
needed by Outrun. The installed September runtime predates that snapshot, so
new binaries require independent regression testing before replacing any
existing release or install.

`libmspack-real-sources.patch` selects libmspack's real source directory
instead of its `cabextract/mspack` symlinks, allowing Windows checkouts with
`core.symlinks=false` without copying or replacing stub files.

`sdk-linux.patch` (29 November 2026) is the Linux layer on top of the SDK
snapshot (sdk-snapshot.patch plus the working-tree changes the Windows build
uses), applied in the Steam Deck build container only: RenderDoc is loaded only
when it injected itself (RTLD_NOLOAD; SteamOS ships librenderdoc.so and loading
it cost GoldenEye 20 fps), POSIX WaitMultiple sleeps the un-truncated remainder
of each 1 ms slice instead of spinning, the guest vblank thread sleeps with
clock_nanosleep instead of a Windows waitable timer, OutRun's socket re-bind and
relay reconnect use POSIX close/ioctl, outrun_apply_present_filter is exported
with default visibility, SDL is built with Vulkan (Plume makes its surface
through SDL), a read+write file open is O_RDWR (it was O_WRONLY, so the save
read back nothing and every save loaded as "damaged"), and overwriting an open
file truncates it in place, as on Windows; SDL_EVENT_QUIT (SIGTERM from Steam or
systemd) closes the game's windows instead of being ignored. The Deck builds the SDK
with -ffile-prefix-map so no build folder ends up in the libraries.
NtResumeThread that arrives before the thread has suspended itself is kept, as
the Windows build does (the guest count wraps to 255 and the next self-suspend
returns at once); Linux dropped it, so OutRun's loader thread (0x820FFD20),
which suspends itself after each job, sometimes waited for ever while the main
thread spun at 0x820FFC70 for the job's flag: about one start in four stuck on
a black screen. With the fix 20 of 20 starts reached the title and 12 of 12
Start presses reached the menu (5 December 2026). The Deck SDK also has
`xma-start-latency.patch` applied and is configured with
REXGLUE_OUTRUN_SPATIAL_FILTERS=ON (Image Filter). Steps: docs/LINUX.md.

`sdk-deck-freeze.patch` (5 December 2026, branch deck-freeze, on top of sdk-linux.patch and
xma-start-latency.patch, Linux only): ReXGlue upstream's Wayland surface type (3529773) backported, SDL's video
driver chosen by SDL_VIDEO_DRIVER (x11 when unset) and logged, the guest memory's /dev/shm name removed right
after it is created, and `host_display_timing_log` (VK_KHR_present_id/present_wait: when presents reach the
screen). See docs/DECK-FREEZE.md.
