# Outrun SDK source patches

`stereo-downmix.patch` (22 December 2026, GitHub issue #15) fixes quiet sound
on stereo (2.0) outputs. When Windows reports a 2-channel playback device the
SDL driver folds the game's 5.1 frames down to stereo in
`include/rex/audio/conversion.h`. The SDK's version did
(FL + SL + 0.5 C) * 0.4, so fronts came out about 8 dB and the centre about
14 dB below what a 5.1 system plays (and its non-x86 copy swapped the
surrounds). The patch replaces both copies with one scalar function:
L = FL + 0.707 C + 0.707 SL, R = FR + 0.707 C + 0.707 SR, LFE dropped, then a
soft limiter per sample (|x| <= 0.8 unchanged, above that
0.8 + 0.2 tanh((|x| - 0.8) / 0.2), so it never passes 1.0). It also logs
"SDL audio output: <rate> Hz, <n> channel(s)" once, so player logs show which
path ran. 6-channel output is unchanged. `conversion.h` is only included by
`src/audio/sdl/sdl_audio_driver.cpp`. `tools/Build-StereoDownmixRuntime.py`
builds it as an isolated relink of the 0.9.3b runtime
(out/release-runtime-0.9-v2, B665A892...): it proves the unmodified source
rebuilds the linked object (apart from the COFF time stamp) and that the
unchanged link command reproduces the parent DLL (apart from the PE time
stamp), then swaps only sdl_audio_driver.cpp.obj. Output
out/stereo-downmix-runtime-20261222 (unscrubbed 4D168980...; scrubbed and
redacted as Make-Release does: 3E9F7B1A...). Linux and macOS build the SDK
from source with the patches: apply this one too (not yet built there).

`xma-start-latency.patch` (28 November 2026) adds the runtime cvar
`xma_start_latency_us` (default 0 since 21 December 2026, see below; 6000 = the
original hold). On an Xbox 360 a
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

21 December 2026: the default is now 0. The inline decode on a context kick
skips a context that is still holding, so the game's audio thread waits for
the worker sweep, which re-polls with a 1 ms timeout (about 15.6 ms at the
default Windows timer resolution). Cornering starts 4 to 6 loops at once
(groups 3, 4 and 5, about 30 starts a second), and a player capture
(outrun_audio_capture, 44 s, Ryzen 9 3900X, 60 FPS) showed 15 submission
stalls of 31 to 125 ms (0.84 s behind in total) at those starts: every sound,
music included, cut out while the PCM itself had no silent block. With
xma_start_latency_us = 0 the same route gave 0 stalls and no audible cuts.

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

`sdk-thread-start.patch` (7 December 2026, overnight audit, Linux only, applied after the patches above; not in
0.9.1; in the next Linux build, tools/linux/build-next.sh): `ThreadStartRoutine` in src/core/threading_posix.cpp set a suspended thread's
suspend count in a second locked step after ending kUninitialized. `Resume()` waits for the first step and does
nothing while the count is 0, so a resume that came between the two was lost and the thread never ran. On the
Deck this was a rare first-start hang (stuck at boot or on the title after Start; 3 of about 69 first starts,
3 of 10 with six busy loops beside the game), different threads parked each time (the file reader, a GPU
start-up worker, a thread started at Start). The patch sets the count in the same locked step. 0.9.1 with a
runtime built with it: 0 of 12 stuck in the same loaded test. The next Linux build (with the two patches below):
0 of 24 starts stuck in Game Mode through Steam and headless, against 0.9.1's 2 of 10 in the same Game Mode test.
Details: OVERNIGHT-AUDIT-REPORT.md ("Steam Deck"), docs/audit/FOLLOWUPS-20261207.md.

`sdk-timer-queue-linux.patch` (7 December 2026, Linux only, after sdk-thread-start.patch; tested on the Deck in
the next Linux build: the thread 16.6% -> 0.8% of a core in races, the game 123% -> 105%, APU 0.25 W less, frame
times unchanged): the runtime's timer thread waited for new items with disruptorplus's publication wait, which starts each
pass with ~4000 pause instructions and then yields in a loop until the next item is due; on the Deck the thread
used ~14% of a core in every run. Linux now does what timer-queue-wait.patch already does on Windows: sleep to
the next due item (at most 1 ms, to see new items), then look at publication without waiting. Callback,
recurrence and disarm code unchanged.

`sdk-procmap-query.patch` (7 December 2026, Linux only; in the next Linux build, which starts and races normally;
its gain was not measurable in races, where the maps parse was 0.01% of 0.9.1's samples): memory::QueryProtect and
Protect() with an old-access query found an address's mapping by reading and parsing all of /proc/self/maps,
on every write-watch fault (MMIOHandler::ExceptionCallback, under the global lock); that text grows with every
protected range. They now ask the kernel for the one mapping with the PROCMAP_QUERY ioctl (Linux 6.11, SteamOS
3.7 and later; struct defined locally because the build's headers are 6.8), falling back to the old parse on
an older kernel. Steps for both: tools/linux/build-next.sh.

`sdk-old-kernel.patch` (23 December 2026, Linux only, after sdk-procmap-query.patch; not with sdk-macos.patch, which
changes the same file): kernels before 4.17 ignore MAP_FIXED_NOREPLACE, so AllocFixed's mmap over an existing
mapping succeeded somewhere else instead of failing with EEXIST, and the range asked for never got its access. On an
Android phone (Linux 4.14) Exit Game froze: a new thread's stack lay over an old guard page and its fill faulted
for ever. A result at another address is now unmapped and handled as EEXIST. The /proc/self/maps fallback for
kernels without PROCMAP_QUERY also reads the file with read() and parses it by hand, as every write-watch fault
goes through it there.

`sdk-commit-without-maps.patch` (24 December 2026, Linux only, after sdk-procmap-query.patch, with or without
sdk-old-kernel.patch; not tried with sdk-macos.patch): a commit on memory already reserved went through
IsRangeFullyMapped, which reads all of /proc/self/maps on every kernel, PROCMAP_QUERY or not. The game commits memory
several times when it starts a sound effect (MmAllocatePhysicalMemoryEx): on an Android phone each hit against a
barrier held the game thread for 0.1 to 0.25 s. mprotect alone now does the usual commit; it fails with ENOMEM when
part of the range is not mapped, and the old path follows. Measured on the phone only; a PC reads that file faster.

`sdk-arm64-barriers.patch` (23 December 2026, ARM64 only, for the SDK that generates the code): the code generator
wrote nothing for sync, lwsync and eieio, which is enough on x86 only. They become sequentially consistent,
acquire-release and release fences. On x86 the first would cost a real fence for nothing, so leave it out there.
Steps for both: docs/LINUX-ARM64.md.
