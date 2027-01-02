// OutRun Online Arcade native renderer ("OutRun Plume"): the game's own Direct3D
// calls drawn with Plume (Direct3D 12) and XenosRecomp-translated shaders instead
// of the emulated Xenos GPU. Written after GoldenEye XBLA's and Perfect Dark's
// native renderers (the same approach and much of the same code, copied into
// this project; nothing is read from those projects). Addresses and device
// offsets are OutRun's (XDK 2.0.7978): native/README.md, d3d_functions_outrun.toml.
//// Like Perfect Dark, OutRun keeps the SDK's Xenos graphics system: its
// vblank is the game's clock (fixed_guest_vblank, the network clock sync) and
// its presenter shows the frames. Once the native D3D12 device is up, Swap
// puts the guest D3D in its own "GPU hung" mode (device+10941 bit 2, the same
// bit in the June 2009 XDK: D3D_CBlocker_Check returns at once and the ring is
// no longer kicked), so the Xenos command processor goes idle and every GPU
// wait in the game returns at once; the native Plume backend draws from the
// D3D calls instead and hands each frame to the presenter. If the native
// device cannot start, hung mode is never set and Xenos carries on as usual.
// Every hook runs the original guest function (__imp__sub_*) too.
//
// Shaders come from a local cache of XenosRecomp output (<exe>\native_shaders\
// <hash>.vs|ps.final.dxil, hash = FNV-1a of the shader container), translated
// on this PC from the player's own files; nothing is shipped.
//
// Device offsets and function addresses are OutRun's: up to ~10944 the device
// matches Perfect Dark's June 2009 layout, above ~11000 it sits 168 bytes lower
// (native/offset_map_pd_to_outrun.txt, native/d3d_functions_outrun.toml).

#if defined(_WIN32)
// Direct3D 12 and Vulkan on Windows; Vulkan only elsewhere (Plume's Vulkan
// backend with SDL windows: PLUME_SDL_VULKAN_ENABLED).
#define OUTRUN_D3D12 1
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#pragma comment(lib, "gdi32.lib")  // (keyglyphs: key caps drawn with GDI)
#else
#define OUTRUN_D3D12 0
#include "win32_compat.h"
#endif
#include "guarded_read.h"
#include "guest_memory.h"
#include "menu_pointer.h"
#include "menu_footer.h"
#include "pad_icons.h"
#include "ultrawide.h"
#include "vehicle_detail.h"
#include "vertex_locations.h"

#include <algorithm>
#if defined(__linux__) && defined(__aarch64__)
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#include <bit>
#include <condition_variable>
#include <deque>
#include <array>
#include <functional>
#include <mutex>
#include <thread>
#include <cmath>
#include <atomic>
#include <cstdio>
#include <chrono>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "generated/default/outrun_init.h"  // PPCContext, generated function declarations
#include "native_shaders.h"
#include "extra_music.h"
#include "texture_packs.h"  // Help & Options > Textures: dumps, packs, AI textures
#include "graphics_api.h"
#include "gpu_hang_watch.h"
#include <rex/chrono/clock.h>
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging/api.h>
#include <rex/runtime.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/system/kernel_state.h>
#if OUTRUN_D3D12
#include <rex/ui/d3d12/d3d12_presenter.h>
#include <rex/ui/d3d12/d3d12_provider.h>
#endif
#include <rex/ui/image_decode.h>
#include <rex/ui/window.h>
#include <rex/filesystem.h>
#include <rex/system/xmemory.h>

#include "plume_render_interface.h"
#if OUTRUN_D3D12
#include "plume_d3d12.h"
#endif
#include "plume_vulkan.h"
#include "native_vk_output.h"

#if OUTRUN_D3D12
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#endif
#include <filesystem>
#include <fstream>
#include <iterator>

#define XXH_INLINE_ALL
#include <xxhash.h>

#if !defined(_WIN32)  // (keyglyphs: key caps drawn with stb_truetype here, GDI on Windows)
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <imstb_truetype.h>
#endif

#if __has_include("renderdoc_app.h")  // test frame captures (renderdoc_tick)
#include "renderdoc_app.h"
#define OUTRUN_HAS_RENDERDOC 1
#else
#define OUTRUN_HAS_RENDERDOC 0
#endif
#include "smaa_embed.h"
#include "../third_party/smaa/AreaTex.h"
#include "../third_party/smaa/SearchTex.h"

// On by default since 0.9.0a (Settings > Graphics > Renderer: Plume / Classic).
REXCVAR_DEFINE_BOOL(gpu_native, true, "GPU",
                    "Renderer: Plume, drawing the game's D3D calls with Direct3D 12 natively (true), or "
                    "Classic, the emulated Xenos GPU (false). Read once at start; Plume uses gpu = d3d12");
REXCVAR_DECLARE(bool, gpu_native_translate);  // pd_native_shaders.cpp
REXCVAR_DECLARE(double, gpu_native_test_remove_device);  // gpu_hang_watch.cpp
REXCVAR_DEFINE_STRING(gpu_native_skip_ps, "", "GPU",
                      "Native renderer test: skip draws whose pixel shader has this cache hash (16 hex digits)");
REXCVAR_DEFINE_STRING(gpu_native_hide_vs, "", "GPU",
                      "Native renderer test: hide draws whose vertex shader has this cache hash (16 hex digits)");
REXCVAR_DEFINE_STRING(gpu_native_hide, "", "GPU",
                      "Native renderer test: hide draws ""a-b"" of each frame, or triangles ""d:a-b"" of draw d");
REXCVAR_DEFINE_BOOL(gpu_native_debug_layer, false, "GPU",
                    "Native renderer test: enable the D3D12 debug layer and log its messages");
// Windows before build 19041 has no ID3D12Device8, Plume's Direct3D 12 device (graphics_api.h).
REXCVAR_DEFINE_INT32(gpu_native_test_no_d3d12, 0, "GPU",
                     "Native renderer test: pretend Plume's Direct3D 12 cannot start (1 = act like Windows build 17763 "
                     "when the Graphics API is picked at start, 2 = fail only when the renderer makes its device)");
// Intel GPUs run Direct3D 12 under Graphics API auto (graphics_api.h, issue #12).
REXCVAR_DEFINE_INT32(gpu_native_test_intel, 0, "GPU",
                     "Native renderer test: 1 = treat the game's GPU as Intel when the Graphics API is picked at start");
REXCVAR_DEFINE_INT32(gpu_native_trace_frame, 0, "GPU",
                     "Native renderer test: log every draw, clear, resolve and target change of this frame (0 = off)");
// Settings > Sun Highlights (pc-settings.toml; docs/CAR-LIGHT.md): native_shaders.cpp sun_highlight.
REXCVAR_DEFINE_INT32(outrun_sun_highlights, 0, "OutRun/Graphics",
                     "Sun highlights on cars, wheels, chrome and drivers (native renderer): 0 Off (as the Xbox 360, where "
                     "they never show), 1 On")
    .range(0, 1);
REXCVAR_DEFINE_DOUBLE(gpu_native_sun_strength, 1.0, "GPU", "Sun Highlights test: strength of the highlight");
REXCVAR_DEFINE_BOOL(gpu_native_f9_trace, false, "GPU",
                    "Tester tool: F9 traces the next two frames into the log (off in releases)");
REXCVAR_DEFINE_BOOL(gpu_native_draw_stacks, false, "GPU",
                    "Native renderer test: with gpu_native_trace_frame, log the guest call stack of each indexed draw");
REXCVAR_DEFINE_BOOL(gpu_native_exact_depth, true, "GPU",
                    "Native renderer: rebuild each world draw's depth from its distance (exact_depth), so flat shadows 1 cm above "
                    "the road don't vanish for a picture through rounding in the game's matrices");
REXCVAR_DEFINE_INT32(gpu_native_trace_count, 1, "GPU",
                     "Native renderer test: how many frames gpu_native_trace_frame traces, from that frame on");
REXCVAR_DEFINE_BOOL(gpu_native_dump_textures, false, "GPU",
                    "Native renderer test: save every decoded texture as a BMP in native_textures (game content: keep local)");
// Help & Options > Textures (texture_packs.h). Off by default: the game's own textures, as on the Xbox 360.
REXCVAR_DEFINE_INT32(outrun_ai_textures, 0, "OutRun/Textures",
                     "Upscale the game's textures (experimental): 0 off, 2 AI 2x, 4 AI 4x. Made on this PC from the "
                     "game's own files the first time each is drawn and kept in textures/ai");
REXCVAR_DEFINE_BOOL(outrun_dump_textures, false, "OutRun/Textures",
                    "Dump textures: save each texture once into textures/dumps, named by its key");
REXCVAR_DEFINE_INT32(outrun_texture_dump_format, 0, "OutRun/Textures",
                     "Dump format: 0 PNG (opens in any paint program), 1 DDS (keeps the compression)");
REXCVAR_DEFINE_BOOL(outrun_custom_textures, false, "OutRun/Textures",
                    "Texture packs: draw images in textures/replacement whose names hold a texture's key in its place");
REXCVAR_DEFINE_STRING(outrun_texture_pack, "", "OutRun/Textures",
                      "Texture pack: one folder in textures/replacement, or empty for all of it");
REXCVAR_DEFINE_BOOL(outrun_test_ai_textures_all, false, "OutRun/Diagnostics",
                    "AI textures test: upscale every texture of 32 x 32 to 1024 x 1024, not only the game's own list");
REXCVAR_DEFINE_INT32(outrun_test_texture_log, 0, "OutRun/Diagnostics",
                     "Texture packs test: log each texture keyed (1), and each replacement drawn (2)");
REXCVAR_DEFINE_BOOL(gpu_native_trace_new_resolves, false, "GPU",
                    "Native renderer test: trace the rest of the frame in which a new resolve destination appears");
REXCVAR_DEFINE_BOOL(gpu_native_prefer_decl, false, "GPU",
                    "Native renderer: lay out vertices from the bound declaration even when the shader's live "
                    "(D3D-patched) fetches can be read");
REXCVAR_DEFINE_BOOL(gpu_native_hide_left_edge, true, "GPU",
                    "Native renderer: show the frame's third pixel column in its first two. The menus' backdrops "
                    "draw a red line down x = 0 (one pixel; two on car and transmission select; Xenos draws it "
                    "too, a TV's overscan hid it)");
REXCVAR_DEFINE_BOOL(gpu_native_half_pixel, true, "GPU",
                    "Native renderer: shift draws whose pixel centre is 0 (D3D9 style, PA_SU_VTX_CNTL) half a "
                    "pixel, as the classic renderer does (false: never)");
REXCVAR_DEFINE_BOOL(gpu_native_rdc_capture, false, "GPU",
                    "Test: capture the next frame with RenderDoc when it is attached");
REXCVAR_DEFINE_BOOL(gpu_native_all_mips, false, "GPU",
                    "Native renderer test: build a full mip chain for every texture");
// 4 by default: the game draws its scene 4x multisampled, and the Xenos path
// keeps that (native at 1x showed stair-stepped edges Xenos doesn't have).
// Smooth foliage (more-aa): with MSAA on, the game's alpha-tested cutouts
// (palm leaves, bushes, fences, crowds) use alpha-to-coverage with the alpha
// sharpened around the game's threshold instead of a hard clip, so their
// edges get the scene's samples too. Off = as the game draws them.
REXCVAR_DEFINE_BOOL(gpu_native_smooth_foliage, false, "GPU",
                    "Native renderer: smooth the edges of cut-out textures (leaves, fences, crowds) with the "
                    "Anti-Aliasing samples (needs MSAA 2x or more); applied at once");
REXCVAR_DEFINE_INT32(gpu_native_foliage_test, 0, "GPU",
                     "Native renderer test: Smooth foliage parts (1 shader only, 2 pipeline only, 3 cut-off >= 0.25 only)");
REXCVAR_DEFINE_BOOL(gpu_native_area_downscale, true, "GPU",
                    "Native renderer (Direct3D 12): when Render Scale makes the picture 2 or more times the window's "
                    "size, average each block of rendered pixels (2x2, 3x3 ...) into one before the picture is scaled "
                    "to the window, instead of one bilinear sample per window pixel");
REXCVAR_DEFINE_BOOL(gpu_native_foliage_log, false, "GPU", "Smooth foliage test: log each shader pair it changes, once");
REXCVAR_DEFINE_INT32(gpu_native_foliage_fw_max, 0, "GPU",
                     "Smooth foliage: the largest alpha change per pixel (x1000) still turned into coverage; above it "
                     "the hard cut stays (0 = no limit)");
REXCVAR_DEFINE_INT32(gpu_native_foliage_aniso, 4, "GPU",
                     "Smooth foliage: at least this Texture Filtering for the cut-outs it changes (0 the setting, "
                     "1 2x, 2 4x, 3 8x, 4 16x): thin rails of distant fences stay whole instead of breaking into "
                     "dashes (Floral Village)");
REXCVAR_DEFINE_INT32(gpu_native_foliage_blend, 0, "GPU",
                     "Smooth foliage test: blended cut-outs too (0 no, 1 coverage and blending, 2 a soft cut-off "
                     "in the alpha for draws that don't write alpha)");
REXCVAR_DEFINE_INT32(gpu_native_post_aa, 0, "GPU",
                     "Native renderer: smooth the whole 3D picture before the HUD is drawn (0 off, 1 FXAA-style, 2 SMAA); "
                     "applied at once");
REXCVAR_DEFINE_INT32(gpu_native_msaa, 4, "GPU",
                     "Native renderer: scene MSAA samples, 4 (as the game asks, and as the Xenos renderer draws), "
                     "8 (smoother edges), 2 or 1 (off, the lightest); applied at once");
// Settings > Vivid Colors / Contrast / Black Level: the output pass applies
// them each frame (GoldenEye's SDK had these cvars; OutRun's runtime has not).
REXCVAR_DEFINE_DOUBLE(color_saturation, 1.0, "GPU", "Native renderer output: colour saturation (1 = as the game)");
REXCVAR_DEFINE_DOUBLE(color_contrast, 1.0, "GPU", "Native renderer output: contrast (1 = as the game)");
REXCVAR_DEFINE_DOUBLE(color_black_level, 0.0, "GPU", "Native renderer output: black level (0 = as the game)");
REXCVAR_DEFINE_INT32(gpu_native_texture_filtering, 2, "GPU",
                     "Native renderer (Graphics > Texture Filtering): anisotropic filtering of linear, mipmapped "
                     "textures: 0 off, 1 2x, 2 4x, 3 8x, 4 16x; applied at once");
REXCVAR_DEFINE_BOOL(gpu_native_log_creation, false, "GPU",
                    "Native renderer test: log every pipeline and texture created");
REXCVAR_DEFINE_BOOL(gpu_native_bc_textures, true, "GPU",
                    "Native renderer: keep DXT textures compressed (BC1-3) with the game's own mips");
REXCVAR_DEFINE_BOOL(gpu_native_depth_copy, true, "GPU",
                    "Native renderer: copy the scene depth for depth resolves (off: the last clear value)");
// Issue #12 (Intel integrated graphics, Direct3D 12 DEVICE_HUNG in races): two workarounds, on for Intel
// integrated graphics (vendor Intel, and integrated or under 1 GB of its own video memory).
// - The depth copy: GoldenEye's copy of this renderer hung an Intel HD 620 on the draw reading the compute
//   depth copy back (GoldenEye commit 3b5a940 turned the copy off there). In the Iris Xe hang report the
//   stopped draw (ps B11E05EDE1B07252) is of the kind that reads the depth resolve here (its copy is made
//   just before that shader's first draw of each frame).
// - The vertex/index cache fills: in the same report the GPU stopped at the only buffer copies of the last
//   four frames (barrier, copy, barrier between draws, inside the 4x MSAA scene). On Intel they go to the
//   small list submitted before the frame list (with the constants copy), so the frame list has none.
REXCVAR_DEFINE_BOOL(gpu_native_depth_copy_intel, false, "GPU",
                    "Native renderer: copy the scene depth for depth resolves on Intel integrated graphics too "
                    "(off: the last clear value there; issue #12)");
REXCVAR_DEFINE_INT32(gpu_native_cache_fill_first, -1, "GPU",
                     "Native renderer: fill the vertex/index cache in a list before the frame instead of between "
                     "its draws (issue #12): -1 = on Intel integrated graphics, 0 = off, 1 = on");
REXCVAR_DEFINE_BOOL(gpu_native_skip_resolves, false, "GPU",
                    "Native renderer test: ignore resolves (wrong picture; for timing only)");
REXCVAR_DEFINE_BOOL(gpu_native_vk_fit_window, true, "GPU",
                    "Native renderer, Vulkan: a picture larger than it shows in the window (Render Scale above 1x) "
                    "is scaled to the window on the GPU before its copy through system memory, the presenter's "
                    "bilinear scaling done first (off: the whole picture, as 0.9.3b)");
REXCVAR_DEFINE_STRING(gpu_native_vk_fit_test_size, "", "GPU",
                      "Native renderer test (Vulkan): WxH used as the window's size by gpu_native_vk_fit_window");
REXCVAR_DEFINE_INT32(gpu_native_profile_frame, 0, "GPU",
                     "Native renderer test: GPU-time every draw, clear and resolve of this frame and log the costliest");
REXCVAR_DEFINE_DOUBLE(gpu_native_long_frame_ms, 25.0, "GPU",
                      "Native renderer test: with gpu_native_frame_stats, log frames longer than this");
REXCVAR_DEFINE_BOOL(gpu_native_warm_shaders, true, "GPU",
                    "Native renderer: translate a level's shaders while it loads, not at their first draw");
REXCVAR_DEFINE_INT32(gpu_native_warm_threads, 0, "GPU",
                     "Native renderer: threads making the listed pipelines at start (0: by the CPU's size, 1-3)");
REXCVAR_DEFINE_BOOL(gpu_native_stage_textures, true, "GPU",
                    "Native renderer: start the texture cache afresh on each new stage (level or front end)");
REXCVAR_DEFINE_BOOL(gpu_native_async_textures, false, "GPU",
                    "Native renderer: prepare new textures past ~1 ms a frame on a worker thread (in level)");
// Checkpoint stutter (issue #5, December 2026): the next stage's scenery comes into view just before each
// checkpoint and asks for a burst of new textures (10-30 in a few frames). Made in the frame, a slow PC
// stops for them. While driving (player_log::Driving: the race clock running, not paused) those past ~1 ms
// a frame are prepared on the worker and put in at most ~2 ms a frame (at least one), so they spread over
// frames: on a fast PC they appear a frame or two later, on a slow one a few frames later, with no hitch.
// The front end and the stage loads before the start line keep loading in the frame (no missing pictures).
// The start countdown spreads them too after its first picture (spread_race_textures).
REXCVAR_DEFINE_BOOL(gpu_native_race_textures_spread, true, "GPU",
                    "Native renderer: while driving, spread bursts of new textures over frames (prepared on a "
                    "worker thread, put in ~2 ms a frame) so slow PCs do not stutter before checkpoints");
// Off by default here: Perfect Dark keeps the Xenos vblank, which already
// reports every vblank to the presenter (GoldenEye had none to anchor to).
// Vulkan hands frames to the presenter through system memory. Waiting for the
// frame just submitted kept the game thread idle while the GPU drew it (the
// Steam Deck: ~7 ms of a 16.7 ms frame); with this on, Swap hands over the
// previous frame instead, whose GPU work has had a whole frame to finish (one
// frame more latency). Default on in the Linux build, off on Windows.
#if defined(_WIN32)
REXCVAR_DEFINE_BOOL(gpu_native_vk_deferred_present, false, "GPU",
#else
REXCVAR_DEFINE_BOOL(gpu_native_vk_deferred_present, true, "GPU",
#endif
                    "Native renderer (Vulkan): present the previous frame at Swap, so the game thread does not wait "
                    "for the GPU to finish the frame it just submitted (one frame more latency)");
// Vulkan, December 2026 (Steam Deck races at ~48 fps with FPS above 60, Windows menu judder): Swap waited
// for the frame's GPU work and copied its picture out of system memory on the game thread. With this on,
// every picture (60 and above) goes to the present thread with a fence of its own: that thread waits for
// the GPU, copies and presents, and the game thread goes straight on (it never waits for the present
// thread either: a picture still queued when a newer one needs its buffer is dropped). Replaces the
// deferred present above. Read once, at start.
REXCVAR_DEFINE_BOOL(gpu_native_vk_present_thread, true, "GPU",
                    "Native renderer (Vulkan): a thread of its own waits for each picture's GPU work, copies and "
                    "presents it, so the game thread never waits for the GPU or the presenter at Swap");
REXCVAR_DEFINE_BOOL(gpu_native_pace, false, "GPU",
                    "Native renderer: present each frame at a fixed moment after the frame's usual arrival");
REXCVAR_DEFINE_INT32(gpu_native_pace_margin_us, 2000, "GPU",
                     "Native renderer: how long after a frame's usual arrival it is presented (paced presents)");
REXCVAR_DEFINE_INT32(gpu_native_gpu_time_frames, 3600, "GPU",
                     "Native renderer test: log the average GPU time per frame every this many frames");
REXCVAR_DEFINE_INT32(gpu_native_frame_stats, 0, "GPU",
                     "Log guest frame times (Swap to Swap) every this many frames, native or Xenos (0 = off)");
REXCVAR_DEFINE_INT32(gpu_native_debug_clear, 0, "GPU",
                     "Native renderer test: clear to this 0xRRGGBB instead of the game's colour (0 = off)");
REXCVAR_DEFINE_INT32(gpu_native_test_timer, 0, "GPU",
                     "Native renderer test: from this frame (in a race), find the countdown in the game's data "
                     "and keep it from running out, so a background run reaches every stage (0 = off)");
// Slow-PC tests (checkpoint stutter, December 2026): the same work made longer by spinning, so runs here act
// like a 4-core Celeron (issue #5's reporter: ~28 fps, a stutter or two before each checkpoint).
REXCVAR_DEFINE_INT32(gpu_native_test_draw_spin_us, 0, "GPU",
                     "Native renderer test: busy-wait this many microseconds in each draw (a slow CPU); 0 = off");
REXCVAR_DEFINE_DOUBLE(gpu_native_test_texture_slow, 1.0, "GPU",
                      "Native renderer test: make preparing each new texture this many times as long (a slow CPU); "
                      "1 = off");
REXCVAR_DEFINE_DOUBLE(gpu_native_test_texture_commit_ms, 0.0, "GPU",
                      "Native renderer test: busy-wait this many ms when each new texture is created on the GPU (a "
                      "slow graphics driver); 0 = off");
REXCVAR_DEFINE_STRING(gpu_native_frame_csv, "", "GPU",
                      "Native renderer test: write every frame's times (interval, swap, stage streaming, new textures, "
                      "pipelines, texture re-check) to this file beside the exe, e.g. logs\\frames.csv; empty = off");
REXCVAR_DEFINE_DOUBLE(gpu_native_test_speed, 1.0, "GPU",
                      "Native renderer test: run the game clock this much faster (2 to 4) so background runs reach "
                      "later stages sooner; 1 = normal");
REXCVAR_DEFINE_INT32(gpu_native_dump_resolves, 0, "GPU",
                     "Native renderer test (Vulkan): at the end of this frame, save every colour resolve's image "
                     "as raw BGRA in native_dumps beside the exe (game content: keep local, delete after)");
REXCVAR_DEFINE_INT32(gpu_native_query_test, 0, "GPU",
                     "Native renderer test: 1 = every occlusion query reads fully visible, 2 = draws inside a "
                     "query write colour (to see them)");
// Settings > HUD (pc-settings.toml): the in-race HUD's textures as the game has
// them, smoothly enlarged and sharpened, redrawn (resources\hud, over the
// enlarged picture parts) or with the race HUD cleared. Applied at once.
REXCVAR_DEFINE_INT32(outrun_hud, 0, "OutRun/Graphics",
                     "In-race HUD: 0 Original, 1 Sharp (enlarged and sharpened), 2 HD (redrawn), 3 Off").range(0, 3);
// Settings > Reflections (pause menu, pc-settings.toml; docs/REFLECTIONS.md): the player car's
// reflection is a cube map the game draws every frame (sub_820F1688: six 256x256 faces, one
// level). Original keeps that (at the Render Scale, as every target); High and Ultra draw the
// faces at two and four times the Original's size (2048 at most) and give the cube mipmaps,
// sampled trilinearly. The game's own drawing, shaders and strengths are unchanged. Applied at once.
REXCVAR_DEFINE_INT32(outrun_reflections, 0, "OutRun/Graphics",
                     "Car reflections (native renderer): 0 Original (as the Xbox 360: 256x256 faces, no mipmaps; "
                     "Render Scale applies), 1 High (faces twice the Original's size, mipmapped), 2 Ultra (four "
                     "times, up to 2048, mipmapped)")
    .range(0, 2);
// Settings > Bloom (main menu, pc-settings.toml; docs/BLOOM.md): the race blurs its picture down to 640x360 and
// adds it back with a screen blend (sub_820F1AF8: sub_820F1CD0, sub_820F1F70, then sub_820F23E8 draws the add).
// Off leaves out that last draw only; the sun glare (sub_820E9E30) and lens flare are separate. Either renderer,
// applied at once.
REXCVAR_DEFINE_BOOL(outrun_bloom, true, "OutRun/Graphics",
                    "Bloom: the soft glow the race adds to bright parts of its picture (true as the Xbox 360; false "
                    "leaves it out; the sun glare stays)");
thread_local bool g_bloom_skip_draw = false;  // (inside sub_820F23E8 with Bloom Off: its quad is not drawn)
REXCVAR_DEFINE_INT32(gpu_native_reflection_size, 0, "GPU",
                     "Reflection test: the cube map's face size in pixels (64-4096, a multiple of 64); 0 = from "
                     "outrun_reflections")
    .range(0, 4096);
REXCVAR_DEFINE_INT32(gpu_native_reflection_mips, -1, "GPU",
                     "Reflection test: mipmaps for the cube map: -1 = with High and Ultra, 0 = never, 1 = always")
    .range(-1, 1);
REXCVAR_DEFINE_INT32(outrun_reflection_update, 6, "OutRun/Graphics",
                     "Experimental: car reflection faces redrawn each game frame: 6 = all (the Xbox 360's), 3 = half "
                     "(the whole cube every 2 frames), 2 = a third, 1 = a sixth. Native renderer at Frame Rate 60 "
                     "only (above 60 every picture redraws all six)")
    .range(1, 6);
REXCVAR_DEFINE_INT32(outrun_reflection_every, 1, "OutRun/Graphics",
                     "Redraw car reflection faces (outrun_reflection_update of them) only every this many game frames "
                     "(1 = every frame). For slow CPUs. Native renderer at Frame Rate 60 only")
    .range(1, 8);
REXCVAR_DEFINE_INT32(outrun_render_percent, 0, "OutRun/Graphics",
                     "Render Scale below 1x, at the next launch: the 3D picture's size in percent of the game's own "
                     "(25-100; 0 = resolution_scale). The menu offers 25, 50 and 75. Known problem: at 37.5 and 40 the "
                     "tyre smoke came out as rectangular blocks (Adreno 612; cause not found)")
    .range(0, 100);
REXCVAR_DEFINE_INT32(gpu_native_trust_static, 0, "GPU",
                     "For slow CPUs: vertex and index data that stayed the same for 30 checks running is hashed against "
                     "the game's memory only every this many frames (0 or 1 = at every draw). Data that changes after "
                     "that long can be shown up to this many frames late")
    .range(0, 64);
REXCVAR_DEFINE_BOOL(outrun_big_little, false, "OutRun/Graphics",
                    "Linux on ARM with fast and slow cores: keep the drawing thread on the fast ones, with a higher "
                    "priority where the system allows it, and HD HUD texture work on the slow ones");
REXCVAR_DEFINE_INT32(gpu_native_reflection_stats, 0, "GPU",
                     "Reflection test: every this many frames with a reflection pass, log its GPU time (0 = off)");
// Frame Rate (FPS-NOTES.md; the scheduling ported from the GoldenEye port's Frame Rate, which grew
// out of this port's Frame Smoothing): the game itself always runs its 60 steps a second; above 60
// the renderer draws extra pictures between its frames with every moving thing (camera, cars,
// traffic, scenery) placed in between (interpolated). 60 by default (the Xbox 360 shows 60).
REXCVAR_DEFINE_INT32(outrun_frame_rate, 60, "OutRun/Graphics",
                     "Frame Rate: pictures a second the native renderer (Plume) shows. 60 = the game's own frames "
                     "(default); 61-1000 = that many, the extra ones drawn in between the game's 60 frames "
                     "(interpolated, shown up to about a game frame later); 0 = Unlimited (as many as the PC can "
                     "draw); 1 = the screen's refresh rate (on its refreshes). The game's speed, handling and timing "
                     "never change. Replaces outrun_frame_smoothing (pc-settings.toml files with it are converted)")
    .range(0, 1000);
REXCVAR_DEFINE_DOUBLE(gpu_native_interp_lead_ms, 0.0, "GPU",
                      "Frame Rate test: if above 0, the time from a game frame's moment to its first in-between "
                      "picture is fixed at this (0 = learned from how long the GPU takes)");
REXCVAR_DEFINE_DOUBLE(gpu_native_interp_lead_pct, 95.0, "GPU",
                      "Frame Rate: the lead covers this share (percent) of pictures' measured ready times (Direct3D "
                      "12: GPU timestamps; Vulkan: when each was copied out of system memory); the rest are shown a "
                      "little late. 0 = learned from counts of late pictures only");
REXCVAR_DEFINE_INT32(gpu_native_interp_dump, 0, "GPU",
                     "Frame Rate test: save the next this many pictures shown (in-between and real) to "
                     "<exe>\\screenshots\\interp-<frame>-<n>.bmp with their alpha in the log (then cleared; Direct3D 12)");
REXCVAR_DEFINE_INT32(gpu_native_interp_dump_from, 0, "GPU",
                     "Frame Rate test: gpu_native_interp_dump starts at this frame");
REXCVAR_DEFINE_INT32(gpu_native_interp_dump_every, 1, "GPU",
                     "Frame Rate test: gpu_native_interp_dump saves one frame's pictures in this many");
REXCVAR_DEFINE_DOUBLE(gpu_native_interp_vblank_phase, 0.5, "GPU",
                      "Frame Rate at the screen's rate: where between two refreshes each picture is presented (0-1 "
                      "of a refresh after one; 0.5 = mid-way)")
    .range(0.0, 1.0);
// Game frames on a screen whose refresh rate isn't a whole multiple of 60 (75, 100, 144, 165 Hz...):
// the 60 frames a second are timed by the host clock, the screen by its own, so each frame is shown on
// the first refresh after it is ready - 4 frames over 5 refreshes at 75 Hz, one held twice. Presented as
// soon as ready, one frame in every few lands within a millisecond or two of a refresh, and a little
// timing noise decides which refresh shows it; the two clocks drift, so for a few seconds at a time
// the held frame jumps about (stutter), then it is regular again (smooth). On: each game frame is
// presented a set time before a refresh (the screen's refreshes followed, as Display Refresh Rate
// does), the refresh picked from the frame's moment with hysteresis, so which frame is held stays put.
REXCVAR_DEFINE_BOOL(outrun_present_on_refreshes, true, "OutRun/Graphics",
                    "Frame Rate 60 (game frames only) on a screen that isn't 60 Hz or a whole multiple (75, 100, "
                    "144 Hz...): present each game frame a set time before one of the screen's refreshes, so the "
                    "frames held for an extra refresh stay evenly spaced (Windows, V-Sync on; Vulkan with its present thread)");
REXCVAR_DEFINE_DOUBLE(gpu_native_refresh_margin_ms, 0.0, "GPU",
                      "outrun_present_on_refreshes: how long before a refresh each game frame is presented (0 = "
                      "automatic: 30% of a refresh, 1.5-4 ms)");
REXCVAR_DEFINE_INT32(gpu_native_refresh_log, 0, "GPU",
                     "Test: log where presents land between the screen's refreshes (followed with "
                     "IDXGIOutput::WaitForVBlank) every this many seconds, with a line a second of presents within "
                     "a millisecond of a refresh and uneven holds (0 = off)");
REXCVAR_DEFINE_INT32(gpu_native_interp_max_pictures, 8, "GPU",
                     "Frame Rate: most pictures drawn for one game frame (2-8; 8 = 480 a second; Vulkan 2)")
    .range(2, 8);
REXCVAR_DEFINE_BOOL(gpu_native_interp_legacy_pacing, false, "GPU",
                    "Frame Rate: 0.9.3b's pacing everywhere (after a load-length frame no in-between pictures for 2 s; "
                    "game frames only for 30 s to 4 min when they don't fit the game thread's budget; Unlimited steps "
                    "every 2 s). Always so in the Linux build, on the Steam Deck and under Proton");
REXCVAR_DEFINE_BOOL(gpu_native_interp_thread, true, "GPU",
                    "Frame Rate (Direct3D 12): pair and replay the in-between pictures on a thread of their own while "
                    "the game thread runs the next frame (off: on the game thread, as in 0.9.3b; never with 0.9.3b's "
                    "pacing, gpu_native_interp_legacy_pacing)");
REXCVAR_DEFINE_BOOL(gpu_native_interp_follow_vblank, true, "GPU",
                    "Frame Rate at the screen's rate (Display Refresh Rate, or a rate within 3% of it): time the "
                    "pictures on the screen's own refreshes (Windows: IDXGIOutput::WaitForVBlank); off = a fixed grid "
                    "at the screen's nominal rate");
REXCVAR_DEFINE_DOUBLE(gpu_native_interp_alpha, 0.0, "GPU",
                      "Frame Rate test: if above 0, every in-between picture is this far towards the newer frame "
                      "(1 = the newer's constants: a replay that should match it); 0 = evenly spaced");
REXCVAR_DEFINE_BOOL(gpu_native_interp_extrapolate, false, "GPU",
                    "Frame Rate experiment (not for play): show the newest game frame as soon as it is ready and "
                    "the pictures after it carried forward from the last two frames, instead of between them: "
                    "about a game frame less delay, but motion overshoots when it changes (braking, turning)");
REXCVAR_DEFINE_INT32(gpu_native_interp_debug, 0, "GPU",
                     "Frame Rate test: 1 = show only the in-between pictures (screenshots see them), 2 = log every "
                     "pairing decision of the next frame, 3 = a line per frame (pairs, cuts)");
REXCVAR_DEFINE_INT32(gpu_native_interp_debug_frame, 0, "GPU",
                     "Frame Rate test: log every pairing decision of this frame (as gpu_native_interp_debug 2)");
REXCVAR_DEFINE_INT32(gpu_native_interp_debug_near, 0, "GPU",
                     "Frame Rate test (tyres): 1 = log near draws (the car) blended between two places far apart on "
                     "screen, and how far jumped near draws sit from the blend; 2 = also limit gpu_native_interp_dump "
                     "to the frames with such a blend");
REXCVAR_DEFINE_STRING(gpu_native_interp_debug_regs, "", "GPU",
                      "Frame Rate test: with gpu_native_interp_debug_frame, log the moving registers of the draws "
                      "whose pixel shader is one of these (hex hashes), in both frames");
REXCVAR_DEFINE_DOUBLE(gpu_native_interp_cam_ratio, 5.0, "GPU",
                      "Frame Rate: a frame whose camera rows (c84-c95) changed this many times more than usual "
                      "is a camera cut (a view switch); 0 = off");
REXCVAR_DEFINE_DOUBLE(gpu_native_interp_cam_floor, 0.03, "GPU",
                      "Frame Rate: the usual camera change the cut rule compares with is at least this (on a straight "
                      "it is near 0, so the first frame of a steer looked 30 times usual; 0.9.2: none, with 5x only a "
                      "change over 0.1 counted, and steering reaches 0.09)");
REXCVAR_DEFINE_BOOL(gpu_native_interp_far_relative, true, "GPU",
                    "Frame Rate: a place (xyz) or depth (w) that stepped over 300 units in a frame is a jump only "
                    "when the step is also over half its distance (0.9.2: any step over 300, so a course section "
                    "1000 units off made the frame a cut)");
REXCVAR_DEFINE_INT32(gpu_native_interp_late_log, 0, "GPU",
                     "Frame Rate test: log this many pictures whose GPU work was not done at their time (each: real "
                     "or blended, when it was due, queued and done, from its frame's moment; Direct3D 12)");
REXCVAR_DEFINE_BOOL(gpu_native_interp_keep_cadence, true, "GPU",
                    "Frame Rate: a picture time a frame has no in-between picture for (a cut, held, loading, the "
                    "menus, over the budget) shows the next picture made after it, the game's frame if none, so "
                    "the screen gets a picture at every time the rate asks for (off: the time is left empty, as "
                    "in 0.9.2; a VRR screen then refreshes late)");
REXCVAR_DEFINE_INT32(gpu_native_interp_vk_blended, 1, "GPU",
                     "Frame Rate (Vulkan): most in-between pictures drawn for one game frame (each comes back through "
                     "system memory; in 0.9.2 a frame with two at Display on a 100 Hz screen often left the GPU busy "
                     "into the next frame, which then had none: about 100 late refreshes in 10 s)")
    .range(1, 3);
REXCVAR_DEFINE_DOUBLE(gpu_native_interp_show_gap, 0.0, "GPU",
                      "Frame Rate test: if above 0, the present thread skips a picture that comes less than this "
                      "many ms after the last one shown while a newer one is queued (a fast screen's rate on a slower one)");
REXCVAR_DEFINE_DOUBLE(outrun_test_game_busy_ms, 0.0, "OutRun/Diagnostics",
                      "Frame Rate test: busy work this many ms on the game thread each frame, before Swap (a slower "
                      "CPU's game thread on a fast PC; 0 = off)")
    .range(0.0, 12.0);
REXCVAR_DEFINE_DOUBLE(outrun_test_screen_hz, 0.0, "OutRun/Diagnostics",
                      "Frame Rate test: Unlimited chooses its rates as for a screen at this refresh rate, pictures "
                      "evenly spaced, pictures the presenter drops not counted (a 240 Hz screen on a slower one; 0 = off)")
    .range(0.0, 500.0);
REXCVAR_DEFINE_INT32(outrun_test_snapshot_steps, 0, "OutRun/Diagnostics",
                     "Same-state test (Frame Rate): every this many game steps, log a hash of every draw's vertex "
                     "constants (camera, cars, traffic) in the frame drawn after that step (0 = off)");
REXCVAR_DEFINE_BOOL(outrun_test_one_step, false, "OutRun/Diagnostics",
                    "Same-state test: the game's own fixed-step switch (byte 0x82687F96 = 0, FPS-NOTES.md): one 60 Hz "
                    "step per frame, never a catch-up step, so snapshots land on the same steps in every run");
REXCVAR_DEFINE_BOOL(outrun_step_edge_center, true, "OutRun",
                    "Keep the game's 60 Hz step edge in the middle of the frame: when the game's clock reading has sat "
                    "near a step edge for two seconds of steady play, move the edge half a frame away (the game's carried "
                    "remainder, FPS-NOTES.md). Off: small timing noise there makes a repeated frame and then a skipped one, "
                    "a hitch every few seconds");
REXCVAR_DEFINE_DOUBLE(outrun_test_step_edge, -1.0, "OutRun/Diagnostics",
                      "Test of outrun_step_edge_center: after the first two seconds of steady play, put the game's step "
                      "remainder at this fraction of a step (e.g. 0.95, next to the edge) once; -1 = off");
REXCVAR_DEFINE_BOOL(gpu_native_log_hud, false, "GPU",
                    "Native renderer test: log each texture cell the HUD sprite shader draws (content hash, texture "
                    "coordinates, screen box), once each");

namespace outrun {
double TakeStreamMs();  // file_reader_fixes.cpp: stage streaming time on the Swap thread since the last call
// Texture Filtering: sampler_slot applies this anisotropy (GoldenEye's
// anisotropic_override setting; 3 = 4x) to linear, mipmapped sampling.
std::atomic<int> g_native_aniso{3};
int NativeAnisotropy() { return g_native_aniso.load(std::memory_order_relaxed); }
// The Render Scale this run (pd_render_scale -> resolution_scale, set in OnPreSetup).
int ActiveRenderScale() {
  const std::string v = rex::cvar::GetFlagByName("resolution_scale");
  const int s = v.empty() ? 1 : std::atoi(v.c_str());
  return s >= 1 && s <= 3 ? s : 1;
}
}  // namespace outrun

namespace plume {
#if OUTRUN_D3D12
std::unique_ptr<RenderInterface> CreateD3D12Interface();
#endif
std::unique_ptr<RenderInterface> CreateVulkanInterface();
}

// Plume's Vulkan swap chain code names it; the SDK's volk, which Plume shares
// (PLUME_EXTERNAL_VOLK), was built without Win32 surfaces, and the renderer
// never makes a swap chain of its own.
#if defined(_WIN32)
extern "C" PFN_vkCreateWin32SurfaceKHR vkCreateWin32SurfaceKHR = nullptr;
#endif

// For the test pad's route (test_script.h): checkpoints passed, seen as the held
// countdown going up (test_timer), and game seconds since the last one (or since it was found).
std::atomic<int> g_test_checkpoints{-1};
std::atomic<double> g_test_stage_seconds{0.0};
std::atomic<double> g_fps{0.0};  // guest frames per second (frame_stats), for Show FPS
std::atomic<double> g_fps_pictures{0.0};  // pictures presented a second, the same windows (Show FPS)
// The game's 60 Hz steps since boot (counted in the main loop's per-step scheduler call, sub_82145EE0, keyboard_context.cpp; FPS-NOTES.md): the
// clock the same-state test's inputs and snapshots run on (test_script.h, outrun_test_snapshot_steps).
std::atomic<uint64_t> g_game_steps{0};
// The periodic statistics lines (frame, pools, video memory, queue lag, GPU
// time): once a minute at 60 fps, so the player log stays short.
constexpr uint64_t kStatsFrames = 3600;
namespace outrun::player_log { void OnSwap(); std::string Where(); rex::ui::Window* AppWindow(); double RaceSeconds(); bool Driving(); bool Countdown(); }
// Test freeze (test_freeze below; test_capture.cpp)
REXCVAR_DEFINE_STRING(outrun_test_freeze_ai, "0,2,4,0", "OutRun/Diagnostics",
                      "Test freeze: the outrun_ai_textures values shot in turn while the game is held (4p: AI 4x with the "
                      "texture pack on; with any p in the list, the others are shot with it off)");
REXCVAR_DEFINE_STRING(outrun_test_freeze_flag, "", "OutRun/Diagnostics",
                      "Test freeze: set this setting (e.g. outrun_bloom) to each outrun_test_freeze_ai value instead of "
                      "outrun_ai_textures; the shots are <name>-<value>");
REXCVAR_DEFINE_BOOL(outrun_test_car_shadows_log, false, "OutRun/Diagnostics",
                    "Test: log textures that lie over the race's shadow map's memory (Car Shadows)");
namespace outrun::test_script { bool TakeFreezeRequest(std::string& name); void Shot(const std::string& name); }

using namespace plume;
namespace texture_packs = outrun::texture_packs;

namespace {

// --- guest memory -----------------------------------------------------------

// The guest memory base never moves once the kernel is up: looked up once (it was a
// kernel_state() call through the runtime library on every guest read, ~1-2% of the game thread).
inline uint8_t* gmem() {
  static uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  return base;
}
// A guest address as the recompiled code reads it: on Windows the SDK maps the 0xE0000000+
// physical heap 4 KB on (rex::memory PhysicalHostOffset). OutRun keeps D3D objects there.
inline uint8_t* gptr(uint32_t a) { return gmem() + a + (a >= 0xE0000000u ? outrun::E0HostOffset() : 0u); }
inline uint32_t g32(uint32_t a) {
  uint32_t v;
  std::memcpy(&v, gptr(a), 4);
  return __builtin_bswap32(v);
}
inline uint16_t g16(uint32_t a) {
  uint16_t v;
  std::memcpy(&v, gptr(a), 2);
  return __builtin_bswap16(v);
}
// Physical memory at 0xE0000000+ is seen 4 KB further on than the raw guest
// address reads (see ge_native_probe.cpp); shader microcode pointers need it.
inline uint32_t gpu_view(uint32_t a) { return a; }  // gptr applies the 0xE0000000+ host offset now

uint64_t fnv1a(const uint8_t* p, size_t n) {
  uint64_t h = 0xCBF29CE484222325ull;
  for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 0x100000001B3ull; }
  return h;
}

void create_scene_targets(const RenderMultisampling& msaa, uint32_t rt = 0, uint32_t w = 0, uint32_t h = 0);
RenderSampleCounts pick_msaa();

// Device fields (offsets into the guest D3D device; see native/d3d_functions.toml).
constexpr uint32_t kDevVsConsts = 1920;     // 256 float4, big-endian
constexpr uint32_t kDevPsConsts = 6016;     // 256 float4
constexpr uint32_t kDevVsBools = 2528 * 4;  // dword index 2528
constexpr uint32_t kDevPsBools = 2532 * 4;
constexpr uint32_t kDevVertexDecl = 11824;
constexpr uint32_t kDevPixelShader = 12700;
constexpr uint32_t kDevVertexShader = 12704;
constexpr uint32_t kDevViewport = 12656;    // X, Y, W, H, MinZ, MaxZ (floats)
// PA_SC_WINDOW_SCISSOR_TL / _BR as the guest D3D writes them (x | y << 16): the
// viewport, cut to the scissor rect while ScissorTestEnable (dev+11864) is on.
constexpr uint32_t kDevWindowScissorTL = 10436;
constexpr uint32_t kDevWindowScissorBR = 10440;
// The register shadows are the GPU packets back to back, as in GoldenEye's
// device: 0x2100-0x2114 at 10444, program 0x2180-0x2184, control
// 0x2200-0x220B at 10548, tessellator 0x2280-0x2294, misc from 0x2300
// (PA_SC_LINE_CNTL) at 10680. Checked in draw traces: 10684 (PA_SC_AA_CONFIG)
// is non-zero only in the multisampled passes and 10692.. hold the guard band
// floats.
constexpr uint32_t kDevVtxCntl = 10688;     // PA_SU_VTX_CNTL (0x2302): bit 0 = pixel centre

// --- native device ----------------------------------------------------------

// The texture cache starts afresh on a new stage (gpu_native_stage_textures).
// OutRun's course/menu change signal is not wired yet: one stage for now.
inline uint32_t stage_number() { return 0; }

constexpr uint32_t kTextureSlots = 4096;  // a race into stage 2 held ~1000 textures before eviction
// Sampler descriptors (set 3); 0 = the default sampler. 64 ran out by Casino Town (a run's 4th stage):
// later fetch states fell back to the default (clamped) sampler, so the sky dome showed its edge texels as
// stripes in some frames. Plume's shader-visible sampler heap holds 1024.
constexpr uint32_t kSamplerSlots = 768;
constexpr uint32_t kFrames = 3;  // frames in flight: a GPU clock stall doesn't block the game thread
// System memory. OutRun's busiest frame (a race loading) used 4.3 MB of its third and a race frame
// under 1 MB, so 32 MB a frame leaves room for the largest texture with mips; more than that in one
// frame is submitted part-way (flush_mid_frame). (Perfect Dark's 288 MB was most of OutRun's extra memory.)
constexpr uint64_t kUploadSize = 96ull << 20;
constexpr uint64_t kSlotUpload = kUploadSize / kFrames;
constexpr uint64_t kSlotConsts = 4ull << 20;  // shader constants per frame (OutRun's race peaks at 1.3 MB)
// The game draws for a 1280x720 EDRAM frame (guest pixels); the scene targets
// are that times the Render Scale (outrun::ActiveRenderScale, set at device start).
// OutRun boots 1280x720 (16:9) or 1024x768 (4:3, Aspect Ratio): pc_menu.cpp sets the
// video mode before the runtime starts. ensure_device takes the frame size the game
// itself chose from that mode (its device parameters), not the video mode.
uint32_t kGuestW = 1280, kGuestH = 720;
// The native renderer's API this run: the SDK presenter's (gpu = d3d12, or
// vulkan: frames then reach the presenter through system memory, native_vk_output.h).
bool g_vulkan = false;
// Vulkan with gpu_native_vk_present_thread (set once the device is up): every picture goes through the
// present thread, which waits for its GPU work, copies it out and presents it.
bool g_vk_async = false;

// Whether Plume made the pipeline (it returns an object either way).
bool pipeline_ok(const RenderPipeline* p) {
  if (!p) return false;
#if OUTRUN_D3D12
  return g_vulkan ? static_cast<const VulkanGraphicsPipeline*>(p)->vk != VK_NULL_HANDLE
                  : static_cast<const D3D12GraphicsPipeline*>(p)->d3d != nullptr;
#else
  return static_cast<const VulkanGraphicsPipeline*>(p)->vk != VK_NULL_HANDLE;
#endif
}
// The Render Scale, in percent: 100, 200 or 300 (resolution_scale), or less (outrun_render_percent) for
// GPUs that can't fill the game's own 1280x720. Sizes are rounded to the nearest pixel, 1 at least.
struct SceneScale {
  uint32_t percent = 100;
  explicit operator float() const { return float(percent) / 100.0f; }
};
inline uint32_t operator*(uint32_t pixels, SceneScale s) {
  return pixels ? std::max(1u, uint32_t((uint64_t(pixels) * s.percent + 50) / 100)) : 0u;
}
SceneScale g_scene_scale;
uint32_t g_scene_w = kGuestW, g_scene_h = kGuestH;
// outrun_big_little: puts the calling thread on the fast or the slow cores (by their maximum frequency; the
// slow ones are those at the lowest). Does nothing when all are alike or the frequencies can't be read. The
// HD HUD's texture threads took both fast cores of a phone for seconds at a race's start, and the game froze.
void place_thread([[maybe_unused]] bool fast) {
#if defined(__linux__) && defined(__aarch64__)
  if (!REXCVAR_GET(outrun_big_little)) return;
  struct Cores { cpu_set_t fast, slow; bool mixed; };
  static const Cores cores = [] {
    Cores c{};
    CPU_ZERO(&c.fast);
    CPU_ZERO(&c.slow);
    const long count = std::min<long>(sysconf(_SC_NPROCESSORS_CONF), CPU_SETSIZE);
    std::vector<long> mhz(size_t(std::max<long>(count, 0)), 0);
    long lowest = 0, highest = 0;
    for (size_t i = 0; i < mhz.size(); ++i) {
      const std::string path = fmt::format("/sys/devices/system/cpu/cpu{}/cpufreq/cpuinfo_max_freq", i);
      if (FILE* h = std::fopen(path.c_str(), "r")) {
        if (std::fscanf(h, "%ld", &mhz[i]) != 1) mhz[i] = 0;
        std::fclose(h);
      }
      if (mhz[i] <= 0) return c;
      lowest = i ? std::min(lowest, mhz[i]) : mhz[i];
      highest = std::max(highest, mhz[i]);
    }
    for (size_t i = 0; i < mhz.size(); ++i) CPU_SET(i, mhz[i] > lowest ? &c.fast : &c.slow);
    c.mixed = highest > lowest;
    return c;
  }();
  if (!cores.mixed) return;
  const bool placed = sched_setaffinity(0, sizeof(cpu_set_t), fast ? &cores.fast : &cores.slow) == 0;
  const bool ranked = setpriority(PRIO_PROCESS, id_t(syscall(SYS_gettid)), fast ? -10 : 10) == 0;
  if (fast)
    REXKRNL_INFO("ORNATIVE drawing thread: fast cores {}, priority {}", placed ? "set" : "refused",
                 ranked ? "raised" : "not raised (not allowed)");
#endif
}
// gpu_native_hide_left_edge: guest pixel columns at x = 0 the menus draw red.
constexpr uint32_t kHiddenEdgeColumns = 2;
constexpr RenderFormat kSceneFormat = RenderFormat::B8G8R8A8_UNORM;
// Depth and stencil as the 360 has them (OutRun's depth surfaces are D24S8: RB_DEPTH_INFO format 0).
// Plume makes it R24G8_TYPELESS, so the depth resolve can read it (R24_UNORM_X8 view); half the size
// of a D32_FLOAT_S8 target. Vulkan on AMD has no D24S8 depth target: D32_FLOAT_S8 there (ensure_device).
RenderFormat kDepthFormat = RenderFormat::D24_UNORM_S8_UINT;
// A texture compute passes write: an unordered-access view in Direct3D 12,
// storage usage in Vulkan (Plume keeps the two flags apart).
constexpr RenderTextureFlags kStorageFlags = RenderTextureFlag::UNORDERED_ACCESS | RenderTextureFlag::STORAGE;

// A vertex input. For declarations: stream = D3D stream, type = D3DDECLTYPE.
// For a shader's own vertex fetches: stream = vertex fetch constant slot, type
// = Xenos format | signed << 8 | integer << 9 (the same bits D3DDECLTYPE uses).
constexpr uint16_t kIdentitySwizzle = 0x688;  // vfetch dst swizzle x,y,z,w (3 bits each)

// Vulkan matches vertex inputs by location: XenosRecomp's [[vk::location]] for
// a D3D declaration usage (USAGE_LOCATIONS in shader_recompiler.cpp).
uint32_t vk_location(uint32_t usage, uint32_t index) {
  switch (usage * 16 + index) {
    case 0 * 16 + 0: return 0;    // Position
    case 0 * 16 + 1: return 15;
    case 3 * 16 + 0: return 1;    // Normal
    case 3 * 16 + 1: return outrun::vertex_locations::kNormal1;  // (moved in the shader too: load_cached_shader)
    case 6 * 16 + 0: return 2;    // Tangent
    case 7 * 16 + 0: return 3;    // Binormal
    case 5 * 16 + 0: case 5 * 16 + 1: case 5 * 16 + 2: case 5 * 16 + 3: return 4 + index;  // TexCoord 0-3
    case 10 * 16 + 0: return 8;   // Color
    case 2 * 16 + 0: return 9;    // BlendIndices
    case 1 * 16 + 0: return 10;   // BlendWeight
    case 10 * 16 + 1: return 11;  // Color 1
    case 5 * 16 + 4: case 5 * 16 + 5: case 5 * 16 + 6: case 5 * 16 + 7: return 12 + (index - 4);  // TexCoord 4-7
    // Any other usage (patches/xenosrecomp.patch gives them 16-31 the same way).
    default: return 16 + ((usage * 4 + (index & 3)) % 16);
  }
}

struct Element {
  uint16_t stream, offset;
  uint32_t type;
  uint8_t usage, index;
  int8_t exp = 0;  // vfetch exponent adjust: values scale by 2^exp
  // Destination swizzle D3D patched into the live vfetch (e.g. BGRA for a
  // D3DCOLOR) where the shader was compiled from an identity template:
  // applied while decoding, since the translated shader doesn't know it.
  uint16_t swizzle = kIdentitySwizzle;
};

struct HostShader {
  std::unique_ptr<RenderShader> shader;
  std::vector<Element> inputs;                  // vertex shaders: from the microcode
  std::vector<uint8_t> container;               // vertex shaders: for re-parsing live microcode
  uint32_t cb_bytes = 4096;                     // constant-buffer bytes the shader reads (<hash>.cbsize)
  std::unordered_map<uint16_t, uint32_t> strides;  // fetch slot -> stride in bytes
  uint64_t hash = 0;
  bool missing = false;
  bool live_inputs = false;  // inputs read from the live microcode (D3D's patched fetches) at the last draw
  // The last parse of the live microcode (parse_vertex_inputs): its address (0: the last parse was
  // not of live microcode) and the fetch words it read there. Inputs and strides depend only on
  // the container (fixed) and those words, so a draw finding the same words keeps them.
  uint32_t parsed_live = 0;
  std::vector<uint32_t> parsed_at;     // container offsets of the fetch instructions read
  std::vector<uint32_t> parsed_words;  // their three words each, as read
};

struct TextureJob;
struct ResolvedTexture {
  std::unique_ptr<RenderTexture> texture;
  std::unique_ptr<RenderTextureView> view;  // cube maps: the cube view in the descriptor
  uint32_t w = 0, h = 0;                     // colour resolves: the copy's size
  // A colour resolve into a cube map (OutRun's car reflection: six faces drawn
  // each frame, each resolved into its own face of one texture).
  bool cube = false;
  // The car reflection at Reflections High / Ultra (refl_write_face): R8G8B8A8 with `levels`
  // mipmaps, each face written by a compute pass; level_views: each level as a 2D array (its
  // targets), refl_set: the pass's descriptors for refl_src (the face's colour target), refl_tail_set:
  // the tail pass's (the levels past the face pass's seven).
  uint32_t levels = 1;
  std::vector<std::unique_ptr<RenderTextureView>> level_views;
  std::unique_ptr<RenderDescriptorSet> refl_set;
  std::unique_ptr<RenderDescriptorSet> refl_tail_set;
  RenderTexture* refl_src = nullptr;
  uint64_t refl_src_made = 0;  // g_refl.targets_made when refl_set was made
  // Colour resolves sampled through a guest texture whose fetch swizzle forces
  // a component to 0 or 1 (X8R8G8B8: alpha 1): a view with that mapping each.
  std::unordered_map<uint16_t, std::pair<std::unique_ptr<RenderTextureView>, uint32_t>> swizzled;
  uint32_t slot = 0;
  std::shared_ptr<TextureJob> job;  // being prepared on the texture worker
  // Textures outside the CAFF heap can be rewritten by the game (classic Dam's
  // 4x4 sky colour ramp): their bytes are re-hashed once a frame when used.
  bool dynamic = false;
  int8_t keyboard = -1;  // the menu atlas: the pad_icons::AtlasStyle its button icons show (0 the game's own, 1 keys); -1 other
  // A HUD texture (hud::kTextures): the Settings > HUD mode it was made for
  // (made again when that changes), and its mip levels when enlarged (its
  // sampler then uses them, though the game samples the base level only).
  int8_t hud_mode = -1;
  uint8_t hud_mips = 0;
  bool hud_pending = false;  // the mode's texture is still being made (hud::build): the game's for now
  // Help & Options > Textures: the name it was looked up by (texture_packs::Key, 0: not looked up), the setting
  // generation that was in, whether its pack or AI image is still on its way (the game's is drawn till then), and
  // whether the game rewrites it often (then it is never dumped or replaced: a picture drawn as the game runs)
  uint64_t pack_key = 0;
  uint32_t pack_gen = 0;
  bool pack_pending = false;
  bool replaced = false;  // drawn from a pack or AI image (its own full mip chain: hud_mips)
  uint8_t rewrites = 0;
  uint32_t addr = 0, span = 0;
  uint64_t content = 0, checked_frame = 0;
  // Full-size depth resolve not copied yet (copy_pending_depth), and the last
  // frame a draw sampled this depth texture (0: never).
  bool depth_pending = false;
  uint64_t depth_used_frame = 0;
  // The depth target (of its set: sets outlive a frame) the resolve reads,
  // whichever set is bound when the copy is made, and whether it is multisampled.
  RenderTexture* depth_src = nullptr;
  bool depth_src_msaa = false;
  // A depth resolve's D24S8 words as an A8R8G8B8 texture samples them (the race
  // reads its depth that way to rebuild it in EDRAM): made from `texture` when
  // sampled through such a view (depth_words_slot).
  bool is_depth = false;
  // The race's shadow map (a depth resolve of the 1024x1024 depth-only pair): Car Shadows filters it.
  bool shadow_map = false;
  std::unique_ptr<RenderTexture> words;
  std::unique_ptr<RenderDescriptorSet> words_set;
  RenderTexture* words_src = nullptr;
  uint32_t words_slot = 0, words_span = 0, words_w = 0, words_h = 0;
  uint64_t words_content = 0;
};

// A piece of a pooled GPU buffer (vertex or index cache entries). Each committed
// buffer costs 64 KB at least and ~0.5 ms to create: Dam's level load made 500
// of them in one frame.
struct GpuAlloc {
  RenderBuffer* buffer = nullptr;
  uint64_t offset = 0;
  uint32_t size_class = 0;  // capacity = class_bytes(size_class)
  explicit operator bool() const { return buffer != nullptr; }
};

// Size classes: four per doubling from 256 bytes (at most ~19% rounding,
// against up to 2x with powers of two).
constexpr uint32_t kSizeClasses = 128;
inline uint64_t class_bytes(uint32_t c) {
  const uint64_t base = 256ull << (c / 4);
  return base + (base / 4) * (c % 4);
}

struct BufferPool {
  uint64_t chunk = 32ull << 20;
  RenderBufferFlags flags = RenderBufferFlag::NONE;
  std::vector<std::unique_ptr<RenderBuffer>> chunks;
  uint64_t bump = UINT64_MAX;  // into chunks.back(); MAX = no chunk yet
  std::vector<GpuAlloc> free_lists[kSizeClasses];
};

struct Native {
  std::unique_ptr<RenderInterface> api;
  std::unique_ptr<RenderDevice> device;
  std::unique_ptr<RenderCommandQueue> queue;
  // Two frames in flight: frame N records into slot N % 2 while the GPU may
  // still run frame N-1. A slot's list, fence and half of the upload ring are
  // reused only after waiting for its fence.
  std::unique_ptr<RenderCommandList> cmds[kFrames];
  std::unique_ptr<RenderCommandFence> fences[kFrames];
  RenderCommandList* cmd = nullptr;
  RenderCommandFence* fence = nullptr;
  uint32_t slot = 0;
  bool pending[kFrames] = {};  // a submission signalling that slot's fence not waited for yet (Plume's
                         // wait blocks on an event: never wait without one, or twice)
  struct Retired { uint64_t frame; BufferPool* pool; GpuAlloc alloc; };
  std::vector<Retired> retired;  // returned to their pool 2 frames later
  struct RetiredTexture { uint64_t frame; std::unique_ptr<RenderTexture> texture; uint32_t slot; };
  std::vector<RetiredTexture> retired_textures;  // re-uploaded dynamic textures: freed kFrames frames later
  struct RetiredSet { uint64_t frame; std::unique_ptr<RenderDescriptorSet> set; };
  std::vector<RetiredSet> retired_sets;  // depth resolve sets remade for another source: likewise
  std::vector<uint32_t> free_slots;
  BufferPool vertex_pool, index_pool;
  std::unique_ptr<RenderCommandSemaphore> acquire;
  std::vector<std::unique_ptr<RenderCommandSemaphore>> release;
  std::vector<std::unique_ptr<RenderFramebuffer>> swap_framebuffers;

  // Presenter output: finished frames go to the SDK
  // presenter, which has a D3D12 device of its own (window, ImGui overlays,
  // FSR), through textures and fences shared between the two devices. Ours:
  // copy frame k into tex[k], signal `ready`. The presenter's queue: wait for
  // `ready`, convert tex[k] into its guest output, signal `done`; tex[k] is
  // written again only after that.
#if !OUTRUN_D3D12  // (the Direct3D 12 hand-off's members, unused here)
  using ID3D12Device = void;
  using ID3D12CommandQueue = void;
  using ID3D12Resource = void;
  using ID3D12Fence = void;
  using ID3D12CommandAllocator = void;
  using ID3D12GraphicsCommandList = void;
  using ID3D12RootSignature = void;
  using ID3D12PipelineState = void;
  using ID3D12DescriptorHeap = void;
  using UINT = uint32_t;
#endif
  struct Out {
    rex::ui::Presenter* presenter = nullptr;
    ID3D12Device* pdev = nullptr;  // the presenter's device and direct queue
    ID3D12CommandQueue* pqueue = nullptr;
    // Shared frames: 3, or more above 60 (interp_ensure_frames: a frame's pictures each need one, and
    // the last frame's still queued). Vulkan: native_vk_output.cpp's kSlots at most.
    static constexpr uint32_t kOutMax = 16;
    static constexpr uint32_t kVkOutMax = 8;
    uint32_t count = 3;
    ID3D12Resource* tex[kOutMax] = {};   // shared frames, opened by our device ...
    ID3D12Resource* ptex[kOutMax] = {};  // ... and by the presenter's
    ID3D12Fence* ready = nullptr;  // created by ours
    ID3D12Fence* ready_p = nullptr;
    ID3D12Fence* done_p = nullptr;  // created by the presenter's
    ID3D12Fence* done = nullptr;
    uint64_t ready_value = 0, done_value = 0;
    uint64_t tex_ready[kOutMax] = {}, tex_done[kOutMax] = {}, list_done[kOutMax] = {};
    ID3D12CommandAllocator* alloc[kOutMax] = {};  // the presenter's lists (a ring; several pictures a frame need more than 3)
    // Frames and lists in turn: 3 at 60; kOutMax while pictures go through the present thread
    // (present_via_thread).
    uint32_t ring = 3;
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12RootSignature* root = nullptr;
    ID3D12PipelineState* pso = nullptr;
    ID3D12DescriptorHeap* heap = nullptr;
    UINT heap_step = 0;
    uint32_t next = 0, next_list = 0;
    // The game's gamma ramp as a 256 x 1 texture (one upload buffer per list).
    ID3D12Resource* ramp = nullptr;
    ID3D12Resource* ramp_upload[kOutMax] = {};
    uint32_t ramp_version = 0;
    bool ramp_ready = false;
    HANDLE event = nullptr;
    // Vulkan: frame k copied into readback[k] by the frame's list, then into
    // the presenter's buffer (native_vk_output.h) once the frame has finished.
    std::unique_ptr<RenderBuffer> readback[kOutMax];  // (3, or up to kVkOutMax above 60)
    uint8_t* readback_ptr[kOutMax] = {};
    uint32_t vk_ramp_version = 0;
    // gpu_native_vk_deferred_present: the frame recorded last (its frame slot
    // and readback buffer), handed over at the next Swap.
    bool vk_held = false;
    uint32_t vk_held_slot = 0, vk_held_k = 0;
  } out;
  // D3DDevice_SetGammaRamp: the display gamma ramp the Xenos path applies to
  // every frame on the way out (its 256-entry table, for 8_8_8_8 front buffers).
  uint16_t gamma_ramp[256 * 3] = {};  // R, G, B; 16-bit values
  uint32_t gamma_ramp_version = 0;

  std::unique_ptr<RenderPipelineLayout> layout;
  std::unique_ptr<RenderDescriptorSet> textures;
  std::unique_ptr<RenderDescriptorSet> samplers;
  std::unique_ptr<RenderSampler> default_sampler;
  std::unique_ptr<RenderTexture> white;
  // 1x1 white cube map: what TextureCube descriptor indices point at when the
  // sampler has no cube texture (slot 0 is the 2D white).
  std::unique_ptr<RenderTexture> white_cube;
  std::unique_ptr<RenderTextureView> white_cube_view;
  uint32_t white_cube_slot = 0;
  std::unique_ptr<RenderBuffer> upload;
  // Shader constants: written to a per-slot upload range, copied in one go into
  // a GPU-local buffer by a short list submitted just before the frame's list
  // (the draws' root CBVs point at the GPU-local copy, not at system memory).
  std::unique_ptr<RenderBuffer> const_upload;
  uint8_t* const_ptr = nullptr;
  std::unique_ptr<RenderBuffer> const_gpu[kFrames];
  std::unique_ptr<RenderCommandList> const_lists[kFrames];
  uint64_t const_used = 0;
  std::unordered_map<uint64_t, uint64_t> const_dedup;  // block hash -> offset, this submission
  std::unique_ptr<RenderQueryPool> timestamps;  // GPU time per frame: [0] frame start, [1] end
  // One-frame profile (gpu_native_profile_frame): a timestamp after every
  // operation; the time since the previous one is that operation's.
  std::unique_ptr<RenderQueryPool> prof_pool;
  std::vector<std::string> prof_labels;
  bool prof_active = false;
  double gpu_ms_sum = 0, gpu_ms_max = 0, copy_ms_sum = 0;
  uint32_t gpu_frames = 0;
  uint8_t* upload_ptr = nullptr;
  uint64_t upload_used = 0;  // within the current slot's half
  uint64_t upload_peak = 0, const_peak = 0;  // highest use of a slot's share (600-frame log)
  uint32_t flushes_600 = 0;

  RenderMultisampling msaa;        // the most a target set gets (gpu_native_msaa)
  RenderMultisampling scene_msaa;  // the bound set's: msaa for the 360's 4x surfaces, 1 for its 1x ones
  // Render targets. The game's scene target (bound with a depth surface) is
  // the MSAA scene above; a target bound without depth (the post-process pass
  // into 400076A0) gets a single-sample colour target of its own, per guest
  // surface. bind_target() makes the bound one match what the game has set.
  // A single-sampled set uses its surface's colour target as its colour: the
  // 360 has one copy of a surface in EDRAM however it is bound (the race's
  // bloom is added to the final picture with the depth surface unbound).
  struct ColorTarget {
    std::unique_ptr<RenderTexture> color;
    std::unique_ptr<RenderFramebuffer> fb;
  };
  std::unordered_map<uint32_t, ColorTarget> color_targets;
  uint32_t guest_rt = 0, guest_depth = 0, front_buffer = 0, scene_surface = 0;
  RenderFramebuffer* bound_fb = nullptr;
  RenderTexture* bound_color = nullptr;
  bool bound_scene = true;
  uint32_t last_resolve_dest = 0, last_resolve_face = 0;
  bool draws_since_resolve = true;
  // Scene depth since its last clear: the clear value, and whether a draw has
  // written depth since (then a depth resolve would need the real contents).
  float depth_clear = 1.0f;
  bool depth_written = true;
  bool intel_igpu = false;  // Intel integrated graphics (issue #12 workarounds), set when the device is made
  // gpu_native_cache_fill_first: vertex/index cache fills waiting for the list before this submission.
  struct CacheFill { RenderBuffer* dst; uint64_t dst_off, src_off, bytes; };
  std::vector<CacheFill> cache_fills;
  uint64_t cache_fills_total = 0;
  // A resolve's clears (flags 0x100 / 0x200) waiting for the scene to be used
  // again (apply_pending_clears): Perfect Dark resolves the scene with them,
  // then binds a second target on the same EDRAM and resolves that to the
  // front buffer with nothing drawn, so that copy has to see the picture.
  bool pending_clear_color = false, pending_clear_depth = false;
  RenderColor pending_color;
  float pending_depth = 1.0f;
  // The set those clears came from (the resolve's source). Applied to another
  // set (one at the same EDRAM address), they are still owed to the source,
  // which gets them when it is next bound: in OutRun's stage transitions the
  // resolve's clear is the scene depth's only clear in a frame (without it the
  // road and the car failed the depth test against the frame before).
  uint64_t pending_src_key = 0;
  struct OwedClear { bool color = false, depth = false; RenderColor color_value; float depth_value = 1.0f; };
  std::unordered_map<uint64_t, OwedClear> clear_on_bind;
  // Bumped by every depth-writing draw and depth clear: a full depth resolve
  // whose destination already holds this generation is skipped (the game
  // resolves the same depth more than once a frame).
  uint64_t depth_gen = 1;
  uint32_t depth_copies = 0;  // full depth copies, for the 600-frame log line
  std::vector<uint32_t> depth_pending;  // destinations with ResolvedTexture::depth_pending
  // Depth resolve pass (native_depth_resolve): sample 0 of the scene depth
  // into an R32F texture per destination; [1] reads a multisampled depth.
  std::unique_ptr<RenderPipelineLayout> depth_layout;
  std::unique_ptr<RenderShader> depth_shader[2];
  std::unique_ptr<RenderPipeline> depth_pipe[2];
  std::unique_ptr<RenderTextureView> depth_view;  // shader view of the scene depth (depth only)
  bool depth_pass_failed = false;
  std::unordered_map<uint32_t, std::unique_ptr<RenderDescriptorSet>> depth_sets;
  std::unique_ptr<RenderShader> words_shader;  // depth -> D24S8 words (depth_words_slot)
  std::unique_ptr<RenderPipeline> words_pipe;
  // EDRAM colour -> depth (apply_pending_restore). The race rebuilds a depth
  // surface by drawing its resolved depth, as words, into a colour surface at
  // the same EDRAM address. edram_color: EDRAM base -> the colour surface last
  // drawn there alone this frame; restore_rt: the one the bound depth is to be
  // rebuilt from before it is next used.
  std::unordered_map<uint32_t, uint32_t> edram_color;
  uint32_t restore_rt = 0;
  std::unique_ptr<RenderPipelineLayout> restore_layout;
  std::unique_ptr<RenderShader> restore_vs, restore_ps;
  std::unique_ptr<RenderPipeline> restore_pipe[5];  // by sample count
  std::unordered_map<uint32_t, std::unique_ptr<RenderDescriptorSet>> restore_sets;  // by colour surface
  bool restore_failed = false;
  std::unique_ptr<RenderTexture> scene;  // the bound set's own colour (none when it shares a colour target)
  RenderTexture* scene_color = nullptr;  // the bound set's colour: scene, or its surface's colour target
  uint32_t scene_tw = 0, scene_th = 0;   // the bound set's size (larger than the scene for a big depth-only pass)
  uint32_t bound_w = 0, bound_h = 0;     // the bound target's size
  std::unique_ptr<RenderTexture> scene_depth;
  std::unique_ptr<RenderFramebuffer> scene_fb;
  // OutRun draws several passes with a depth buffer (reflections, the car
  // preview, glare at 640x360 / 320x180 / 256x256), not one scene as Perfect
  // Dark: each guest colour+depth pair gets its own scene-sized set, swapped
  // into scene / scene_depth / scene_fb / depth_view while it is bound, so a
  // small pass no longer draws over the top-left of the main picture. A set is
  // multisampled only when the guest surface is (RB_SURFACE_INFO at +24, bits
  // 16-17): the race's scene tiles are 4x, its reflection, bloom, glare and
  // final passes 1x (a 4x set with depth is 44 MB at 1280x720).
  struct SceneSet {
    std::unique_ptr<RenderTexture> color, depth;  // color: none when it shares a colour target
    RenderTexture* color_ptr = nullptr;
    uint32_t w = 0, h = 0;
    std::unique_ptr<RenderFramebuffer> fb;
    std::unique_ptr<RenderTextureView> depth_view;
    RenderMultisampling msaa;
  };
  std::unordered_map<uint64_t, SceneSet> scene_sets;  // parked sets, by rt << 32 | depth
  uint64_t scene_key = 0;
  bool scene_key_set = false;

  std::unordered_map<uint32_t, HostShader> shaders;            // guest shader object
  // object -> container it was created from (boot shaders) and the container's hash then: the game frees
  // that memory after creating, and at boot loads the next shader file into it while the first frames
  // draw. A blob whose bytes no longer match is not used (container_bytes): 0.9.2 translated a half-loaded
  // file there and crashed in the translator (8 Dec 2026, one start in 26).
  struct CreatedBlob { uint32_t blob; uint64_t hash; };
  std::unordered_map<uint32_t, CreatedBlob> created_blobs;
  uint32_t blobs_changed = 0;  // (for the log)
  // Shaders a level registered in place (warm_registered_shaders): object ->
  // vertex?, the hash its bytes had last frame and the frame it was registered.
  struct WarmEntry { bool vertex; uint64_t last_hash; uint64_t frame; };
  std::unordered_map<uint32_t, WarmEntry> warm;
  uint32_t warm_requested = 0;
  // shaders, created_blobs and warm belong to the thread that draws. The game creates and registers
  // shaders on any thread (the hooks at the end of this file): at boot its loader thread creates them
  // while the main thread draws the first frames, and a lookup during an insert crashed (8 Dec 2026,
  // container_bytes in begin_frame). Another thread's change waits in shader_ops and is taken in at
  // the drawing thread's next draw (take_shader_ops), before any HostShader is looked up.
  struct ShaderOp { uint32_t object, blob; bool created, vertex; uint64_t hash = 0; };
  std::mutex shader_ops_mutex;
  std::vector<ShaderOp> shader_ops;
  std::atomic<bool> shader_ops_pending{false};
  std::atomic<std::thread::id> draw_thread{};
  uint32_t shader_ops_queued = 0, draw_thread_changes = 0;  // (for the log)
  std::unordered_map<uint64_t, std::unique_ptr<RenderPipeline>> pipelines;
  std::mutex warm_mutex;  // pipelines the boot worker made, for begin_frame to take in
  std::vector<std::pair<uint64_t, std::unique_ptr<RenderPipeline>>> warm_made;
  std::unordered_map<uint32_t, ResolvedTexture> resolved;      // guest texture -> host copy
  // Resolve destinations by their memory (fetch constant base address): another
  // texture object made over the same memory samples the resolved picture too.
  // In hung mode nothing writes resolves to guest memory, so decoding such a
  // texture from memory gave black (the Perfect Menu's blurred background).
  std::unordered_map<uint32_t, uint32_t> resolved_base;      // base address -> guest texture in `resolved`
  std::unordered_map<uint64_t, ResolvedTexture> textures_by_fetch;  // fetch constant hash -> upload
  uint32_t textures_stage = 0;  // the stage textures_by_fetch was filled in (begin_frame)
  std::vector<std::unique_ptr<RenderSampler>> sampler_objects;
  std::unordered_map<uint64_t, uint32_t> sampler_slots;        // filter/clamp/mip key -> sampler slot
  // Decoded vertex data kept on the GPU between frames (see cached_vertices).
  struct VertexCacheEntry {
    GpuAlloc buffer;
    uint64_t capacity = 0, content = 0, last_frame = 0;
    uint32_t misses = 0;  // content changes seen: past a few, decoded into the ring every time
    uint32_t stable = 0;  // checks in a row that found the content unchanged (gpu_native_trust_static)
  };
  std::unordered_map<uint64_t, VertexCacheEntry> vertex_cache;
  // Converted 32-bit index lists of indexed draws, the same way (index fetch from
  // the upload heap, i.e. system memory, made Dam's big draws slow on the GPU).
  struct IndexCacheEntry {
    GpuAlloc buffer;
    uint64_t capacity = 0, content = 0, last_frame = 0;
    uint32_t misses = 0, count = 0, vcount = 0, stable = 0;
    int64_t lo = 0;
    RenderPrimitiveTopology topo = RenderPrimitiveTopology::TRIANGLE_LIST;
  };
  std::unordered_map<uint64_t, IndexCacheEntry> index_cache;
  uint32_t vcache_hits = 0, vcache_misses = 0, last_vcache_hits = 0, last_vcache_misses = 0;
  uint32_t next_slot = 1;

  bool failed = false;
  bool recording = false;
  bool layout_bound = false;  // root signature + descriptor tables set on the current list
  uint64_t frames = 0;
  uint32_t draws = 0, skipped = 0;
  uint32_t centre0_draws = 0, centre1_draws = 0;  // this frame's draws by PA_SU_VTX_CNTL pixel centre
  uint32_t skip_reason[8] = {};  // shader, decl, prim, range, stream, pipeline, upload
  // Creation work on the game thread this frame (and the last presented one).
  double pipe_ms = 0, tex_ms = 0, last_pipe_ms = 0, last_tex_ms = 0;
  double sect[5] = {}, last_sect[5] = {};
  double present_ms[4] = {};  // last present: acquire, submit, present, fence wait
  double tex_decode_ms = 0, tex_mip_ms = 0, last_tex_decode_ms = 0, last_tex_mip_ms = 0;
  double vdecode_ms = 0, last_vdecode_ms = 0;
  double flush_ms = 0, alloc_ms = 0, hash_ms = 0, last_flush_ms = 0, last_alloc_ms = 0, last_hash_ms = 0;
  // (Test timing, g_prof_draws) the once-a-frame check of every used texture's bytes: ms, MB, textures.
  double rehash_ms = 0, last_rehash_ms = 0, rehash_mb = 0, last_rehash_mb = 0;
  uint32_t rehash_n = 0, last_rehash_n = 0;
  uint32_t flushes = 0, last_flushes = 0;  // draw path: parse, indices, decode, state+submit, total
  uint32_t pipe_n = 0, tex_n = 0, last_pipe_n = 0, last_tex_n = 0;
  uint32_t pipe_total = 0;  // pipelines the game thread made itself since start (the warm-up missed them)
  double pipe_total_ms = 0;
  uint32_t tex_requests = 0;  // new textures asked for this frame (many = a level load)
  double tex_commit_ms = 0;   // worker-prepared textures put in this frame (gpu_native_race_textures_spread)
  uint32_t tex_waiting = 0, last_tex_waiting = 0;  // textures left waiting for a later frame (spread)
  bool countdown_shown = false;  // the countdown's first picture (its burst of textures) is done: spread from here
  // Present pacing and its statistics.
  double pace_period = 1000.0 / 60.0, pace_next = 0, pace_last_arrival = 0, pace_waited_ms = 0;
  double pace_last_present = 0, pace_wait_sum = 0;
  std::vector<double> present_intervals;
  uint32_t last_counter = 0, double_steps = 0, zero_steps = 0;
  uint32_t step_phase[11] = {};  // note_steps: the step remainder in tenths (10 = a step or more)
  // Same-state test (outrun_test_snapshot_steps): this frame's hash of its draws' vertex constants.
  uint64_t snap_hash = 0xCBF29CE484222325ull, snap_next = 0;
  uint32_t snap_draws = 0;
};

Native g;

// --- Car reflections (outrun_reflections; docs/REFLECTIONS.md) ------------------------------
// The game's reflection object (static; sub_820F1068 makes it at boot, sub_820F1688 draws it):
// +4 the cube map (256x256 A8R8G8B8, one level), +16 the depth surface and +20 the colour surface
// each face is drawn in (256x256, 1x). sub_820F1688 draws all six faces every frame it runs (a
// loop of six: view, scene, Resolve into face n). Original leaves all of it as it is. High and
// Ultra (or the test cvars) make it "custom": the pass's colour+depth pair gets a set of the
// larger face size, its viewport and scissor are scaled to it, and each face is written by a
// compute pass (refl_write_face) into an R8G8B8A8 cube with mipmaps instead of copied.
constexpr uint32_t kReflObject = 0x82687D30;
constexpr uint32_t kReflFaceLevels = 7;  // mip levels the face pass writes (a 64x64 tile per group: 64 .. 1)
constexpr uint32_t kReflTailLevels = 6;  // and the most the tail pass writes after them (4096: 64 tiles -> 32 .. 1)
constexpr uint32_t kReflMaxFace = 2048;  // High / Ultra: the largest face (the test cvar can go past it)
struct Reflections {
  bool in_pass = false;             // inside sub_820F1688
  bool custom = false;              // this pass is drawn at another size or with mipmaps
  uint32_t cube = 0, depth = 0, rt = 0;  // the guest objects (kReflObject +4, +16, +20)
  uint32_t guest = 256;             // the guest's face size
  uint32_t face = 256;              // host pixels per face side, this pass
  uint32_t levels = 1;              // mip levels of the host cube, this pass
  uint32_t face_index = 0;          // faces resolved so far in this pass
  uint32_t draw_mask = 0x3F;        // faces this pass redraws (outrun_reflection_update)
  uint32_t cursor = 0;              // the next face a partial update redraws
  uint32_t last_face = 0, last_levels = 0;  // the last pass's (a change redraws all six)
  uint64_t passes = 0;
  uint64_t targets_made = 0;        // create_scene_targets calls (a texture at an old address is not the old one)
  uint32_t cube_base = 0;           // the cube's guest memory (virtual; logged)
  uint32_t host_levels = 1;         // mip levels of the host cube now (sampler_slot: 1 = as the game's)
  bool face_mismatch = false;       // a resolve's face was not the next in order: partial updates off
  // The face pass (compute), and the tail pass that finishes the chain down to 1x1 from the face
  // pass's 64x64-tile averages (tiles: float4 a tile, 64x64 tiles a face; no tail pipe: the chain
  // stops at kReflFaceLevels).
  std::unique_ptr<RenderPipelineLayout> layout;
  std::unique_ptr<RenderShader> shader, tail_shader;
  std::unique_ptr<RenderPipeline> pipe, tail_pipe;
  std::unique_ptr<RenderBuffer> tiles;
  bool failed = false;
  // GPU time of the pass (gpu_native_reflection_stats).
  std::unique_ptr<RenderQueryPool> times;
  bool timed[kFrames] = {};
  bool timing_now = false;          // this pass wrote its start time
  uint32_t flushes_at_begin = 0;
  double ms_sum = 0, ms_max = 0;
  uint32_t ms_n = 0;
  // Retired mipmapped cubes with their views and sets, kept until the frames in flight are done with
  // them (the texture is declared first, so it goes last: its views need it).
  struct Retired {
    uint64_t frame;
    std::unique_ptr<RenderTexture> texture;
    std::vector<std::unique_ptr<RenderTextureView>> views;
    std::unique_ptr<RenderDescriptorSet> set, tail_set;
  };
  std::vector<Retired> retired;
} g_refl;

// Target pixels per guest pixel for a surface pair: the Render Scale, or more for the race's shadow map (a 1024x1024
// depth surface bound without a colour one) when Vehicle Detail makes that map cover more road.
// Below 1x (outrun_render_percent) the shadow map keeps the Render Scale: those GPUs are the slow ones.
bool is_shadow_pair(uint32_t rt, uint32_t depth) {
  if (rt || !depth) return false;
  const uint32_t d = g32(depth + 36);
  return ((d >> 18) & 0x3FFF) == 1023 && ((d >> 3) & 0x7FFF) == 1023;
}
SceneScale pair_scale(uint32_t rt, uint32_t depth) {
  if (g_scene_scale.percent < 100 || !is_shadow_pair(rt, depth)) return g_scene_scale;
  return SceneScale{outrun::vehicle_detail::ShadowMapScale(g_scene_scale.percent / 100) * 100};
}

// Draws now go into the reflection's pair, drawn larger (a custom pass). By the pair's addresses
// (the game's own static surfaces, used for nothing else), so a bind outside sub_820F1688 agrees.
bool refl_scaled_target() {
  return g_refl.custom && g.guest_rt && g.guest_rt == g_refl.rt && g.guest_depth == g_refl.depth;
}
// A face this pass leaves as it is (outrun_reflection_update below 6): its draws, clears and
// resolve are skipped; the cube keeps the face from an earlier frame.
bool refl_skipped_face() {
  return g_refl.in_pass && g_refl.draw_mask != 0x3F && g.guest_rt && g.guest_rt == g_refl.rt &&
         g_refl.face_index < 6 && !((g_refl.draw_mask >> g_refl.face_index) & 1);
}

// --- Frame Rate (outrun_frame_rate; FPS-NOTES.md; first Frame Smoothing, from the Perfect Dark
// port's approach B; the any-rate scheduling from the GoldenEye port's Frame Rate) ----
//
// The game keeps stepping 60 times a second (a fixed 1/60 s step, FPS-NOTES section 1). Every
// command of a frame's list is recorded as it is made (RecList forwards it to the real list and
// keeps a copy), and with it, per draw, the vertex shader constants it was given. Once the frame
// is done, its recording is replayed into further lists with each draw's constants blended towards
// the same draw of the frame before (paired by shaders, primitive, count, first texture and
// viewport), and those pictures are shown between the real ones from a present thread at times
// interp_schedule sets (any rate: whole multiples of 60 evenly, others on a fixed grid of times).
// Draws with no partner are drawn as the newer frame has them; a draw whose constants jumped is not
// blended; a frame where many did (a camera cut) is shown as it is. Pixels only: the game thread,
// its clock, input, physics and network play don't change.
// (Frame Rate's replays on the blend thread record barriers through their own state tracking: ReplayStates.)
void replay_barriers(RenderCommandList* l, RenderBarrierStages s, const RenderBufferBarrier* b, uint32_t nb,
                     const RenderTextureBarrier* t, uint32_t nt);
struct RecList final : RenderCommandList {
  RenderCommandList* real = nullptr;
  bool rec = false;   // keep copies of the commands (Frame Rate above 60)
  bool bad = false;   // this frame can't be replayed (submitted part-way: flush_mid_frame)
  std::vector<std::function<void(RenderCommandList*)>> ops;
  // What its barriers named (the blend thread's replays keep these resources' states themselves: ReplayStates).
  std::vector<RenderTexture*> tex_touched;
  std::vector<RenderBuffer*> buf_touched;

  template <class F> void keep(F&& f) { if (rec) ops.emplace_back(std::forward<F>(f)); }

  void begin() override {
    real->begin();
    ops.clear();
    tex_touched.clear();
    buf_touched.clear();
    bad = false;
  }
  void end() override { real->end(); }
  void barriers(RenderBarrierStages s, const RenderBufferBarrier* b, uint32_t nb, const RenderTextureBarrier* t,
                uint32_t nt) override {
    real->barriers(s, b, nb, t, nt);
    if (!rec) return;
    for (uint32_t i = 0; i < nt; ++i) tex_touched.push_back(t[i].texture);
    for (uint32_t i = 0; i < nb; ++i) buf_touched.push_back(b[i].buffer);
    std::vector<RenderBufferBarrier> bb(b, b + nb);
    std::vector<RenderTextureBarrier> tb(t, t + nt);
    ops.emplace_back([s, bb = std::move(bb), tb = std::move(tb)](RenderCommandList* l) {
      replay_barriers(l, s, bb.data(), uint32_t(bb.size()), tb.data(), uint32_t(tb.size()));
    });
  }
  void dispatch(uint32_t x, uint32_t y, uint32_t z) override {
    real->dispatch(x, y, z);
    keep([=](RenderCommandList* l) { l->dispatch(x, y, z); });
  }
  void traceRays(uint32_t w, uint32_t h, uint32_t d, RenderBufferReference t, const RenderShaderBindingGroupsInfo& i) override {
    real->traceRays(w, h, d, t, i);
    bad = true;
  }
  void drawInstanced(uint32_t a, uint32_t b, uint32_t c, uint32_t d) override {
    real->drawInstanced(a, b, c, d);
    keep([=](RenderCommandList* l) { l->drawInstanced(a, b, c, d); });
  }
  void drawIndexedInstanced(uint32_t a, uint32_t b, uint32_t c, int32_t d, uint32_t e) override {
    real->drawIndexedInstanced(a, b, c, d, e);
    keep([=](RenderCommandList* l) { l->drawIndexedInstanced(a, b, c, d, e); });
  }
  void setPipeline(const RenderPipeline* p) override {
    real->setPipeline(p);
    keep([=](RenderCommandList* l) { l->setPipeline(p); });
  }
  void setComputePipelineLayout(const RenderPipelineLayout* p) override {
    real->setComputePipelineLayout(p);
    keep([=](RenderCommandList* l) { l->setComputePipelineLayout(p); });
  }
  void setComputePushConstants(uint32_t r, const void* data, uint32_t off, uint32_t size) override {
    real->setComputePushConstants(r, data, off, size);
    if (!rec) return;
    std::vector<uint8_t> v(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    ops.emplace_back([=, v = std::move(v)](RenderCommandList* l) { l->setComputePushConstants(r, v.data(), off, size); });
  }
  void setComputeDescriptorSet(RenderDescriptorSet* s, uint32_t i) override {
    real->setComputeDescriptorSet(s, i);
    keep([=](RenderCommandList* l) { l->setComputeDescriptorSet(s, i); });
  }
  void setGraphicsPipelineLayout(const RenderPipelineLayout* p) override {
    real->setGraphicsPipelineLayout(p);
    keep([=](RenderCommandList* l) { l->setGraphicsPipelineLayout(p); });
  }
  void setGraphicsPushConstants(uint32_t r, const void* data, uint32_t off, uint32_t size) override;  // below (Vulkan: a draw's constants)
  void setGraphicsDescriptorSet(RenderDescriptorSet* s, uint32_t i) override {
    real->setGraphicsDescriptorSet(s, i);
    keep([=](RenderCommandList* l) { l->setGraphicsDescriptorSet(s, i); });
  }
  void setGraphicsRootDescriptor(RenderBufferReference ref, uint32_t i) override;  // below (a draw's constants)
  void setRaytracingPipelineLayout(const RenderPipelineLayout* p) override { real->setRaytracingPipelineLayout(p); bad = true; }
  void setRaytracingPushConstants(uint32_t r, const void* d, uint32_t o, uint32_t s) override {
    real->setRaytracingPushConstants(r, d, o, s);
    bad = true;
  }
  void setRaytracingDescriptorSet(RenderDescriptorSet* s, uint32_t i) override { real->setRaytracingDescriptorSet(s, i); bad = true; }
  void setIndexBuffer(const RenderIndexBufferView* v) override {
    real->setIndexBuffer(v);
    if (!rec) return;
    const bool has = v != nullptr;
    const RenderIndexBufferView copy = has ? *v : RenderIndexBufferView();
    ops.emplace_back([=](RenderCommandList* l) { l->setIndexBuffer(has ? &copy : nullptr); });
  }
  void setVertexBuffers(uint32_t start, const RenderVertexBufferView* v, uint32_t n, const RenderInputSlot* s) override {
    real->setVertexBuffers(start, v, n, s);
    if (!rec) return;
    std::vector<RenderVertexBufferView> vv(v, v + n);
    std::vector<RenderInputSlot> ss;
    if (s) ss.assign(s, s + n);
    ops.emplace_back([=, vv = std::move(vv), ss = std::move(ss)](RenderCommandList* l) {
      l->setVertexBuffers(start, vv.data(), n, ss.empty() ? nullptr : ss.data());
    });
  }
  void setViewports(const RenderViewport* v, uint32_t n) override {
    real->setViewports(v, n);
    if (!rec) return;
    std::vector<RenderViewport> vv(v, v + n);
    ops.emplace_back([vv = std::move(vv)](RenderCommandList* l) { l->setViewports(vv.data(), uint32_t(vv.size())); });
  }
  void setScissors(const RenderRect* r, uint32_t n) override {
    real->setScissors(r, n);
    if (!rec) return;
    std::vector<RenderRect> rr(r, r + n);
    ops.emplace_back([rr = std::move(rr)](RenderCommandList* l) { l->setScissors(rr.data(), uint32_t(rr.size())); });
  }
  void setFramebuffer(const RenderFramebuffer* f) override {
    real->setFramebuffer(f);
    keep([=](RenderCommandList* l) { l->setFramebuffer(f); });
  }
  void setDepthBias(float a, float b, float c) override {
    real->setDepthBias(a, b, c);
    keep([=](RenderCommandList* l) { l->setDepthBias(a, b, c); });
  }
  void clearColor(uint32_t i, RenderColor c, const RenderRect* r, uint32_t n) override {
    real->clearColor(i, c, r, n);
    if (!rec) return;
    std::vector<RenderRect> rr(r, r + n);
    ops.emplace_back([=, rr = std::move(rr)](RenderCommandList* l) {
      l->clearColor(i, c, rr.empty() ? nullptr : rr.data(), uint32_t(rr.size()));
    });
  }
  void clearDepthStencil(bool d, bool s, float dv, uint32_t sv, const RenderRect* r, uint32_t n) override {
    real->clearDepthStencil(d, s, dv, sv, r, n);
    if (!rec) return;
    std::vector<RenderRect> rr(r, r + n);
    ops.emplace_back([=, rr = std::move(rr)](RenderCommandList* l) {
      l->clearDepthStencil(d, s, dv, sv, rr.empty() ? nullptr : rr.data(), uint32_t(rr.size()));
    });
  }
  void copyBufferRegion(RenderBufferReference d, RenderBufferReference s, uint64_t n) override {
    real->copyBufferRegion(d, s, n);
    keep([=](RenderCommandList* l) { l->copyBufferRegion(d, s, n); });
  }
  void copyTextureRegion(const RenderTextureCopyLocation& d, const RenderTextureCopyLocation& s, uint32_t x, uint32_t y,
                         uint32_t z, const RenderBox* box) override {
    real->copyTextureRegion(d, s, x, y, z, box);
    if (!rec) return;
    const bool has = box != nullptr;
    const RenderBox b = has ? *box : RenderBox();
    ops.emplace_back([=](RenderCommandList* l) { l->copyTextureRegion(d, s, x, y, z, has ? &b : nullptr); });
  }
  void copyBuffer(const RenderBuffer* d, const RenderBuffer* s) override {
    real->copyBuffer(d, s);
    keep([=](RenderCommandList* l) { l->copyBuffer(d, s); });
  }
  void copyTexture(const RenderTexture* d, const RenderTexture* s) override {
    real->copyTexture(d, s);
    keep([=](RenderCommandList* l) { l->copyTexture(d, s); });
  }
  void resolveTexture(const RenderTexture* d, const RenderTexture* s) override {
    real->resolveTexture(d, s);
    keep([=](RenderCommandList* l) { l->resolveTexture(d, s); });
  }
  void resolveTextureRegion(const RenderTexture* d, uint32_t x, uint32_t y, const RenderTexture* s, const RenderRect* r,
                            RenderResolveMode m) override {
    real->resolveTextureRegion(d, x, y, s, r, m);
    if (!rec) return;
    const bool has = r != nullptr;
    const RenderRect rr = has ? *r : RenderRect();
    ops.emplace_back([=](RenderCommandList* l) { l->resolveTextureRegion(d, x, y, s, has ? &rr : nullptr, m); });
  }
  void buildBottomLevelAS(const RenderAccelerationStructure* a, RenderBufferReference b,
                          const RenderBottomLevelASBuildInfo& i) override { real->buildBottomLevelAS(a, b, i); bad = true; }
  void buildTopLevelAS(const RenderAccelerationStructure* a, RenderBufferReference b, RenderBufferReference c,
                       const RenderTopLevelASBuildInfo& i) override { real->buildTopLevelAS(a, b, c, i); bad = true; }
  void discardTexture(const RenderTexture* t) override {
    real->discardTexture(t);
    keep([=](RenderCommandList* l) { l->discardTexture(t); });
  }
  // Queries and timestamps belong to the real frame only.
  void resetQueryPool(const RenderQueryPool* p, uint32_t f, uint32_t n) override { real->resetQueryPool(p, f, n); }
  void writeTimestamp(const RenderQueryPool* p, uint32_t i) override { real->writeTimestamp(p, i); }
};
RecList g_rec;

// The API's own list under the recorder (raw D3D12 / Vulkan calls that aren't part of the picture go to it).
inline RenderCommandList* real_cmd() { return g.cmd == &g_rec ? g_rec.real : g.cmd; }
// A raw API call that is part of the picture (stencil reference, blend factor, region resolves): made on
// the real list and, while Frame Rate records, kept for the replays (f takes the list to write).
template <class F> void cmd_raw(F&& f) {
  if (g.cmd == &g_rec) {
    f(g_rec.real);
    g_rec.keep(f);
  } else {
    f(g.cmd);
  }
}

// --- GPU hang diagnostics (gpu_hang_watch.h, issue #12) ----------------------------------------
// With gpu_native_dred on Direct3D 12, each op the frame list gets from here (draw, clear, copy,
// resolve, dispatch, query resolve) is noted in a ring with what it was, and a marker "#<seq>" goes
// on the list just before it. DRED's breadcrumbs (each list's ops and how many the GPU finished)
// then show the markers among the ops, so a hang names the entry it stopped in. Barriers and state
// have no marker: they belong to the entry after them. Frame Rate's in-between lists replay the
// frame without markers. Nothing here changes what is drawn.
struct HangOp {
  uint64_t seq = 0, frame = 0, vs = 0, ps = 0;
  uint32_t draw = 0, count = 0, verts = 0;
  uint16_t w = 0, h = 0;
  uint8_t kind = 0, prim = 0, msaa = 0, slot = 0;
};
enum HangKind : uint8_t {
  kHangDraw, kHangDrawFull, kHangClearColor, kHangClearDepth, kHangCopyTexture, kHangCopyBuffer, kHangResolve,
  kHangDispatch, kHangQueryResolve, kHangTimestamp
};
const char* const kHangKindName[] = {"draw", "fullscreen draw", "clear colour", "clear depth", "copy texture",
                                     "copy buffer", "resolve", "dispatch", "query resolve",
                                     "timestamp"};
constexpr uint64_t kHangRing = 1u << 16;
struct HangLog {
  bool on = false;                     // this frame (begin_frame): Direct3D 12 and gpu_native_dred
  bool markers = false;                // and gpu_native_dred_markers: a marker before each entry
  bool open = false;                   // the frame list is open (begun, not ended)
  std::unique_ptr<HangOp[]> ring;      // by seq % kHangRing
  std::atomic<uint64_t> seq{0};        // the last entry's
  uint64_t slot_first[kFrames] = {};   // the first seq on each slot's list since it was last begun
  std::mutex where_mutex;
  std::string where[8];                // player_log::Where() at each frame's start, by frame % 8
  uint64_t where_frame[8] = {};
  // Race GPU time lines (every ~10 s while racing).
  double race_ms_sum = 0, race_ms_max = 0, race_t0 = 0;
  uint32_t race_n = 0;
} g_hang;

// Called before the op is recorded on the frame list (only while it is open: hang_list_begun).
void hang_op(uint8_t kind, uint32_t count = 0, uint32_t verts = 0, uint32_t prim = 0, uint64_t vs = 0, uint64_t ps = 0) {
#if OUTRUN_D3D12
  if (!g_hang.on || !g_hang.open) return;
  const uint64_t seq = g_hang.seq.load(std::memory_order_relaxed) + 1;
  HangOp& o = g_hang.ring[seq % kHangRing];
  o.seq = seq;
  o.frame = g.frames + 1;
  o.vs = vs;
  o.ps = ps;
  o.draw = g.draws;
  o.count = count;
  o.verts = verts;
  o.w = uint16_t(g.bound_w);
  o.h = uint16_t(g.bound_h);
  o.kind = kind;
  o.prim = uint8_t(prim);
  o.msaa = g.bound_scene ? uint8_t(g.scene_msaa.sampleCount) : 1;
  o.slot = uint8_t(g.slot);
  g_hang.seq.store(seq, std::memory_order_release);
  if (!g_hang.markers) return;
  wchar_t m[24];
  const int n = swprintf_s(m, L"#%llu", static_cast<unsigned long long>(seq));
  static_cast<D3D12CommandList*>(real_cmd())->d3d->SetMarker(0, m, UINT((n + 1) * sizeof(wchar_t)));
#else
  (void)kind; (void)count; (void)verts; (void)prim; (void)vs; (void)ps;
#endif
}
// The frame list was (re)begun: markers on it count from the next seq (DRED without breadcrumb context).
void hang_list_begun() {
  g_hang.open = true;
  if (g_hang.on) g_hang.slot_first[g.slot % kFrames] = g_hang.seq.load(std::memory_order_relaxed) + 1;
}

#if OUTRUN_D3D12  // the DRED report (Direct3D 12 only: hang_ops_text is hooked in only there)
std::string hang_op_line(const HangOp& o) {
  std::string s = fmt::format("#{} frame {} slot {} {}", o.seq, o.frame, o.slot, kHangKindName[std::min<size_t>(o.kind, 9)]);
  if (o.kind == kHangDraw || o.kind == kHangDrawFull)
    s += fmt::format(" draw#{} prim {} indices {} verts {} vs {:016X} ps {:016X}", o.draw, o.prim, o.count, o.verts, o.vs, o.ps);
  else
    s += fmt::format(" (before draw#{}){}", o.draw, o.count ? fmt::format(" size {}", o.count) : std::string());
  s += fmt::format(" target {}x{} msaa {}", o.w, o.h, o.msaa);
  return s;
}

std::string hang_narrow(const std::wstring& w) {
  std::string s;
  for (wchar_t c : w) s += c > 0 && c < 128 ? char(c) : '?';
  return s;
}
// The DRED op an entry makes on the list (Plume issues exactly one D3D12 op per call it records).
bool hang_op_matches(uint8_t kind, int op) {
  switch (kind) {
    case kHangDraw: return op == D3D12_AUTO_BREADCRUMB_OP_DRAWINDEXEDINSTANCED;
    case kHangDrawFull: return op == D3D12_AUTO_BREADCRUMB_OP_DRAWINSTANCED;
    case kHangClearColor: return op == D3D12_AUTO_BREADCRUMB_OP_CLEARRENDERTARGETVIEW;
    case kHangClearDepth: return op == D3D12_AUTO_BREADCRUMB_OP_CLEARDEPTHSTENCILVIEW;
    case kHangCopyTexture: return op == D3D12_AUTO_BREADCRUMB_OP_COPYTEXTUREREGION || op == D3D12_AUTO_BREADCRUMB_OP_COPYRESOURCE;
    case kHangCopyBuffer: return op == D3D12_AUTO_BREADCRUMB_OP_COPYBUFFERREGION;
    case kHangResolve:
      return op == D3D12_AUTO_BREADCRUMB_OP_RESOLVESUBRESOURCE || op == D3D12_AUTO_BREADCRUMB_OP_RESOLVESUBRESOURCEREGION;
    case kHangDispatch: return op == D3D12_AUTO_BREADCRUMB_OP_DISPATCH;
    case kHangQueryResolve:
    case kHangTimestamp: return op == D3D12_AUTO_BREADCRUMB_OP_RESOLVEQUERYDATA;  // (Plume: EndQuery + ResolveQueryData)
    default: return false;
  }
}
// Ops that are not entries: markers, events, barriers.
bool hang_op_is_entry(int op) {
  return op != D3D12_AUTO_BREADCRUMB_OP_SETMARKER && op != D3D12_AUTO_BREADCRUMB_OP_BEGINEVENT &&
         op != D3D12_AUTO_BREADCRUMB_OP_ENDEVENT && op != D3D12_AUTO_BREADCRUMB_OP_RESOURCEBARRIER && op != 45 /*BARRIER*/;
}

// The report's Plume part (gpu_hang_watch.cpp calls it once, inside the report).
std::string hang_ops_text(const std::vector<outrun::gpu_hang::Node>& real_nodes) {
  std::vector<outrun::gpu_hang::Node> nodes = real_nodes;
  std::string selftest;
  if (REXCVAR_GET(gpu_native_test_remove_device) > 0 && g_hang.ring) {
    // Test: DRED gives no breadcrumbs for a device the game removes itself, so made-up nodes check the
    // mapping: the current frame list's entries as DRED would list them, stopped at the middle entry's
    // op; with marker strings, with markers counted, and with no markers (ops counted). All must name it.
    const uint64_t newest = g_hang.seq.load(std::memory_order_acquire);
    const uint32_t slot = g_hang.ring[newest % kHangRing].slot % kFrames;
    const uint64_t first = g_hang.slot_first[slot];
    if (first && first <= newest && newest - first < kHangRing - 1) {
      const uint64_t mid = first + (newest - first) / 2;
      static const int kOp[] = {D3D12_AUTO_BREADCRUMB_OP_DRAWINDEXEDINSTANCED, D3D12_AUTO_BREADCRUMB_OP_DRAWINSTANCED,
                                D3D12_AUTO_BREADCRUMB_OP_CLEARRENDERTARGETVIEW, D3D12_AUTO_BREADCRUMB_OP_CLEARDEPTHSTENCILVIEW,
                                D3D12_AUTO_BREADCRUMB_OP_COPYTEXTUREREGION, D3D12_AUTO_BREADCRUMB_OP_COPYBUFFERREGION,
                                D3D12_AUTO_BREADCRUMB_OP_RESOLVESUBRESOURCE, D3D12_AUTO_BREADCRUMB_OP_DISPATCH,
                                D3D12_AUTO_BREADCRUMB_OP_RESOLVEQUERYDATA, D3D12_AUTO_BREADCRUMB_OP_RESOLVEQUERYDATA};
      outrun::gpu_hang::Node a, c;
      a.list = c.list = L"OutRun frame list " + std::to_wstring(slot);
      a.queue = L"test: made-up node, marker strings";
      c.queue = L"test: made-up node, no markers";
      for (uint64_t q = first; q <= newest; ++q) {
        const int op = kOp[std::min<size_t>(g_hang.ring[q % kHangRing].kind, 9)];
        if (q % 7 == 0) {  // (some barriers, as the real lists have)
          a.ops.push_back(D3D12_AUTO_BREADCRUMB_OP_RESOURCEBARRIER);
          c.ops.push_back(D3D12_AUTO_BREADCRUMB_OP_RESOURCEBARRIER);
        }
        a.context.emplace_back(uint32_t(a.ops.size()), L"#" + std::to_wstring(q));
        a.ops.push_back(D3D12_AUTO_BREADCRUMB_OP_SETMARKER);
        if (q == mid) a.done = uint32_t(a.ops.size()), c.done = uint32_t(c.ops.size());
        a.ops.push_back(op);
        c.ops.push_back(op);
      }
      a.count = uint32_t(a.ops.size());
      c.count = uint32_t(c.ops.size());
      outrun::gpu_hang::Node b = a;
      b.queue = L"test: made-up node, markers counted";
      b.context.clear();
      nodes.push_back(std::move(a));
      nodes.push_back(std::move(b));
      nodes.push_back(std::move(c));
      selftest = fmt::format("Test (gpu_native_test_remove_device): three made-up nodes for frame list {}, stopped in "
                             "entry #{}; the three lines below must name it.\n", slot, mid);
      REXLOG_WARN("GPU hang: {}", selftest.substr(0, selftest.size() - 1));
    }
  }
  std::string file =
      "== Plume op list\n"
      "Each entry is one op Plume recorded on a frame list (one D3D12 op each: a draw, clear, copy, resolve,\n"
      "dispatch or query resolve). Mapping to DRED's history above: with gpu_native_dred_markers a marker\n"
      "\"#<seq>\" (SETMARKER) goes on the list just before each entry; without markers (the default) the n-th\n"
      "op of 'OutRun frame list <slot>' that is not a barrier, marker or event is that slot's first entry since\n"
      "the list was begun + n (checked against the op kinds; 'kinds match' below). Barriers and state changes\n"
      "belong to the entry after them.\n";
  if (!g_hang.ring) return file + "(no entries: the renderer is not Plume on Direct3D 12)\n";
  file += selftest;
  const uint64_t newest = g_hang.seq.load(std::memory_order_acquire);
  const uint64_t oldest = newest > kHangRing - 1 ? newest - (kHangRing - 1) : 1;
  auto entry = [&](uint64_t q) -> const HangOp* {
    return q >= oldest && q <= newest && g_hang.ring[q % kHangRing].seq == q ? &g_hang.ring[q % kHangRing] : nullptr;
  };
  uint64_t focus = 0;  // the entry the GPU stopped in, on an unfinished frame list
  for (const auto& x : nodes) {
    if (x.done >= x.count || x.list.rfind(L"OutRun frame list ", 0) != 0) continue;
    const uint32_t slot = uint32_t(_wtoi(x.list.c_str() + 18)) % kFrames;
    bool has_markers = false;
    for (int op : x.ops) has_markers |= op == D3D12_AUTO_BREADCRUMB_OP_SETMARKER;
    std::string line;
    uint64_t at = 0;
    if (has_markers) {
      auto seq_at = [&](uint32_t i) -> uint64_t {  // the marker at op i -> its seq
        for (const auto& [ci, s] : x.context)
          if (ci == i && !s.empty() && s[0] == L'#') return _wcstoui64(s.c_str() + 1, nullptr, 10);
        uint64_t n = 0;  // (no context: count the markers before it)
        for (uint32_t k = 0; k < i; ++k) n += x.ops[k] == D3D12_AUTO_BREADCRUMB_OP_SETMARKER;
        return g_hang.slot_first[slot] + n;
      };
      int64_t passed = -1, next = -1;
      for (uint32_t i = 0; i < x.count; ++i) {
        if (x.ops[i] != D3D12_AUTO_BREADCRUMB_OP_SETMARKER) continue;
        if (i < x.done) passed = i;
        else if (next < 0) next = i;
      }
      const uint64_t a = passed >= 0 ? seq_at(uint32_t(passed)) : 0, b = next >= 0 ? seq_at(uint32_t(next)) : 0;
      // The marked entry's own op is the first entry op after its marker.
      bool own_done = false;
      for (int64_t i = passed + 1; passed >= 0 && i < int64_t(x.count); ++i)
        if (hang_op_is_entry(x.ops[size_t(i)])) { own_done = i < int64_t(x.done); break; }
      at = a ? (own_done && b ? b : a) : 0;
      line = fmt::format("Plume: frame list {} stopped at op {} of {} ({}): last marker passed {}, next marker {}; the GPU "
                         "was in entry {}", slot, x.done, x.count, hang_narrow(x.queue), a ? fmt::format("#{} (op {})", a, passed) : std::string("none"),
                         b ? fmt::format("#{} (op {})", b, next) : std::string("none"),
                         a ? fmt::format("#{}{}", at, own_done ? " (#" + std::to_string(a) + "'s op done: barriers before the next)" : "")
                           : std::string("before the first marker"));
    } else {
      // No markers: count the entry ops. The first op not done is entry first + (entry ops done).
      const uint64_t first = g_hang.slot_first[slot];
      uint32_t done_entries = 0, checked = 0, match = 0;
      uint32_t k = 0;
      for (uint32_t i = 0; i < x.count; ++i) {
        if (!hang_op_is_entry(x.ops[i])) continue;
        if (i < x.done) ++done_entries;
        if (const HangOp* o = entry(first + k)) {
          ++checked;
          match += hang_op_matches(o->kind, x.ops[i]);
        }
        ++k;
      }
      at = first ? first + done_entries : 0;
      const bool barrier = x.ops[x.done] == D3D12_AUTO_BREADCRUMB_OP_RESOURCEBARRIER;
      line = fmt::format("Plume: frame list {} stopped at op {} of {} ({}: {}): {} entry ops done of {} on the list; the "
                         "GPU was in entry #{}{}; kinds match {} of {} entries{}", slot, x.done, x.count, hang_narrow(x.queue),
                         outrun::gpu_hang::OpName(x.ops[x.done]), done_entries, k, at,
                         barrier ? " (at a barrier before it)" : "", match, checked,
                         checked && match == checked ? " (mapping exact)"
                         : checked                   ? " (mapping approximate: the op list and Plume's entries differ)"
                                                     : " (entries no longer in the ring)");
    }
    REXLOG_ERROR("GPU hang: {}", line);
    file += line + "\n";
    if (at && entry(at)) focus = std::max(focus, at);
  }
  // The log: the entries around it (or the newest ones).
  const uint64_t centre = focus ? focus : newest;
  for (uint64_t q = std::max(oldest, centre > 8 ? centre - 8 : 1); q <= std::min(newest, centre + 8); ++q)
    if (const HangOp* o = entry(q)) REXLOG_ERROR("GPU hang:   {}{}", hang_op_line(*o), q == focus ? "   <-- GPU here" : "");
  // The file: from two frames before it to the newest entry (at most 40000).
  const HangOp* c = entry(centre);
  const uint64_t from_frame = c ? c->frame : 0;
  uint64_t first = centre;
  while (first > oldest && entry(first - 1) && entry(first - 1)->frame + 2 >= from_frame) --first;
  if (newest - first > 40000) first = newest - 40000;
  file += fmt::format("Entries #{} to #{} (newest):\n", first, newest);
  uint64_t frame = 0;
  for (uint64_t q = first; q <= newest; ++q) {
    const HangOp* o = entry(q);
    if (!o) continue;
    if (o->frame != frame) {
      frame = o->frame;
      std::lock_guard lock(g_hang.where_mutex);
      file += fmt::format("-- frame {}{}\n", frame,
                          g_hang.where_frame[frame % 8] == frame ? ": " + g_hang.where[frame % 8] : std::string());
    }
    file += hang_op_line(*o) + (q == focus ? "   <-- GPU here\n" : "\n");
  }
  return file;
}
#endif  // OUTRUN_D3D12
// D3D12 debug names, so DRED's nodes say which list and queue they are.
void hang_name_list(RenderCommandList* l, const std::wstring& name) {
#if OUTRUN_D3D12
  if (!g_vulkan && l) static_cast<D3D12CommandList*>(l)->d3d->SetName(name.c_str());
#else
  (void)l; (void)name;
#endif
}

// One draw of a recorded frame, for pairing and blending (set_common_state).
struct InterpDraw {
  uint64_t vs = 0, ps = 0;
  uint32_t prim = 0, count = 0, tex0 = 0;
  uint32_t vp = 0;            // the guest viewport's place and size, hashed: draws pair only within their view
  bool up = false;
  uint32_t op = 0;            // index in g_rec.ops of its vertex-constant root descriptor
  uint32_t bytes = 0;         // the constant block's size (what the shader reads)
  std::vector<float> c;       // the block, little-endian floats as uploaded
  uint64_t push[3] = {};      // Vulkan: the draw's push constants (vertex, pixel, shared constant addresses)
  float step = -1;            // its largest translation change from its partner (interp_pair_frame), which
                              // the next frame's jump test compares with; -1: not paired (not known)
};
struct Interp {
  bool on = false;                     // this frame is being recorded for it (outrun_frame_rate above 60)
  bool ready = false, failed = false;  // its lists, buffers and extra shared frames made (on first use)
  std::vector<InterpDraw> cur, prev;   // this frame's draws, the last frame's
  bool prev_ok = false;
  InterpDraw next;                     // filled by native_draw for the draw being set up
  bool next_pending = false;
  static constexpr uint32_t kSubMax = 8;  // in-between pictures per game frame (gpu_native_interp_max_pictures)
  uint32_t subs = 1;                      // in-between pictures a frame at most (interp_mode)
  // How a frame's pictures are timed (interp_mode, from Frame Rate; FPS-NOTES.md):
  // - kEven: n pictures a game frame, evenly spaced, the real one last (120 = 2, 180 = 3, 240 = 4;
  //   Unlimited: n as many as fit). The real frame is shown (n - 1) / n of a frame plus the lead
  //   after its moment.
  // - kSnapped: the same on the screen's refreshes (Display Refresh Rate on a 120/180/240 Hz screen):
  //   each frame's last picture lands mid-way between two refreshes.
  // - kMapped: pictures on a fixed grid of times (1 / rate, or the screen's refreshes), each showing
  //   the game as it was a fixed time earlier (one frame plus the lead): 90, 144, 165, a 100 Hz
  //   screen. Even motion at any rate, a frame's time more latency than kEven.
  enum Mode : uint8_t { kEven, kSnapped, kMapped };
  Mode mode = kEven;
  uint32_t frame_n = 2;        // kEven / kSnapped: pictures a frame
  double step_ms = 0;          // kSnapped / kMapped: the grid's spacing
  double grid_anchor = 0;      // ... and a time on it
  bool vblank_grid = false;    // the grid is the screen's refreshes (VblankClock)
  double window_end = 0;       // the last frame's window end (its last picture's time)
  double last_moment = 0;      // the last frame's moment
  double last_scheduled = 0;   // the latest picture time queued
  double lead_ms = 3.0;        // from a frame's moment to its first picture (learned: CPU + GPU work)
  uint64_t late_seen = 0;      // the present thread's GPU-late count at the window's start
  uint64_t lead_shown0 = 0;    // pictures shown at the window's start
  uint32_t lead_ok = 0;        // windows in a row without a late picture (the lead shrinks after 2)
  double target_hz = 60;       // what Frame Rate asks for now (logged)
  uint32_t unlimited_n = 2;    // Unlimited: pictures a frame now, adapted to the PC
  uint32_t adapt_frames = 0, adapt_bad = 0, adapt_good = 0;
  uint64_t adapt_dropped = 0;  // (the present thread's dropped pictures at the last Unlimited look)
  uint32_t unlimited_failed = 0, unlimited_failed_age = 0;  // (the count a frame that last had to come down; looks since)
  // Unlimited outside 0.9.3b's pacing (interp_unlimited_steady): how many in-between pictures each of the last
  // kFitN frames that blended had room for (interp_budget_subs), and the rates' hold-offs after a step down.
  static constexpr uint32_t kFitN = 600;
  uint8_t fit[kFitN] = {};
  uint32_t fit_pos = 0, fit_count = 0;
  uint64_t unl_since = 0;                // frames since Unlimited's rate last changed (or it came on)
  uint32_t unl_trouble = 0;              // looks (1 s each) with trouble, as bits, newest lowest
  uint32_t unl_ups = 0;                  // steps up since it came on
  double unl_hold_until[kSubMax + 1] = {}, unl_hold_ms[kSubMax + 1] = {}, unl_up_at[kSubMax + 1] = {};
  // Game frames only for a while when the game thread has no room for even one in-between picture (a slow CPU,
  // or the Steam Deck in races): recording a frame's commands for pictures that are never made still costs the
  // game thread (about 0.6 ms a frame on the Deck, enough to make a heavy race stretch late). interp_hold counts
  // frames without room; interp_park stops the recording until park_until_ms (30 s, then twice as long each time
  // it still doesn't fit, 4 minutes at most); interp_parked tries again then, or at once after a load-length frame.
  uint32_t no_room = 0, room_frames = 0;
  double work_avg = 0, park_until_ms = 0, park_last_ms = 0, park_ms = 30000.0;
  // GPU time of the real frame and of each in-between picture (Direct3D 12 timestamps), smoothed.
  std::unique_ptr<RenderQueryPool> gpu_times;  // per slot and picture: start, end
  double replay_gpu_ms = 1.0, real_gpu_ms = 1.0;
  uint32_t timed[kFrames] = {};  // pictures timed in that slot's last use
  // This frame's pictures (present_frame): time, blend amount (1 = the real frame), shared frame.
  // fill (gpu_native_interp_keep_cadence): a time no in-between picture was made for, showing the next
  // picture after it again (k and real from it; `due`: that picture's time).
  struct Picture { double at; float alpha; uint32_t k; bool real; uint32_t sub = 0; bool fill = false; double due = 0; };
  static constexpr uint32_t kPicMax = 66;  // (a frame's pictures with keep cadence: its times, up to 63, and the real one)
  // Statistics for the Frame Rate line (every 600 frames).
  uint64_t pics_made = 0, pics_skipped_late = 0, pics_trimmed = 0, pics_filled = 0;
  double latency_sum = 0;
  // How long before the first picture's time a frame's pictures were queued (its GPU work's room).
  double room_sum = 0, room_lo = 1e9;
  uint32_t room_n = 0, room_short = 0;
  // Direct3D 12: each slot's pictures' times and the lead then; from their GPU timestamps, how much
  // lead each picture needed (its GPU work's end on the CPU's clock less its time without the lead),
  // the last 1200 (interp_adapt follows a percentile of them); and how long after its submit each
  // real frame's GPU work began (logged).
  struct Samples {
    static constexpr uint32_t kN = 1200;
    float v[kN] = {};
    uint32_t n = 0, pos = 0, fresh = 0;
    void add(double x) {
      v[pos] = float(x);
      pos = (pos + 1) % kN;
      n = std::min(n + 1, kN);
      ++fresh;
    }
    double pct(double p) const {  // (the value p percent of them are at or under; 0 with none)
      if (n == 0) return 0.0;
      float tmp[kN];
      std::copy(v, v + n, tmp);
      const uint32_t idx = std::min(n - 1, uint32_t(p / 100.0 * double(n - 1) + 0.5));
      std::nth_element(tmp, tmp + idx, tmp + n);
      return tmp[idx];
    }
  };
  double due_sub[kFrames][kSubMax] = {}, due_real[kFrames] = {}, due_lead[kFrames] = {}, submitted[kFrames] = {};
  Samples needs, start_delay;
  std::unique_ptr<RenderCommandList> lists[kFrames][kSubMax];
  std::unique_ptr<RenderCommandFence> fences[kFrames][kSubMax];
  bool pending[kFrames][kSubMax] = {};
  std::vector<std::pair<uint32_t, uint32_t>> pairs;  // this frame's draw -> the last frame's, to blend
  std::vector<uint8_t> spun;  // per pair: its model's axes turned too far to blend (a wheel's spin), its place didn't
  std::unique_ptr<RenderBuffer> consts;  // blended constant blocks, kFrames x kSubMax parts (upload heap)
  uint8_t* consts_ptr = nullptr;
  uint64_t last_cut = UINT64_MAX - 1;  // g.frames at the last cut
  double cam_ema = 0;                  // the usual camera change a frame (median over draws, c84-c95; cut rule)
  double last_frame_ms = 0, frame_interval_ms = 0;  // when the last frame was presented, and the interval
  uint32_t calm = 0;                   // frames since smoothing came on or the last load-length frame (> 100 ms)
  uint64_t loads = 0, held_after_loads = 0;  // load-length frames, and frames held after them (600-frame line)
  double load_at_ms = 0, load_ms = 0;  // the last one, until blending resumed: when, how long
  uint32_t load_held = 0;              // (frames held since it)
  uint64_t parks = 0;                  // interp_park calls (600-frame line)
  uint64_t held = 0;                   // frames without blended pictures because the game was loading or late
  uint64_t busy = 0;                   // ... because the GPU hadn't finished the last frame's pictures yet
  uint64_t still = 0;                  // ... because the game took no step this frame (paused, or ahead)
  uint64_t overflow = 0;               // pictures whose blended constants didn't all fit kInterpConsts
  // Colour resolves the real frame wrote: kept in a copy before the in-between frames' replays and
  // put back after each, so the real picture is the last write (a later frame may sample them).
  struct Written { RenderTexture* tex; uint32_t w, h; };
  struct Saved { RenderTexture* tex; std::unique_ptr<RenderTexture> copy; uint32_t w, h; };
  std::vector<Written> written;  // this frame's
  std::vector<Saved> saved;      // their copies (kept, by texture and size)
  double pair_ms = 0;            // the last frame's pairing (CPU, game thread): counted in the budget
  double pair_sum = 0;           // (and its total, for the 600-frame line)
  RenderCommandFence* last_fence = nullptr;  // the last frame's last submission (real or blended)
  // The game thread's own budget: its work for a frame (from the last present's end to Swap) plus the
  // in-between frames' replays (CPU, measured per picture) must leave room before the next vblank.
  double swap_arrive_ms = 0, present_end_ms = 0, work_ms = 0, per_sub_ms = 1.0;
  uint64_t trimmed = 0;                // frames whose pictures were trimmed to stay within it
  double vblank_ms = 0;                // when Swap's guest vblank wait returned
  double first_draw_ms = 0;            // when this frame's recording began (begin_frame: its first command)
  double gap_sum = 0, gap_lo = 1e9;    // (from the last present's end to it: the game's own work before drawing)
  uint32_t gap_n = 0;
  double gap_last = 4.0, gap_ema = 4.0;  // (the last one, and smoothed, falling fast: the blend thread's window)
  // Statistics (every 600 frames).
  uint64_t frames = 0, shown = 0, cuts = 0, bad = 0, draws = 0, paired = 0, blended = 0, jumped = 0;
  double replay_ms = 0, work_sum = 0, work_max = 0;
  // The frame being recorded (filled by the draws and resolves; at its present it becomes cur / written, and
  // g_rec's commands become `ops`), so the blend thread can pair and replay the presented frame from cur,
  // prev, written and ops while the game thread records the next one (interp_take_frame).
  std::vector<InterpDraw> rec_cur;
  std::vector<Written> rec_written;
  std::vector<std::function<void(RenderCommandList*)>> ops;
  std::vector<RenderTexture*> tex_touched;
  std::vector<RenderBuffer*> buf_touched;
} g_interp;
constexpr uint64_t kInterpConsts = 4ull << 20;  // per frame slot and in-between picture
uint64_t g_interp_consts_most = 0;              // (the most a picture used: logged with the 600-frame line)

// The blend thread's hand-off (see interp_run_job).
struct BlendThread {
  std::mutex m;
  std::condition_variable cv;
  bool started = false, has_job = false, busy = false;
  std::atomic<bool> cancel{false};
  struct Job {
    uint32_t slot = 0, n = 0, real_k = 0, taken = 0;
    double moment = 0, lead = 0;
    RenderTexture* front = nullptr;
    RenderCommandFence* real_fence = nullptr;
    Interp::Picture pics[Interp::kPicMax];
  } job;
  // (Game thread.) A job handed off and not joined yet.
  bool handed = false;
  // Statistics: the blend thread's (written during a job, read by the game thread after the join), and the
  // game thread's waits.
  double busy_sum = 0, busy_max = 0;
  uint64_t jobs = 0, cut_short = 0, abandoned = 0;
  double wait_sum = 0, wait_max = 0;
  uint64_t waits = 0;
  double frame_wait = 0;  // (game thread) this frame's wait in blend_join, left out of its own work
  uint64_t late = 0;      // in-between pictures left out: their time came before they could be made
  uint64_t behind = 0;    // in-between pictures left out: no free shared frame, or the GPU behind
  double last_submit_ms = 0, submit_max = 0;  // (blend thread) its last replay's submit, the longest
  // Scene framebuffers replaced while a frame's replays may still set them (game thread): those of the frame
  // being recorded, and those of the frame the blend thread has (dropped once it is joined).
  std::vector<std::unique_ptr<RenderFramebuffer>> old_fbs, job_fbs;
} g_blend;

double now_ms();
void precise_wait_until(double target_ms);
// Pictures that went to the screen (Show FPS and the Frame Rate line: above 60, more than the game's frames).
std::atomic<uint64_t> g_pictures{0};
void note_picture() { g_pictures.fetch_add(1, std::memory_order_relaxed); }
// The guest vblank each Swap waits for (wait_for_vblank), as now_ms() when the SDK's vsync worker
// reported it: a frame's moment (interp_schedule), even when Swap came after it.
std::atomic<double> g_vblank_at_ms{0.0};
// gpu_native_refresh_log: game frame `seq` (g_rseq) presented at `t` (now_ms()); its GPU work ended at `gpu_end`.
void refresh_note_present(uint64_t seq, double t, double moment);
void refresh_note_gpu(uint64_t seq, double gpu_end);
uint64_t g_rseq = 0;                 // game frames with a picture (game thread)
uint64_t g_rslot_seq[8] = {};        // (each frame slot's last frame, for its GPU end timestamp)
// outrun_present_on_refreshes in use: game frames through the present thread, timed on the screen's refreshes.
bool g_refresh_pace_on = false;

// Presents at set moments on a thread of its own while Frame Rate is above 60 (all of them:
// present_to_presenter is not called from two threads): the game thread queues a frame's
// pictures with their times and goes on. The presenter shows each at once (its present uses
// sync interval 0: a newer picture replaces an older one not yet on the screen).
struct PresentQueue {
  // (wait: Vulkan, the replay that wrote readback k; queued, moment: when it was queued and its frame's
  // moment, for gpu_native_interp_late_log)
  // lead: Frame Rate's lead when it was scheduled (Vulkan: the lead each picture needed, below); due: the
  // time the lead is measured against (a picture presented again early for keep cadence: its own time).
  struct Item { double at; uint32_t k; VkFence wait; double queued = 0, moment = 0; bool real = true; float lead = -1; double due = 0; uint64_t seq = 0; };
  std::mutex mutex;
  std::condition_variable cv;
  std::deque<Item> items;
  bool started = false;  // (from then on every present goes through the thread)
  // Present spacing, logged every 1200 presents.
  double last = 0, sum = 0, sum2 = 0, lo = 1e9, hi = 0, late_sum = 0, late_hi = 0;
  double call_sum = 0, call_hi = 0;  // (how long the present itself took: present_to_presenter)
  double copy_sum = 0, copy_hi = 0;  // (Vulkan: copying a picture out of system memory, vk_copy)
  // Vulkan (no GPU timestamps here): the lead each picture needed, from when it was ready to show (its
  // replay's fence seen signalled and its pixels copied; the real one: when it was queued) - exact
  // when this thread waited for it, at most that otherwise. interp_adapt takes them (under `mutex`).
  std::vector<float> needs;
  // outrun_present_on_refreshes on Vulkan (no GPU timestamps): for each paced game frame, from its moment to
  // its pixels in a presenter buffer and its present call done (the present thread; refresh_pace_note_end
  // takes them on the game thread, under `mutex`).
  std::vector<float> paced_ends;
  uint32_t n = 0;
  // Shared frames queued or being presented (never written while so), whether the front item is
  // being presented, and pictures dropped (the thread fell behind: a later one was due already,
  // or the game thread needed its shared frame).
  int in_use[Native::Out::kOutMax] = {};
  bool busy = false;
  uint64_t dropped = 0;
  uint64_t starved = 0;  // pictures shown although behind, as none was shown for 50 ms
  std::atomic<uint64_t> dropped_total{0};  // (read by interp_adapt: Unlimited)
  bool active = false;  // pictures go through it now (game thread only; Frame Rate on, or its last ones queued)
  // Pictures whose GPU work wasn't finished when their time came (Frame Rate's lead learns from it).
  std::atomic<uint64_t> gpu_late{0};
  uint64_t gpu_late_logged = 0;
  // g_vk_async: fences of the present thread's own, one per queued picture, signalled by an empty
  // submit after the picture's GPU work (never a frame slot's fence: the game thread waits on and
  // resets those when it reuses the slot, which raced the present thread's wait). `free`: reset,
  // ready; `dropped`: their picture was dropped before the present thread waited (reset once signalled).
  std::vector<VkFence> fences_free, fences_dropped;
  uint32_t fences_made = 0;
  // (The present thread's own time, logged with the presents line: waiting for the GPU, waiting for a
  // presenter buffer, the copy into it.)
  double gpu_wait_sum = 0, gpu_wait_hi = 0, stage_wait_sum = 0, stage_wait_hi = 0;
  uint32_t timed = 0;
  // The spacing Frame Rate asks for (set by the game thread each frame) and the presents since the
  // last line that came 2 and 3 times that or more after the one before (a VRR screen's late refreshes).
  std::atomic<double> spacing{0.0};
  uint32_t gaps2 = 0, gaps3 = 0;
} g_pq;
void present_to_presenter(uint32_t k);
bool vk_copy(uint32_t k);
uint32_t g_vk_size[Native::Out::kOutMax][2] = {};  // (Vulkan: each picture's size as it goes to the presenter)
void vk_present_slot(uint32_t k, uint32_t slot);
VkFence g_vk_wait[Native::Out::kOutMax] = {};  // Vulkan: the picture in readback k is done once this signals
// g_vk_async: a fence of the present thread's, signalled once the work submitted on the queue so far is done
// (an empty submit: a fence signal covers everything submitted before it). Game thread; never waits.
VkFence vk_picture_fence() {
  auto* dev = static_cast<VulkanDevice*>(g.device.get());
  VkFence f = VK_NULL_HANDLE;
  {
    std::lock_guard<std::mutex> lock(g_pq.mutex);
    if (!g_pq.fences_free.empty()) {
      f = g_pq.fences_free.back();
      g_pq.fences_free.pop_back();
    } else {
      for (size_t i = 0; i < g_pq.fences_dropped.size(); ++i)
        if (vkGetFenceStatus(dev->vk, g_pq.fences_dropped[i]) == VK_SUCCESS) {
          f = g_pq.fences_dropped[i];
          g_pq.fences_dropped.erase(g_pq.fences_dropped.begin() + ptrdiff_t(i));
          vkResetFences(dev->vk, 1, &f);
          break;
        }
    }
  }
  if (!f) {
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (vkCreateFence(dev->vk, &fi, nullptr, &f) != VK_SUCCESS) return VK_NULL_HANDLE;
    ++g_pq.fences_made;
  }
  auto* q = static_cast<VulkanCommandQueue*>(g.queue.get());
  VkResult r;
  {
    const std::scoped_lock queue_lock(*q->queue->mutex);
    r = vkQueueSubmit(q->queue->vk, 0, nullptr, f);
  }
  if (r != VK_SUCCESS) {
    std::lock_guard<std::mutex> lock(g_pq.mutex);
    g_pq.fences_free.push_back(f);
    return VK_NULL_HANDLE;
  }
  return f;
}
// A queued picture's fence nobody will wait on (its picture dropped; under g_pq.mutex).
inline void vk_fence_dropped(VkFence f) {
  if (g_vk_async && f) g_pq.fences_dropped.push_back(f);
}
// gpu_native_interp_late_log: a line for a picture whose GPU work wasn't done at its time, with when it
// was due, queued, shown and done from its frame's moment (Direct3D 12: waits here, after its present,
// up to 30 ms for that work; Vulkan: `gpu_done` is when its fence was seen signalled).
void log_late_picture(const PresentQueue::Item& it, double shown, double gpu_done) {
  static std::atomic<int32_t> logged{0};
  if (logged.fetch_add(1, std::memory_order_relaxed) >= REXCVAR_GET(gpu_native_interp_late_log)) return;
#if OUTRUN_D3D12
  if (!g_vulkan && g.out.ready) {
    static HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    const uint64_t want = g.out.tex_ready[it.k];
    if (ev && g.out.ready->GetCompletedValue() < want && SUCCEEDED(g.out.ready->SetEventOnCompletion(want, ev)))
      WaitForSingleObject(ev, 30);
    gpu_done = now_ms();
  }
#endif
  const double m = it.moment > 0 ? it.moment : it.queued;
  REXKRNL_INFO("ORNATIVE late picture: {} (k {}), from its frame's moment: due {:.2f} ms, queued {:.2f}, shown {:.2f}, "
               "GPU work done {:.2f} (queue lag {})",
               it.real ? "real" : "blended", it.k, it.at - m, it.queued - m, shown - m, gpu_done - m,
#if OUTRUN_D3D12
               !g_vulkan && g.out.ready ? int64_t(g.out.ready_value) - int64_t(g.out.ready->GetCompletedValue()) : 0
#else
               0
#endif
  );
}
void present_thread_main() {
#if defined(_WIN32)
  SetThreadDescription(GetCurrentThread(), L"OutRun Plume presents");
#endif
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
  for (;;) {
    PresentQueue::Item it;
    {
      std::unique_lock<std::mutex> lock(g_pq.mutex);
      g_pq.cv.wait(lock, [] { return !g_pq.items.empty(); });
      it = g_pq.items.front();
      g_pq.busy = true;
    }
    bool late_gpu = false;
    double vk_done = 0, vk_copy_ms = -1, need = -1e9, gpu_wait = -1, vk_ready = 0;
    uint32_t vk_slot = UINT32_MAX;  // (g_vk_async: the presenter buffer holding this picture's pixels)
    if (it.wait || (g_vk_async && g_vulkan)) {
      // Vulkan: an in-between picture (g_vk_async: any picture): its GPU work, then its pixels into a
      // presenter buffer. (Timed pictures only count as late: at 60, `at` is when it was queued.)
      VkDevice dev = static_cast<VulkanDevice*>(g.device.get())->vk;
      const double t_wait = now_ms();
      if (it.wait) {
        late_gpu = it.at > 0 && it.lead >= 0 && vkGetFenceStatus(dev, it.wait) != VK_SUCCESS && now_ms() > it.at - 1.0;
        vkWaitForFences(dev, 1, &it.wait, VK_TRUE, UINT64_MAX);
        if (g_vk_async) {
          vkResetFences(dev, 1, &it.wait);
          std::lock_guard<std::mutex> lock(g_pq.mutex);
          g_pq.fences_free.push_back(it.wait);
        }
      }
      vk_done = now_ms();
      gpu_wait = vk_done - t_wait;
      double stage_wait = 0;
      if (g_vk_async) {
        Native::Out& o = g.out;
        if (uint8_t* dst = outrun::native_vk::StagingAny(&vk_slot, &stage_wait); dst && o.readback_ptr[it.k])
          std::memcpy(dst, o.readback_ptr[it.k],
                      size_t(g_vk_size[it.k][0] ? g_vk_size[it.k][0] : g_scene_w) *
                          (g_vk_size[it.k][1] ? g_vk_size[it.k][1] : g_scene_h) * 4);
        else if (vk_slot != UINT32_MAX) {
          outrun::native_vk::Unreserve(vk_slot);
          vk_slot = UINT32_MAX;
        }
      } else {
        vk_copy(it.k);
      }
      const double ready = now_ms();
      vk_ready = ready;
      vk_copy_ms = ready - vk_done;
      if (g_vk_async) {
        g_pq.gpu_wait_sum += gpu_wait;
        g_pq.gpu_wait_hi = std::max(g_pq.gpu_wait_hi, gpu_wait);
        g_pq.stage_wait_sum += stage_wait;
        g_pq.stage_wait_hi = std::max(g_pq.stage_wait_hi, stage_wait);
        ++g_pq.timed;
      }
      late_gpu = late_gpu || (it.at > 0 && it.lead >= 0 && ready > it.at + 0.5);  // (the copy out of system memory included)
      // (A picture presented twice, keep cadence: measured by the first, which waits for its GPU work.)
      if (it.at > 0 && it.lead >= 0 && (it.wait || !g_vk_async)) need = ready - (it.due - it.lead);
    } else if (g_vulkan && it.at > 0 && it.lead >= 0) {
      need = it.queued - (it.at - it.lead);
    }
    precise_wait_until(it.at);
    const double t = now_ms();
    bool skip = false;
    {
      std::lock_guard<std::mutex> lock(g_pq.mutex);
      // Behind (the presenter or the system held this thread up): the next picture is due already,
      // so this one would only be on screen for a moment - shown is the newer one.
      if (g_pq.items.size() > 1 && g_pq.items[1].at > 0 && g_pq.items[1].at <= t) skip = true;
      // (Vulkan: only for a next picture whose GPU work is done. One still drawing would be shown
      // later than this one can be, so with the GPU slower than the frames every picture went.)
      if (skip && g_vulkan && g_pq.items[1].wait) {
        VkDevice dev = static_cast<VulkanDevice*>(g.device.get())->vk;
        if (vkGetFenceStatus(dev, g_pq.items[1].wait) != VK_SUCCESS) skip = false;
      }
      if (const double gap = REXCVAR_GET(gpu_native_interp_show_gap); gap > 0 && g_pq.last > 0 && t - g_pq.last < gap)
        skip = skip || g_pq.items.size() > 1;
      // Never behind for good: when the GPU is slower than the frames (a weak integrated GPU at
      // Render Scale 2x/3x), every picture's GPU work ends after the next one is due, so each was
      // dropped for the next and the window kept its last picture while the game ran on. One shown
      // at least every 50 ms.
      if (skip && g_pq.last > 0 && t - g_pq.last > 50.0) {
        skip = false;
        if (g_pq.starved++ == 0)
          REXKRNL_INFO("ORNATIVE presents: the GPU is slower than the frames ({:.0f} ms since the last picture); "
                       "showing pictures that are behind", t - g_pq.last);
      }
    }
    if (g_vk_async && vk_slot == UINT32_MAX) skip = true;  // (its pixels didn't reach a presenter buffer)
    if (skip && vk_slot != UINT32_MAX) outrun::native_vk::Unreserve(vk_slot);
    if (!skip) {
#if OUTRUN_D3D12
      if (!g_vulkan && g.out.ready && g.out.ready->GetCompletedValue() < g.out.tex_ready[it.k]) late_gpu = true;
#endif
      if (late_gpu) g_pq.gpu_late.fetch_add(1, std::memory_order_relaxed);
      if (REXCVAR_GET(gpu_native_refresh_log) > 0 && it.real && it.seq) refresh_note_present(it.seq, t, it.moment);
      if (g_vk_async) vk_present_slot(it.k, vk_slot);
      else present_to_presenter(it.k);
      note_picture();
      const double call = now_ms() - t;
      // (Vulkan, a game frame paced by outrun_present_on_refreshes (it has its moment): when it could have been
      // shown at the earliest - its pixels ready and the present call's time - for the pacing's lead.)
      if (g_vk_async && it.real && it.seq && it.moment > 0 && it.lead < 0 && vk_ready > 0) {
        std::lock_guard<std::mutex> lock(g_pq.mutex);
        if (g_pq.paced_ends.size() < 256) g_pq.paced_ends.push_back(float(vk_ready + call - it.moment));
      }
      g_pq.call_sum += call;
      g_pq.call_hi = std::max(g_pq.call_hi, call);
      if (late_gpu && REXCVAR_GET(gpu_native_interp_late_log) > 0) log_late_picture(it, t, vk_done);
    }
    {
      std::lock_guard<std::mutex> lock(g_pq.mutex);
      g_pq.items.pop_front();
      --g_pq.in_use[it.k];
      g_pq.busy = false;
      if (need > -50.0 && need < 100.0 && g_pq.needs.size() < 4096) g_pq.needs.push_back(float(need));
      if (vk_copy_ms >= 0) {
        g_pq.copy_sum += vk_copy_ms;
        g_pq.copy_hi = std::max(g_pq.copy_hi, vk_copy_ms);
      }
      if (skip) {
        ++g_pq.dropped;
        ++g_pq.dropped_total;
      } else if (g_pq.last > 0 && t - g_pq.last < 100.0) {
        const double iv = t - g_pq.last, late = it.at > 0 ? std::max(0.0, t - it.at) : 0.0;
        if (const double sp = g_pq.spacing.load(std::memory_order_relaxed); sp > 0) {
          g_pq.gaps2 += iv >= sp * 2.0 - 0.5 ? 1 : 0;
          g_pq.gaps3 += iv >= sp * 3.0 - 0.5 ? 1 : 0;
        }
        g_pq.sum += iv;
        g_pq.sum2 += iv * iv;
        g_pq.lo = std::min(g_pq.lo, iv);
        g_pq.hi = std::max(g_pq.hi, iv);
        g_pq.late_sum += late;
        g_pq.late_hi = std::max(g_pq.late_hi, late);
        if (++g_pq.n == 1200) {
          const double mean = g_pq.sum / g_pq.n;
          const uint64_t gl = g_pq.gpu_late.load(std::memory_order_relaxed);
          REXKRNL_INFO("ORNATIVE presents: {} spaced {:.2f} ms on average (sd {:.2f}, {:.2f}-{:.2f}) = {:.1f} a second; "
                       "{} gaps of twice the asked {:.2f} ms or more ({} of three times); "
                       "{:.2f} ms after their moment on average, {:.2f} at most; {} dropped (behind), {} GPU work not "
                       "done at their moment; a present took {:.2f} ms on average, {:.2f} at most{}",
                       g_pq.n, mean, std::sqrt(std::max(0.0, g_pq.sum2 / g_pq.n - mean * mean)), g_pq.lo, g_pq.hi,
                       mean > 0 ? 1000.0 / mean : 0.0, g_pq.gaps2, g_pq.spacing.load(std::memory_order_relaxed),
                       g_pq.gaps3, g_pq.late_sum / g_pq.n, g_pq.late_hi, g_pq.dropped,
                       gl - g_pq.gpu_late_logged, g_pq.call_sum / g_pq.n, g_pq.call_hi,
                       g_vulkan ? fmt::format("; a copy out of system memory {:.2f} ms on average, {:.2f} at most{}",
                                              g_pq.copy_sum / g_pq.n, g_pq.copy_hi,
                                              g_vk_async && g_pq.timed
                                                  ? fmt::format(" (waiting for a presenter buffer {:.2f}, {:.2f} at "
                                                                "most); waiting for the GPU {:.2f} ms on average, "
                                                                "{:.2f} at most; {} fences",
                                                                g_pq.stage_wait_sum / g_pq.timed, g_pq.stage_wait_hi,
                                                                g_pq.gpu_wait_sum / g_pq.timed, g_pq.gpu_wait_hi,
                                                                g_pq.fences_made)
                                                  : std::string())
                                : std::string());
          g_pq.call_sum = g_pq.call_hi = g_pq.copy_sum = g_pq.copy_hi = 0;
          g_pq.gpu_wait_sum = g_pq.gpu_wait_hi = g_pq.stage_wait_sum = g_pq.stage_wait_hi = 0;
          g_pq.timed = 0;
          g_pq.gaps2 = g_pq.gaps3 = 0;
          g_pq.gpu_late_logged = gl;
          g_pq.sum = g_pq.sum2 = g_pq.late_sum = g_pq.late_hi = g_pq.hi = 0;
          g_pq.lo = 1e9;
          g_pq.n = 0;
          g_pq.dropped = 0;
        }
      }
      if (!skip) g_pq.last = t;
    }
    g_pq.cv.notify_all();
  }
}
void present_at(double at, uint32_t k, double moment = 0, bool real = true, float lead = -1, double due = 0,
                uint64_t seq = 0) {
  {
    std::lock_guard<std::mutex> lock(g_pq.mutex);
    if (!g_pq.started) {
      g_pq.started = true;
      std::thread(present_thread_main).detach();
    }
    g_pq.items.push_back({at, k, g_vulkan ? g_vk_wait[k] : VK_NULL_HANDLE, now_ms(), moment, real, lead, due > 0 ? due : at, seq});
    if (g_vulkan) g_vk_wait[k] = VK_NULL_HANDLE;
    ++g_pq.in_use[k];
  }
  g_pq.cv.notify_all();
}
// A shared frame no queued or showing picture uses, from start on and not in `taken`. If every one
// is in use, the oldest picture still waiting gives up its frame (it is dropped): the game thread
// never waits for the presenter. Only if that finds none either (all taken this frame) it waits.
uint32_t free_frame(uint32_t start, uint32_t taken, bool wait = true) {
  std::unique_lock<std::mutex> lock(g_pq.mutex);
  const uint32_t count = g.out.count;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t k = (start + i) % count;
    if (g_pq.in_use[k] == 0 && !(taken & (1u << k))) return k;
  }
  for (size_t j = g_pq.busy ? 1 : 0; j < g_pq.items.size(); ++j) {
    const uint32_t k = g_pq.items[j].k;
    if (taken & (1u << k)) continue;
    vk_fence_dropped(g_pq.items[j].wait);
    g_pq.items.erase(g_pq.items.begin() + ptrdiff_t(j));
    ++g_pq.dropped;
    ++g_pq.dropped_total;
    if (--g_pq.in_use[k] == 0) {
      if (g_vulkan) {
        vk_fence_dropped(g_vk_wait[k]);
        g_vk_wait[k] = VK_NULL_HANDLE;
      }
      return k;
    }
    --j;
  }
  if (!wait) return UINT32_MAX;  // (the blend thread: none free now, the picture is left out)
  for (int round = 0; round < 2; ++round) {
    g_pq.cv.wait_for(lock, std::chrono::milliseconds(50));
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t k = (start + i) % count;
      if (g_pq.in_use[k] == 0 && !(taken & (1u << k))) return k;
    }
  }
  return start % count;
}
// Whether this frame's pictures go through the present thread: while Frame Rate is above 60 (Vulkan with
// g_vk_async: always); once it's back at 60 and the thread has shown what it had, back to the path from
// before it (presented from the game thread, 3 shared frames and presenter lists in turn).
bool present_via_thread() {
  Native::Out& o = g.out;
  if (g_interp.on || g_vk_async || g_refresh_pace_on) {
    if (!g_pq.active) {
      g_pq.active = true;
      o.ring = Native::Out::kOutMax;
    }
    return true;
  }
  if (!g_pq.active) return false;
  std::lock_guard<std::mutex> lock(g_pq.mutex);
  if (!g_pq.items.empty() || g_pq.busy) return true;
  g_pq.active = false;
  o.ring = 3;
  o.next %= 3;
  o.next_list %= 3;
  REXKRNL_INFO("ORNATIVE frame rate back to the game's own: pictures presented as before");
  return false;
}

// Vulkan passes a draw's three constant blocks as device addresses in push constants.
void RecList::setGraphicsPushConstants(uint32_t r, const void* data, uint32_t off, uint32_t size) {
  real->setGraphicsPushConstants(r, data, off, size);
  if (!rec) return;
  if (g_interp.next_pending && size >= 24) {
    std::memcpy(g_interp.next.push, data, 24);
    g_interp.next.op = uint32_t(ops.size());
    g_interp.rec_cur.push_back(std::move(g_interp.next));
    g_interp.next = {};
    g_interp.next_pending = false;
  }
  std::vector<uint8_t> v(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
  ops.emplace_back([=, v = std::move(v)](RenderCommandList* l) { l->setGraphicsPushConstants(r, v.data(), off, size); });
}

void RecList::setGraphicsRootDescriptor(RenderBufferReference ref, uint32_t i) {
  real->setGraphicsRootDescriptor(ref, i);
  if (!rec) return;
  if (i == 0 && g_interp.next_pending) {  // a draw's vertex constants: remember where
    g_interp.next.op = uint32_t(ops.size());
    g_interp.rec_cur.push_back(std::move(g_interp.next));
    g_interp.next = {};
    g_interp.next_pending = false;
  }
  ops.emplace_back([=](RenderCommandList* l) { l->setGraphicsRootDescriptor(ref, i); });
}

// Occlusion queries (see query_begin): per guest query object, the last result.
constexpr uint32_t kMaxQueries = 512;
struct Occlusion {
#if OUTRUN_D3D12
  ID3D12QueryHeap* heap = nullptr;
  ID3D12Resource* readback = nullptr;
#else
  void* heap = nullptr;
  void* readback = nullptr;
#endif
  const uint64_t* mapped = nullptr;
  bool failed = false;
  std::unordered_map<uint32_t, uint32_t> slot_of;  // guest query object -> slot
  // Per slot: the last finished result in guest samples (UINT32_MAX: none yet).
  // OutRun's sun glare scales with the count (0x820EA36C: up to 1280x720x4),
  // so host samples are scaled to the 360's 4x scene at 1280x720 (factor).
  std::vector<uint32_t> samples;
  std::vector<float> factor;
  std::vector<uint32_t> owner;                     // per slot: its guest query object
  uint32_t next_reuse = 0;                         // slots handed on round-robin once all are taken
  std::vector<uint32_t> ended[kFrames];            // per frame slot: query slots resolved in it
  int32_t open = -1;                               // slot begun in the list being recorded
  uint32_t begins = 0, reads = 0;
  // Vulkan: a query must be reset before each use and begin and end inside one
  // render pass instance. Each begin takes the next index of its frame slot's
  // range (reset when the frame starts); the query itself begins at the next
  // draw, inside the pass, and ends at the game's end or when the pass ends.
  VkQueryPool vk_pool = VK_NULL_HANDLE;
  uint32_t vk_next[kFrames] = {};
  bool vk_reset[kFrames] = {};
  uint32_t vk_index = 0;
  bool vk_begun = false;
  std::vector<std::pair<uint32_t, int32_t>> vk_ended[kFrames];  // (query slot, pool index; -1: no draws, 0 samples)
} g_occ;

// Test flight recorder (gpu_native_trace_new_resolves): every frame is traced
// into a ring of the last 1500 lines, written to the log when a new resolve
// destination appears (so the frames that led up to it can be read).
std::deque<std::string> g_trace_ring;
inline bool recording_trace() { return REXCVAR_GET(gpu_native_trace_new_resolves); }
inline bool tracing() {
  if (recording_trace()) return true;
  const int32_t f = REXCVAR_GET(gpu_native_trace_frame);
  return f > 0 && g.frames + 1 >= uint64_t(f) && g.frames + 1 < uint64_t(f) + uint64_t(std::max(1, REXCVAR_GET(gpu_native_trace_count)));
}
// Player marks (F8, player_log.cpp): the next frame traced into a file
// beside the log instead of into it. Requested from the game thread, opened
// and closed by present_frame on the GPU thread.
std::mutex g_mark_trace_mutex;
std::string g_mark_trace_request;            // path asked for (empty: none)
std::FILE* g_mark_trace_file = nullptr;
std::string g_mark_trace_path;
uint64_t g_mark_trace_frame = 0, g_mark_trace_bytes = 0;
uint32_t g_mark_trace_lines = 0, g_mark_trace_draws = 0;
constexpr uint64_t kMarkTraceCap = 8u << 20;  // bytes; the rest of a frame is cut
void trace_line(std::string s) {
  if (g_mark_trace_file) {
    if (g_mark_trace_bytes < kMarkTraceCap) {
      s += char(10);
      std::fwrite(s.data(), 1, s.size(), g_mark_trace_file);
      g_mark_trace_bytes += s.size();
      ++g_mark_trace_lines;
      if (s.rfind("draw#", 0) == 0) ++g_mark_trace_draws;
    }
    return;
  }
  if (!recording_trace()) { REXKRNL_INFO("ORNATIVE trace {}", s); return; }
  g_trace_ring.push_back(std::move(s));
  if (g_trace_ring.size() > 12000) g_trace_ring.pop_front();
}
void dump_trace_ring(const char* why) {
  REXKRNL_INFO("ORNATIVE flight recorder ({}): {} lines", why, g_trace_ring.size());
  for (const std::string& s : g_trace_ring) REXKRNL_INFO("ORNATIVE rec {}", s);
  g_trace_ring.clear();
}
#define NTRACE(...) do { if (tracing()) trace_line(fmt::format(__VA_ARGS__)); } while (0)

struct Stream {
  uint32_t vb = 0, offset = 0, stride = 0;
};
Stream g_streams[16];
uint32_t g_textures[32];                                   // guest texture per sampler
std::atomic<uint32_t> g_clear_color{0xFF000000u};
uint32_t g_spec_bits = 2;
uint32_t g_vs_cb_bytes = 4096, g_ps_cb_bytes = 3584;  // what the current draw's shaders read  // shared c17.y: bit 0 R11G11B10 normals, bit 1 alpha test

std::wstring exe_dir() {
  wchar_t path[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
  std::wstring s(path, path + n);
  const size_t slash = s.find_last_of(L"\\/");
  return slash == std::wstring::npos ? L"." : s.substr(0, slash);
}

void flush_mid_frame();
void warm_pipelines();
uint32_t alloc_texture_slot();
void close_open_query();
void harvest_queries(uint32_t s);
void refl_harvest_time(uint32_t s);
void begin_vulkan_query();
void reset_vulkan_queries();

// Makes room for `size` more bytes of upload data, submitting the frame so far
// and waiting for it if the ring is too full. Only call it where no command
// state for the current draw has been recorded yet (the start of a draw, or a
// texture upload done before the draw's own allocations).
void ensure_room(uint64_t size) {
  if (g.upload_used + size + 4096 > kSlotUpload || g.const_used + 16384 > kSlotConsts) flush_mid_frame();
}

uint64_t const_alloc(uint64_t size) {
  const uint64_t off = (g.const_used + 255) & ~255ull;
  if (off + size > kSlotConsts) return UINT64_MAX;
  g.const_used = off + size;
  g.const_peak = std::max(g.const_peak, g.const_used);
  return off;
}

void blend_join(double may_wait_ms);
// Submits the current slot's list, preceded by the copy of this submission's
// constants into the GPU-local constant buffer.
void submit_frame_lists(RenderCommandSemaphore** waits, uint32_t wait_count, RenderCommandSemaphore** signals,
                        uint32_t signal_count) {
  // (Frame Rate's blend thread: the last frame's replays go to the GPU before this list.)
  if (g_blend.handed) blend_join(0);
  const RenderCommandList* lists[2];
  uint32_t n = 0;
  if (g.const_used || !g.cache_fills.empty()) {
    RenderCommandList* c = g.const_lists[g.slot].get();
    RenderBuffer* dst = g.const_gpu[g.slot].get();
    c->begin();
    if (g.timestamps) c->writeTimestamp(g.timestamps.get(), 2 * kFrames + g.slot);
    if (g.const_used) {
      c->barriers(RenderBarrierStage::COPY, RenderBufferBarrier(dst, RenderBufferAccess::WRITE));
      c->copyBufferRegion(RenderBufferReference(dst, 0), RenderBufferReference(g.const_upload.get(), g.slot * kSlotConsts),
                          g.const_used);
      c->barriers(RenderBarrierStage::GRAPHICS, RenderBufferBarrier(dst, RenderBufferAccess::READ));
    }
    if (!g.cache_fills.empty()) {  // (cache_fill_first) each pool buffer once to copy, all copies, back to read
      static thread_local std::vector<RenderBufferBarrier> bars;
      bars.clear();
      for (const auto& f : g.cache_fills)
        if (std::none_of(bars.begin(), bars.end(), [&](const RenderBufferBarrier& b) { return b.buffer == f.dst; }))
          bars.push_back(RenderBufferBarrier(f.dst, RenderBufferAccess::WRITE));
      c->barriers(RenderBarrierStage::COPY, bars.data(), uint32_t(bars.size()));
      for (const auto& f : g.cache_fills)
        c->copyBufferRegion(RenderBufferReference(f.dst, f.dst_off), RenderBufferReference(g.upload.get(), f.src_off),
                            f.bytes);
      for (auto& b : bars) b.accessBits = RenderBufferAccess::READ;
      c->barriers(RenderBarrierStage::GRAPHICS, bars.data(), uint32_t(bars.size()));
      g.cache_fills_total += g.cache_fills.size();
      g.cache_fills.clear();
    }
    c->end();
    lists[n++] = c;
  }
  lists[n++] = real_cmd();
#if OUTRUN_D3D12
  // GPU hang diagnostics test (gpu_native_test_remove_device): the queue first waits for a fence nothing
  // signals (as a hung GPU would leave it), so this frame's lists are in flight when the device goes.
  if (!g_vulkan && outrun::gpu_hang::TakeNativeTestRemoval()) {
    ID3D12Device5* dev = static_cast<D3D12Device*>(g.device.get())->d3d;
    ID3D12Fence* never = nullptr;
    if (SUCCEEDED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&never))))
      static_cast<D3D12CommandQueue*>(g.queue.get())->d3d->Wait(never, 1);
    g.queue->executeCommandLists(lists, n, waits, wait_count, signals, signal_count, g.fence);
    REXKRNL_WARN("GPU hang watch test: removing the device with frame {} queued (entries up to #{})", g.frames + 1,
                 g_hang.seq.load());
    dev->RemoveDevice();
    return;
  }
#endif
  g.queue->executeCommandLists(lists, n, waits, wait_count, signals, signal_count, g.fence);
}

double now_ms() {
  static LARGE_INTEGER freq{};
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return double(t.QuadPart) * 1000.0 / double(freq.QuadPart);
}

// The per-draw section timers only feed the frame_stats / long frame log: with
// gpu_native_frame_stats off (or gpu_native_long_frame_ms >= 1000) they read no
// clock (~10 reads a draw, ~1000 draws a frame were ~2.5% of the game thread on
// the Steam Deck). Set once a frame.
bool g_prof_draws = false;
inline double prof_ms() { return g_prof_draws ? now_ms() : 0.0; }
// gpu_native_trust_static: whether a draw may take a cached buffer's content as unchanged without hashing it.
// The key spreads the checks over the frames.
inline bool trust_static(bool has_buffer, uint32_t stable, uint64_t key) {
  const uint32_t every = uint32_t(std::max(0, REXCVAR_GET(gpu_native_trust_static)));
  return every > 1 && has_buffer && stable >= 30 && (g.frames + key) % every != 0;
}

GpuAlloc pool_alloc_impl(BufferPool& pool, uint64_t size);
GpuAlloc pool_alloc(BufferPool& pool, uint64_t size) {
  const double t0 = prof_ms();
  const GpuAlloc a = pool_alloc_impl(pool, size);
  g.alloc_ms += prof_ms() - t0;
  return a;
}

GpuAlloc pool_alloc_impl(BufferPool& pool, uint64_t size) {
  uint32_t cls = 0;
  while (cls + 1 < kSizeClasses && class_bytes(cls) < size) ++cls;
  if (!pool.free_lists[cls].empty()) {
    const GpuAlloc a = pool.free_lists[cls].back();
    pool.free_lists[cls].pop_back();
    return a;
  }
  const uint64_t bytes = class_bytes(cls);
  if (bytes > pool.chunk) {  // larger than a chunk: a buffer of its own
    pool.chunks.insert(pool.chunks.begin(), g.device->createBuffer(RenderBufferDesc::DefaultBuffer(bytes, pool.flags)));
    return GpuAlloc{pool.chunks.front().get(), 0, cls};
  }
  if (pool.bump == UINT64_MAX || pool.bump + bytes > pool.chunk) {
    pool.chunks.push_back(g.device->createBuffer(RenderBufferDesc::DefaultBuffer(pool.chunk, pool.flags)));
    pool.bump = 0;
  }
  const GpuAlloc a{pool.chunks.back().get(), pool.bump, cls};
  pool.bump += bytes;
  return a;
}

// Back to its pool's free list once no frame in flight can use it.
void retire(BufferPool& pool, GpuAlloc& a) {
  if (!a) return;
  g.retired.push_back({g.frames, &pool, a});
  a = GpuAlloc{};
}

uint64_t upload_alloc(uint64_t size, uint64_t align = 256) {
  uint64_t off = (g.upload_used + align - 1) & ~(align - 1);
  if (off + size > kSlotUpload) return UINT64_MAX;
  g.upload_used = off + size;
  g.upload_peak = std::max(g.upload_peak, g.upload_used);
  return g.slot * kSlotUpload + off;
}


// Issue #12 workarounds (gpu_native_depth_copy_intel, gpu_native_cache_fill_first).
bool depth_copy_on() {
  return REXCVAR_GET(gpu_native_depth_copy) && (!g.intel_igpu || REXCVAR_GET(gpu_native_depth_copy_intel));
}
bool cache_fill_first() {
  const int32_t v = REXCVAR_GET(gpu_native_cache_fill_first);
  return v > 0 || (v < 0 && g.intel_igpu);
}

// A vertex/index cache fill from the upload ring: between draws on the frame list, or (cache_fill_first)
// in the list submitted just before it. Callers fill only regions no earlier draw of this submission read
// (a new allocation when filling first), so moving the copy ahead changes nothing drawn.
void cache_fill(RenderBuffer* dst, uint64_t dst_off, uint64_t src_off, uint64_t bytes) {
  if (cache_fill_first()) {
    g.cache_fills.push_back({dst, dst_off, src_off, bytes});
    return;
  }
  g.cmd->barriers(RenderBarrierStage::COPY, RenderBufferBarrier(dst, RenderBufferAccess::WRITE));
  hang_op(kHangCopyBuffer), g.cmd->copyBufferRegion(RenderBufferReference(dst, dst_off),
                                                    RenderBufferReference(g.upload.get(), src_off), bytes);
  g.cmd->barriers(RenderBarrierStage::GRAPHICS, RenderBufferBarrier(dst, RenderBufferAccess::READ));
}

// D3D12 debug layer (gpu_native_debug_layer): messages are copied to the game log.
void drain_debug_messages(const char* where) {
#if !OUTRUN_D3D12
  (void)where;
}
#else
  if (!REXCVAR_GET(gpu_native_debug_layer) || !g.device || g_vulkan) return;
  auto* dev = static_cast<D3D12Device*>(g.device.get())->d3d;
  ID3D12InfoQueue* q = nullptr;
  if (FAILED(dev->QueryInterface(IID_PPV_ARGS(&q)))) return;
  const UINT64 n = q->GetNumStoredMessages();
  for (UINT64 i = 0; i < n && i < 20; ++i) {
    SIZE_T len = 0;
    q->GetMessage(i, nullptr, &len);
    std::vector<uint8_t> buf(len);
    auto* m = reinterpret_cast<D3D12_MESSAGE*>(buf.data());
    if (SUCCEEDED(q->GetMessage(i, m, &len)) && m->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
      REXKRNL_WARN("ORNATIVE d3d12 ({}): {}", where, std::string(m->pDescription, m->DescriptionByteLength));
  }
  q->ClearStoredMessages();
  q->Release();
  rex::FlushLogging();
}
#endif

#if OUTRUN_D3D12
rex::ui::d3d12::D3D12Provider* sdk_provider() {
  auto* ks = rex::system::kernel_state();
  auto* rt = ks ? ks->emulator() : nullptr;
  auto* gs = rt ? rt->graphics_system() : nullptr;
  if (!gs || !gs->presenter() || !gs->provider()) return nullptr;
  // Perfect Dark keeps the SDK's Xenos graphics system; OnPreSetup forces gpu = d3d12.
  return dynamic_cast<rex::ui::d3d12::D3D12Provider*>(gs->provider());
}
#endif  // OUTRUN_D3D12

// The presenter's adapter by name, so Plume opens its device on the same GPU
// (shared textures only work within one adapter).
#if OUTRUN_D3D12
std::string sdk_adapter_name() {
  auto* provider = sdk_provider();
  if (!provider) return {};
  IDXGIFactory4* factory = nullptr;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return {};
  std::string name;
  IDXGIAdapter1* adapter = nullptr;
  if (SUCCEEDED(factory->EnumAdapterByLuid(provider->GetDevice()->GetAdapterLuid(), IID_PPV_ARGS(&adapter)))) {
    DXGI_ADAPTER_DESC1 desc{};
    if (SUCCEEDED(adapter->GetDesc1(&desc))) {
      char utf8[256] = {};
      WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, utf8, sizeof(utf8) - 1, nullptr, nullptr);
      name = utf8;
    }
    adapter->Release();
  }
  factory->Release();
  return name;
}
#endif  // OUTRUN_D3D12

// The renderer's API follows the SDK presenter's: decided once a presenter
// exists, before the first shader is translated (SPIR-V for Vulkan).
void choose_api() {
  static bool chosen = false;
  if (chosen) return;
  if (outrun::native_vk::PresenterIsVulkan(nullptr)) g_vulkan = true;
#if OUTRUN_D3D12
  else if (sdk_provider()) g_vulkan = false;
#endif
  else return;  // no presenter yet
  chosen = true;
  outrun::native_shaders::SetSpirv(g_vulkan);
}

// The output pass on the presenter's device: converts a shared B8G8R8A8 frame
// into its R10G10B10A2 guest output, applying the gamma ramp and then Vivid
// Colours / Black Level (as the Xenos path's apply_gamma_color does). GoldenEye's
// version also drew its menu backdrop here; the bindings are kept as they were
// (t1 unused).
constexpr char kOutputShader[] = R"(
cbuffer push_consts : register(b0) {
  uint2 size;
  float uv_scale_x, uv_scale_y, uv_offset_x, uv_offset_y;
  float key_r, key_g, key_b, key_tolerance;
  uint layout_4x3;  // (here: the area downscale factor; 0 or 1 none)
  uint mode;  // 8 gamma ramp, 16 colour adjustment, 32 footer highlight
  float black_level, contrast, saturation, highlight_scale, temperature, gamma_;
  float highlight_x0, highlight_y0, highlight_x1, highlight_y1;  // output pixels
};
// The footer prompt under the mouse (menu_footer.h): a capsule in the menus'
// orange, behind the game's lettering. Only the blue strip behind the label
// takes the fill: white letters, their dark edge, key caps and pad buttons
// stay; then a dark edge like the game's own highlighted rows.
float3 footer_highlight(float3 c, float2 p, float4 r, float s) {
  const float2 centre = (r.xy + r.zw) * 0.5, extent = (r.zw - r.xy) * 0.5;
  const float radius = extent.y;
  const float2 q = abs(p - centre) - (extent - radius);
  const float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
  if (d > 1.0) return c;
  const float t = saturate((p.y - r.y) / max(r.w - r.y, 1.0));
  const float3 fill = lerp(float3(1.0, 0.80, 0.16), float3(1.0, 0.45, 0.0), t);
  const float luma = dot(c, float3(0.299, 0.587, 0.114));
  const float back = saturate((c.b - max(c.r, c.g)) * 5.0 - 0.5) * saturate((luma - 0.05) * 10.0);
  float3 o = lerp(c, fill, back);
  o = lerp(o, float3(0.03, 0.09, 0.31), saturate(d + 2.0 * s + 0.5));
  return lerp(c, o, saturate(0.5 - d));
}

Texture2D<float4> src : register(t0);
Texture2D<float4> image : register(t1);
Texture2D<float4> ramp : register(t2);  // the game's gamma ramp: 256 x 1, R/G/B tables
SamplerState image_sampler : register(s0);
RWTexture2D<float4> dst : register(u0);

[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID) {
  [branch] if (id.x >= size.x || id.y >= size.y) return;
  float3 c;
  [branch] if (layout_4x3 > 1u) {  // area downscale: the average of a factor x factor block (output_box_factor)
    c = 0.0;
    for (uint j = 0; j < layout_4x3; ++j)
      for (uint i = 0; i < layout_4x3; ++i) c += src[id.xy * layout_4x3 + uint2(i, j)].rgb;
    c /= float(layout_4x3 * layout_4x3);
  } else {
    c = src[id.xy].rgb;
  }
  [branch] if (mode & 8u) {
    uint3 i = uint3(round(saturate(c) * 255.0));
    c = float3(ramp.Load(int3(i.r, 0, 0)).r, ramp.Load(int3(i.g, 0, 0)).g, ramp.Load(int3(i.b, 0, 0)).b);
  }
  [branch] if (mode & 16u) {
    c = saturate((c - black_level) / (1.0 - black_level));
    float luma = dot(c, float3(0.299, 0.587, 0.114));
    c = luma + (c - luma) * saturation;
    c = saturate((c - 0.25) * contrast + 0.25);  // pivot on a dark grey: the game is dark
  }
  [branch] if (mode & 32u)
    c = footer_highlight(c, float2(id.xy) + 0.5, float4(highlight_x0, highlight_y0, highlight_x1, highlight_y1),
                         highlight_scale);
  dst[id.xy] = float4(c, 1.0);
}
)";

#if OUTRUN_D3D12
bool share_handle(ID3D12Device* from, ID3D12DeviceChild* object, ID3D12Device* to, REFIID iid, void** opened) {
  HANDLE h = nullptr;
  if (FAILED(from->CreateSharedHandle(object, nullptr, GENERIC_ALL, nullptr, &h))) return false;
  const bool ok = SUCCEEDED(to->OpenSharedHandle(h, iid, opened));
  CloseHandle(h);
  return ok;
}
#endif  // OUTRUN_D3D12

struct OutputConstants {  // kOutputShader's push_consts
  uint32_t size[2];
  float uv_scale[2], uv_offset[2];
  float key[3], key_tolerance;
  uint32_t layout_4x3, mode;
  float black_level, contrast, saturation, highlight_scale, temperature, gamma;
  float highlight[4];
};

// Vulkan: three readback buffers here, the output pass on the presenter's
// device (native_vk_output.h).
// Readback buffers up to `count` (3 at start; Frame Rate above 60 asks for more, interp_ensure_frames).
bool make_vk_readbacks(uint32_t count) {
  Native::Out& o = g.out;
  const uint64_t bytes = uint64_t(g_scene_w) * g_scene_h * 4;
  for (uint32_t i = o.count; i < std::min(count, Native::Out::kVkOutMax); ++i) {
    o.readback[i] = g.device->createBuffer(RenderBufferDesc::ReadbackBuffer(bytes));
    o.readback_ptr[i] = o.readback[i] ? static_cast<uint8_t*>(o.readback[i]->map()) : nullptr;
    if (!o.readback_ptr[i]) return false;
    o.count = i + 1;
  }
  return true;
}

bool setup_vulkan_output() {
  Native::Out& o = g.out;
  o.count = 0;
  // (The present thread at 60: the picture showing, the next queued, this frame's, and room for the GPU
  // or the presenter running a frame late before a queued picture has to be dropped.)
  if (!make_vk_readbacks(g_vk_async ? 5 : 3)) return false;
  if (!outrun::native_vk::Setup(g_scene_w, g_scene_h)) return false;
  o.presenter = static_cast<rex::system::IGraphicsSystem*>(rex::system::kernel_state()->emulator()->graphics_system())
                    ->presenter();
  return true;
}

#if OUTRUN_D3D12
// Shared frames up to `count` (3 at start; Frame Rate above 60 asks for more, interp_ensure_frames).
bool make_shared_frames(uint32_t count) {
  Native::Out& o = g.out;
  ID3D12Device* dev = static_cast<D3D12Device*>(g.device.get())->d3d;
  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC rd{};
  rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  rd.Width = g_scene_w;
  rd.Height = g_scene_h;
  rd.DepthOrArraySize = 1;
  rd.MipLevels = 1;
  rd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  rd.SampleDesc.Count = 1;
  for (uint32_t i = o.count; i < std::min(count, Native::Out::kOutMax); ++i) {
    if (FAILED(dev->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &rd, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                            IID_PPV_ARGS(&o.tex[i]))))
      return false;
    if (!share_handle(dev, o.tex[i], o.pdev, IID_PPV_ARGS(&o.ptex[i]))) {
      o.tex[i]->Release();
      o.tex[i] = nullptr;
      return false;
    }
    o.count = i + 1;
  }
  return true;
}
#endif  // OUTRUN_D3D12

bool setup_presenter_output() {
  if (g_vulkan) return setup_vulkan_output();
#if !OUTRUN_D3D12
  return false;
}
#else
  rex::ui::d3d12::D3D12Provider* provider = sdk_provider();
  if (!provider) return false;
  Native::Out& o = g.out;
  ID3D12Device* dev = static_cast<D3D12Device*>(g.device.get())->d3d;
  o.pdev = provider->GetDevice();
  o.pqueue = provider->GetDirectQueue();
  const LUID a = dev->GetAdapterLuid(), b = o.pdev->GetAdapterLuid();
  if (a.LowPart != b.LowPart || a.HighPart != b.HighPart) {
    REXKRNL_WARN("ORNATIVE the presenter is on another GPU: using a swap chain of our own");
    return false;
  }
  o.count = 0;
  if (!make_shared_frames(3)) return false;
  if (FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&o.ready))) ||
      !share_handle(dev, o.ready, o.pdev, IID_PPV_ARGS(&o.ready_p)) ||
      FAILED(o.pdev->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&o.done_p))) ||
      !share_handle(o.pdev, o.done_p, dev, IID_PPV_ARGS(&o.done)))
    return false;

  ID3DBlob* code = nullptr;
  ID3DBlob* errors = nullptr;
  if (FAILED(D3DCompile(kOutputShader, sizeof(kOutputShader) - 1, "pd_native_output", nullptr, nullptr, "main",
                        "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors))) {
    REXKRNL_ERROR("ORNATIVE output shader: {}",
                  errors ? std::string(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize()) : "");
    if (errors) errors->Release();
    return false;
  }
  D3D12_DESCRIPTOR_RANGE ranges[2] = {};
  ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
  ranges[0].NumDescriptors = 3;
  ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
  ranges[1].NumDescriptors = 1;
  ranges[1].OffsetInDescriptorsFromTableStart = 3;
  D3D12_ROOT_PARAMETER params[2] = {};
  params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
  params[0].Constants.Num32BitValues = sizeof(OutputConstants) / 4;
  params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
  params[1].DescriptorTable.NumDescriptorRanges = 2;
  params[1].DescriptorTable.pDescriptorRanges = ranges;
  D3D12_STATIC_SAMPLER_DESC sampler{};
  sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
  sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  sampler.MaxLOD = D3D12_FLOAT32_MAX;
  D3D12_ROOT_SIGNATURE_DESC rs{};
  rs.NumParameters = 2;
  rs.pParameters = params;
  rs.NumStaticSamplers = 1;
  rs.pStaticSamplers = &sampler;
  ID3DBlob* rs_blob = nullptr;
  bool ok = SUCCEEDED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &rs_blob, nullptr)) &&
            SUCCEEDED(o.pdev->CreateRootSignature(0, rs_blob->GetBufferPointer(), rs_blob->GetBufferSize(),
                                                  IID_PPV_ARGS(&o.root)));
  if (rs_blob) rs_blob->Release();
  if (ok) {
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd{};
    pd.pRootSignature = o.root;
    pd.CS = {code->GetBufferPointer(), code->GetBufferSize()};
    ok = SUCCEEDED(o.pdev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&o.pso)));
  }
  code->Release();
  D3D12_DESCRIPTOR_HEAP_DESC hd{};
  hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  hd.NumDescriptors = 4 * Native::Out::kOutMax;  // frame, backdrop, gamma ramp and output per command list
  hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  ok = ok && SUCCEEDED(o.pdev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&o.heap)));
  o.heap_step = o.pdev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  for (uint32_t i = 0; ok && i < Native::Out::kOutMax; ++i)
    ok = SUCCEEDED(o.pdev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&o.alloc[i])));
  ok = ok && SUCCEEDED(o.pdev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, o.alloc[0], nullptr,
                                                 IID_PPV_ARGS(&o.list))) &&
       SUCCEEDED(o.list->Close());
  if (o.list) o.list->SetName(L"OutRun hand-off list (presenter device)");
  outrun::gpu_hang::Watch(o.pdev, "SDK");
  o.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  if (!ok || !o.event) return false;
  o.presenter = static_cast<rex::system::IGraphicsSystem*>(rex::system::kernel_state()->emulator()->graphics_system())
                    ->presenter();
  return true;
}
#endif  // OUTRUN_D3D12

#if OUTRUN_D3D12
D3D12_RESOURCE_BARRIER transition(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
  D3D12_RESOURCE_BARRIER b{};
  b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  b.Transition.pResource = r;
  b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  b.Transition.StateBefore = from;
  b.Transition.StateAfter = to;
  return b;
}
#endif  // OUTRUN_D3D12

float cvar_float(const char* name, float def) {
  const std::string v = rex::cvar::GetFlagByName(name);
  return v.empty() ? def : float(std::atof(v.c_str()));
}

// The output pass's settings for this frame: the size, and Vivid Colours /
// Black Level read live from the SDK's cvars with its clamps (GetColorAdjust);
// the ramp's bit is set by the caller.
void output_constants(OutputConstants& c) {
  c = {};
  c.size[0] = g_scene_w;
  c.size[1] = g_scene_h;
  c.saturation = std::clamp(float(REXCVAR_GET(color_saturation)), 0.0f, 3.0f);
  c.contrast = std::clamp(float(REXCVAR_GET(color_contrast)), 0.5f, 2.0f);
  c.black_level = std::clamp(float(REXCVAR_GET(color_black_level)), 0.0f, 0.25f);
  if (c.saturation != 1.0f || c.contrast != 1.0f || c.black_level != 0.0f) c.mode |= 16;
  // The footer prompt under the mouse (menu_affordances.cpp): canvas to output pixels.
  const auto h = outrun::pointer::highlight.load();
  if (GetTickCount64() < h.until) {
    const float sx = g_scene_w / 1280.0f, sy = g_scene_h / 720.0f;
    c.highlight[0] = h.left * sx;
    c.highlight[1] = h.top * sy;
    c.highlight[2] = h.right * sx;
    c.highlight[3] = h.bottom * sy;
    c.highlight_scale = sy;
    c.mode |= 32;
  }
}

// The 360's D3D adjusts every gamma ramp for the display it is told about
// (VdGetCurrentDisplayGamma; the SDK reports a BT.709 HDTV) before writing it
// to the GPU: sRGB-encoded in, BT.709-encoded out. Under Xenos this is what
// turns GoldenEye's identity ramp into the darker table it shows with (entry
// 64 -> 194 of 1023); the native renderer applies the same.
uint16_t for_display(uint16_t value) {
  const double v = value / 65535.0;
  const double linear = v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
  const double out = linear < 0.018 ? 4.5 * linear : 1.099 * std::pow(linear, 0.45) - 0.099;
  return uint16_t(std::clamp(out, 0.0, 1.0) * 65535.0 + 0.5);
}

// Uploads the game's gamma ramp when it changed (recorded into `list`; list
// slot `a` owns the upload buffer). Returns whether the ramp texture exists.
#if OUTRUN_D3D12
bool update_gamma_ramp(ID3D12GraphicsCommandList* list, uint32_t a) {
  Native::Out& o = g.out;
  // Never set by the game (Perfect Dark never sets one): D3D's own identity
  // ramp, which Xenos still shows through the display adjustment above (a
  // shot under Xenos maps sRGB 60 -> 44, 136 -> 124: for_display exactly).
  if (!g.gamma_ramp_version) {
    for (uint32_t i = 0; i < 256; ++i) g.gamma_ramp[i] = g.gamma_ramp[256 + i] = g.gamma_ramp[512 + i] = uint16_t(i * 257);
    g.gamma_ramp_version = 1;
  }
  if (!o.ramp) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC td{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = 256;
    td.Height = 1;
    td.DepthOrArraySize = 1;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R16G16B16A16_UNORM;
    td.SampleDesc.Count = 1;
    if (FAILED(o.pdev->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                               IID_PPV_ARGS(&o.ramp))))
      return false;
    o.ramp_version = 0;
  }
  if (o.ramp_version != g.gamma_ramp_version) {
    if (!o.ramp_upload[a]) {
      D3D12_HEAP_PROPERTIES heap{};
      heap.Type = D3D12_HEAP_TYPE_UPLOAD;
      D3D12_RESOURCE_DESC bd{};
      bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
      bd.Width = 256 * 8;
      bd.Height = 1;
      bd.DepthOrArraySize = 1;
      bd.MipLevels = 1;
      bd.SampleDesc.Count = 1;
      bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
      if (FAILED(o.pdev->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                 nullptr, IID_PPV_ARGS(&o.ramp_upload[a]))))
        return o.ramp_ready;
    }
    uint16_t* mapped = nullptr;
    if (FAILED(o.ramp_upload[a]->Map(0, nullptr, reinterpret_cast<void**>(&mapped)))) return o.ramp_ready;
    // (OutRun never sets a ramp either: its setter 0x82293200 and table writer
    // 0x8229C520 were not called in a menu-to-car-select run, 4 Nov 2026.)
    for (int i = 0; i < 256; ++i) {
      mapped[i * 4 + 0] = for_display(g.gamma_ramp[i]);
      mapped[i * 4 + 1] = for_display(g.gamma_ramp[256 + i]);
      mapped[i * 4 + 2] = for_display(g.gamma_ramp[512 + i]);
      mapped[i * 4 + 3] = 0xFFFF;
    }
    o.ramp_upload[a]->Unmap(0, nullptr);
    if (o.ramp_ready) {
      D3D12_RESOURCE_BARRIER b = transition(o.ramp, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
      list->ResourceBarrier(1, &b);
    }
    D3D12_TEXTURE_COPY_LOCATION to{}, from{};
    to.pResource = o.ramp;
    to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    from.pResource = o.ramp_upload[a];
    from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    from.PlacedFootprint.Footprint = {DXGI_FORMAT_R16G16B16A16_UNORM, 256, 1, 1, 256 * 8};
    list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    D3D12_RESOURCE_BARRIER b = transition(o.ramp, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    list->ResourceBarrier(1, &b);
    o.ramp_version = g.gamma_ramp_version;
    o.ramp_ready = true;
  }
  return o.ramp_ready;
}
#endif  // OUTRUN_D3D12

// Hands shared frame k to the presenter: its queue waits for our copy, then
// converts the frame into the guest output it paints (with FSR, the overlays).
void vk_present(uint32_t k);
#if OUTRUN_D3D12
double display_refresh_hz();
extern std::atomic<HWND> g_game_hwnd;
// Area downscale (gpu_native_area_downscale): how many rendered pixels across make one window pixel, whole
// numbers 2 to 4, else 1. The presenter scales the picture to the window with one bilinear sample per
// window pixel: from 3x that takes 1 rendered pixel of 9. Looked up every 30 frames.
uint32_t output_box_factor() {
  static uint32_t factor = 1, frames = 0;
  if (!REXCVAR_GET(gpu_native_area_downscale)) return 1;
  if (frames++ % 30 == 0) {
    display_refresh_hz();  // (starts the lookup that finds the window)
    RECT r{};
    const HWND h = g_game_hwnd.load(std::memory_order_relaxed);
    factor = 1;
    if (h && GetClientRect(h, &r) && r.right > 0 && r.bottom > 0 && g_scene_w && g_scene_h) {
      const double fit = std::min(double(r.right) / g_scene_w, double(r.bottom) / g_scene_h);
      const uint32_t f = uint32_t(std::floor(1.0 / fit + 0.01));
      if (f >= 2) factor = std::min(f, 4u);
    }
    static uint32_t logged = 0;
    if (factor != logged) {
      logged = factor;
      REXKRNL_INFO("ORNATIVE area downscale: {}x{} picture, window {}x{}: {}", g_scene_w, g_scene_h, r.right, r.bottom,
                   factor > 1 ? fmt::format("{0}x{0} blocks averaged", factor) : std::string("off (one sample is enough)"));
    }
  }
  return factor;
}
void present_to_presenter(uint32_t k) {
  if (g_vulkan) {  // (Frame Rate's present thread; staged by the game thread)
    vk_present(k);
    return;
  }
  Native::Out& o = g.out;
  const uint32_t f = output_box_factor(), ow = g_scene_w / f, oh = g_scene_h / f;
  o.presenter->RefreshGuestOutput(ow, oh, ow, oh,
                                  [k, &o, f, ow, oh](rex::ui::Presenter::GuestOutputRefreshContext& context) {
    auto& c = static_cast<rex::ui::d3d12::D3D12Presenter::D3D12GuestOutputRefreshContext&>(context);
    context.SetIs8bpc(true);
    const uint32_t a = o.next_list;
    o.next_list = (a + 1) % o.ring;
    if (o.list_done[a] && o.done_p->GetCompletedValue() < o.list_done[a]) {
      o.done_p->SetEventOnCompletion(o.list_done[a], o.event);
      WaitForSingleObject(o.event, INFINITE);
    }
    o.alloc[a]->Reset();
    o.list->Reset(o.alloc[a], o.pso);
    ID3D12Resource* dst = c.resource_uav_capable();
    OutputConstants constants;
    output_constants(constants);
    constants.size[0] = ow;
    constants.size[1] = oh;
    constants.layout_4x3 = f;
    for (float& v : constants.highlight) v /= float(f);
    constants.highlight_scale /= float(f);
    ID3D12Resource* picture = nullptr;  // (GoldenEye's backdrop picture: none here)
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = o.heap->GetCPUDescriptorHandleForHeapStart();
    cpu.ptr += SIZE_T(a) * 4 * o.heap_step;
    D3D12_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sv.Texture2D.MipLevels = 1;
    o.pdev->CreateShaderResourceView(o.ptex[k], &sv, cpu);
    cpu.ptr += o.heap_step;
    sv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    o.pdev->CreateShaderResourceView(picture, &sv, cpu);
    cpu.ptr += o.heap_step;
    sv.Format = DXGI_FORMAT_R16G16B16A16_UNORM;
    o.pdev->CreateShaderResourceView(update_gamma_ramp(o.list, a) ? o.ramp : nullptr, &sv, cpu);
    if (o.ramp_ready && REXCVAR_GET(gpu_native_query_test) != 30) constants.mode |= 8;  // (30: test without it)
    cpu.ptr += o.heap_step;
    D3D12_UNORDERED_ACCESS_VIEW_DESC uv{};
    uv.Format = rex::ui::d3d12::D3D12Presenter::kGuestOutputFormat;
    uv.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    o.pdev->CreateUnorderedAccessView(dst, nullptr, &uv, cpu);
    constexpr auto kOutState = rex::ui::d3d12::D3D12Presenter::kGuestOutputInternalState;
    D3D12_RESOURCE_BARRIER in[2] = {
        transition(o.ptex[k], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
        transition(dst, kOutState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS)};
    o.list->ResourceBarrier(2, in);
    o.list->SetComputeRootSignature(o.root);
    o.list->SetDescriptorHeaps(1, &o.heap);
    D3D12_GPU_DESCRIPTOR_HANDLE gpu = o.heap->GetGPUDescriptorHandleForHeapStart();
    gpu.ptr += UINT64(a) * 4 * o.heap_step;
    o.list->SetComputeRoot32BitConstants(0, sizeof(constants) / 4, &constants, 0);
    o.list->SetComputeRootDescriptorTable(1, gpu);
    o.list->Dispatch((ow + 7) / 8, (oh + 7) / 8, 1);
    D3D12_RESOURCE_BARRIER back[2] = {
        transition(o.ptex[k], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON),
        transition(dst, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kOutState)};
    o.list->ResourceBarrier(2, back);
    o.list->Close();
    {  // how far behind each queue is when a frame is handed over (in frames)
      static uint64_t frames = 0, ready_lag = 0, done_lag = 0, ready_most = 0, done_most = 0;
      const uint64_t r = o.ready_value - o.ready->GetCompletedValue(), d = o.done_value - o.done_p->GetCompletedValue();
      ready_lag += r; done_lag += d;
      ready_most = std::max(ready_most, r); done_most = std::max(done_most, d);
      if (++frames == kStatsFrames) {
        REXKRNL_INFO("ORNATIVE queue lag at hand-over: native {:.2f} frames (most {}), presenter {:.2f} (most {})",
                     double(ready_lag) / frames, ready_most, double(done_lag) / frames, done_most);
        frames = ready_lag = done_lag = ready_most = done_most = 0;
      }
    }
    o.pqueue->Wait(o.ready_p, o.tex_ready[k]);
    ID3D12CommandList* lists[] = {o.list};
    o.pqueue->ExecuteCommandLists(1, lists);
    o.pqueue->Signal(o.done_p, ++o.done_value);
    o.list_done[a] = o.tex_done[k] = o.done_value;
    return true;
  });
}
#endif  // OUTRUN_D3D12
#if !OUTRUN_D3D12
void present_to_presenter(uint32_t k) { vk_present(k); }  // (Frame Rate's present thread)
#endif

// Test (gpu_native_dump_resolves, Vulkan): every colour resolve's image at
// the end of one frame, copied into readback buffers by the frame's list and
// written out once it has finished.
struct ResolveDump {
  uint32_t dest, w, h;
  std::unique_ptr<RenderBuffer> buffer;
};
std::vector<ResolveDump> g_resolve_dumps;

void record_resolve_dumps() {
  const VkCommandBuffer cb = static_cast<VulkanCommandList*>(real_cmd())->vk;
  for (auto& [dest, r] : g.resolved) {
    if (r.texture)
      REXKRNL_INFO("ORNATIVE test: resolve {:08X} {}x{} format {} depth {} cube {}", dest,
                   static_cast<VulkanTexture*>(r.texture.get())->desc.width,
                   static_cast<VulkanTexture*>(r.texture.get())->desc.height,
                   int(static_cast<VulkanTexture*>(r.texture.get())->desc.format), r.is_depth, r.cube);
    if (r.cube) continue;
    // Colour resolves; depth resolves (R32F) and their D24S8 words (marked + 1 in the name).
    for (RenderTexture* tex : {r.texture.get(), r.words.get()}) {
      if (!tex) continue;
      auto* t = static_cast<VulkanTexture*>(tex);
      if (t->desc.format != RenderFormat::B8G8R8A8_UNORM && t->desc.format != RenderFormat::R8G8B8A8_UNORM &&
          t->desc.format != RenderFormat::R32_FLOAT)
        continue;
      ResolveDump d{dest + (tex == r.words.get() ? 1u : 0u), t->desc.width, t->desc.height,
                    g.device->createBuffer(RenderBufferDesc::ReadbackBuffer(uint64_t(t->desc.width) * t->desc.height * 4))};
      g.cmd->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(tex, RenderTextureLayout::COPY_SOURCE));
      VkBufferImageCopy region{};
      region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      region.imageSubresource.layerCount = 1;
      region.imageExtent = {d.w, d.h, 1};
      vkCmdCopyImageToBuffer(cb, t->vk, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                             static_cast<VulkanBuffer*>(d.buffer.get())->vk, 1, &region);
      g.cmd->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(tex, RenderTextureLayout::SHADER_READ));
      g_resolve_dumps.push_back(std::move(d));
    }
  }
  VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, nullptr, 0, nullptr);
}

std::wstring exe_dir();

void write_resolve_dumps() {
  const std::wstring dir = exe_dir() + L"\\native_dumps";
  CreateDirectoryW(dir.c_str(), nullptr);
  for (ResolveDump& d : g_resolve_dumps) {
    const auto* p = static_cast<const uint8_t*>(d.buffer->map());
    wchar_t name[96];
    swprintf(name, 96, L"\\%llu-%08X-%ux%u.bgra", static_cast<unsigned long long>(g.frames), d.dest, d.w, d.h);
    if (FILE* f = _wfopen((dir + name).c_str(), L"wb")) {
      std::fwrite(p, 1, size_t(d.w) * d.h * 4, f);
      std::fclose(f);
    }
  }
  REXKRNL_INFO("ORNATIVE test: {} colour resolves saved in native_dumps", g_resolve_dumps.size());
  g_resolve_dumps.clear();
}

// Vulkan: frame k (finished: its fence has signalled) into the presenter's
// buffer, with the gamma ramp and colour settings (vk_stage), then to the
// presenter (vk_present; from the present thread with Frame Rate above 60).
outrun::native_vk::OutputSettings g_vk_settings[Native::Out::kOutMax];
bool vk_copy(uint32_t k) {  // (game thread, or the present thread for an in-between picture)
  Native::Out& o = g.out;
  uint8_t* dst = outrun::native_vk::Staging(k);
  if (!dst || !o.readback_ptr[k]) return false;
  // (Plume's readback memory is host-cached and coherent on Windows drivers: no invalidate.)
  const uint32_t pw = g_vk_size[k][0] ? g_vk_size[k][0] : g_scene_w, ph = g_vk_size[k][1] ? g_vk_size[k][1] : g_scene_h;
  std::memcpy(dst, o.readback_ptr[k], size_t(pw) * ph * 4);
  return true;
}
void vk_settings(uint32_t k) {  // (game thread)
  Native::Out& o = g.out;
  if (!g.gamma_ramp_version) {  // never set by the game: D3D's identity ramp (update_gamma_ramp)
    for (uint32_t i = 0; i < 256; ++i) g.gamma_ramp[i] = g.gamma_ramp[256 + i] = g.gamma_ramp[512 + i] = uint16_t(i * 257);
    g.gamma_ramp_version = 1;
  }
  if (o.vk_ramp_version != g.gamma_ramp_version) {
    uint32_t ramp[256];
    auto ten = [](uint16_t v) { return uint32_t((uint32_t(for_display(v)) * 1023u + 32767u) / 65535u); };
    for (uint32_t i = 0; i < 256; ++i)
      ramp[i] = ten(g.gamma_ramp[i]) | ten(g.gamma_ramp[256 + i]) << 10 | ten(g.gamma_ramp[512 + i]) << 20;
    outrun::native_vk::SetRamp(ramp);
    o.vk_ramp_version = g.gamma_ramp_version;
  }
  OutputConstants c;
  output_constants(c);
  outrun::native_vk::OutputSettings settings;
  settings.mode = c.mode | (REXCVAR_GET(gpu_native_query_test) != 30 ? 8u : 0u);  // (30: test without the ramp)
  settings.black_level = c.black_level;
  settings.contrast = c.contrast;
  settings.saturation = c.saturation;
  // (At the size the picture goes at: gpu_native_vk_fit_window.)
  const uint32_t pw = g_vk_size[k][0] ? g_vk_size[k][0] : g_scene_w, ph = g_vk_size[k][1] ? g_vk_size[k][1] : g_scene_h;
  const float fx = float(pw) / g_scene_w, fy = float(ph) / g_scene_h;
  settings.width = pw;
  settings.height = ph;
  settings.highlight_scale = c.highlight_scale * fy;
  settings.highlight[0] = c.highlight[0] * fx;
  settings.highlight[1] = c.highlight[1] * fy;
  settings.highlight[2] = c.highlight[2] * fx;
  settings.highlight[3] = c.highlight[3] * fy;
  g_vk_settings[k] = settings;
}
bool vk_stage(uint32_t k) {
  if (!vk_copy(k)) return false;
  vk_settings(k);
  return true;
}
void vk_present(uint32_t k) { outrun::native_vk::Present(k, g_vk_settings[k]); }
void vk_present_slot(uint32_t k, uint32_t slot) { outrun::native_vk::Present(slot, g_vk_settings[k]); }  // (g_vk_async)
void present_vulkan(uint32_t k) {
  if (vk_stage(k)) vk_present(k);
}

void prof_mark(std::string label);

// gpu_native_vk_fit_window: the size the presenter shows the picture at in the window (fitted, as its
// letterboxing), or the picture's own size when that isn't smaller or the presenter's effect isn't plain
// bilinear (CAS and FSR work from the whole picture). Each picture's size: g_vk_size[k].
struct VkFit {
  std::unique_ptr<RenderTexture> down;  // the picture at the window's size (TRANSFER_SRC after its copy)
  uint32_t w = 0, h = 0;
  std::vector<std::pair<uint64_t, std::unique_ptr<RenderTexture>>> retired;  // (frame retired, image)
  uint32_t log_w = 0, log_h = 0;
} g_vk_fit;
void vk_fit_size(uint32_t& w, uint32_t& h) {
  w = g_scene_w;
  h = g_scene_h;
  rex::ui::Window* window = outrun::player_log::AppWindow();
  if (!REXCVAR_GET(gpu_native_vk_fit_window) || !window || !g.out.presenter) return;
  if (g.out.presenter->GetGuestOutputPaintConfigFromUIThread().GetEffect() !=
      rex::ui::Presenter::GuestOutputPaintConfig::Effect::kBilinear)
    return;
  uint32_t ww = window->GetActualPhysicalWidth(), wh = window->GetActualPhysicalHeight();
  if (const std::string& test = REXCVAR_GET(gpu_native_vk_fit_test_size); !test.empty())
    std::sscanf(test.c_str(), "%ux%u", &ww, &wh);
  if (!ww || !wh) return;
  // Fitted with the picture's aspect (square pixels: RefreshGuestOutput gets the size as the aspect).
  uint32_t fw = ww, fh = uint32_t(std::lround(double(ww) * g_scene_h / g_scene_w));
  if (fh > wh) {
    fh = wh;
    fw = uint32_t(std::lround(double(wh) * g_scene_w / g_scene_h));
  }
  if (fw >= g_scene_w || fh >= g_scene_h || fw < 16 || fh < 16) return;
  w = fw;
  h = fh;
}

// Vulkan: the picture src into readback[k] in list l (Plume copies buffers into images only), for the
// CPU once the list's fence has signalled.
bool record_vk_readback(RenderCommandList* l, RenderTexture* src, uint32_t k) {
  auto* t = static_cast<VulkanTexture*>(src);
  if (t->desc.width != g_scene_w || t->desc.height != g_scene_h || !g.out.readback[k]) return false;
  l->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(src, RenderTextureLayout::COPY_SOURCE));
  uint32_t dw = 0, dh = 0;
  vk_fit_size(dw, dh);
  for (auto it = g_vk_fit.retired.begin(); it != g_vk_fit.retired.end();)  // (lists that used them are done)
    it = g.frames > it->first + 16 ? g_vk_fit.retired.erase(it) : it + 1;
  if (dw != g_scene_w && (dw != g_vk_fit.w || dh != g_vk_fit.h)) {
    if (g_vk_fit.down) g_vk_fit.retired.emplace_back(g.frames, std::move(g_vk_fit.down));
    g_vk_fit.down = g.device->createTexture(RenderTextureDesc::Texture2D(dw, dh, 1, t->desc.format));
    g_vk_fit.w = g_vk_fit.down ? dw : 0;
    g_vk_fit.h = g_vk_fit.down ? dh : 0;
  }
  if (dw != g_scene_w && !g_vk_fit.down) dw = g_scene_w, dh = g_scene_h;  // (no image: the whole picture)
  if (dw != g_vk_fit.log_w || dh != g_vk_fit.log_h) {
    REXKRNL_INFO("ORNATIVE Vulkan: pictures go to the presenter at {}x{}{} (frame {}x{})", dw, dh,
                 dw != g_scene_w ? ", scaled to the window on the GPU" : "", g_scene_w, g_scene_h);
    g_vk_fit.log_w = dw;
    g_vk_fit.log_h = dh;
  }
  g_vk_size[k][0] = dw;
  g_vk_size[k][1] = dh;
  const VkCommandBuffer cb = static_cast<VulkanCommandList*>(l)->vk;
  if (dw != g_scene_w) {
    // Bilinear blit into `down` (as the presenter's bilinear scaling: one tap per window pixel at its
    // centre), then `down` into readback[k] packed at dw a row. With gpu_native_hide_left_edge the
    // picture's columns [s, 2s) also go over [0, s), as below, in window columns.
    const VkImage down = static_cast<VulkanTexture*>(g_vk_fit.down.get())->vk;
    VkImageMemoryBarrier to_dst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    to_dst.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;  // (the last picture's copy out of it)
    to_dst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    to_dst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    to_dst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    to_dst.srcQueueFamilyIndex = to_dst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_dst.image = down;
    to_dst.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
                         1, &to_dst);
    const int32_t s = REXCVAR_GET(gpu_native_hide_left_edge) ? int32_t(kHiddenEdgeColumns * g_scene_scale) : 0;
    const int32_t sd = s ? std::max(1, int32_t(std::lround(double(s) * dw / g_scene_w))) : 0;
    VkImageBlit blits[2]{};
    for (VkImageBlit& b : blits) {
      b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    }
    blits[0].srcOffsets[0] = {s, 0, 0};
    blits[0].srcOffsets[1] = {int32_t(g_scene_w), int32_t(g_scene_h), 1};
    blits[0].dstOffsets[0] = {sd, 0, 0};
    blits[0].dstOffsets[1] = {int32_t(dw), int32_t(dh), 1};
    blits[1].srcOffsets[0] = {s, 0, 0};
    blits[1].srcOffsets[1] = {2 * s, int32_t(g_scene_h), 1};
    blits[1].dstOffsets[0] = {0, 0, 0};
    blits[1].dstOffsets[1] = {sd, int32_t(dh), 1};
    vkCmdBlitImage(cb, t->vk, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, down, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   s ? 2 : 1, blits, VK_FILTER_LINEAR);
    VkImageMemoryBarrier to_src = to_dst;
    to_src.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    to_src.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    to_src.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    to_src.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
                         1, &to_src);
    VkBufferImageCopy r{};
    r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    r.bufferRowLength = dw;
    r.bufferImageHeight = dh;
    r.imageExtent = {dw, dh, 1};
    vkCmdCopyImageToBuffer(cb, down, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           static_cast<VulkanBuffer*>(g.out.readback[k].get())->vk, 1, &r);
    VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
                         VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, nullptr, 0,
                         nullptr);
    l->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(src, RenderTextureLayout::SHADER_READ));
    return true;
  }
  // With gpu_native_hide_left_edge, columns [s, 2s) also go to [0, s)
  // (s = the hidden columns at this render scale): two regions that write
  // different bytes.
  const uint32_t s = REXCVAR_GET(gpu_native_hide_left_edge) ? kHiddenEdgeColumns * g_scene_scale : 0;
  VkBufferImageCopy regions[2]{};
  for (VkBufferImageCopy& r : regions) {
    r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    r.imageSubresource.layerCount = 1;
    r.bufferRowLength = g_scene_w;
    r.bufferImageHeight = g_scene_h;
  }
  regions[0].bufferOffset = uint64_t(s) * 4;
  regions[0].imageOffset = {int32_t(s), 0, 0};
  regions[0].imageExtent = {g_scene_w - s, g_scene_h, 1};
  regions[1].imageOffset = {int32_t(s), 0, 0};
  regions[1].imageExtent = {s, g_scene_h, 1};
  vkCmdCopyImageToBuffer(cb, t->vk, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         static_cast<VulkanBuffer*>(g.out.readback[k].get())->vk, s ? 2 : 1, regions);
  VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, nullptr, 0,
                       nullptr);
  l->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(src, RenderTextureLayout::SHADER_READ));
  return true;
}

// Copies the frame Swap was given into shared frame k (recorded at the end of
// the frame's command list).
bool copy_to_presenter_texture(uint32_t k) {
  const auto front = g.resolved.find(g.front_buffer);
  if (front == g.resolved.end() || !front->second.texture) {
    static uint32_t missing = 0;
    if ((missing++ % 60) == 0)
      REXKRNL_INFO("ORNATIVE no resolved image for front buffer {:08X} ({} frames so far)", g.front_buffer, missing);
    return false;
  }
  RenderTexture* src = front->second.texture.get();
  if (g_vulkan) {
    if (!record_vk_readback(real_cmd(), src, k)) return false;
    prof_mark("present copy");
    return true;
  }
#if !OUTRUN_D3D12
  return false;
#else
  g.cmd->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(src, RenderTextureLayout::COPY_SOURCE));
  ID3D12GraphicsCommandList* l = static_cast<D3D12CommandList*>(real_cmd())->d3d;
  D3D12_RESOURCE_BARRIER b = transition(g.out.tex[k], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
  l->ResourceBarrier(1, &b);
  if (const UINT s = REXCVAR_GET(gpu_native_hide_left_edge) ? kHiddenEdgeColumns * g_scene_scale : 0) {
    // Columns [s, w) in place and [s, 2s) again over [0, s): copies to
    // different texels, so no barrier between them (gpu_native_hide_left_edge).
    D3D12_TEXTURE_COPY_LOCATION to{}, from{};
    to.pResource = g.out.tex[k];
    to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    from.pResource = static_cast<D3D12Texture*>(src)->d3d;
    from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    const D3D12_BOX rest{s, 0, 0, g_scene_w, g_scene_h, 1}, edge{s, 0, 0, 2 * s, g_scene_h, 1};
    hang_op(kHangCopyTexture);
    l->CopyTextureRegion(&to, s, 0, 0, &from, &rest);
    hang_op(kHangCopyTexture);
    l->CopyTextureRegion(&to, 0, 0, 0, &from, &edge);
  } else {
    hang_op(kHangCopyTexture);
    l->CopyResource(g.out.tex[k], static_cast<D3D12Texture*>(src)->d3d);
  }
  b = transition(g.out.tex[k], D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
  l->ResourceBarrier(1, &b);
  g.cmd->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(src, RenderTextureLayout::SHADER_READ));
  prof_mark("present copy");
  return true;
#endif
}

bool ensure_device() {
  if (g.out.presenter) return true;
  if (g.failed) return false;
  // Every failure below leaves the Xenos renderer running: hung mode (Swap)
  // is only set once this device is up.
  auto fail = [](const char* what) {
    g.failed = true;
    REXKRNL_ERROR("ORNATIVE {}: staying on the Xenos renderer", what);
    return false;
  };
  choose_api();
  std::string vk_name;
  if (outrun::native_vk::PresenterIsVulkan(&vk_name)) {
    if (!g_vulkan) {  // (decided before the presenter existed: translate for Vulkan from now on)
      g_vulkan = true;
      outrun::native_shaders::SetSpirv(true);
    }
    g.api = CreateVulkanInterface();
    if (g.api) g.device = g.api->createDevice(vk_name);
    if (!g.device) return fail("could not create a Vulkan device");
    if (!g.device->getCapabilities().bufferDeviceAddress) {
      g.device.reset();
      return fail("the Vulkan device has no buffer device addresses (the translated shaders read constants through them)");
    }
    // AMD's Vulkan drivers have no D24S8 depth target.
    VkFormatProperties fp{};
    vkGetPhysicalDeviceFormatProperties(static_cast<VulkanDevice*>(g.device.get())->physicalDevice,
                                        VK_FORMAT_D24_UNORM_S8_UINT, &fp);
    if (!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) {
      kDepthFormat = RenderFormat::D32_FLOAT_S8_UINT;
      REXKRNL_INFO("ORNATIVE no D24S8 depth target on this Vulkan device: D32_FLOAT_S8 instead");
    }
  } else {
#if !OUTRUN_D3D12
    return fail("the SDK presenter is not Vulkan");
#else
    if (!sdk_provider()) return fail("the SDK presenter is neither Direct3D 12 nor Vulkan");
    if (REXCVAR_GET(gpu_native_debug_layer)) {
      ID3D12Debug* dbg = nullptr;
      if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dbg)))) { dbg->EnableDebugLayer(); dbg->Release(); }
    }
    if (REXCVAR_GET(gpu_native_test_no_d3d12) == 2)
      return fail("could not create a D3D12 device (test: gpu_native_test_no_d3d12 = 2)");
    g.api = CreateD3D12Interface();
    if (g.api) g.device = g.api->createDevice(sdk_adapter_name());
    if (!g.device) {
      const uint32_t build = outrun::graphics_api::WindowsBuild();
      if (build != 0 && build < outrun::graphics_api::kPlumeD3D12MinBuild) {
        g.api.reset();
        return fail(fmt::format("could not create a D3D12 device (Plume's needs Windows 10 version 2004, build {}; "
                                "this is build {}: Settings > Graphics API = Vulkan keeps Plume)",
                                outrun::graphics_api::kPlumeD3D12MinBuild, build).c_str());
      }
      return fail("could not create a D3D12 device");
    }
#endif
  }
  g.queue = g.device->createCommandQueue(RenderCommandListType::DIRECT);
  {
    const RenderDeviceDescription& d = g.device->getDescription();
    g.intel_igpu = d.vendor == RenderDeviceVendor::INTEL &&
                   (d.type == RenderDeviceType::INTEGRATED || d.dedicatedVideoMemory < (1ull << 30));
    outrun::vehicle_detail::SetVideoMemory(d.type == RenderDeviceType::INTEGRATED ? 0 : d.dedicatedVideoMemory);
    REXKRNL_INFO("ORNATIVE car shadows: {} MB of the card's own memory: Ultra's shadow map up to {}", d.dedicatedVideoMemory >> 20,
                 outrun::vehicle_detail::LargestMapPossible() * 1024);
    REXKRNL_INFO("ORNATIVE Intel integrated graphics: {}; depth copy {}, cache fills {}", g.intel_igpu ? "yes" : "no",
                 depth_copy_on() ? "on" : "off (the last clear value)",
                 cache_fill_first() ? "before the frame list" : "between draws");
  }
#if OUTRUN_D3D12
  if (!g_vulkan && g.queue) {  // GPU hang diagnostics (gpu_hang_watch.h): DRED names, the device watcher
    static_cast<D3D12CommandQueue*>(g.queue.get())->d3d->SetName(L"OutRun Plume queue");
    outrun::gpu_hang::SetOpsHook(hang_ops_text);
    outrun::gpu_hang::ClaimNativeTestRemoval();
    outrun::gpu_hang::Watch(static_cast<D3D12Device*>(g.device.get())->d3d, "Plume");
  }
#endif
  g_vk_async = g_vulkan && REXCVAR_GET(gpu_native_vk_present_thread);
  if (g_vulkan)
    REXKRNL_INFO("ORNATIVE Vulkan pictures: {}", g_vk_async ? "the present thread waits for the GPU, copies and presents"
                 : REXCVAR_GET(gpu_native_vk_deferred_present) ? "deferred present at Swap (game thread)"
                                                              : "waited for, copied and presented at Swap (game thread)");
  {
    const int percent = REXCVAR_GET(outrun_render_percent);
    g_scene_scale.percent = percent ? uint32_t(std::clamp(percent, 25, 100))
                                    : uint32_t(std::clamp(outrun::ActiveRenderScale(), 1, 3)) * 100;
  }
  {
    // The game's own frame size, not the video mode's. 0x820EC590 asks XGetVideoMode and
    // looks the display size up in its mode table at 0x82596CA0 (19 entries of 264 bytes:
    // width, height, kind; only kind 2 counts, the last match wins, else entry 18); the
    // entry's width and height become the back buffer in the device parameters it passes
    // to CreateDevice (0x8265CCD8). That ran before the first frame reaches ensure_device.
    const int vw = std::atoi(rex::cvar::GetFlagByName("video_mode_width").c_str());
    const int vh = std::atoi(rex::cvar::GetFlagByName("video_mode_height").c_str());
    const uint32_t gw = g32(0x8265CCD8), gh = g32(0x8265CCDC);
    if (gw >= 320 && gw <= 3840 && gh >= 240 && gh <= 2160) {
      kGuestW = gw;
      kGuestH = gh;
    } else {
      REXKRNL_WARN("ORNATIVE game frame size not readable ({}x{}): assuming {}x{}", gw, gh, kGuestW, kGuestH);
    }
    // The table holds 640x480, 640x576, 720x480, 1024x768 and 1280x720 only, so any
    // other video mode (1920x1080, 2560x1440, 3840x2160...) draws 1280x720.
    g_scene_w = kGuestW * g_scene_scale;
    g_scene_h = kGuestH * g_scene_scale;
    REXKRNL_INFO("ORNATIVE scene {}x{} (game frame {}x{}, video mode {}x{}, render scale {}x)", g_scene_w, g_scene_h,
                 kGuestW, kGuestH, vw, vh, float(g_scene_scale));
  }
  if (!setup_presenter_output()) {
    g.out = {};
    g.queue.reset();
    g.device.reset();
    return fail("could not share frames with the SDK presenter");
  }
  for (uint32_t i = 0; i < kFrames; ++i) {
    g.cmds[i] = g.queue->createCommandList();
    hang_name_list(g.cmds[i].get(), L"OutRun frame list " + std::to_wstring(i));
    g.fences[i] = g.device->createCommandFence();
  }
  g.cmd = g.cmds[0].get();
  g.fence = g.fences[0].get();

  // Binding model expected by XenosRecomp's shader_common.h: bindless
  // Texture2D/3D/Cube arrays in spaces 0-2, samplers in space 3, and the
  // vertex / pixel / shared constant buffers as root CBVs b0-b2 in space 4.
  RenderPipelineLayoutBuilder lb;
  lb.begin(false, true);
  RenderDescriptorSetBuilder tb;
  tb.begin();
  tb.addTexture(0, kTextureSlots);
  tb.end(true, kTextureSlots);
  g.textures = tb.create(g.device.get());
  lb.addDescriptorSet(tb);
  lb.addDescriptorSet(tb);
  lb.addDescriptorSet(tb);
  RenderDescriptorSetBuilder sb;
  sb.begin();
  sb.addSampler(0, kSamplerSlots);
  sb.end(true, kSamplerSlots);
  g.samplers = sb.create(g.device.get());
  lb.addDescriptorSet(sb);
  if (g_vulkan) {
    // XenosRecomp's Vulkan shaders read their constants through three buffer
    // addresses in push constants (vertex, pixel, shared).
    lb.addPushConstant(0, 0, 24, RenderShaderStageFlag::VERTEX | RenderShaderStageFlag::PIXEL);
  } else {
    lb.addRootDescriptor(0, 4, RenderRootDescriptorType::CONSTANT_BUFFER);
    lb.addRootDescriptor(1, 4, RenderRootDescriptorType::CONSTANT_BUFFER);
    lb.addRootDescriptor(2, 4, RenderRootDescriptorType::CONSTANT_BUFFER);
  }
  lb.end();
  g.layout = lb.create(g.device.get());

  RenderSamplerDesc sd;
  sd.minFilter = RenderFilter::LINEAR;
  sd.magFilter = RenderFilter::LINEAR;
  sd.mipmapMode = RenderMipmapMode::LINEAR;
  sd.addressU = sd.addressV = sd.addressW = RenderTextureAddressMode::CLAMP;
  g.default_sampler = g.device->createSampler(sd);
  for (uint32_t i = 0; i < 16; ++i) g.samplers->setSampler(i, g.default_sampler.get());

  // GPU time per frame (Direct3D 12 only: Vulkan timestamps would need resetting before each use).
  if (!g_vulkan) g.timestamps = g.device->createQueryPool(3 * kFrames);  // per slot: start, end; then constants-copy starts
  g.vertex_pool.flags = RenderBufferFlag::VERTEX;
  g.index_pool.flags = RenderBufferFlag::INDEX;
  g.index_pool.chunk = 4ull << 20;  // Dam's index lists come to ~1 MB
  if (!g_vulkan) g.prof_pool = g.device->createQueryPool(4096);
  g.upload = g.device->createBuffer(RenderBufferDesc::UploadBuffer(kUploadSize));
  g.const_upload = g.device->createBuffer(RenderBufferDesc::UploadBuffer(kSlotConsts * kFrames));
  g.const_ptr = static_cast<uint8_t*>(g.const_upload->map());
  for (uint32_t i = 0; i < kFrames; ++i) {
    g.const_gpu[i] = g.device->createBuffer(RenderBufferDesc::DefaultBuffer(
        kSlotConsts, RenderBufferFlag::CONSTANT | (g_vulkan ? RenderBufferFlag::DEVICE_ADDRESSABLE : 0)));
    g.const_lists[i] = g.queue->createCommandList();
    hang_name_list(g.const_lists[i].get(), L"OutRun constants copy " + std::to_wstring(i));
  }
  g.upload_ptr = static_cast<uint8_t*>(g.upload->map());

  // The game's scene target is 4x multisampled (RB_SURFACE_INFO, mirrored at
  // device+10940, has msaa_samples = 2): the scene and its depth match, and
  // resolves / present average the samples.
  g.msaa.sampleCount = pick_msaa();
  create_scene_targets(g.msaa);  // (remade at the first bind if that surface is single-sampled)

  // Slot 0 of the texture heap: 1x1 white, sampled by anything not yet supported.
  g.white = g.device->createTexture(RenderTextureDesc::Texture2D(1, 1, 1, RenderFormat::R8G8B8A8_UNORM));
  {
    const uint64_t off = upload_alloc(256, 512);
    std::memset(g.upload_ptr + off, 0xFF, 4);
    g.cmd->begin();
    g.cmd->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(g.white.get(), RenderTextureLayout::COPY_DEST));
    hang_op(kHangCopyTexture), g.cmd->copyTextureRegion(
        RenderTextureCopyLocation::Subresource(g.white.get()),
        RenderTextureCopyLocation::PlacedFootprint(g.upload.get(), RenderFormat::R8G8B8A8_UNORM, 1, 1, 1, 64, off));
    g.cmd->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(g.white.get(), RenderTextureLayout::SHADER_READ));
    g.cmd->end();
    const RenderCommandList* l = g.cmd;
    g.queue->executeCommandLists(&l, 1, nullptr, 0, nullptr, 0, g.fence);
    g.queue->waitForCommandFence(g.fence);
    g.upload_used = 0;
  }
  for (uint32_t i = 0; i < kTextureSlots; ++i) g.textures->setTexture(i, g.white.get(), RenderTextureLayout::SHADER_READ);
  {
    g.white_cube = g.device->createTexture(RenderTextureDesc::Texture(RenderTextureDimension::TEXTURE_2D, 1, 1, 1, 1, 6,
                                                                      RenderFormat::R8G8B8A8_UNORM, RenderTextureFlag::CUBE));
    RenderTextureViewDesc vd = RenderTextureViewDesc::TextureCube(RenderFormat::R8G8B8A8_UNORM);
    vd.arraySize = 6;
    vd.mipLevels = 1;
    g.white_cube_view = g.white_cube->createTextureView(vd);
    const uint64_t off = upload_alloc(256, 512);
    std::memset(g.upload_ptr + off, 0xFF, 4);
    g.cmd->begin();
    g.cmd->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(g.white_cube.get(), RenderTextureLayout::COPY_DEST));
    for (uint32_t face = 0; face < 6; ++face)
      hang_op(kHangCopyTexture), g.cmd->copyTextureRegion(
          RenderTextureCopyLocation::Subresource(g.white_cube.get(), 0, face),
          RenderTextureCopyLocation::PlacedFootprint(g.upload.get(), RenderFormat::R8G8B8A8_UNORM, 1, 1, 1, 64, off));
    g.cmd->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(g.white_cube.get(), RenderTextureLayout::SHADER_READ));
    g.cmd->end();
    const RenderCommandList* l = g.cmd;
    g.queue->executeCommandLists(&l, 1, nullptr, 0, nullptr, 0, g.fence);
    g.queue->waitForCommandFence(g.fence);
    g.upload_used = 0;
    g.white_cube_slot = alloc_texture_slot();
    g.textures->setTexture(g.white_cube_slot, g.white_cube.get(), RenderTextureLayout::SHADER_READ, g.white_cube_view.get());
  }

  REXKRNL_INFO("ORNATIVE {} device up, frames go to the SDK presenter", g_vulkan ? "Vulkan" : "D3D12");
  std::thread(warm_pipelines).detach();
  return true;
}


// The scene's sample count from gpu_native_msaa (1, 2 or 4), as far as the GPU
// supports it for both the colour and depth formats.
RenderSampleCounts pick_msaa() {
  const int32_t want = REXCVAR_GET(gpu_native_msaa);
  const RenderSampleCounts supported = g.device->getSampleCountsSupported(kSceneFormat) &
                                       g.device->getSampleCountsSupported(kDepthFormat);
  for (RenderSampleCounts c : {RenderSampleCount::COUNT_8, RenderSampleCount::COUNT_4, RenderSampleCount::COUNT_2})
    if (want >= int32_t(c) && (supported & c)) return c;
  return RenderSampleCount::COUNT_1;
}

// The colour target of a guest colour surface (made when first needed).
Native::ColorTarget& color_target(uint32_t rt) {
  Native::ColorTarget& t = g.color_targets[rt];
  if (!t.color) {
    t.color = g.device->createTexture(RenderTextureDesc::ColorTarget(g_scene_w, g_scene_h, kSceneFormat));
    const RenderTexture* c = t.color.get();
    t.fb = g.device->createFramebuffer(RenderFramebufferDesc(&c, 1));
  }
  return t;
}

// The size a set for this guest pair gets: the scene's, or a depth-only
// surface's own when it is larger (the race's shadow map is 1024x1024: in a
// 1280x720 target its lower rows were lost and its resolve, read with the
// 1024x1024 texture's coordinates, put shadows in the wrong places).
// RB_SURFACE_INFO-adjacent size word at +36: width-1 in bits 18-31, height-1
// in bits 3-17.
void set_size_for(uint32_t rt, uint32_t depth, uint32_t& w, uint32_t& h) {
  w = g_scene_w;
  h = g_scene_h;
  // The reflection's pair, drawn larger (Reflections High / Ultra): a set of one face.
  if (g_refl.custom && rt && rt == g_refl.rt && depth == g_refl.depth) {
    w = h = g_refl.face;
    return;
  }
  if (rt || !depth) return;
  const uint32_t d = g32(depth + 36);
  const uint32_t sw = ((d >> 18) & 0x3FFF) + 1, sh = ((d >> 3) & 0x7FFF) + 1;
  if (sw > 4096 || sh > 4096) return;
  const SceneScale k = pair_scale(rt, depth);
  w = std::max(w, sw * k);
  h = std::max(h, sh * k);
}

// A colour and depth target set of this size and sample count, made the bound
// one (scene / scene_color / scene_depth / scene_fb). A single-sampled
// scene-sized set for colour surface rt draws into rt's colour target.
void create_scene_targets(const RenderMultisampling& msaa, uint32_t rt, uint32_t w, uint32_t h) {
  if (!w || !h) { w = g_scene_w; h = g_scene_h; }
  ++g_refl.targets_made;
  if (rt && msaa.sampleCount == RenderSampleCount::COUNT_1 && w == g_scene_w && h == g_scene_h) {
    g.scene.reset();
    g.scene_color = color_target(rt).color.get();
  } else {
    g.scene = g.device->createTexture(RenderTextureDesc::ColorTarget(w, h, kSceneFormat, msaa));
    g.scene_color = g.scene.get();
  }
  g.scene_tw = w;
  g.scene_th = h;
  // Depth with stencil (OutRun marks the car in the stencil and draws its shadow
  // volume there), made typeless by Plume so the depth resolve can read it.
  g.scene_depth = g.device->createTexture(RenderTextureDesc::DepthTarget(w, h, kDepthFormat, msaa));
  const RenderTexture* sc = g.scene_color;
  if (g.scene_fb) g_blend.old_fbs.push_back(std::move(g.scene_fb));  // (a replay still being recorded may set it)
  g.scene_fb = g.device->createFramebuffer(RenderFramebufferDesc(&sc, 1, g.scene_depth.get()));
  g.depth_view.reset();  // (made for this depth when a depth resolve needs it)
  g.scene_msaa = msaa;
}

// The sample count a guest colour+depth pair gets: the user's for a surface the
// 360 multisamples (its RB_SURFACE_INFO at +24, bits 16-17: 0 1x, 1 2x, 2 4x),
// one sample for the rest.
RenderMultisampling msaa_for(uint32_t rt, uint32_t depth) {
  const uint32_t surface = rt ? rt : depth;
  const uint32_t guest = surface ? (g32(surface + 24) >> 16) & 3 : 2;
  RenderMultisampling m = g.msaa;
  if (guest == 0) m.sampleCount = RenderSampleCount::COUNT_1;
  else if (guest == 1 && m.sampleCount > RenderSampleCount::COUNT_2) m.sampleCount = RenderSampleCount::COUNT_2;
  return m;
}

// --- shaders ----------------------------------------------------------------

// Rebuilds the contiguous container (virtual part + physical part) exactly as
// the probe saved it, so the hash matches the translated cache.
bool container_at(uint32_t container, uint32_t physical, std::vector<uint8_t>& out) {
  const uint32_t flags = g32(container), vsize = g32(container + 4), psize = g32(container + 8);
  if ((flags & 0xFFFFFF00u) != 0x102A1100u || vsize < 36 || vsize > 65536 || psize > 65536) return false;
  out.resize(vsize + psize);
  std::memcpy(out.data(), gptr(container), vsize);
  std::memcpy(out.data() + vsize, gptr(physical ? physical : container + vsize), psize);
  return true;
}

// The blob a shader was created from (it may since have been freed: then the
// copy kept in the object, with its microcode at the object's GPU address).
bool container_bytes(uint32_t object, bool vertex, std::vector<uint8_t>& out) {
  const auto created = g.created_blobs.find(object);
  if (created != g.created_blobs.end() && container_at(created->second.blob, 0, out)) {
    if (!created->second.hash || fnv1a(out.data(), out.size()) == created->second.hash) return true;
    // (Its memory holds something else now - another shader file loading into it: Native::created_blobs.)
    if (++g.blobs_changed <= 3 || g.blobs_changed == 100)
      REXKRNL_INFO("ORNATIVE shaders: {} {:08X}'s blob at {:08X} has changed since it was created (frame {}; {} so "
                   "far): its own copy used", vertex ? "vertex shader" : "pixel shader", object, created->second.blob,
                   g.frames, g.blobs_changed);
    g.created_blobs.erase(created);
  }
  return container_at(object + (vertex ? 872 : 40), gpu_view(g32(object + (vertex ? 32 : 24))), out);
}


// Vertex shaders registered with XGRegisterVertexShader carry their own vertex
// fetch: each vertex element (usage, index, microcode address) points at a
// vfetch instruction giving the fetch constant slot, offset, stride and format
// (layout as XenosRecomp's VertexFetchInstruction). Mini fetches reuse the
// previous full fetch's slot and stride.
// live_micro: guest address of the microcode the GPU runs (D3D patches the
// vfetch format/stride/offset there when a declaration is bound; boot shaders'
// original blobs keep zeroed templates). 0 = use the container's own copy.
void parse_vertex_inputs(const std::vector<uint8_t>& blob, HostShader& hs, uint32_t live_micro = 0) {
  auto be = [&](size_t o) { return o + 4 <= blob.size() ? __builtin_bswap32(*reinterpret_cast<const uint32_t*>(&blob[o])) : 0u; };
  const uint32_t vsize = be(4), shader = be(24);
  const uint32_t phys_off = be(shader), field18 = be(shader + 24), count = be(shader + 28);
  const size_t micro = size_t(vsize) + phys_off;
  auto mc = [&](size_t o) { return live_micro ? g32(live_micro + uint32_t(o - micro)) : be(o); };
  // Every draw parses its vertex shader's live microcode (it can be patched for another
  // declaration): when the fetch words there are the ones the last parse read, the result is
  // the same, so it is kept (this parse cost ~0.5 ms a race frame, overnight audit).
  if (live_micro && hs.parsed_live == live_micro) {
    bool same = true;
    for (size_t k = 0; k < hs.parsed_at.size() && same; ++k) {
      const size_t at = hs.parsed_at[k];
      same = mc(at) == hs.parsed_words[k * 3] && mc(at + 4) == hs.parsed_words[k * 3 + 1] &&
             mc(at + 8) == hs.parsed_words[k * 3 + 2];
    }
    if (same) return;
  }
  hs.parsed_live = 0;  // (set again below once this parse is complete)
  hs.parsed_at.clear();
  hs.parsed_words.clear();
  hs.inputs.clear();
  hs.strides.clear();
  // The fetches as the GPU runs them, in microcode order: a mini fetch takes
  // the slot and stride of the full fetch before it.
  struct Fetch { uint32_t address, d0, d1, d2; uint16_t slot; uint32_t stride; };
  std::vector<uint32_t> addresses;
  for (uint32_t i = 0; i < count && i < 32; ++i) addresses.push_back(be(shader + 36 + (field18 + i) * 4) & 0xFFF);
  std::sort(addresses.begin(), addresses.end());
  addresses.erase(std::unique(addresses.begin(), addresses.end()), addresses.end());
  std::vector<Fetch> fetches;
  uint16_t last_slot = 0;
  uint32_t last_stride = 0;
  for (const uint32_t address : addresses) {
    const size_t at = micro + size_t(address) * 12;
    const uint32_t d0 = mc(at), d1 = mc(at + 4), d2 = mc(at + 8);
    if (live_micro) {
      hs.parsed_at.push_back(uint32_t(at));
      hs.parsed_words.insert(hs.parsed_words.end(), {d0, d1, d2});
    }
    if ((d0 & 0x1F) != 0) continue;  // not a vertex fetch
    if (!((d1 >> 30) & 1)) {         // full fetch
      last_slot = uint16_t(((d0 >> 20) & 0x1F) * 3 + ((d0 >> 25) & 3));
      last_stride = (d2 & 0xFF) * 4;
    }
    fetches.push_back({address, d0, d1, d2, last_slot, last_stride});
  }
  // Each element is fed by the fetch that writes the register and components
  // its compiled fetch writes (d0 bits 12-17, d1 bits 0-11): D3D's patching
  // for the bound streams can move fetches to other addresses (the passenger's
  // hair: its second keyframe's position and the texcoords swapped places,
  // so the keyframe was read from the texcoords).
  for (uint32_t i = 0; i < count && i < 32; ++i) {
    const uint32_t e = be(shader + 36 + (field18 + i) * 4);
    const uint32_t address = e & 0xFFF, usage = (e >> 12) & 0xF, index = (e >> 16) & 0xF;
    const size_t at = micro + size_t(address) * 12;
    const uint32_t t0 = be(at), t1 = be(at + 4);
    const uint32_t reg = (t0 >> 12) & 0x3F, mask = t1 & 0xFFF;
    const Fetch* f = nullptr;
    for (const Fetch& c : fetches)
      if (c.address == address) f = &c;
    auto writes = [&](const Fetch& c, bool same_mask) {
      return ((c.d0 >> 12) & 0x3F) == reg && (!same_mask || (c.d1 & 0xFFF) == mask);
    };
    if ((t0 & 0x1F) == 0 && (!f || !writes(*f, true))) {
      const Fetch* by_mask = nullptr;
      const Fetch* by_reg = nullptr;
      int regs = 0;
      for (const Fetch& c : fetches) {
        if (writes(c, true) && !by_mask) by_mask = &c;
        if (writes(c, false)) { by_reg = &c; ++regs; }
      }
      if (by_mask) f = by_mask;
      else if (regs == 1) f = by_reg;
    }
    if (!f) continue;
    const uint32_t d1 = f->d1, d2 = f->d2;
    const int32_t offset = (int32_t(d2 << 1) >> 9) * 4;
    // d1: bit 12 signed (format_comp_all), bit 13 integer (num_format_all);
    // bit 14 is only the signed rounding mode.
    const uint32_t type = ((d1 >> 16) & 0x3F) | (((d1 >> 12) & 1) << 8) | (((d1 >> 13) & 1) << 9);
    const int8_t exp = int8_t(int32_t((d1 >> 24) & 0x3F) << 26 >> 26);
    const uint16_t templ = uint16_t(mask), live = uint16_t(d1 & 0xFFF);
    hs.inputs.push_back({f->slot, uint16_t(offset), type, uint8_t(usage), uint8_t(index), exp,
                         (templ == kIdentitySwizzle || templ == 0) && live ? live : kIdentitySwizzle});
    hs.strides[f->slot] = f->stride;
  }
  hs.parsed_live = live_micro;
}

// A Vulkan vertex shader's inputs below location 16 (vertex_locations.h).
void lower_vertex_locations(std::vector<uint8_t>& spirv, uint64_t hash) {
  if (outrun::vertex_locations::Lower(spirv) == outrun::vertex_locations::Result::kTaken)
    REXKRNL_WARN("ORNATIVE shader {:016X} reads both TEXCOORD6 and NORMAL1: vertex location {} is taken", hash,
                 outrun::vertex_locations::kNormal1);
}

// <hash>.vs|ps.final.dxil (boot shaders translated locally may lack the kind)
// and its .cbsize from the shader cache.
RenderShader* load_cached_shader(HostShader& hs, bool vertex) {
  {  // read into memory at start (or translated since): no file reads on the game thread
    static thread_local std::vector<uint8_t> code;
    int64_t cb = -1;
    if (outrun::native_shaders::Cached(hs.hash, vertex, code, cb)) {
      if (g_vulkan && vertex) lower_vertex_locations(code, hs.hash);
      hs.shader = g.device->createShader(code.data(), code.size(), "main",
                                         g_vulkan ? RenderShaderFormat::SPIRV : RenderShaderFormat::DXIL);
      if (hs.shader) {
        hs.cb_bytes = vertex ? 4096 : 3584;
        if (cb >= 0) hs.cb_bytes = std::min<uint32_t>(uint32_t(cb), hs.cb_bytes);
        return hs.shader.get();
      }
    }
  }
  const std::wstring& dir = outrun::native_shaders::CacheDir();
  wchar_t name[64];
  for (const wchar_t* kind : {vertex ? L"vs." : L"ps.", L""}) {
    swprintf(name, 64, L"\\%016llX.%ls%ls", static_cast<unsigned long long>(hs.hash), kind,
             outrun::native_shaders::FinalExtension());
    FILE* f = _wfopen((dir + name).c_str(), L"rb");
    if (!f) continue;
    std::fseek(f, 0, SEEK_END);
    std::vector<uint8_t> dxil(static_cast<size_t>(std::ftell(f)));
    std::fseek(f, 0, SEEK_SET);
    std::fread(dxil.data(), 1, dxil.size(), f);
    std::fclose(f);
    if (g_vulkan && vertex) lower_vertex_locations(dxil, hs.hash);
    hs.shader = g.device->createShader(dxil.data(), dxil.size(), "main",
                                       g_vulkan ? RenderShaderFormat::SPIRV : RenderShaderFormat::DXIL);
    if (!hs.shader) continue;
    hs.cb_bytes = vertex ? 4096 : 3584;
    std::wstring cb = dir + name;
    cb.replace(cb.rfind(L"final."), std::wstring(outrun::native_shaders::FinalExtension()).size(), L"cbsize");
    if (FILE* c = _wfopen(cb.c_str(), L"rb")) {
      unsigned v = 0;
      if (std::fscanf(c, "%u", &v) == 1) hs.cb_bytes = std::min<uint32_t>(v, hs.cb_bytes);
      std::fclose(c);
    }
    return hs.shader.get();
  }
  return nullptr;
}

// Level shaders are registered in place while the level loads, and their
// microcode streams in a little later. Once an object's bytes read the same
// two frames running, its translation starts (outrun::native_shaders::Request does
// nothing for one already cached), so a first run translates a level's shaders
// during its loading instead of at their first draw. A shader drawn before
// that is translated then, as before; the hash is the same either way.
void warm_registered_shaders() {
  choose_api();
  for (auto it = g.warm.begin(); it != g.warm.end();) {
    auto& [object, w] = *it;
    std::vector<uint8_t> blob;
    if (g.frames - w.frame > 600 || !container_bytes(object, w.vertex, blob)) {
      if (g.frames - w.frame > 600) it = g.warm.erase(it); else ++it;
      continue;
    }
    // Microcode not streamed in yet: all zeros past the container's header.
    const uint32_t vsize = (uint32_t(blob[4]) << 24) | (uint32_t(blob[5]) << 16) | (uint32_t(blob[6]) << 8) | blob[7];
    bool filled = false;
    for (size_t i = vsize; i < blob.size() && !filled; ++i) filled = blob[i] != 0;
    const uint64_t hash = fnv1a(blob.data(), blob.size());
    if (!filled || hash != w.last_hash) {
      w.last_hash = hash;
      ++it;
      continue;
    }
    outrun::native_shaders::Request(hash, std::move(blob));
    ++g.warm_requested;
    it = g.warm.erase(it);
  }
}

// A shader the game just created from `created` (container_bytes as it will be, without reading
// created_blobs, which belongs to the drawing thread): start translating it if it isn't cached, so it
// is usually ready by the time a draw needs it. Returns the hash of the container at `created` (0 if it
// isn't one yet), for container_bytes to check it against later.
uint64_t request_translation(uint32_t object, uint32_t created, bool vertex) {
  choose_api();
  std::vector<uint8_t> blob;
  const bool at_created = container_at(created, 0, blob);
  if (!at_created && !container_at(object + (vertex ? 872 : 40), gpu_view(g32(object + (vertex ? 32 : 24))), blob))
    return 0;
  const uint64_t hash = fnv1a(blob.data(), blob.size());  // before the move: argument order is unspecified
  outrun::native_shaders::Request(hash, std::move(blob));
  return at_created ? hash : 0;
}

// A shader object created (from `blob`) or registered in place, on the drawing thread: its host
// shader is made again at its next draw; one registered in place is watched (warm_registered_shaders).
void apply_shader_op(const Native::ShaderOp& op) {
  g.shaders.erase(op.object);
  if (op.created) {
    g.created_blobs[op.object] = {op.blob, op.hash};
  } else {
    g.created_blobs.erase(op.object);
    if (op.object) g.warm[op.object] = {op.vertex, 0, g.frames};
  }
}

// At each draw and frame start (no HostShader is held then): this is the drawing thread; take in the
// changes other threads made since.
void take_shader_ops() {
  const std::thread::id me = std::this_thread::get_id();
  if (g.draw_thread.load(std::memory_order_relaxed) != me) {
    if (g.draw_thread.load(std::memory_order_relaxed) != std::thread::id() && g.draw_thread_changes++ < 8)
      REXKRNL_INFO("ORNATIVE shaders: another thread draws now (frame {})", g.frames);
    g.draw_thread.store(me, std::memory_order_release);
  }
  if (!g.shader_ops_pending.load(std::memory_order_acquire)) return;
  std::vector<Native::ShaderOp> ops;
  {
    std::lock_guard lock(g.shader_ops_mutex);
    ops.swap(g.shader_ops);
    g.shader_ops_pending.store(false, std::memory_order_relaxed);
  }
  for (const Native::ShaderOp& op : ops) apply_shader_op(op);
}

// From the hooks, on the thread that called the game's function.
void shader_changed(const Native::ShaderOp& op) {
  if (std::this_thread::get_id() == g.draw_thread.load(std::memory_order_acquire)) {
    take_shader_ops();  // (after what other threads changed before)
    apply_shader_op(op);
    return;
  }
  std::lock_guard lock(g.shader_ops_mutex);
  g.shader_ops.push_back(op);
  g.shader_ops_pending.store(true, std::memory_order_release);
  const uint32_t n = ++g.shader_ops_queued;
  if (n <= 3 || n == 100 || n == 1000)
    REXKRNL_INFO("ORNATIVE shaders: {} {:08X} {} on another thread than the drawing one (frame {}; {} so far): "
                 "taken in at its next draw", op.vertex ? "vertex shader" : "pixel shader", op.object,
                 op.created ? "created" : "registered", g.frames, n);
}

RenderShader* host_shader(uint32_t object, bool vertex) {
  if (!object) return nullptr;
  HostShader& hs = g.shaders[object];
  if (hs.shader) return hs.shader.get();
  if (hs.missing) return nullptr;
  std::vector<uint8_t> blob;
  // Not cached as missing: the post-process PS is bound on frame 1 before its
  // container is filled in, and becomes valid a few frames later.
  if (!container_bytes(object, vertex, blob)) return nullptr;
  hs.hash = fnv1a(blob.data(), blob.size());
  if (vertex) { parse_vertex_inputs(blob, hs); hs.container = blob; }
  // From the cache (native_shaders); a shader not there yet is translated now
  // (usually already started when the game created it, see request_translation)
  // and this draw waits for it, so nothing is drawn with pieces missing.
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (RenderShader* shader = load_cached_shader(hs, vertex)) return shader;
    if (attempt == 0) {
      outrun::native_shaders::Request(hs.hash, blob);
      const double t0 = now_ms();
      const uint32_t waits = outrun::native_shaders::GameThreadWaits();
      if (!outrun::native_shaders::Wait(hs.hash)) break;
      if (outrun::native_shaders::GameThreadWaits() != waits)  // (rare: a first run's late shaders)
        REXKRNL_INFO("ORNATIVE shader {:016X} ({}) was not translated yet: its first draw waited {:.1f} ms ({})",
                     hs.hash, vertex ? "vs" : "ps", now_ms() - t0, outrun::player_log::Where());
    }
  }
  hs.missing = true;
  if (!REXCVAR_GET(gpu_native_translate)) {
    // Leave the container for the local translation step (native/translate_shaders.ps1).
    const std::wstring missing = outrun::native_shaders::CacheDir() + L"\\missing";
    CreateDirectoryW(missing.c_str(), nullptr);
    wchar_t name[64];
    swprintf(name, 64, L"\\%016llX.%ls.bin", static_cast<unsigned long long>(hs.hash), vertex ? L"vs" : L"ps");
    if (FILE* f = _wfopen((missing + name).c_str(), L"wb")) {
      std::fwrite(blob.data(), 1, blob.size(), f);
      std::fclose(f);
    }
  }
  REXKRNL_WARN("ORNATIVE no shader {:016X} ({}) for object {:08X} ({} bytes)", hs.hash, vertex ? "vs" : "ps", object,
               blob.size());
  return nullptr;
}

// --- vertex input -----------------------------------------------------------

const char* kSemantics[] = {"POSITION", "BLENDWEIGHT", "BLENDINDICES", "NORMAL", "PSIZE", "TEXCOORD",
                            "TANGENT", "BINORMAL", "TESSFACTOR", "POSITIONT", "COLOR", "FOG", "DEPTH",
                            "SAMPLE"};


// D3DDECLTYPE on Xbox 360: low 6 bits = Xenos vertex format, bit 8 = signed,
// bit 9 = integer (not normalised); the rest is the component swizzle, which
// the vertex fetch in the microcode applies itself.
RenderFormat element_format(uint32_t type, uint32_t& component_bytes) {
  const uint32_t fmt = type & 0x3F;
  const bool sign = (type >> 8) & 1, integer = (type >> 9) & 1;
  component_bytes = 4;
  switch (fmt) {
    case 6: component_bytes = 1;
      return integer ? (sign ? RenderFormat::R8G8B8A8_SINT : RenderFormat::R8G8B8A8_UINT)
                     : (sign ? RenderFormat::R8G8B8A8_SNORM : RenderFormat::R8G8B8A8_UNORM);
    case 25: component_bytes = 2;
      return integer ? (sign ? RenderFormat::R16G16_SINT : RenderFormat::R16G16_UINT)
                     : (sign ? RenderFormat::R16G16_SNORM : RenderFormat::R16G16_UNORM);
    case 26: component_bytes = 2;
      return integer ? (sign ? RenderFormat::R16G16B16A16_SINT : RenderFormat::R16G16B16A16_UINT)
                     : (sign ? RenderFormat::R16G16B16A16_SNORM : RenderFormat::R16G16B16A16_UNORM);
    case 31: component_bytes = 2; return RenderFormat::R16G16_FLOAT;
    case 32: component_bytes = 2; return RenderFormat::R16G16B16A16_FLOAT;
    case 36: return RenderFormat::R32_FLOAT;
    case 37: return RenderFormat::R32G32_FLOAT;
    case 38: return RenderFormat::R32G32B32A32_FLOAT;
    case 57: return RenderFormat::R32G32B32_FLOAT;
    case 7: return RenderFormat::UNKNOWN;  // 2:10:10:10 - Plume has no such format yet
    default: return RenderFormat::UNKNOWN;
  }
}

std::vector<Element> read_decl(uint32_t decl) {
  std::vector<Element> els;
  if (!decl) return els;
  const uint32_t n = std::min<uint32_t>(g32(decl + 24), 32);
  for (uint32_t i = 0; i < n; ++i) {
    const uint32_t e = decl + 52 + i * 12;
    Element el{g16(e), g16(e + 2), g32(e + 4), *gptr(e + 9), *gptr(e + 10)};
    if (el.stream == 0xFF) break;
    // D3DDECLTYPE carries the component swizzle in bits 10-21 (3 bits each:
    // FLOAT3 = x,y,z,1; FLOAT2 = x,y,0,1; D3DCOLOR = z,y,x,w), which D3D writes
    // into the vfetch it patches; decoded here instead.
    if (const uint16_t sw = uint16_t((el.type >> 10) & 0xFFF)) el.swizzle = sw;
    els.push_back(el);
  }
  return els;
}

// Vertex decoding, done on the CPU the way the Xenos vertex fetch does it: read
// the dwords with the fetch constant's endian mode (0 none, 1 8in16, 2 8in32,
// 3 16in32), take components from the low bits up, then normalise (or not,
// for integer formats), apply the sign and scale by 2^exp. Every element is
// written as 16 bytes: float4, or for XenosRecomp's uint4 inputs (BLENDINDICES,
// NORMAL, TANGENT, BINORMAL) the raw bits (float formats as asuint, packed
// 11:11:10 normals as the dword in .x with spec bit 0).
struct Source {
  uint32_t addr = 0, stride = 0, endian = 2;
};

// 16-bit pairs. Vertex buffers follow the fetch constant's swap as is, but the
// game's own memory passed to DrawVerticesUP / Begin+EndVertices has the first
// value as X (the menu font's U and V came out crossed): those sources carry
// endian bit 2, which swaps the halves back.
inline uint32_t fetch_pair(uint32_t addr, uint32_t endian);

inline uint32_t fetch_dword(uint32_t addr, uint32_t endian) {
  uint32_t w;
  std::memcpy(&w, gptr(addr), 4);
  switch (endian & 3) {
    case 1: return ((w & 0x00FF00FFu) << 8) | ((w >> 8) & 0x00FF00FFu);
    case 2: return __builtin_bswap32(w);
    case 3: return (w << 16) | (w >> 16);
    default: return w;
  }
}

inline bool uint_usage(uint8_t usage) { return usage == 2 || usage == 3 || usage == 6 || usage == 7; }

float half_to_float(uint16_t h) {
  const uint32_t sign = uint32_t(h & 0x8000) << 16, e = (h >> 10) & 0x1F, m = h & 0x3FF;
  uint32_t bits;
  if (e == 0) {
    if (m == 0) bits = sign;
    else { float f = std::ldexp(float(m), -24); std::memcpy(&bits, &f, 4); bits |= sign; }
  } else if (e == 31) bits = sign | 0x7F800000u | (m << 13);
  else bits = sign | ((e + 112) << 23) | (m << 13);
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}

inline uint32_t fetch_pair(uint32_t addr, uint32_t endian) {
  const uint32_t w = fetch_dword(addr, endian);
  return (endian & 4) ? (w << 16) | (w >> 16) : w;
}

// Host vertex format per element: as small as the source allows (a vertex
// used to be 16 bytes per element: ~100 MB of cached vertices in Dam).
enum class HostKind : uint8_t { kRecord, kF32, kU32, kU8x4, kU16x2, kU16x4, kRaw };
struct HostFmt {
  RenderFormat format;
  uint32_t size;
  HostKind kind;
};

HostFmt host_format(const Element& el) {
  const uint32_t fmt = el.type & 0x3F;
  const bool sign = (el.type >> 8) & 1, integer = (el.type >> 9) & 1, plain = !integer && el.exp == 0;
  if (uint_usage(el.usage)) {
    if ((fmt == 16 || fmt == 17) && el.usage != 2) return {RenderFormat::R32_UINT, 4, HostKind::kU32};  // shader reads .x
    if (el.usage == 2 && fmt == 6) return {RenderFormat::R8G8B8A8_UINT, 4, HostKind::kU8x4};
    return {RenderFormat::R32G32B32A32_UINT, 16, HostKind::kRecord};
  }
  switch (fmt) {
    case 57: return {RenderFormat::R32G32B32_FLOAT, 12, HostKind::kF32};
    case 37: return {RenderFormat::R32G32_FLOAT, 8, HostKind::kF32};
    case 36: return {RenderFormat::R32_FLOAT, 4, HostKind::kF32};
    case 6:
      if (plain) return {sign ? RenderFormat::R8G8B8A8_SNORM : RenderFormat::R8G8B8A8_UNORM, 4, HostKind::kU8x4};
      break;
    case 25:
      if (plain) return {sign ? RenderFormat::R16G16_SNORM : RenderFormat::R16G16_UNORM, 4, HostKind::kU16x2};
      return {RenderFormat::R32G32_FLOAT, 8, HostKind::kF32};
    case 26:
      if (plain) return {sign ? RenderFormat::R16G16B16A16_SNORM : RenderFormat::R16G16B16A16_UNORM, 8, HostKind::kU16x4};
      break;
    case 31: return {RenderFormat::R16G16_FLOAT, 4, HostKind::kRaw};
    case 32: return {RenderFormat::R16G16B16A16_FLOAT, 8, HostKind::kRaw};
    default: break;
  }
  return {RenderFormat::R32G32B32A32_FLOAT, 16, HostKind::kRecord};
}

void decode_element(const Element& el, uint32_t addr, uint32_t endian, uint8_t* out, const HostFmt& hf) {
  const uint32_t fmt = el.type & 0x3F;
  const bool sign = (el.type >> 8) & 1, integer = (el.type >> 9) & 1;
  const float scale = std::ldexp(1.0f, el.exp);
  float f[4] = {0, 0, 0, 1};
  uint32_t u[4] = {0, 0, 0, 1};
  bool is_float = false;
  auto fixed = [&](uint32_t raw, int bits, int c) {
    int64_t v = raw;
    if (sign && ((raw >> (bits - 1)) & 1)) v -= int64_t(1) << bits;
    u[c] = uint32_t(v);
    float x = float(v);
    if (!integer) x = sign ? std::max(x / float((1 << (bits - 1)) - 1), -1.0f) : x / float((int64_t(1) << bits) - 1);
    f[c] = x * scale;
  };
  switch (fmt) {
    case 6: { const uint32_t w = fetch_dword(addr, endian); for (int c = 0; c < 4; ++c) fixed((w >> (8 * c)) & 0xFF, 8, c); break; }
    case 7: { const uint32_t w = fetch_dword(addr, endian);
      fixed(w & 0x3FF, 10, 0); fixed((w >> 10) & 0x3FF, 10, 1); fixed((w >> 20) & 0x3FF, 10, 2); fixed(w >> 30, 2, 3); break; }
    case 16: case 17: { const uint32_t w = fetch_dword(addr, endian);
      if (uint_usage(el.usage)) { u[0] = w; u[1] = u[2] = u[3] = 0; break; }
      fixed(w & 0x7FF, 11, 0); fixed((w >> 11) & 0x7FF, 11, 1); fixed(w >> 22, 10, 2); break; }
    case 25: { const uint32_t w = fetch_pair(addr, endian); fixed(w & 0xFFFF, 16, 0); fixed(w >> 16, 16, 1); break; }
    case 26: { for (int d = 0; d < 2; ++d) { const uint32_t w = fetch_pair(addr + 4 * d, endian);
        fixed(w & 0xFFFF, 16, 2 * d); fixed(w >> 16, 16, 2 * d + 1); } break; }
    case 31: { const uint32_t w = fetch_pair(addr, endian); f[0] = half_to_float(w & 0xFFFF); f[1] = half_to_float(w >> 16);
      u[0] = w; is_float = true; break; }
    case 32: { for (int d = 0; d < 2; ++d) { const uint32_t w = fetch_pair(addr + 4 * d, endian);
        f[2 * d] = half_to_float(w & 0xFFFF); f[2 * d + 1] = half_to_float(w >> 16); u[d] = w; } is_float = true; break; }
    case 36: case 37: case 38: case 57: {
      const int n = fmt == 36 ? 1 : fmt == 37 ? 2 : fmt == 57 ? 3 : 4;
      for (int c = 0; c < n; ++c) { const uint32_t w = fetch_dword(addr + 4 * c, endian); std::memcpy(&f[c], &w, 4); }
      is_float = true; break; }
    default: {
      static uint64_t logged = 0;
      if (fmt < 64 && !(logged & (1ull << fmt))) {
        logged |= 1ull << fmt;
        REXKRNL_WARN("ORNATIVE vertex format {} (type {:08X}, usage {}) not decoded yet", fmt, el.type, el.usage);
      }
      break;
    }
  }
  if (el.swizzle != kIdentitySwizzle) {  // the live vfetch's dst swizzle: 0-3 = x..w, 4 = 0, 5 = 1
    const float sf[4] = {f[0], f[1], f[2], f[3]};
    const uint32_t su[4] = {u[0], u[1], u[2], u[3]};
    for (int c = 0; c < 4; ++c) {
      const uint32_t sel = (el.swizzle >> (3 * c)) & 7;
      if (sel < 4) { f[c] = sf[sel]; u[c] = su[sel]; }
      else if (sel == 4) { f[c] = 0.0f; u[c] = 0; }
      else if (sel == 5) { f[c] = 1.0f; u[c] = 1; }
    }
  }
  switch (hf.kind) {
    case HostKind::kF32: std::memcpy(out, f, hf.size); return;
    case HostKind::kU32: std::memcpy(out, &u[0], 4); return;
    case HostKind::kRaw: std::memcpy(out, u, hf.size); return;
    case HostKind::kU8x4: for (int c = 0; c < 4; ++c) out[c] = uint8_t(u[c]); return;
    case HostKind::kU16x2:
    case HostKind::kU16x4:
      for (uint32_t c = 0; c < hf.size / 2; ++c) { const uint16_t v = uint16_t(u[c]); std::memcpy(out + 2 * c, &v, 2); }
      return;
    case HostKind::kRecord: break;
  }
  if (uint_usage(el.usage)) {
    // Normals, tangents and binormals reach the shader through
    // tfetchR11G11B10, which unpacks 11_11_10 bits (spec bit 0) and otherwise
    // reinterprets the input as floats: every other format goes over as float
    // bits (the Rare logo's 2_10_10_10 normals were arriving as raw integers).
    // Blend indices are used as numbers and stay integers.
    // Perfect Dark's blend indices are floats (FLOAT2): the shader converts
    // the uint4 input by value, so they go over as the numbers they hold.
    const bool packed = fmt == 16 || fmt == 17;
    if (el.usage == 2 && is_float)
      for (int c = 0; c < 4; ++c) u[c] = uint32_t(std::max(0.0f, std::round(f[c])));
    else if (is_float || (el.usage != 2 && !packed))
      for (int c = 0; c < 4; ++c) std::memcpy(&u[c], &f[c], 4);
    std::memcpy(out, u, 16);
  } else {
    std::memcpy(out, f, 16);
  }
}

// Physical address -> a guest address the CPU can read. Physical memory shows
// up through several aliases and not every page is mapped in every one: the
// 0xA0000000 view, the 0xE0000000 view (whose CPU addresses are 4 KB behind
// the physical address), and 0xC0000000. Pick the first whose first and last
// bytes of [phys, phys+size) can be read.
bool readable_seh(uint32_t a, uint32_t b) {
  OR_GUARD_BEGIN
    volatile uint8_t x = *gptr(a);
    volatile uint8_t y = *gptr(b);
    (void)x; (void)y;
  OR_GUARD_FAULT
    return false;
  OR_GUARD_END
  return true;
}

// parse_vertex_inputs over live microcode, catching a bad page.
bool parse_live_inputs_try(const std::vector<uint8_t>& blob, HostShader& hs, uint32_t live_micro) {
  OR_GUARD_BEGIN
    parse_vertex_inputs(blob, hs, live_micro);
  OR_GUARD_FAULT
    return false;
  OR_GUARD_END
  return true;
}
bool parse_live_inputs_seh(const std::vector<uint8_t>& blob, HostShader& hs, uint32_t live_micro) {
  if (parse_live_inputs_try(blob, hs, live_micro)) return true;
  static bool logged = false;
  if (!logged) {
    logged = true;
    REXKRNL_WARN("ORNATIVE live vertex microcode at {:08X} unreadable; using the shader's own fetches", live_micro);
  }
  return false;
}

uint32_t cpu_view_of_physical(uint32_t phys, uint32_t size) {
  if (!phys) return 0;
  const uint32_t last = size ? size - 1 : 0;
  for (uint32_t base : {0xA0000000u + phys, outrun::E0ViewOfPhysical(phys), 0xC0000000u + phys})
    if (readable_seh(base, base + last)) return base;
  return 0;
}

// --- guest textures -----------------------------------------------------------
//
// A texture's 24-byte fetch constant sits at +28 in its D3D object (the same
// bytes SetTexture copies into the device). Decoded fields (Xenos layout):
//   d0: bits 10-18 clamp x/y/z, 22-30 pitch / 32 texels, 31 tiled
//   d1: bits 0-5 format, 6-7 endian, 12-31 base address / 4 KB (physical)
//   d2: (2D) bits 0-12 width-1, 13-25 height-1
//   d3: bits 1-12 swizzle (3 bits per component: 0-3 = x,y,z,w, 4 = 0, 5 = 1),
//       19-20 mag filter, 21-22 min filter
//   d5: bits 9-10 dimension (1 = 2D)
// Only the base level of 2D textures is uploaded for now (no mips), converted to
// RGBA8 on the CPU with the swizzle applied, since the translated shaders
// leave the fetch-constant swizzle to the hardware.

// XGAddress2DTiledOffset: texel (block) offset of (x, y) in a tiled surface.
uint32_t tiled_offset(uint32_t x, uint32_t y, uint32_t pitch, uint32_t bpb) {
  const uint32_t aligned = (pitch + 31) & ~31u;
  const uint32_t log_bpp = (bpb >> 2) + ((bpb >> 1) >> (bpb >> 2));
  const uint32_t macro = ((x >> 5) + (y >> 5) * (aligned >> 5)) << (log_bpp + 7);
  const uint32_t micro = ((x & 7) + ((y & 6) << 2)) << log_bpp;
  const uint32_t off = macro + ((micro & ~15u) << 1) + (micro & 15) + ((y & 8) << (3 + log_bpp)) + ((y & 1) << 4);
  return (((off & ~511u) << 3) + ((off & 448) << 2) + (off & 63) + ((y & 16) << 7) +
          (((((y & 8) >> 2) + (x >> 3)) & 3) << 6)) >> log_bpp;
}

struct TexFormat {
  uint32_t bpb, block;  // bytes per block, block size in texels (1 or 4)
};
bool tex_format(uint32_t fmt, TexFormat& f) {
  switch (fmt) {
    case 2: f = {1, 1}; return true;                       // k_8
    case 3: case 4: case 10: case 15: f = {2, 1}; return true;  // 1555, 565, 8_8, 4444
    case 6: f = {4, 1}; return true;                       // 8888
    case 18: f = {8, 4}; return true;                      // DXT1
    case 19: case 20: f = {16, 4}; return true;            // DXT2/3, DXT4/5
    default: return false;
  }
}

inline uint32_t swap_by_endian(uint32_t w, uint32_t endian) {
  switch (endian & 3) {
    case 1: return ((w & 0x00FF00FFu) << 8) | ((w >> 8) & 0x00FF00FFu);
    case 2: return __builtin_bswap32(w);
    case 3: return (w << 16) | (w >> 16);
    default: return w;
  }
}

void rgb565(uint16_t c, uint8_t* o) {
  o[0] = uint8_t(((c >> 11) & 31) * 255 / 31);
  o[1] = uint8_t(((c >> 5) & 63) * 255 / 63);
  o[2] = uint8_t((c & 31) * 255 / 31);
}

// Decodes one block (already endian-swapped to little-endian) into RGBA texels
// laid out as x,y,z,w components (Xenos component order: x = lowest bits).
void decode_block(uint32_t fmt, const uint8_t* b, uint8_t out[16][4]) {
  switch (fmt) {
    case 2: out[0][0] = out[0][1] = out[0][2] = out[0][3] = b[0]; break;
    case 10: out[0][0] = b[0]; out[0][1] = b[1]; out[0][2] = 0; out[0][3] = 255; break;
    case 4: { uint16_t c = uint16_t(b[0] | b[1] << 8); out[0][2] = uint8_t((c & 31) * 255 / 31);
      out[0][1] = uint8_t(((c >> 5) & 63) * 255 / 63); out[0][0] = uint8_t(((c >> 11) & 31) * 255 / 31); out[0][3] = 255; break; }
    case 3: { uint16_t c = uint16_t(b[0] | b[1] << 8); out[0][0] = uint8_t((c & 31) * 255 / 31);
      out[0][1] = uint8_t(((c >> 5) & 31) * 255 / 31); out[0][2] = uint8_t(((c >> 10) & 31) * 255 / 31); out[0][3] = (c >> 15) ? 255 : 0; break; }
    case 15: { uint16_t c = uint16_t(b[0] | b[1] << 8);
      for (int k = 0; k < 4; ++k) out[0][k] = uint8_t(((c >> (4 * k)) & 15) * 17); break; }
    case 6: for (int k = 0; k < 4; ++k) out[0][k] = b[k]; break;
    case 18: case 19: case 20: {
      const uint8_t* cb = fmt == 18 ? b : b + 8;
      uint8_t pal[4][4];
      const uint16_t c0 = uint16_t(cb[0] | cb[1] << 8), c1 = uint16_t(cb[2] | cb[3] << 8);
      rgb565(c0, pal[0]); rgb565(c1, pal[1]);
      pal[0][3] = pal[1][3] = pal[2][3] = pal[3][3] = 255;
      if (fmt != 18 || c0 > c1) {
        for (int k = 0; k < 3; ++k) { pal[2][k] = uint8_t((2 * pal[0][k] + pal[1][k]) / 3); pal[3][k] = uint8_t((pal[0][k] + 2 * pal[1][k]) / 3); }
      } else {
        for (int k = 0; k < 3; ++k) { pal[2][k] = uint8_t((pal[0][k] + pal[1][k]) / 2); pal[3][k] = 0; }
        pal[3][3] = 0;
      }
      const uint32_t bits = uint32_t(cb[4]) | uint32_t(cb[5]) << 8 | uint32_t(cb[6]) << 16 | uint32_t(cb[7]) << 24;
      for (int t = 0; t < 16; ++t) std::memcpy(out[t], pal[(bits >> (2 * t)) & 3], 4);
      if (fmt == 19) {
        for (int t = 0; t < 16; ++t) out[t][3] = uint8_t(((b[t / 2] >> (4 * (t & 1))) & 15) * 17);
      } else if (fmt == 20) {
        uint8_t a[8] = {b[0], b[1]};
        if (a[0] > a[1]) for (int k = 2; k < 8; ++k) a[k] = uint8_t(((8 - k) * a[0] + (k - 1) * a[1]) / 7);
        else { for (int k = 2; k < 6; ++k) a[k] = uint8_t(((6 - k) * a[0] + (k - 1) * a[1]) / 5); a[6] = 0; a[7] = 255; }
        uint64_t ab = 0;
        for (int k = 0; k < 6; ++k) ab |= uint64_t(b[2 + k]) << (8 * k);
        for (int t = 0; t < 16; ++t) out[t][3] = a[(ab >> (3 * t)) & 7];
      }
      break;
    }
  }
}

// Decodes a whole 2D level into RGBA8 (with the swizzle); false on a fault.
bool decode_texture_seh(uint32_t addr, uint32_t fmt, uint32_t endian, bool tiled, uint32_t width, uint32_t height,
                        uint32_t pitch, uint32_t swizzle, uint8_t* out, uint32_t row_bytes, uint32_t ox = 0,
                        uint32_t oy = 0) {
  TexFormat tf;
  if (!tex_format(fmt, tf)) return false;
  const uint32_t bw = (width + tf.block - 1) / tf.block, bh = (height + tf.block - 1) / tf.block;
  const uint32_t pitch_blocks = std::max<uint32_t>(pitch / tf.block, bw);
  OR_GUARD_BEGIN
    for (uint32_t by = 0; by < bh; ++by) {
      for (uint32_t bx = 0; bx < bw; ++bx) {
        const uint32_t idx = tiled ? tiled_offset(bx + ox, by + oy, pitch_blocks, tf.bpb)
                                   : (by + oy) * pitch_blocks + bx + ox;
        uint8_t raw[16];
        std::memcpy(raw, gptr(addr) + idx * tf.bpb, tf.bpb);
        for (uint32_t k = 0; k + 3 < tf.bpb + 3 && k < tf.bpb; k += 4) {
          uint32_t w = 0;
          std::memcpy(&w, raw + k, std::min<uint32_t>(4, tf.bpb - k));
          w = tf.bpb >= 4 ? swap_by_endian(w, endian) : (endian == 1 || endian == 2 ? ((w & 0xFF) << 8 | (w >> 8 & 0xFF)) : w);
          std::memcpy(raw + k, &w, std::min<uint32_t>(4, tf.bpb - k));
        }
        uint8_t texels[16][4];
        decode_block(fmt, raw, texels);
        const uint32_t n = tf.block;
        for (uint32_t ty = 0; ty < n; ++ty)
          for (uint32_t tx = 0; tx < n; ++tx) {
            const uint32_t x = bx * n + tx, y = by * n + ty;
            if (x >= width || y >= height) continue;
            const uint8_t* src = texels[ty * n + tx];
            uint8_t* dst = out + size_t(y) * row_bytes + size_t(x) * 4;
            for (int c = 0; c < 4; ++c) {
              const uint32_t sel = (swizzle >> (3 * c)) & 7;
              dst[c] = sel < 4 ? src[sel] : sel == 4 ? 0 : 255;
            }
          }
      }
    }
  OR_GUARD_FAULT
    return false;
  OR_GUARD_END
  return true;
}

// Debug: decoded RGBA texture -> <exe>\native_textures\<object>_f<fmt>_<w>x<h>.bmp.
void dump_texture(uint32_t tex, uint32_t fmt, uint32_t width, uint32_t height, const uint8_t* rgba, uint32_t row_bytes) {
  const std::wstring dir = exe_dir() + L"\\native_textures";
  CreateDirectoryW(dir.c_str(), nullptr);
  wchar_t name[96];
  swprintf(name, 96, L"\\%08X_f%u_%ux%u.bmp", tex, fmt, width, height);
  FILE* f = _wfopen((dir + name).c_str(), L"wb");
  if (!f) return;
  const uint32_t image = width * height * 4;
  uint8_t h[54] = {'B', 'M'};
  auto put = [&](int at, uint32_t v) { std::memcpy(h + at, &v, 4); };
  put(2, 54 + image); put(10, 54); put(14, 40); put(18, width); put(22, uint32_t(-int32_t(height)));
  h[26] = 1; h[28] = 32; put(34, image);
  std::fwrite(h, 1, 54, f);
  std::vector<uint8_t> row(width * 4);
  for (uint32_t y = 0; y < height; ++y) {
    const uint8_t* src = rgba + size_t(y) * row_bytes;
    for (uint32_t x = 0; x < width; ++x) {
      row[x * 4 + 0] = src[x * 4 + 2]; row[x * 4 + 1] = src[x * 4 + 1];
      row[x * 4 + 2] = src[x * 4 + 0]; row[x * 4 + 3] = src[x * 4 + 3];
    }
    std::fwrite(row.data(), 1, row.size(), f);
  }
  std::fclose(f);
}

// Packed mips (fetch dword 5 bit 11): a base level whose shorter side (rounded
// up to a power of two) is 16 texels or less lies inside the 32x32 mip-tail
// tile, 16 texels across (taller than wide or square) or down (wider), as in
// the SDK's TextureInfo::GetPackedTileOffset. Offsets are in blocks.
void packed_base_offset(const uint32_t* f, uint32_t width, uint32_t height, uint32_t block, uint32_t& ox, uint32_t& oy) {
  ox = oy = 0;
  if (!((f[5] >> 11) & 1)) return;
  const auto log2_ceil = [](uint32_t v) { uint32_t l = 0; while ((1u << l) < v) ++l; return l; };
  const uint32_t lw = log2_ceil(width), lh = log2_ceil(height);
  if (std::min(lw, lh) > 4) return;
  if (lw > lh) oy = 16 / block; else ox = 16 / block;
}

// Untiles one level of DXT blocks into rows of `row_pitch` bytes, swapping
// each 16-bit word (DXT data is 8in16): the result is a little-endian BCn level.
bool untile_blocks_seh(uint32_t addr, uint32_t endian, bool tiled, uint32_t bw, uint32_t bh, uint32_t pitch_blocks,
                       uint32_t bpb, uint8_t* out, uint32_t row_pitch, uint32_t ox = 0, uint32_t oy = 0) {
  OR_GUARD_BEGIN
    for (uint32_t by = 0; by < bh; ++by) {
      uint8_t* row = out + size_t(by) * row_pitch;
      for (uint32_t bx = 0; bx < bw; ++bx) {
        const uint32_t idx = tiled ? tiled_offset(bx + ox, by + oy, pitch_blocks, bpb) : (by + oy) * pitch_blocks + bx + ox;
        const uint8_t* src = gptr(addr) + size_t(idx) * bpb;
        uint8_t* dst = row + size_t(bx) * bpb;
        if (endian == 1 || endian == 2)
          for (uint32_t k = 0; k < bpb; k += 2) { dst[k] = src[k + 1]; dst[k + 1] = src[k]; }
        else
          std::memcpy(dst, src, bpb);
      }
    }
  OR_GUARD_FAULT
    return false;
  OR_GUARD_END
  return true;
}

// A guest texture made ready in ordinary memory, on the game thread or on the
// texture worker: its levels laid out with the row pitch the upload footprint
// needs (256-byte aligned), so committing it is a copy.
struct PreparedTexture {
  bool ok = false;
  RenderFormat format = RenderFormat::R8G8B8A8_UNORM;
  uint32_t width = 0, height = 0;
  uint32_t block_bytes = 4, block = 1;  // footprint row width (texels) = row_pitch / block_bytes * block
  struct Level {
    uint32_t w, h, rows, row_pitch;
    size_t offset;
  };
  std::vector<Level> levels;  // faces x mips, face by face
  std::vector<uint8_t> data;
  uint32_t faces = 1;  // 6: a cube map
  int8_t keyboard = -1;  // as ResolvedTexture::keyboard
  int8_t hud_mode = -1;  // as ResolvedTexture::hud_mode
  bool hud_pending = false;  // as ResolvedTexture::hud_pending
  uint64_t pack_key = 0;      // as ResolvedTexture::pack_key
  bool pack_pending = false;  // as ResolvedTexture::pack_pending
  bool replaced = false;      // a pack or AI image (full mip chain)
};

// Keyboard keys in the menus' button icons for keyboard prompts (user request),
// and Kenney's icons for PlayStation, Nintendo, Steam Deck and Xbox Series
// controllers (pad_icons.h: Help & Options > Settings > Button Prompts and
// Controller Icons): the front end's 2048x2048 DXT3 atlas holds the 36x36 A, X
// and Y icons in a row at (1288, 1008) and the B icon at (2012, 732). Each is
// drawn over in place with a key cap naming the key that does that job in
// the menus (Enter, Esc, Q, E) or with the controller's button in that place,
// so every screen that shows them changes alike. The game's own style (an Xbox
// pad, or Controller Icons > Xbox 360) leaves the atlas as it is.
namespace keyglyphs {
struct Icon { uint32_t x, y; char button; const char* key; outrun::pad_icons::Button pad; };
constexpr Icon kIcons[] = {{1288, 1008, 'A', "Enter", outrun::pad_icons::kA},
                           {2012, 732, 'B', "Esc", outrun::pad_icons::kB},
                           {1324, 1008, 'X', "Q", outrun::pad_icons::kX},
                           {1360, 1008, 'Y', "E", outrun::pad_icons::kY}};
constexpr uint32_t kSize = 36;

uint16_t to565(int r, int g, int b) { return uint16_t(((r * 31 + 127) / 255) << 11 | ((g * 63 + 127) / 255) << 5 | ((b * 31 + 127) / 255)); }
void from565(uint16_t c, int& r, int& g, int& b) {
  r = ((c >> 11) & 31) * 255 / 31; g = ((c >> 5) & 63) * 255 / 63; b = (c & 31) * 255 / 31;
}

// The mean colour of a BC2 block's endpoints: enough to tell the icons apart.
void block_colour(const uint8_t* block, int& r, int& g, int& b) {
  int r0, g0, b0, r1, g1, b1;
  from565(uint16_t(block[8] | block[9] << 8), r0, g0, b0);
  from565(uint16_t(block[10] | block[11] << 8), r1, g1, b1);
  r = (r0 + r1) / 2; g = (g0 + g1) / 2; b = (b0 + b1) / 2;
}

#if !defined(_WIN32)
// Linux: the key's name in a bold face from the system fonts, with stb_truetype
// (as GDI's DrawText does on Windows: em height, centred, grey anti-aliasing).
std::vector<uint8_t> load_key_font() {
  for (const char* path : {"/System/Library/Fonts/Supplemental/Arial Black.ttf",
                           "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
                           "/usr/share/fonts/noto/NotoSans-Black.ttf", "/usr/share/fonts/noto/NotoSans-Bold.ttf",
                           "/usr/share/fonts/TTF/NotoSans-Bold.ttf", "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
                           "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
                           "/usr/share/fonts/liberation/LiberationSans-Bold.ttf",
                           "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"}) {
    std::ifstream in(path, std::ios::binary);
    if (in) return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
  }
  return {};
}
void text_coverage_stb(const char* name, bool word, float x0, float y0, float x1, float y1, std::vector<uint8_t>& cover) {
  static const std::vector<uint8_t> ttf = load_key_font();
  if (ttf.empty()) return;
  stbtt_fontinfo font;
  if (!stbtt_InitFont(&font, ttf.data(), stbtt_GetFontOffsetForIndex(ttf.data(), 0))) return;
  int ascent = 0, descent = 0, gap = 0;
  stbtt_GetFontVMetrics(&font, &ascent, &descent, &gap);
  for (int height = word ? 15 : 17; height >= 8; --height) {
    const float sc = stbtt_ScaleForMappingEmToPixels(&font, float(height));
    float width = 0;
    for (const char* c = name; *c; ++c) {
      int adv = 0, lsb = 0;
      stbtt_GetCodepointHMetrics(&font, *c, &adv, &lsb);
      width += adv * sc;
      if (c[1]) width += sc * stbtt_GetCodepointKernAdvance(&font, c[0], c[1]);
    }
    if (width > int(x1 - x0) - 4 && height != 8) continue;
    float pen = (x0 + x1 - width) * 0.5f;
    const float baseline = (y0 + y1) * 0.5f + (ascent + descent) * sc * 0.5f;
    for (const char* c = name; *c; ++c) {
      const float fx = pen - std::floor(pen);
      int bx0, by0, bx1, by1;
      stbtt_GetCodepointBitmapBoxSubpixel(&font, *c, sc, sc, fx, 0, &bx0, &by0, &bx1, &by1);
      const int gw = bx1 - bx0, gh = by1 - by0;
      if (gw > 0 && gh > 0) {
        std::vector<uint8_t> glyph(size_t(gw) * gh);
        stbtt_MakeCodepointBitmapSubpixel(&font, glyph.data(), gw, gh, gw, sc, sc, fx, 0, *c);
        const int ox = int(std::floor(pen)) + bx0, oy = int(std::lround(baseline)) + by0;
        for (int y = 0; y < gh; ++y)
          for (int x = 0; x < gw; ++x) {
            const int px = ox + x, py = oy + y;
            if (px < 0 || py < 0 || px >= int(kSize) || py >= int(kSize)) continue;
            uint8_t& d = cover[size_t(py) * kSize + px];
            d = std::max(d, glyph[size_t(y) * gw + x]);
          }
      }
      int adv = 0, lsb = 0;
      stbtt_GetCodepointHMetrics(&font, *c, &adv, &lsb);
      pen += adv * sc;
      if (c[1]) pen += sc * stbtt_GetCodepointKernAdvance(&font, c[0], c[1]);
    }
    return;
  }
}
#endif

// A key cap (RGBA, 36x36): a light rounded key with a dark edge and the key's
// name in a heavy face, sized to fit.
std::vector<uint8_t> render_key(const char* name) {
  std::vector<uint8_t> rgba(kSize * kSize * 4, 0);
  const bool word = std::strlen(name) > 1;
  // Letter keys are square, as tall as the word keys (Esc, Enter).
  const float x0 = word ? 1.5f : 7.5f, y0 = 7.5f, x1 = word ? kSize - 1.5f : kSize - 7.5f, y1 = kSize - 7.5f,
              radius = word ? 5.0f : 4.0f;
  // Text coverage from GDI (grey anti-aliasing, white on black).
  std::vector<uint8_t> cover(kSize * kSize, 0);
#if !defined(_WIN32)
  text_coverage_stb(name, word, x0, y0, x1, y1, cover);
#else
  if (HDC dc = CreateCompatibleDC(nullptr)) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = int(kSize);
    bi.bmiHeader.biHeight = -int(kSize);
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    if (HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0)) {
      HGDIOBJ old = SelectObject(dc, bmp);
      std::memset(bits, 0, kSize * kSize * 4);
      for (int height = word ? 15 : 17; height >= 8; --height) {
        HFONT font = CreateFontA(-height, 0, 0, 0, FW_HEAVY, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, "Segoe UI");
        HGDIOBJ oldFont = SelectObject(dc, font);
        SIZE extent{};
        GetTextExtentPoint32A(dc, name, int(std::strlen(name)), &extent);
        if (extent.cx <= int(x1 - x0) - 4 || height == 8) {
          SetBkMode(dc, TRANSPARENT);
          SetTextColor(dc, RGB(255, 255, 255));
          RECT rc{int(x0), int(y0), int(x1), int(y1)};
          DrawTextA(dc, name, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
          GdiFlush();
          const auto* px = static_cast<const uint8_t*>(bits);
          for (uint32_t i = 0; i < kSize * kSize; ++i) cover[i] = px[i * 4 + 1];
          SelectObject(dc, oldFont);
          DeleteObject(font);
          break;
        }
        SelectObject(dc, oldFont);
        DeleteObject(font);
      }
      SelectObject(dc, old);
      DeleteObject(bmp);
    }
    DeleteDC(dc);
  }
#endif
  for (uint32_t y = 0; y < kSize; ++y)
    for (uint32_t x = 0; x < kSize; ++x) {
      // Signed distance to the rounded rectangle, anti-aliased over a pixel.
      const float px = x + 0.5f, py = y + 0.5f;
      const float qx = std::max(std::abs(px - (x0 + x1) / 2) - ((x1 - x0) / 2 - radius), 0.0f);
      const float qy = std::max(std::abs(py - (y0 + y1) / 2) - ((y1 - y0) / 2 - radius), 0.0f);
      const float d = std::sqrt(qx * qx + qy * qy) - radius;
      const float shape = std::clamp(0.5f - d, 0.0f, 1.0f), face = std::clamp(-1.5f - d, 0.0f, 1.0f);
      const float t = cover[y * kSize + x] / 255.0f;
      float r = 20 + (226 - 20) * face, g = 24 + (229 - 24) * face, b = 40 + (236 - 40) * face;
      r += (28 - r) * t; g += (32 - g) * t; b += (48 - b) * t;
      uint8_t* o = &rgba[(y * kSize + x) * 4];
      o[0] = uint8_t(r); o[1] = uint8_t(g); o[2] = uint8_t(b); o[3] = uint8_t(shape * 255.0f + 0.5f);
    }
  return rgba;
}

// One 4x4 block of RGBA to BC2: explicit 4-bit alpha, then the colours as two
// endpoints (the darkest and lightest visible texels) and their blends.
void encode_bc2(const uint8_t* rgba, uint32_t stride, uint8_t* out) {
  int lo = 1 << 30, hi = -1, li = 0, hi_i = 0;
  for (int i = 0; i < 16; ++i) {
    const uint8_t* t = rgba + (i / 4) * stride + (i % 4) * 4;
    const int a4 = (t[3] * 15 + 127) / 255;
    out[i / 2] = uint8_t((i & 1) ? (out[i / 2] | a4 << 4) : a4);
    if (t[3] < 8) continue;
    const int l = t[0] * 3 + t[1] * 6 + t[2];
    if (l < lo) { lo = l; li = i; }
    if (l > hi) { hi = l; hi_i = i; }
  }
  const uint8_t* a = rgba + (hi_i / 4) * stride + (hi_i % 4) * 4;
  const uint8_t* b = rgba + (li / 4) * stride + (li % 4) * 4;
  const uint16_t c0 = to565(a[0], a[1], a[2]), c1 = to565(b[0], b[1], b[2]);
  int pr[4], pg[4], pb[4];
  from565(c0, pr[0], pg[0], pb[0]);
  from565(c1, pr[1], pg[1], pb[1]);
  pr[2] = (2 * pr[0] + pr[1]) / 3; pg[2] = (2 * pg[0] + pg[1]) / 3; pb[2] = (2 * pb[0] + pb[1]) / 3;
  pr[3] = (pr[0] + 2 * pr[1]) / 3; pg[3] = (pg[0] + 2 * pg[1]) / 3; pb[3] = (pb[0] + 2 * pb[1]) / 3;
  uint32_t indices = 0;
  for (int i = 0; i < 16; ++i) {
    const uint8_t* t = rgba + (i / 4) * stride + (i % 4) * 4;
    int best = 0, dist = 1 << 30;
    for (int k = 0; k < 4; ++k) {
      const int d = (t[0] - pr[k]) * (t[0] - pr[k]) + (t[1] - pg[k]) * (t[1] - pg[k]) + (t[2] - pb[k]) * (t[2] - pb[k]);
      if (d < dist) { dist = d; best = k; }
    }
    indices |= uint32_t(best) << (i * 2);
  }
  out[8] = uint8_t(c0); out[9] = uint8_t(c0 >> 8); out[10] = uint8_t(c1); out[11] = uint8_t(c1 >> 8);
  for (int k = 0; k < 4; ++k) out[12 + k] = uint8_t(indices >> (k * 8));
}

// The menu atlas? Its icons' colours give it away (green A, red B, blue X,
// yellow Y). Then the keys or Kenney's icons go in (pad_icons::AtlasStyle).
// Returns PreparedTexture::keyboard: the style shown.
int8_t apply(PreparedTexture& p, uint32_t fmt) {
  if (fmt != 19 || p.width != 2048 || p.height != 2048 || p.levels.empty()) return -1;
  const auto& lv = p.levels[0];
  auto block = [&](uint32_t x, uint32_t y) { return p.data.data() + lv.offset + size_t(y / 4) * lv.row_pitch + size_t(x / 4) * 16; };
  for (const Icon& icon : kIcons) {
    int r, g, b;
    block_colour(block(icon.x + 16, icon.y + 16), r, g, b);
    const bool ok = icon.button == 'A' ? g > r + 40 && g > b + 40
                  : icon.button == 'B' ? r > g + 60 && r > b + 60
                  : icon.button == 'X' ? b > r + 40 && b > g
                                       : r > b + 60 && g > b + 40;
    if (!ok) return -1;
  }
  const int style = outrun::pad_icons::AtlasStyle();
  if (style == outrun::pad_icons::kGameArt) return 0;
  // Each style's four icons, made once (the texture worker and the game thread may both get here).
  static std::mutex made_lock;
  static std::vector<std::vector<uint8_t>> made[outrun::pad_icons::kSteamDeck + 1];
  std::vector<std::vector<uint8_t>> icons;
  {
    std::lock_guard lock(made_lock);
    auto& m = made[std::clamp(style, 0, int(outrun::pad_icons::kSteamDeck))];
    if (m.empty())
      for (const Icon& icon : kIcons)
        m.push_back(style == outrun::pad_icons::kKeys ? render_key(icon.key)
                                                      : outrun::pad_icons::RenderIcon(style, icon.pad, kSize));
    icons = m;
  }
  for (size_t i = 0; i < std::size(kIcons); ++i) {
    if (icons[i].size() != kSize * kSize * 4) continue;  // (no icon: the game's own stays)
    for (uint32_t by = 0; by < kSize; by += 4)
      for (uint32_t bx = 0; bx < kSize; bx += 4)
        encode_bc2(icons[i].data() + (by * kSize + bx) * 4, kSize * 4, block(kIcons[i].x + bx, kIcons[i].y + by));
  }
  return int8_t(style);
}
}  // namespace keyglyphs

// DXT1/3/5 textures go to the GPU compressed (BC1/2/3), with the game's own mip
// chain: level 0 at the base address, levels 1.. one after another from the mip
// address, each padded to 32x32-block tiles and 4 KB. From the first level
// with a side of 16 texels or less they're packed together into one tile (the
// mip tail), each at its own offset, as the classic renderer reads them (they
// used to be left out). Sizes that aren't powers of two store their mips as
// levels of the size rounded up to powers of two, as the SDK's
// GetGuestTextureLayout reads them; they used to go to the RGBA path, whose
// box-filtered mips differ from the game's. Ported from the GoldenEye port's
// native renderer. The plain swizzle and a base level of whole blocks only;
// returns false to leave the texture to the RGBA path.
bool prepare_bc(const uint32_t* f, uint32_t addr, uint32_t tex, PreparedTexture& p) {
  constexpr uint32_t swizzle_identity = 0x688;
  const uint32_t fmt = f[1] & 0x3F, endian = (f[1] >> 6) & 3;
  const bool tiled = (f[0] >> 31) & 1;
  const uint32_t width = (f[2] & 0x1FFF) + 1, height = ((f[2] >> 13) & 0x1FFF) + 1;
  const uint32_t pitch = ((f[0] >> 22) & 0x1FF) * 32, swizzle = (f[3] >> 1) & 0xFFF;
  if ((fmt != 18 && fmt != 19 && fmt != 20) || swizzle != swizzle_identity || !REXCVAR_GET(gpu_native_bc_textures))
    return false;
  if (width % 4 || height % 4) return false;  // the host's BCn base level is whole blocks
  const bool pow2 = (width & (width - 1)) == 0 && (height & (height - 1)) == 0;
  if (!pow2 && !tiled) return false;  // (linear mips: the RGBA path's rebuilt chain, as before)
  const uint32_t bpb = fmt == 18 ? 8 : 16;
  p.format = fmt == 18 ? RenderFormat::BC1_UNORM : fmt == 19 ? RenderFormat::BC2_UNORM : RenderFormat::BC3_UNORM;
  p.width = width; p.height = height; p.block_bytes = bpb; p.block = 4;
  const uint32_t mip_phys = f[5] & 0xFFFFF000u, guest_last = (f[4] >> 6) & 0xF;
  const auto log2_ceil = [](uint32_t v) { uint32_t l = 0; while ((1u << l) < v) ++l; return l; };
  const auto blocks = [](uint32_t texels) { return std::max(1u, (texels + 3) / 4); };
  // Mips are stored (pitch, tiles, size) as levels of the base size rounded up to powers of two.
  const uint32_t pow2_w = 1u << log2_ceil(width), pow2_h = 1u << log2_ceil(height);
  // The packed mip tail: from the first level whose shorter side is 16 texels or
  // less, the remaining levels share one 32x32-block tile at the address that
  // level would have, each at its own offset (the SDK's GetPackedMipOffset).
  const bool packed_mips = (f[5] >> 11) & 1;
  const uint32_t min_log = std::min(log2_ceil(width), log2_ceil(height));
  const uint32_t packed_level = packed_mips ? (min_log > 4 ? min_log - 4 : 0) : 32;
  uint32_t levels = 1;
  if (tiled && mip_phys)
    while (levels <= guest_last && std::max(width >> levels, height >> levels) >= 1) ++levels;
  const uint32_t mip_addr = levels > 1 ? (mip_phys >= 0xE0000000u ? gpu_view(mip_phys) : cpu_view_of_physical(mip_phys & 0x1FFFFFFFu, 4096))
                                       : 0;
  if (levels > 1 && !mip_addr) levels = 1;
  // Block offset of level l inside the packed tail.
  const auto packed_offset = [&](uint32_t l, uint32_t& bx, uint32_t& by) {
    const uint32_t lw = log2_ceil(width), lh = log2_ceil(height);
    const uint32_t base = min_log > 4 ? min_log - 4 : 0, pm = l - base;
    uint32_t x = 0, y = 0;
    if (pm < 3) {
      if (lw > lh) y = 16 >> pm; else x = 16 >> pm;
    } else {
      if (lw > lh) x = (1u << (lw - base)) >> (pm - 2); else y = (1u << (lh - base)) >> (pm - 2);
    }
    bx = x / 4;
    by = y / 4;
  };
  size_t total = 0;
  for (uint32_t l = 0; l < levels; ++l) {
    const uint32_t w = std::max(1u, width >> l), h = std::max(1u, height >> l), bw = blocks(w), bh = blocks(h);
    const uint32_t row_pitch = (bw * bpb + 255) & ~255u;
    p.levels.push_back({w, h, bh, row_pitch, total});
    total += size_t(row_pitch) * bh;
  }
  p.data.resize(total);
  uint32_t level_addr = addr;
  for (uint32_t l = 0; l < levels; ++l) {
    const PreparedTexture::Level& lv = p.levels[l];
    const uint32_t bw = blocks(lv.w), bh = lv.rows;
    const uint32_t stored_bw = blocks(pow2_w >> l), stored_bh = blocks(pow2_h >> l);
    const bool in_tail = l >= 1 && l >= packed_level;
    // A level in the packed tail is addressed within the tail level's tiles.
    const uint32_t tail = std::max(packed_level, 1u);
    const uint32_t pitch_blocks = l == 0 ? std::max(pitch / 4, bw) : in_tail ? blocks(pow2_w >> tail) : stored_bw;
    if (l == 1) level_addr = mip_addr;
    uint32_t ox = 0, oy = 0;
    if (l == 0) packed_base_offset(f, width, height, 4, ox, oy);
    else if (in_tail) packed_offset(l, ox, oy);
    if (!untile_blocks_seh(level_addr, endian, tiled, bw, bh, pitch_blocks, bpb, p.data.data() + lv.offset, lv.row_pitch,
                           ox, oy)) {
      if (l == 0) return true;  // handled, failed
      p.levels.resize(l);       // the chain so far is still usable
      break;
    }
    if (REXCVAR_GET(gpu_native_dump_textures)) {
      std::vector<uint8_t> rgba(size_t(lv.w) * lv.h * 4);
      if (decode_texture_seh(level_addr, fmt, endian, tiled, lv.w, lv.h, pitch_blocks * 4, swizzle_identity, rgba.data(),
                             lv.w * 4, ox, oy))
        dump_texture(tex + l * 0x10000000u, fmt, lv.w, lv.h, rgba.data(), lv.w * 4);
    }
    if (l >= 1 && !in_tail) {  // next level: this one's 32x32-block tiles, 4 KB aligned (the tail stays put)
      const uint64_t size = uint64_t((stored_bw + 31) & ~31u) * ((stored_bh + 31) & ~31u) * bpb;
      level_addr += uint32_t((size + 4095) & ~4095ull);
    }
  }
  p.ok = true;
  p.keyboard = keyglyphs::apply(p, fmt);
  if (REXCVAR_GET(gpu_native_log_creation))
    REXKRNL_INFO("ORNATIVE texture {:08X}: BC{} {}x{} {} levels (mips at {:08X})", tex, fmt - 17, width, height,
                 p.levels.size(), mip_phys);
  return true;
}

// Everything else is decoded to RGBA8; mip levels the guest texture has (fetch
// dword 4 bits 6-9 = last level) are rebuilt from level 0 with a box filter.
void fill_rgba_levels(PreparedTexture& p, std::vector<uint8_t> prev, uint32_t width, uint32_t height, uint32_t levels);

void prepare_rgba(const uint32_t* f, uint32_t addr, uint32_t tex, PreparedTexture& p) {
  const uint32_t fmt = f[1] & 0x3F, endian = (f[1] >> 6) & 3;
  const bool tiled = (f[0] >> 31) & 1;
  const uint32_t width = (f[2] & 0x1FFF) + 1, height = ((f[2] >> 13) & 0x1FFF) + 1;
  const uint32_t pitch = ((f[0] >> 22) & 0x1FF) * 32, swizzle = (f[3] >> 1) & 0xFFF;
  uint32_t levels = 1;
  const uint32_t guest_last = REXCVAR_GET(gpu_native_all_mips) ? 15 : (f[4] >> 6) & 0xF;
  while (levels <= guest_last && std::max(width, height) >> levels) ++levels;
  std::vector<uint8_t> prev(size_t(width) * height * 4);
  TexFormat tf{};
  tex_format(fmt, tf);
  uint32_t ox = 0, oy = 0;
  packed_base_offset(f, width, height, std::max(1u, tf.block), ox, oy);
  if (!decode_texture_seh(addr, fmt, endian, tiled, width, height, std::max(pitch, width), swizzle, prev.data(), width * 4,
                          ox, oy))
    return;
  if (REXCVAR_GET(gpu_native_log_creation))
    REXKRNL_INFO("ORNATIVE texture {:08X}: d0 {:08X} d3 {:08X} fmt {} {}x{} pitch {} tiled {} endian {} swizzle {:03X} d4 {:08X} d5 {:08X} "
                 "levels {}", tex, f[0], f[3], fmt, width, height, pitch, tiled, endian, swizzle, f[4], f[5], levels);
  if (REXCVAR_GET(gpu_native_dump_textures)) dump_texture(tex, fmt, width, height, prev.data(), width * 4);
  fill_rgba_levels(p, std::move(prev), width, height, levels);
}

// `prev`: the base level, RGBA8 rows of width * 4 bytes. Fills `p` with it and
// `levels - 1` box-filtered mips.
void fill_rgba_levels(PreparedTexture& p, std::vector<uint8_t> prev, uint32_t width, uint32_t height, uint32_t levels) {
  std::vector<uint8_t> cur;
  p.format = RenderFormat::R8G8B8A8_UNORM;
  p.width = width; p.height = height; p.block_bytes = 4; p.block = 1;
  size_t total = 0;
  for (uint32_t l = 0, w = width, h = height; l < levels; ++l, w = std::max(1u, w / 2), h = std::max(1u, h / 2)) {
    const uint32_t row_pitch = (w * 4 + 255) & ~255u;
    p.levels.push_back({w, h, h, row_pitch, total});
    total += size_t(row_pitch) * h;
  }
  p.data.resize(total);
  uint32_t w = width, h = height;
  for (uint32_t l = 0; l < levels; ++l) {
    const PreparedTexture::Level& lv = p.levels[l];
    if (l) {  // box-filter the previous level
      cur.resize(size_t(lv.w) * lv.h * 4);
      const size_t sp = size_t(w) * 4;
      for (uint32_t y = 0; y < lv.h; ++y) {
        const uint8_t* r0 = prev.data() + std::min(y * 2, h - 1) * sp;
        const uint8_t* r1 = prev.data() + std::min(y * 2 + 1, h - 1) * sp;
        uint8_t* d = cur.data() + size_t(y) * lv.w * 4;
        for (uint32_t x = 0; x < lv.w; ++x) {
          const uint32_t a = std::min(x * 2, w - 1) * 4, b = std::min(x * 2 + 1, w - 1) * 4;
          for (int c = 0; c < 4; ++c) d[x * 4 + c] = uint8_t((r0[a + c] + r0[b + c] + r1[a + c] + r1[b + c] + 2) >> 2);
        }
      }
      prev.swap(cur);
      w = lv.w; h = lv.h;
    }
    for (uint32_t y = 0; y < lv.h; ++y)
      std::memcpy(p.data.data() + lv.offset + size_t(y) * lv.row_pitch, prev.data() + size_t(y) * lv.w * 4, size_t(lv.w) * 4);
  }
  p.ok = true;
}

void prepare_2d(const uint32_t* f, uint32_t addr, uint32_t tex, PreparedTexture& p) {
  if (!prepare_bc(f, addr, tex, p)) prepare_rgba(f, addr, tex, p);
}

// Cube maps (fetch dimension 3; Perfect Dark's shiny surfaces: logos, metal,
// flags): six faces one after another, each laid out like a 2D texture's base
// level, at a stride of the face's 32x32-block tiles rounded up to 4 KB (as
// xenia's texture layout has array slices). The base level only, for now.
uint32_t cube_face_stride(const uint32_t* f) {
  TexFormat tf{};
  if (!tex_format(f[1] & 0x3F, tf)) return 0;
  const bool tiled = (f[0] >> 31) & 1;
  const uint32_t width = (f[2] & 0x1FFF) + 1, height = ((f[2] >> 13) & 0x1FFF) + 1;
  const uint32_t pitch = ((f[0] >> 22) & 0x1FF) * 32;
  const uint32_t bw = (std::max(pitch, width) + tf.block - 1) / tf.block, bh = (height + tf.block - 1) / tf.block;
  const uint64_t bytes = tiled ? uint64_t((bw + 31) & ~31u) * ((bh + 31) & ~31u) * tf.bpb : uint64_t(bw) * bh * tf.bpb;
  return uint32_t((bytes + 4095) & ~4095ull);
}

void prepare_cube(const uint32_t* f, uint32_t addr, uint32_t tex, PreparedTexture& p) {
  uint32_t ff[6];
  std::memcpy(ff, f, sizeof(ff));
  ff[4] &= ~(0xFu << 6);                 // last mip level 0: the base level only
  ff[5] = (ff[5] & ~(3u << 9)) | (1u << 9);  // each face as a 2D texture
  const uint32_t stride = cube_face_stride(f);
  if (!stride) return;
  for (uint32_t face = 0; face < 6; ++face) {
    PreparedTexture q;
    prepare_2d(ff, addr + face * stride, tex, q);
    if (!q.ok || q.levels.empty() || (face && (q.format != p.format || q.width != p.width || q.height != p.height)))
      return;
    if (!face) {
      p.format = q.format;
      p.width = q.width;
      p.height = q.height;
      p.block_bytes = q.block_bytes;
      p.block = q.block;
    }
    const size_t base = p.data.size();
    PreparedTexture::Level lv = q.levels[0];
    lv.offset += base;
    p.levels.push_back(lv);
    p.data.insert(p.data.end(), q.data.begin(), q.data.begin() + q.levels[0].offset + size_t(lv.row_pitch) * lv.rows);
  }
  p.faces = 6;
  p.ok = true;
}

// Thread-safe: reads guest memory only (under SEH) and fills `p`.
void prepare_texture(const uint32_t* f, uint32_t addr, uint32_t tex, PreparedTexture& p) {
  if (((f[5] >> 9) & 3) == 3) prepare_cube(f, addr, tex, p);
  else prepare_2d(f, addr, tex, p);
}

// Settings > HUD. The race HUD is drawn from a handful of small textures
// (a 128x128 dial, a 16x128 needle, 512x512 and 1024x512 sheets) stretched
// about 1.5 screen pixels per texel at 720p, 4.5 at 4K. They are known by the
// content hash of their guest bytes (native_hud_table.h). For each mode the
// texture is made anew from the game's own pixels:
//   Sharp: enlarged (Catmull-Rom, premultiplied alpha) and sharpened (unsharp mask);
//   HD:    as Sharp, with the redrawn parts (resources\hud\<hash>.png, at the
//          enlarged size) over the cells the table marks as redrawn;
//   Off:   the cells only the race draws cleared (results, menus keep theirs).
// Enlarged textures carry full mips and their sampler uses them (hud_mips).
namespace hud {
#include "native_hud_table.h"

int mode() { return std::clamp(REXCVAR_GET(outrun_hud), 0, 3); }

const Texture* find(uint64_t content) {
  for (const Texture& t : kTextures)
    if (t.hash == content) return &t;
  return nullptr;
}

// The base level as RGBA8 rows (prepare_rgba's decode, BC formats included).
bool decode_base(const uint32_t* f, uint32_t addr, std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h) {
  const uint32_t fmt = f[1] & 0x3F, endian = (f[1] >> 6) & 3;
  const bool tiled = (f[0] >> 31) & 1;
  w = (f[2] & 0x1FFF) + 1;
  h = ((f[2] >> 13) & 0x1FFF) + 1;
  const uint32_t pitch = ((f[0] >> 22) & 0x1FF) * 32, swizzle = (f[3] >> 1) & 0xFFF;
  TexFormat tf{};
  if (!tex_format(fmt, tf)) return false;
  uint32_t ox = 0, oy = 0;
  packed_base_offset(f, w, h, std::max(1u, tf.block), ox, oy);
  rgba.assign(size_t(w) * h * 4, 0);
  return decode_texture_seh(addr, fmt, endian, tiled, w, h, std::max(pitch, w), swizzle, rgba.data(), w * 4, ox, oy);
}

// Catmull-Rom enlargement by k (separable, clamped edges like the HUD's
// samplers), on premultiplied colour so transparent texels add no dark fringe;
// then, when `amount` > 0, an unsharp mask (box blur of radius k / 2).
// Returns straight-alpha RGBA8.
std::vector<uint8_t> enlarge(const std::vector<uint8_t>& src, uint32_t w, uint32_t h, uint32_t k, float amount) {
  const uint32_t W = w * k, H = h * k;
  std::vector<float> pre(size_t(w) * h * 4);
  for (size_t i = 0; i < size_t(w) * h; ++i) {
    const float a = src[i * 4 + 3] / 255.0f;
    for (int c = 0; c < 3; ++c) pre[i * 4 + c] = src[i * 4 + c] / 255.0f * a;
    pre[i * 4 + 3] = a;
  }
  struct Taps { int i[4]; float w[4]; };
  auto taps = [k](uint32_t n, uint32_t N) {
    std::vector<Taps> t(N);
    for (uint32_t x = 0; x < N; ++x) {
      const float s = (x + 0.5f) / float(k) - 0.5f;
      const int i0 = int(std::floor(s));
      const float f = s - float(i0);
      const float f2 = f * f, f3 = f2 * f;
      const float wt[4] = {-0.5f * f3 + f2 - 0.5f * f, 1.5f * f3 - 2.5f * f2 + 1.0f, -1.5f * f3 + 2.0f * f2 + 0.5f * f,
                           0.5f * f3 - 0.5f * f2};
      for (int j = 0; j < 4; ++j) {
        t[x].i[j] = std::clamp(i0 - 1 + j, 0, int(n) - 1);
        t[x].w[j] = wt[j];
      }
    }
    return t;
  };
  const std::vector<Taps> tx = taps(w, W), ty = taps(h, H);
  std::vector<float> row(size_t(W) * h * 4);  // horizontal pass
  for (uint32_t y = 0; y < h; ++y)
    for (uint32_t x = 0; x < W; ++x)
      for (int c = 0; c < 4; ++c) {
        float v = 0;
        for (int j = 0; j < 4; ++j) v += tx[x].w[j] * pre[(size_t(y) * w + tx[x].i[j]) * 4 + c];
        row[(size_t(y) * W + x) * 4 + c] = v;
      }
  std::vector<float> big(size_t(W) * H * 4);  // vertical pass
  for (uint32_t y = 0; y < H; ++y)
    for (uint32_t x = 0; x < W; ++x)
      for (int c = 0; c < 4; ++c) {
        float v = 0;
        for (int j = 0; j < 4; ++j) v += ty[y].w[j] * row[(size_t(ty[y].i[j]) * W + x) * 4 + c];
        big[(size_t(y) * W + x) * 4 + c] = v;
      }
  row.clear();
  row.shrink_to_fit();
  if (amount > 0 && k >= 2) {
    const int r = int(k / 2);
    std::vector<float> tmp(big.size()), blur(big.size());
    for (uint32_t y = 0; y < H; ++y)  // box blur, rows then columns
      for (int c = 0; c < 4; ++c) {
        float sum = 0;
        for (int x = -r; x <= r; ++x) sum += big[(size_t(y) * W + std::clamp(x, 0, int(W) - 1)) * 4 + c];
        for (uint32_t x = 0; x < W; ++x) {
          tmp[(size_t(y) * W + x) * 4 + c] = sum / float(2 * r + 1);
          sum += big[(size_t(y) * W + std::min(int(x) + r + 1, int(W) - 1)) * 4 + c] -
                 big[(size_t(y) * W + std::max(int(x) - r, 0)) * 4 + c];
        }
      }
    for (uint32_t x = 0; x < W; ++x)
      for (int c = 0; c < 4; ++c) {
        float sum = 0;
        for (int y = -r; y <= r; ++y) sum += tmp[(size_t(std::clamp(y, 0, int(H) - 1)) * W + x) * 4 + c];
        for (uint32_t y = 0; y < H; ++y) {
          blur[(size_t(y) * W + x) * 4 + c] = sum / float(2 * r + 1);
          sum += tmp[(size_t(std::min(int(y) + r + 1, int(H) - 1)) * W + x) * 4 + c] -
                 tmp[(size_t(std::max(int(y) - r, 0)) * W + x) * 4 + c];
        }
      }
    for (size_t i = 0; i < big.size(); ++i) big[i] += amount * (big[i] - blur[i]);
  }
  // Hard alpha edges (outlined lettering, icons: every texel around nearly
  // clear or nearly opaque) stay hard: the enlarged ramp, k pixels wide, is
  // narrowed to about 1.5 pixels. Soft glows and shadows keep theirs.
  std::vector<uint8_t> hard(size_t(w) * h);
  for (uint32_t y = 0; y < h; ++y)
    for (uint32_t x = 0; x < w; ++x) {
      bool ok = true;
      for (int dy = -1; dy <= 1 && ok; ++dy)
        for (int dx = -1; dx <= 1 && ok; ++dx) {
          const uint8_t a = src[(size_t(std::clamp(int(y) + dy, 0, int(h) - 1)) * w + std::clamp(int(x) + dx, 0, int(w) - 1)) * 4 + 3];
          ok = a < 26 || a > 229;
        }
      hard[size_t(y) * w + x] = ok;
    }
  const float ramp = std::min(0.5f, 0.75f / float(k));
  std::vector<uint8_t> out(size_t(W) * H * 4);
  for (size_t i = 0; i < size_t(W) * H; ++i) {
    float a = std::clamp(big[i * 4 + 3], 0.0f, 1.0f);
    if (k >= 2 && hard[size_t((i / W) / k) * w + (i % W) / k] && a > 0.0f && a < 1.0f) {
      const float t = std::clamp((a - 0.5f + ramp) / (2.0f * ramp), 0.0f, 1.0f);
      const float crisp = t * t * (3.0f - 2.0f * t);
      for (int c = 0; c < 3; ++c) big[i * 4 + c] *= crisp / a;  // same colour, new coverage
      big[i * 4 + 3] = a = crisp;
    }
    out[i * 4 + 3] = uint8_t(a * 255.0f + 0.5f);
    for (int c = 0; c < 3; ++c)
      out[i * 4 + c] = a > 0.0f ? uint8_t(std::clamp(big[i * 4 + c] / a, 0.0f, 1.0f) * 255.0f + 0.5f) : 0;
  }
  return out;
}

// The enlargement: as large as fits one upload (a level of at most ~30 MB with
// its mips: 4x for 512x512 sheets, 3x for 1024x512, 2x for 1024x1024), at most 8x.
uint32_t scale_for(uint32_t w, uint32_t h) {
  uint32_t k = 8;
  while (k > 1 && double(w) * k * h * k * 4 * 1.34 > 30.0 * 1024 * 1024) --k;
  return k;
}

// Clear texels take the colour of their nearest visible ones (a few texels
// out). The HUD blends straight alpha, so bilinear filtering and mips mix a
// clear texel's colour into the edge: black ones (as enlarging and the art
// leave them) put a dark seam around holes and shapes, e.g. the gear frame.
void bleed(std::vector<uint8_t>& rgba, uint32_t w, uint32_t h, int passes = 6) {
  std::vector<uint8_t> done(size_t(w) * h);
  for (size_t i = 0; i < done.size(); ++i) done[i] = rgba[i * 4 + 3] != 0;
  for (int pass = 0; pass < passes; ++pass) {
    std::vector<uint32_t> fill;
    for (uint32_t y = 0; y < h; ++y)
      for (uint32_t x = 0; x < w; ++x) {
        const size_t i = size_t(y) * w + x;
        if (done[i]) continue;
        uint32_t sum[3] = {}, n = 0;
        const int nb[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (const auto& d : nb) {
          const int xx = int(x) + d[0], yy = int(y) + d[1];
          if (xx < 0 || yy < 0 || xx >= int(w) || yy >= int(h)) continue;
          const size_t j = size_t(yy) * w + xx;
          if (!done[j]) continue;
          for (int c = 0; c < 3; ++c) sum[c] += rgba[j * 4 + c];
          ++n;
        }
        if (!n) continue;
        for (int c = 0; c < 3; ++c) rgba[i * 4 + c] = uint8_t(sum[c] / n);
        fill.push_back(uint32_t(i));
      }
    if (fill.empty()) break;
    for (uint32_t i : fill) done[i] = 1;
  }
}

// Made textures by content hash and mode, kept for the session (a stage change
// starts the texture cache afresh). Made on a thread of their own: a sheet
// takes a few hundred milliseconds, so the game's own texture is drawn until
// it is ready (ResolvedTexture::hud_pending), a frame or few.
struct Made {
  std::vector<uint8_t> rgba;
  uint32_t w = 0, h = 0;
};
std::mutex g_cache_mutex;
std::unordered_map<uint64_t, std::shared_ptr<const Made>> g_cache;
std::unordered_set<uint64_t> g_building;
std::unordered_set<uint64_t> g_failed;  // (not decodable: the game's own texture, never built again)

uint64_t cache_key(uint64_t hash, int mode) { return hash ^ (uint64_t(mode) << 60); }

std::shared_ptr<const Made> cached(uint64_t hash, int mode) {
  std::lock_guard<std::mutex> lock(g_cache_mutex);
  const auto it = g_cache.find(cache_key(hash, mode));
  return it != g_cache.end() ? it->second : nullptr;
}

void build(const Texture& e, std::array<uint32_t, 6> f, uint32_t addr, int mode) {
  const double t0 = now_ms();
  auto made = std::make_shared<Made>();
  uint32_t w = 0, h = 0;
  std::vector<uint8_t> base;
  if (decode_base(f.data(), addr, base, w, h)) {
    if (mode == 3) {  // Off: the race's cells cleared
      for (const Rect& r : e.rects) {
        if (!(r.flags & kRace)) continue;
        for (uint32_t y = r.y; y < std::min(r.y + r.h, h); ++y)
          for (uint32_t x = r.x; x < std::min(r.x + r.w, w); ++x) std::memset(&base[(size_t(y) * w + x) * 4], 0, 4);
      }
      made->rgba = std::move(base);
      made->w = w;
      made->h = h;
    } else {
      const uint32_t k = scale_for(w, h);
      made->rgba = enlarge(base, w, h, k, 0.6f);
      made->w = w * k;
      made->h = h * k;
      if (mode == 2) {  // HD: the redrawn cells over the enlarged picture
        int aw = 0, ah = 0;
        size_t png_bytes = 0;
        std::vector<uint8_t> art;
        // A translated sheet has the English one's digits and symbols in the same
        // cells, so its art too, unless a redrawn cell holds a word.
        const std::filesystem::path folder = std::filesystem::path(exe_dir()) / "hud";
        std::ifstream file(folder / fmt::format("{:016X}.png", e.hash), std::ios::binary);
        if (!file && e.english && !redrawn_words(e.english))
          file = std::ifstream(folder / fmt::format("{:016X}.png", e.english), std::ios::binary);
        if (file) {
          const std::vector<uint8_t> png((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
          png_bytes = png.size();
          art = rex::ui::DecodeImageRGBA(png.data(), png.size(), aw, ah);
        }
        if (!art.empty() && uint32_t(aw) == made->w && uint32_t(ah) == made->h) {
          for (const Rect& r : e.rects) {
            if (!(r.flags & kRedrawn)) continue;
            const uint32_t x0 = std::min(r.x * k, made->w), y0 = std::min(r.y * k, made->h);
            const uint32_t x1 = std::min((r.x + r.w) * k, made->w), y1 = std::min((r.y + r.h) * k, made->h);
            for (uint32_t y = y0; y < y1; ++y)
              std::memcpy(&made->rgba[(size_t(y) * made->w + x0) * 4], &art[(size_t(y) * made->w + x0) * 4],
                          size_t(x1 - x0) * 4);
          }
        } else if (std::any_of(e.rects.begin(), e.rects.end(), [](const Rect& r) { return r.flags & kRedrawn; })) {
          REXKRNL_WARN("ORNATIVE HUD: no redrawn art {}x{} for {:016X} ({}) in the hud folder beside outrun.exe "
                       "(file {} bytes, decoded {}x{}); enlarged only", made->w, made->h, e.hash, e.name, png_bytes, aw, ah);
        }
        // A light logo on a dark disc (the dial's emblem, not redrawn): its
        // enlarged brightness is re-cut into crisp edges, a light shape over the
        // redrawn dial's disc colour.
        for (const Rect& r : e.rects) {
          if (!(r.flags & kLogo)) continue;
          const uint32_t x0 = std::min(r.x * k, made->w), y0 = std::min(r.y * k, made->h);
          const uint32_t x1 = std::min((r.x + r.w) * k, made->w), y1 = std::min((r.y + r.h) * k, made->h);
          // Brightness (over black), blurred by 0.3 texel so the 18 x 21 texel
          // shape's stair steps round off, then cut with a soft 70-170 ramp:
          // a hard cut left it blobby with stray dots (user, 9 Nov).
          const uint32_t rw = x1 - x0, rh = y1 - y0;
          std::vector<float> lum(size_t(rw) * rh), tmp(lum.size());
          for (uint32_t y = 0; y < rh; ++y)
            for (uint32_t x = 0; x < rw; ++x) {
              const uint8_t* px = &made->rgba[(size_t(y0 + y) * made->w + x0 + x) * 4];
              lum[size_t(y) * rw + x] = (0.299f * px[0] + 0.587f * px[1] + 0.114f * px[2]) * (px[3] / 255.0f);
            }
          const float sigma = 0.3f * float(k);
          const int rad = int(std::ceil(sigma * 3.0f));
          std::vector<float> kern(size_t(2 * rad + 1));
          float ksum = 0.0f;
          for (int i = -rad; i <= rad; ++i) ksum += kern[size_t(i + rad)] = std::exp(-0.5f * float(i * i) / (sigma * sigma));
          for (float& v : kern) v /= ksum;
          for (int pass = 0; pass < 2; ++pass) {
            std::vector<float>& src = pass ? tmp : lum;
            std::vector<float>& dst = pass ? lum : tmp;
            for (uint32_t y = 0; y < rh; ++y)
              for (uint32_t x = 0; x < rw; ++x) {
                float s = 0.0f;
                for (int i = -rad; i <= rad; ++i) {
                  const int xx = pass ? int(x) : std::clamp(int(x) + i, 0, int(rw) - 1);
                  const int yy = pass ? std::clamp(int(y) + i, 0, int(rh) - 1) : int(y);
                  s += kern[size_t(i + rad)] * src[size_t(yy) * rw + xx];
                }
                dst[size_t(y) * rw + x] = s;
              }
          }
          for (uint32_t y = y0; y < y1; ++y)
            for (uint32_t x = x0; x < x1; ++x) {
              uint8_t* px = &made->rgba[(size_t(y) * made->w + x) * 4];
              float t = std::clamp((lum[size_t(y - y0) * rw + (x - x0)] - 70.0f) / 100.0f, 0.0f, 1.0f);
              t = t * t * (3.0f - 2.0f * t);
              const float out_a = t + (1.0f - t) * (150.0f / 255.0f);
              const float c = out_a > 0 ? t * 245.0f / out_a : 0.0f;
              px[0] = px[1] = px[2] = uint8_t(std::clamp(c, 0.0f, 255.0f));
              px[3] = uint8_t(out_a * 255.0f + 0.5f);
            }
        }
      }
    }
  }
  if (mode != 3 && !made->rgba.empty()) bleed(made->rgba, made->w, made->h);
  std::lock_guard<std::mutex> lock(g_cache_mutex);
  g_building.erase(cache_key(e.hash, mode));
  if (made->rgba.empty()) {  // (not decodable: the game's own stays; not tried again each frame on a new thread)
    if (g_failed.insert(cache_key(e.hash, mode)).second)
      REXKRNL_WARN("ORNATIVE HUD texture {:016X} ({}) for mode {}: not decodable, the game's own is used", e.hash,
                   e.name, mode);
    return;
  }
  REXKRNL_INFO("ORNATIVE HUD texture {:016X} ({}) for mode {}: {}x{} in {:.0f} ms", e.hash, e.name, mode, made->w,
               made->h, now_ms() - t0);
  g_cache[cache_key(e.hash, mode)] = std::move(made);
}

// Prepares a HUD texture for the current mode; false for other textures.
// `pending`: the mode's texture is still being made (the game's is prepared).
bool prepare(const uint32_t* f, uint32_t addr, uint32_t tex, uint64_t content, PreparedTexture& p, bool& pending) {
  pending = false;
  if (((f[5] >> 9) & 3) == 3) return false;
  const Texture* e = find(content);
  if (!e) return false;
  const int m = mode();
  if (m != 0) {
    if (const auto made = cached(content, m)) {
      uint32_t levels = 1;
      if (m != 3)
        while (std::max(made->w, made->h) >> levels) ++levels;
      fill_rgba_levels(p, made->rgba, made->w, made->h, levels);
      p.hud_mode = int8_t(m);
      return true;
    }
    std::lock_guard<std::mutex> lock(g_cache_mutex);
    pending = !g_failed.count(cache_key(content, m));
    if (pending && g_building.insert(cache_key(content, m)).second) {
      std::array<uint32_t, 6> ff;
      std::copy(f, f + 6, ff.begin());
      std::thread([e, ff, addr, m] { place_thread(false); build(*e, ff, addr, m); }).detach();
    }
  }
  prepare_texture(f, addr, tex, p);
  p.hud_mode = int8_t(m);
  return true;
}
}  // namespace hud

// Help & Options > Textures (texture_packs.h): a pack or AI image in place of the game's texture.
namespace packs {
RenderFormat render_format(texture_packs::Fmt f) {
  switch (f) {
    case texture_packs::Fmt::BC1: return RenderFormat::BC1_UNORM;
    case texture_packs::Fmt::BC2: return RenderFormat::BC2_UNORM;
    case texture_packs::Fmt::BC3: return RenderFormat::BC3_UNORM;
    case texture_packs::Fmt::BC7: return RenderFormat::BC7_UNORM;
    default: return RenderFormat::R8G8B8A8_UNORM;
  }
}

// a pack or AI image as a prepared texture (rows at the upload pitch)
void to_prepared(const texture_packs::Image& img, PreparedTexture& p) {
  const bool bc = img.format != texture_packs::Fmt::RGBA8;
  PreparedTexture q;
  q.format = render_format(img.format);
  q.width = img.width;
  q.height = img.height;
  q.block = bc ? 4 : 1;
  q.block_bytes = img.format == texture_packs::Fmt::BC1 ? 8 : bc ? 16 : 4;
  size_t total = 0;
  for (uint32_t l = 0; l < img.levels.size(); ++l) {
    const uint32_t w = std::max(1u, img.width >> l), h = std::max(1u, img.height >> l);
    const uint32_t rows = bc ? std::max(1u, (h + 3) / 4) : h;
    const uint32_t row_pitch = (img.levels[l].pitch + 255) & ~255u;
    if (size_t(img.levels[l].pitch) * rows > img.levels[l].px.size()) break;
    q.levels.push_back({w, h, rows, row_pitch, total});
    total += size_t(row_pitch) * rows;
  }
  if (q.levels.empty()) return;
  q.data.resize(total);
  for (uint32_t l = 0; l < q.levels.size(); ++l)
    for (uint32_t r = 0; r < q.levels[l].rows; ++r)
      std::memcpy(q.data.data() + q.levels[l].offset + size_t(r) * q.levels[l].row_pitch,
                  img.levels[l].px.data() + size_t(r) * img.levels[l].pitch, img.levels[l].pitch);
  q.ok = true;
  q.replaced = true;
  q.pack_key = p.pack_key;
  p = std::move(q);
}

// Looks the prepared texture up (any thread). Images the build draws itself win: Settings > HUD's Sharp and HD
// textures and the menu atlas with key caps are never looked up; the HUD's textures with HUD Original and the
// menu atlas with a controller can be dumped and replaced by a pack, never upscaled by AI.
void apply(const uint32_t* f, PreparedTexture& p) {
  if (!p.ok || p.faces != 1 || p.levels.empty() || p.hud_mode > 0 || p.keyboard > 0) return;
  if (!texture_packs::Active()) return;
  if (outrun::extra_music::IsTitleTexture(f[1] & 0xFFFFF000)) return;  // (a name on the radio we draw, no texture of the game's)
  texture_packs::Source s;
  s.xenos_format = f[1] & 0x3F;
  s.width = p.width;
  s.height = p.height;
  s.format = p.format == RenderFormat::BC1_UNORM   ? texture_packs::Fmt::BC1
             : p.format == RenderFormat::BC2_UNORM ? texture_packs::Fmt::BC2
             : p.format == RenderFormat::BC3_UNORM ? texture_packs::Fmt::BC3
                                                   : texture_packs::Fmt::RGBA8;
  s.data = p.data.data() + p.levels[0].offset;
  s.pitch = p.levels[0].row_pitch;
  const bool ai = p.hud_mode < 0 && p.keyboard < 0;
  const uint64_t key = ai ? texture_packs::Key(s) : texture_packs::SourceKey(s);
  if (!key) return;
  texture_packs::Dump(key, s);
  if (REXCVAR_GET(outrun_test_texture_log) >= 1)
    REXLOG_INFO("Textures: {:016x} {}x{} format {}", key, s.width, s.height, s.xenos_format);
  p.pack_key = key;
  texture_packs::Image img;
  switch (texture_packs::Take(key, img)) {
    case texture_packs::Lookup::Ready: to_prepared(img, p); break;
    case texture_packs::Lookup::Loading: p.pack_pending = true; break;
    default: break;
  }
}

// once a frame (begin_frame): the settings into texture_packs
void update() {
  static bool started = false;
  if (!started) {
    started = true;
    texture_packs::Init(std::filesystem::path(exe_dir()) / "textures");
  }
  texture_packs::Settings s;
  s.ai = uint32_t(std::max(0, REXCVAR_GET(outrun_ai_textures)));
  s.dump = REXCVAR_GET(outrun_dump_textures);
  s.dump_format = REXCVAR_GET(outrun_texture_dump_format) == 1 ? 1 : 0;
  s.packs = REXCVAR_GET(outrun_custom_textures);
  s.pack = REXCVAR_GET(outrun_texture_pack);
  s.ai_all = REXCVAR_GET(outrun_test_ai_textures_all);
  texture_packs::Update(s);
  // the counts, every 10 s while they change (for the log: AI made / loaded from textures\ai, packs, dumps)
  static auto next = std::chrono::steady_clock::now();
  static texture_packs::Stats shown{};
  if (const auto now = std::chrono::steady_clock::now(); now >= next) {
    next = now + std::chrono::seconds(10);
    const texture_packs::Stats t = texture_packs::GetStats();
    if (std::memcmp(&t, &shown, sizeof t)) {
      shown = t;
      REXKRNL_INFO("ORNATIVE textures: AI made {}, AI loaded {}, AI failed {}, pack images {}, dumped {}", t.ai_made,
                   t.ai_loaded, t.ai_failed, t.pack_loaded, t.dumped);
    }
  }
}
}  // namespace packs

// prepare_texture with Settings > HUD and Help & Options > Textures applied (`content`: the guest bytes' hash).
// packs false: a texture the game keeps rewriting (never dumped or replaced)
void prepare_texture_hud(const uint32_t* f, uint32_t addr, uint32_t tex, uint64_t content, PreparedTexture& p,
                         bool packs = true) {
  bool pending = false;
  if (!hud::prepare(f, addr, tex, content, p, pending)) prepare_texture(f, addr, tex, p);
  p.hud_pending = pending;
  if (packs) packs::apply(f, p);
}

// Game thread, at the start of a draw (may flush the upload ring): creates the
// host texture and records the copies of its levels.
// Descriptor slots: a slot freed by a re-uploaded or evicted texture is reused
// only once no frame in flight can still read it. Out of slots, a texture gets
// slot 0 (white): the time-over title came out as a white box late in a
// session before textures unused for a while were evicted (begin_frame).
uint32_t alloc_texture_slot() {
  if (!g.free_slots.empty()) {
    const uint32_t slot = g.free_slots.back();
    g.free_slots.pop_back();
    return slot;
  }
  if (g.next_slot < kTextureSlots) return g.next_slot++;
  static bool logged = false;
  if (!logged) {
    logged = true;
    REXKRNL_WARN("ORNATIVE texture slots used up ({}): new textures draw white", kTextureSlots);
  }
  return 0;
}

uint32_t commit_texture(ResolvedTexture& t, const PreparedTexture& p) {
  if (!p.ok || p.levels.empty()) { t.slot = UINT32_MAX; return 0; }
  if (const double cost = REXCVAR_GET(gpu_native_test_texture_commit_ms); cost > 0) {  // (test: a slow driver)
    const double until = now_ms() + cost;
    while (now_ms() < until) {
    }
  }
  t.keyboard = p.keyboard;
  t.hud_mode = p.hud_mode;
  t.hud_pending = p.hud_pending;
  t.hud_mips = (p.hud_mode >= 0 || p.replaced) && p.faces == 1 && p.levels.size() > 1 ? uint8_t(p.levels.size()) : 0;
  t.pack_key = p.pack_key;
  t.pack_pending = p.pack_pending;
  t.replaced = p.replaced;
  t.pack_gen = texture_packs::Generation();
  uint64_t total = 0;
  for (const auto& lv : p.levels) total += uint64_t(lv.row_pitch) * lv.rows + 512;
  ensure_room(total);
  const uint32_t mips = uint32_t(p.levels.size()) / p.faces;
  t.texture = g.device->createTexture(
      p.faces == 6 ? RenderTextureDesc::Texture(RenderTextureDimension::TEXTURE_2D, p.width, p.height, 1, mips, 6, p.format,
                                                RenderTextureFlag::CUBE)
                   : RenderTextureDesc::Texture2D(p.width, p.height, mips, p.format));
  t.view.reset();
  if (p.faces == 6) {
    RenderTextureViewDesc vd = RenderTextureViewDesc::TextureCube(p.format);
    vd.arraySize = 6;
    vd.mipLevels = mips;
    t.view = t.texture->createTextureView(vd);
  }
  t.slot = alloc_texture_slot();
  g.cmd->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(t.texture.get(), RenderTextureLayout::COPY_DEST));
  for (uint32_t l = 0; l < p.levels.size(); ++l) {
    const auto& lv = p.levels[l];
    const uint64_t bytes = uint64_t(lv.row_pitch) * lv.rows;
    const uint64_t off = upload_alloc(bytes, 512);
    if (off == UINT64_MAX) break;
    std::memcpy(g.upload_ptr + off, p.data.data() + lv.offset, bytes);
    hang_op(kHangCopyTexture), g.cmd->copyTextureRegion(RenderTextureCopyLocation::Subresource(t.texture.get(), l % mips, l / mips),
                             RenderTextureCopyLocation::PlacedFootprint(g.upload.get(), p.format, lv.w, lv.h, 1,
                                                                        lv.row_pitch / p.block_bytes * p.block, off));
  }
  g.cmd->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(t.texture.get(), RenderTextureLayout::SHADER_READ));
  g.textures->setTexture(t.slot, t.texture.get(), RenderTextureLayout::SHADER_READ, t.view.get());
  return t.slot;
}

// Texture worker: prepares textures the game thread had no time for this
// frame (gpu_native_async_textures); the game thread commits them later.
struct TextureJob {
  uint32_t f[6] = {}, addr = 0, tex = 0;
  uint64_t content = 0;
  bool packs = true;
  PreparedTexture result;
  std::atomic<bool> done{false};
};

struct TextureWorker {
  std::mutex mutex;
  std::condition_variable cv;
  std::deque<std::shared_ptr<TextureJob>> queue;
  bool started = false;

  void push(std::shared_ptr<TextureJob> job) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      queue.push_back(std::move(job));
      if (!started) {
        started = true;
        std::thread([this] { run(); }).detach();
      }
    }
    cv.notify_one();
  }

  void run() {
    for (;;) {
      std::shared_ptr<TextureJob> job;
      {
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait(lock, [this] { return !queue.empty(); });
        job = std::move(queue.front());
        queue.pop_front();
      }
      const double t0 = now_ms();
      prepare_texture_hud(job->f, job->addr, job->tex, job->content, job->result, job->packs);
      if (const double slow = REXCVAR_GET(gpu_native_test_texture_slow); slow > 1.0) {  // (test: a slow CPU)
        const double until = now_ms() + (now_ms() - t0) * (slow - 1.0);
        while (now_ms() < until) {
        }
      }
      job->done.store(true, std::memory_order_release);
    }
  }
};
TextureWorker g_texture_worker;

// Host texture slot for a guest texture object (0 = white when unsupported or
// still being prepared). may_commit: the caller is at the start of a draw,
// where new textures may be created (their uploads can flush the ring).
bool hash_bytes_seh(uint32_t addr, uint32_t bytes, uint64_t* out);

void copy_pending_depth(uint32_t dest, ResolvedTexture& r);
void depth_will_change();
uint32_t depth_words_slot(uint32_t dest, ResolvedTexture& r, bool may_commit);
void apply_pending_restore();

// The slot of a colour resolve as `tex` samples it: its own, or a view whose
// components follow the constant selectors (0 / 1) of tex's fetch swizzle.
// The colour channels keep the host order (the resolve holds the picture).
uint32_t resolved_slot(uint32_t tex, ResolvedTexture& r) {
  if (!r.texture || r.span != 0 || r.cube || r.is_depth || g.depth_sets.count(tex)) return r.slot;
  const uint16_t sw = uint16_t((g32(tex + 40) >> 1) & 0xFFF);
  bool constant = false;
  for (int c = 0; c < 4; ++c) constant |= ((sw >> (3 * c)) & 7) >= 4;
  if (!constant) return r.slot;
  auto& v = r.swizzled[sw];
  if (!v.first) {
    RenderTextureViewDesc vd = RenderTextureViewDesc::Texture2D(kSceneFormat);
    RenderSwizzle* comps[4] = {&vd.componentMapping.r, &vd.componentMapping.g, &vd.componentMapping.b, &vd.componentMapping.a};
    for (int c = 0; c < 4; ++c) {
      const uint32_t sel = (sw >> (3 * c)) & 7;
      *comps[c] = sel == 4 ? RenderSwizzle::ZERO : sel == 5 ? RenderSwizzle::ONE : RenderSwizzle::IDENTITY;
    }
    v.first = r.texture->createTextureView(vd);
    v.second = alloc_texture_slot();
    g.textures->setTexture(v.second, r.texture.get(), RenderTextureLayout::SHADER_READ, v.first.get());
    REXKRNL_INFO("ORNATIVE resolve {:08X} sampled with swizzle {:03X}: view in slot {}", tex, sw, v.second);
  }
  return v.second;
}

// The resolve a guest texture samples: its own, or one made over the same memory.
const ResolvedTexture* resolved_for(uint32_t tex) {
  if (const auto r = g.resolved.find(tex); r != g.resolved.end()) return &r->second;
  if (const auto rb = g.resolved_base.find(g32(tex + 32) & 0xFFFFF000u); rb != g.resolved_base.end())
    if (const auto r = g.resolved.find(rb->second); r != g.resolved.end() && r->second.texture) return &r->second;
  return nullptr;
}

// The race's shadow map as a draw samples it: the resolve's own texture object only (another texture over the
// same memory is something else to the game: Car Shadows leaves it alone).
const ResolvedTexture* shadow_map_texture(uint32_t tex) {
  const auto r = g.resolved.find(tex);
  if (r == g.resolved.end() || !r->second.shadow_map) {
    if (REXCVAR_GET(outrun_test_car_shadows_log) && tex)
      if (const ResolvedTexture* a = resolved_for(tex); a && a->shadow_map) {
        static int logged = 0;
        if (logged++ < 8) REXKRNL_INFO("ORNATIVE car shadows: texture {:08X} lies over the shadow map's memory (left alone)", tex);
      }
    return nullptr;
  }
  return &r->second;
}

// gpu_native_race_textures_spread: new textures go to the worker and are put in ~2 ms a frame while driving, and in the
// start countdown after its first picture (g.countdown_shown).
bool spread_race_textures() {
  if (!REXCVAR_GET(gpu_native_race_textures_spread)) return false;
  return outrun::player_log::Driving() || (g.countdown_shown && outrun::player_log::Countdown());
}

uint32_t texture_slot(uint32_t tex, bool may_commit = false) {
  if (!tex) return 0;
  const auto r = g.resolved.find(tex);
  if (r != g.resolved.end()) {
    if (r->second.depth_pending && may_commit) {
      r->second.depth_used_frame = g.frames + 1;
      copy_pending_depth(tex, r->second);
    }
    return resolved_slot(tex, r->second);
  }
  uint32_t f[6];
  for (int i = 0; i < 6; ++i) f[i] = g32(tex + 28 + i * 4);
  if (const auto rb = g.resolved_base.find(f[1] & 0xFFFFF000u); rb != g.resolved_base.end()) {
    const auto rr = g.resolved.find(rb->second);
    if (rr != g.resolved.end() && rr->second.texture) {
      // A depth resolve read through a k_8_8_8_8 texture: its D24S8 words.
      if (rr->second.is_depth && (f[1] & 0x3F) == 6) return depth_words_slot(rb->second, rr->second, may_commit);
      return resolved_slot(tex, rr->second);
    }
  }
  const uint64_t key = fnv1a(reinterpret_cast<const uint8_t*>(f), sizeof(f));
  ResolvedTexture& t = g.textures_by_fetch[key];
  if (t.job) {  // on the worker
    if (!may_commit || !t.job->done.load(std::memory_order_acquire)) return 0;
    // Spread (gpu_native_race_textures_spread): ~2 ms of these a frame, at least one; the rest next frame.
    if (g.tex_commit_ms > 2.0 && spread_race_textures()) {
      ++g.tex_waiting;
      return 0;
    }
    const std::shared_ptr<TextureJob> job = std::move(t.job);
    const double t0 = now_ms();
    const uint32_t slot = commit_texture(t, job->result);
    const double ms = now_ms() - t0;
    g.tex_commit_ms += ms;
    g.tex_ms += ms;
    return slot;
  }
  // The menu atlas, when its icons change (keys or the controller, its kind, the settings): its icons again.
  if (t.texture && t.keyboard >= 0 && may_commit && t.keyboard != outrun::pad_icons::AtlasStyle()) {
    g.retired_textures.push_back({g.frames, std::move(t.texture), t.slot});
    PreparedTexture p;
    prepare_texture_hud(f, t.addr, tex, t.content, p);
    return commit_texture(t, p);
  }
  // A HUD texture, when Settings > HUD changes: made again for the new mode.
  if (t.texture && t.hud_mode >= 0 && may_commit &&
      (t.hud_mode != hud::mode() || (t.hud_pending && hud::cached(t.content, t.hud_mode)))) {
    g.retired_textures.push_back({g.frames, std::move(t.texture), t.slot});
    PreparedTexture p;
    prepare_texture_hud(f, t.addr, tex, t.content, p);
    return commit_texture(t, p);
  }
  // Help & Options > Textures: a pack or AI image ready (a few a frame: each is a large upload), or the settings
  // changed (looked up again; the old copy stays till the frames in flight are done with it).
  constexpr uint8_t kRewritesForDrawn = 3;  // rewritten more often than this: drawn as the game runs, left alone
  if (t.texture && may_commit && t.pack_pending) {
    static uint64_t frame = 0;
    static uint32_t taken = 0;
    if (frame != g.frames) frame = g.frames, taken = 0;
    texture_packs::Image img;
    const auto r = taken < 4 ? texture_packs::Take(t.pack_key, img) : texture_packs::Lookup::Loading;
    if (r == texture_packs::Lookup::Ready) {
      ++taken;
      PreparedTexture p;
      p.pack_key = t.pack_key;
      packs::to_prepared(img, p);
      if (p.ok) {
        if (REXCVAR_GET(outrun_test_texture_log) >= 2)
          REXLOG_INFO("Textures: {:016x} replaced, {}x{} {} levels", t.pack_key, p.width, p.height, p.levels.size());
        g.retired_textures.push_back({g.frames, std::move(t.texture), t.slot});
        return commit_texture(t, p);
      }
    }
    if (r != texture_packs::Lookup::Loading) t.pack_pending = false;
  }
  if (t.texture && may_commit && t.pack_gen != texture_packs::Generation() && t.hud_mode <= 0 && t.keyboard <= 0 &&
      t.rewrites <= kRewritesForDrawn && (t.pack_key || texture_packs::Active())) {
    g.retired_textures.push_back({g.frames, std::move(t.texture), t.slot});
    PreparedTexture p;
    prepare_texture_hud(f, t.addr, tex, t.content, p);
    return commit_texture(t, p);
  }
  if (t.texture && t.dynamic && may_commit && t.checked_frame != g.frames + 1) {
    t.checked_frame = g.frames + 1;
    uint64_t h = 0;
    const double t_hash = g_prof_draws ? now_ms() : 0.0;
    const bool hashed = hash_bytes_seh(t.addr, t.span, &h);
    if (g_prof_draws) {
      g.rehash_ms += now_ms() - t_hash;
      g.rehash_mb += double(t.span) / 1048576.0;
      ++g.rehash_n;
    }
    if (hashed && h != t.content) {
      // Rewritten by the game: upload again (the old copy and its slot stay
      // until the frames in flight are done with them).
      g.retired_textures.push_back({g.frames, std::move(t.texture), t.slot});
      t.content = h;
      if (t.rewrites < 255) ++t.rewrites;
      PreparedTexture p;
      prepare_texture_hud(f, t.addr, tex, t.content, p, t.rewrites <= kRewritesForDrawn);
      return commit_texture(t, p);
    }
  }
  if (t.texture || t.slot == UINT32_MAX || !may_commit) return t.texture ? t.slot : 0;
  struct Timer {
    double t0 = now_ms();
    ~Timer() {
      double ms = now_ms() - t0;
      if (const double slow = REXCVAR_GET(gpu_native_test_texture_slow); slow > 1.0) {
        const double until = now_ms() + ms * (slow - 1.0);
        while (now_ms() < until) {
        }
        ms *= slow;
      }
      g.tex_ms += ms;
      ++g.tex_n;
    }
  } timer;
  const uint32_t fmt = f[1] & 0x3F, dim = (f[5] >> 9) & 3;
  const bool tiled = (f[0] >> 31) & 1;
  const uint32_t width = (f[2] & 0x1FFF) + 1, height = ((f[2] >> 13) & 0x1FFF) + 1;
  const uint32_t pitch = ((f[0] >> 22) & 0x1FF) * 32;
  const uint32_t phys = f[1] & 0xFFFFF000u;
  TexFormat tf;
  if ((dim != 1 && dim != 3) || !tex_format(fmt, tf) || width > 4096 || height > 4096) {
    t.slot = UINT32_MAX;
    static uint64_t logged = 0;
    if (fmt < 64 && !(logged & (1ull << fmt))) {
      logged |= 1ull << fmt;
      REXKRNL_WARN("ORNATIVE texture format {} dim {} {}x{} not uploaded yet", fmt, dim, width, height);
    }
    return 0;
  }
  const uint32_t bh = (height + tf.block - 1) / tf.block, pitch_blocks = std::max<uint32_t>(pitch, width) / tf.block;
  const uint32_t span = dim == 3 ? cube_face_stride(f) * 6
                        : tiled ? ((pitch_blocks + 31) & ~31u) * ((bh + 31) & ~31u) * tf.bpb : pitch_blocks * bh * tf.bpb;
  // Base addresses stored in the 0xE0000000 range (CAFF-loaded textures) are
  // read 4 KB on, like shader microcode (tested: the title logo only decodes
  // there); true physical addresses go through the mapped alias.
  const uint32_t addr = phys >= 0xE0000000u ? gpu_view(phys) : cpu_view_of_physical(phys & 0x1FFFFFFFu, span);
  if (!addr) { t.slot = UINT32_MAX; return 0; }
  // OutRun rewrites textures in the 0xE0000000 heap too (the car's paint colour
  // goes into its body texture): every texture is re-hashed once a frame when used.
  t.dynamic = true;
  t.addr = addr;
  t.span = span;
  if (t.dynamic) {
    hash_bytes_seh(addr, span, &t.content);
    t.checked_frame = g.frames + 1;
  } else if (!REXCVAR_GET(gpu_native_stage_textures)) {
    hash_bytes_seh(addr, span, &t.content);  // (test: kept to count stale ones in begin_frame)
  }
  // In level, a burst of new textures (new objects coming into view) used to
  // cost a 25 ms frame: past ~1 ms of texture work in a frame they go to the
  // worker, and the draws using them wait a frame or two. Frames that ask for
  // many at once are level loads, which are long anyway: those stay here, so
  // a level doesn't open with missing textures.
  // The front end (stage 90) loads in the frame, as the Xenos path does: on
  // the worker, the main menu's first frame or two drew without its pages and
  // photo, showing the bare green folder for a moment.
  ++g.tex_requests;
  // While driving (gpu_native_race_textures_spread) every new texture goes to the worker, however many come
  // (the stage loads before the start line, the large bursts, are not driving), and is put in when ready
  // within ~2 ms a frame: the first one of a frame made here cost a whole new texture's time on a slow PC.
  const bool spread = spread_race_textures();
  if (spread || (REXCVAR_GET(gpu_native_async_textures) && stage_number() != 90u && g.tex_requests <= 24 &&
                 g.tex_ms + (now_ms() - timer.t0) > 1.0)) {
    auto job = std::make_shared<TextureJob>();
    std::memcpy(job->f, f, sizeof(f));
    job->addr = addr;
    job->tex = tex;
    job->content = t.content;
    t.job = job;
    g_texture_worker.push(std::move(job));
    return 0;
  }
  const double t_dec = now_ms();
  PreparedTexture p;
  prepare_texture_hud(f, addr, tex, t.content, p);
  g.tex_decode_ms += now_ms() - t_dec;
  const uint32_t slot = commit_texture(t, p);
  // (Test, with gpu_native_frame_stats: one texture that cost more than 3 ms, before any slow-PC stretch.)
  if (REXCVAR_GET(gpu_native_frame_stats) > 0 && now_ms() - timer.t0 > 3.0)
    REXKRNL_INFO("ORNATIVE slow texture: format {} {}x{}{} took {:.1f} ms (decode {:.1f})", fmt, width, height,
                 dim == 3 ? " cube" : "", now_ms() - timer.t0, now_ms() - t_dec);
  return slot;
}

// True while the texture's data is still being prepared on the worker: draws
// using it wait (the object appears a frame or two later instead of white).
bool texture_pending(uint32_t tex) {
  if (!tex || g.resolved.count(tex)) return false;
  uint32_t f[6];
  for (int i = 0; i < 6; ++i) f[i] = g32(tex + 28 + i * 4);
  const auto it = g.textures_by_fetch.find(fnv1a(reinterpret_cast<const uint8_t*>(f), sizeof(f)));
  return it != g.textures_by_fetch.end() && it->second.job != nullptr;
}

// Sampler slot from the texture's fetch constant (filters, clamp modes, mip
// filter, anisotropy, LOD bias and mip range), as the SDK's Xenos texture
// cache sets its samplers up. Clamp and filter come from the device's copy of
// the fetch constant (device+1152 + sampler*24: SetTexture copies the
// texture's in, and SetSamplerState patches it there), not the texture header.
//   d3: 19-20 mag, 21-22 min, 23-24 mip filter (0 point, 1 linear, 2 base map),
//       25-27 aniso (0 off, n = 2^(n-1):1)
//   d4: 2-5 / 6-9 mip min / max level, 12-21 LOD bias (signed, 1/32 units)
// The Texture Filtering setting (anisotropic_override, -1 = the game's own; the
// Xenos plugin's default 3 = 4x when that cvar isn't loaded) applies as there:
// to linear, mipmapped sampling only.
bool g_foliage_a2c = false;  // this draw: Smooth foliage applies
uint32_t sampler_slot(uint32_t dev, uint32_t sampler, uint32_t tex) {
  if (!tex) return 0;
  const uint32_t fetch = dev + 1152 + sampler * 24;
  const uint32_t d0 = g32(fetch), d3 = g32(fetch + 12), d4 = g32(fetch + 16);
  const uint32_t clamp_x = (d0 >> 10) & 7, clamp_y = (d0 >> 13) & 7;
  uint32_t mag = (d3 >> 19) & 3, min = (d3 >> 21) & 3;  // (Car Shadows may make them linear)
  int32_t bias = int32_t(d4 << 10) >> 22;  // bits 12-21, sign-extended
  // An enlarged HUD texture (Settings > HUD): the game samples its base level
  // only (base map); minified at low resolutions that would shimmer, so its
  // mips are used.
  // A pack or AI image (Help & Options > Textures) is larger than the game's texture: its whole chain is
  // used too, so it does not shimmer where the game's texture had few or no mips.
  uint32_t mip = (d3 >> 23) & 3, mip_min = (d4 >> 2) & 0xF, mip_max = std::max((d4 >> 6) & 0xF, mip_min);
  if (mag == 1 && min == 1 && (mip == 2 || texture_packs::Active())) {
    uint32_t f[6];
    for (int i = 0; i < 6; ++i) f[i] = g32(tex + 28 + i * 4);
    const auto it = g.textures_by_fetch.find(fnv1a(reinterpret_cast<const uint8_t*>(f), sizeof(f)));
    if (it != g.textures_by_fetch.end() && it->second.hud_mips > 1 && (mip == 2 || it->second.replaced)) {
      if (mip == 2) bias = 0;
      mip = 1;
      mip_min = 0;
      mip_max = std::min<uint32_t>(it->second.hud_mips - 1, 15);
    }
  }
  // The car reflection's cube with mipmaps (Reflections High / Ultra): sampled through them,
  // trilinearly (the game's sampler already filters linearly between levels; its cube has one).
  // (Matched by the texture object, as the draw finds it: the fetch constant holds the GPU's physical
  // address, 0x1000 past the cube object's virtual one in this range, so it never equals cube_base.)
  if (g_refl.host_levels > 1 && mag == 1 && min == 1 && ((g32(tex + 48) >> 9) & 3) == 3)
    if (const ResolvedTexture* r = resolved_for(tex); r && r->cube && r->levels > 1) {
      static bool logged = false;
      if (!logged) {
        logged = true;
        REXKRNL_INFO("ORNATIVE reflections: cube sampled through texture {:08X} (fetch {:08X}, cube {:08X} at {:08X}): "
                     "mip filter {} levels {}-{} -> linear 0-{}", tex, g32(fetch + 4), g_refl.cube, g_refl.cube_base,
                     mip, mip_min, mip_max, r->levels - 1);
      }
      mip = 1;
      mip_min = 0;
      mip_max = r->levels - 1;
      bias = 0;
    }
  // Car Shadows High / Ultra: the race's shadow map is read linearly (its shaders' four taps make a tent
  // filter of that; native_shaders.cpp car_shadow_filter). Original: the game's sampler.
  if (outrun::vehicle_detail::CarShadows() > 0 && (mag != 1 || min != 1))
    if (const ResolvedTexture* r = shadow_map_texture(tex)) {
      static bool logged = false;
      if (!logged) {
        logged = true;
        REXKRNL_INFO("ORNATIVE car shadows: shadow map {:08X} sampled with mag {} min {} mip {}: linear", tex, mag, min, mip);
      }
      mag = min = 1;
    }
  // Texture Filtering: off, 2x, 4x, 8x, 16x (the sampler key holds it, so a
  // change makes new samplers as states come up).
  static constexpr int32_t kAniso[] = {0, 2, 3, 4, 5};
  const int32_t override_aniso = kAniso[std::clamp(REXCVAR_GET(gpu_native_texture_filtering), 0, 4)];
  uint32_t aniso = (d3 >> 25) & 7;
  if (override_aniso > -1 && override_aniso < 6 && mip != 2 && mag == 1 && min == 1 && mip_max > 0) aniso = uint32_t(override_aniso);
  if (g_foliage_a2c && REXCVAR_GET(gpu_native_foliage_aniso) > 0 && mip != 2 && mag == 1 && min == 1 && mip_max > 0)
    aniso = std::max<uint32_t>(aniso, uint32_t(kAniso[std::clamp(REXCVAR_GET(gpu_native_foliage_aniso), 0, 4)]));
  aniso = std::min<uint32_t>(aniso, 5);
  // d5 bits 0-1: the border colour (0 transparent black, 1 opaque white, 2-3
  // the YCbCr blacks). OutRun's shadow map is sampled clamp-to-border, white:
  // terrain beyond the map's reach is lit. The default (opaque black) left the
  // cliffs and buildings past it in shadow, a third darker than on Xenos.
  const uint32_t border = g32(fetch + 20) & 3;
  const uint64_t key = uint64_t(clamp_x) | clamp_y << 3 | mag << 6 | min << 8 | mip << 10 | aniso << 12 | mip_min << 15 |
                       mip_max << 19 | uint64_t(uint32_t(bias) & 0x3FF) << 23 | uint64_t(border) << 33;
  const auto it = g.sampler_slots.find(key);
  if (it != g.sampler_slots.end()) return it->second;
  if (g.sampler_objects.size() >= kSamplerSlots - 1) {
    static bool logged = false;
    if (!logged) {
      logged = true;
      REXKRNL_WARN("ORNATIVE sampler slots used up ({}): new sampler states use the default", kSamplerSlots);
    }
    return 0;
  }
  // Xenos clamp modes: 0 repeat, 1 mirrored repeat, 2 clamp to edge, 3 mirror
  // clamp to edge, 4 clamp to halfway, 5 mirror clamp to halfway, 6 clamp to
  // border, 7 mirror clamp to border.
  auto addr = [](uint32_t c) {
    switch (c) {
      case 0: return RenderTextureAddressMode::WRAP;
      case 1: return RenderTextureAddressMode::MIRROR;
      case 2: case 3: case 4: case 5: return RenderTextureAddressMode::CLAMP;
      default: return RenderTextureAddressMode::BORDER;
    }
  };
  RenderSamplerDesc sd;
  sd.magFilter = mag == 0 ? RenderFilter::NEAREST : RenderFilter::LINEAR;
  sd.minFilter = min == 0 ? RenderFilter::NEAREST : RenderFilter::LINEAR;
  sd.mipmapMode = mip == 0 ? RenderMipmapMode::NEAREST : RenderMipmapMode::LINEAR;
  if (aniso) {
    sd.anisotropyEnabled = true;
    sd.maxAnisotropy = 1u << (aniso - 1);
  }
  sd.mipLODBias = float(bias) / 32.0f;
  sd.minLOD = float(mip_min);
  sd.maxLOD = mip == 2 ? float(mip_min) : float(mip_max);  // base map: no mips
  sd.addressU = addr(clamp_x);
  sd.addressV = addr(clamp_y);
  sd.addressW = RenderTextureAddressMode::CLAMP;
  sd.borderColor = border == 1 ? RenderBorderColor::OPAQUE_WHITE : RenderBorderColor::TRANSPARENT_BLACK;
  g.sampler_objects.push_back(g.device->createSampler(sd));
  const uint32_t slot = uint32_t(g.sampler_objects.size());  // slot 0 = default
  g.samplers->setSampler(slot, g.sampler_objects.back().get());
  g.sampler_slots[key] = slot;
  return slot;
}

bool hash_bytes_seh(uint32_t addr, uint32_t bytes, uint64_t* out) {
  OR_GUARD_BEGIN
    *out = XXH3_64bits(gptr(addr), bytes);
  OR_GUARD_FAULT
    return false;
  OR_GUARD_END
  return true;
}

// xxHash of every source's bytes for vertices [first, first + vcount).
bool hash_sources_seh(const Source* srcs, size_t n, uint32_t first, uint32_t vcount, uint64_t* out) {
  OR_GUARD_BEGIN
    uint64_t h = 0;
    for (size_t i = 0; i < n; ++i)
      h = XXH3_64bits_withSeed(gptr(srcs[i].addr) + size_t(first) * srcs[i].stride, size_t(vcount) * srcs[i].stride, h);
    *out = h;
  OR_GUARD_FAULT
    return false;
  OR_GUARD_END
  return true;
}

// --- render states from the device shadows --------------------------------
// Field locations come from the D3D render-state getters (d3d_functions.toml):
// RB_DEPTHCONTROL (+10548), PA_SU_SC_MODE_CNTL (+10568), RB_BLENDCONTROL
// (+11840), blend enables (+11844), RB_COLORCONTROL (+10556), ZEnable (+11868),
// ColorWriteEnable (+11852), AlphaRef float (+10500). OutRun's getters
// (0x82282BD0..0x82283030): RB_BLEND_RED/GREEN/BLUE/ALPHA floats at +10464..
// +10476; RB_STENCILREFMASK at +10496 (ref, mask, write mask in its low three
// bytes); RB_DEPTHCONTROL bit 0 stencil on (with a depth surface), bit 7 two-
// sided, bits 8-19 func/fail/pass/zfail, bits 20-31 the same for back faces.
// PA_SU_POLY_OFFSET_FRONT_SCALE / _OFFSET / BACK_SCALE / _OFFSET at +10832..
// +10844 (the depth bias setters, 0x822830F8 and 0x822831C0), switched on by
// PA_SU_SC_MODE_CNTL bits 11 (front) and 12 (back).
struct DrawState {
  bool z_enable, z_write, blend;
  uint8_t z_func, cull, src, dst, op, src_a, dst_a, op_a, write_mask;
  bool alpha_test;
  uint8_t alpha_func;
  float alpha_ref;
  bool alpha_to_mask;  // RB_COLORCONTROL bit 4: alpha also sets the MSAA coverage (soft text edges)
  bool stencil, stencil_bf;
  uint32_t stencil_ops;  // RB_DEPTHCONTROL bits 8-31 as they are
  uint8_t stencil_ref, stencil_mask, stencil_write;
  float blend_factor[4];
  float poly_scale, poly_offset;  // depth bias: slope (1/16 pixel units) and constant (depth units)
};

DrawState read_state(uint32_t dev) {
  DrawState st{};
  const uint32_t depth = g32(dev + 10548), mode = g32(dev + 10568), blend = g32(dev + 11856);
  const uint32_t enables = g32(dev + 11860), color = g32(dev + 10556);
  st.z_enable = g32(dev + 11884) != 0;
  st.z_write = (depth >> 2) & 1;
  st.z_func = (depth >> 4) & 7;
  st.cull = mode & 7;
  st.blend = (enables >> 31) & 1;
  st.src = blend & 0x1F; st.op = (blend >> 5) & 7; st.dst = (blend >> 8) & 0x1F;
  st.src_a = (blend >> 16) & 0x1F; st.op_a = (blend >> 21) & 7; st.dst_a = (blend >> 24) & 0x1F;
  if (!((enables >> 30) & 1)) { st.src_a = st.src; st.dst_a = st.dst; st.op_a = st.op; }
  st.write_mask = uint8_t(g32(dev + 11868) & 0xF);
  st.alpha_test = (color >> 3) & 1;
  st.alpha_func = color & 7;
  st.alpha_to_mask = (color >> 4) & 1;
  uint32_t ref = g32(dev + 10500);
  std::memcpy(&st.alpha_ref, &ref, 4);
  st.stencil = depth & 1;
  st.stencil_bf = (depth >> 7) & 1;
  st.stencil_ops = depth >> 8;
  const uint32_t srm = g32(dev + 10496);
  st.stencil_ref = uint8_t(srm);
  st.stencil_mask = uint8_t(srm >> 8);
  st.stencil_write = uint8_t(srm >> 16);
  for (int i = 0; i < 4; ++i) {
    const uint32_t u = g32(dev + 10464 + 4 * i);
    std::memcpy(&st.blend_factor[i], &u, 4);
  }
  // Depth bias as the Xenos path takes it (draw_util::GetPreferredFacePolygonOffset):
  // the front face's unless front faces are culled, else the back face's.
  // OutRun sets it for road markings and other decals and for its shadow map;
  // without it the markings fought the road (flickering lines, user, 4 Nov).
  auto f32 = [&](uint32_t off) { const uint32_t u = g32(dev + off); float f; std::memcpy(&f, &u, 4); return f; };
  if (((mode >> 11) & 1) && !(mode & 1)) {
    st.poly_scale = f32(10832);
    st.poly_offset = f32(10836);
  }
  if (((mode >> 12) & 1) && !(mode & 2) && st.poly_scale == 0.0f && st.poly_offset == 0.0f) {
    st.poly_scale = f32(10840);
    st.poly_offset = f32(10844);
  }
  return st;
}
DrawState g_draw_state{};  // state of the draw being prepared (pipeline key + desc)
// This draw's alpha test becomes sharpened alpha-to-coverage (Smooth foliage):
// a scene draw at 2x+ with a GREATER / GREATER_EQUAL alpha test, no blending
// (coverage plus blending would fade it twice) and colour written.
// Full-picture smoothing (gpu_native_post_aa): its state; the pass is further down.
struct PostAa {
  std::unique_ptr<RenderShader> vs, ps;
  std::unique_ptr<RenderSampler> sampler;
  std::unique_ptr<RenderPipelineLayout> layout;
  std::unique_ptr<RenderPipeline> pipe[5];  // by sample count (1, 2, 4, 8)
  std::unique_ptr<RenderTexture> src;
  std::unique_ptr<RenderDescriptorSet> set;
  uint32_t w = 0, h = 0;
  bool failed = false;
  bool done = false;           // this frame's picture is smoothed
  uint32_t scene_draws = 0;    // depth-tested draws into the scene this frame
  uint32_t fronts[2] = {0, 0};  // the last front buffers (the game alternates two)
  uint64_t passes = 0;
} g_paa;
void post_aa_apply();
bool smaa_setup();
void smaa_apply();

RenderBlend to_blend(uint8_t b) {
  switch (b) {
    case 0: return RenderBlend::ZERO;
    case 1: return RenderBlend::ONE;
    case 4: return RenderBlend::SRC_COLOR;
    case 5: return RenderBlend::INV_SRC_COLOR;
    case 6: return RenderBlend::SRC_ALPHA;
    case 7: return RenderBlend::INV_SRC_ALPHA;
    case 8: return RenderBlend::DEST_COLOR;
    case 9: return RenderBlend::INV_DEST_COLOR;
    case 10: return RenderBlend::DEST_ALPHA;
    case 11: return RenderBlend::INV_DEST_ALPHA;
    case 12: case 14: return RenderBlend::BLEND_FACTOR;  // constant colour / constant alpha (see blend_factor)
    case 13: case 15: return RenderBlend::INV_BLEND_FACTOR;
    case 16: return RenderBlend::SRC_ALPHA_SAT;
    default: return RenderBlend::ONE;
  }
}

// The alpha equation's factor. Direct3D 12 refuses colour factors there (the
// pipeline is not made), and the 360, like D3D9, reads that colour's alpha:
// without a separate alpha blend the glare pass's DEST_COLOR blend is copied
// into the alpha equation.
RenderBlend to_blend_alpha(uint8_t b) {
  switch (b) {
    case 4: return RenderBlend::SRC_ALPHA;
    case 5: return RenderBlend::INV_SRC_ALPHA;
    case 8: return RenderBlend::DEST_ALPHA;
    case 9: return RenderBlend::INV_DEST_ALPHA;
    default: return to_blend(b);
  }
}

// The blend factor a draw's blend equation reads (D3DRS_BLENDFACTOR, RB_BLEND_*):
// Direct3D 12 has one factor, so a blend that only asks for the constant
// alpha (14/15) gets it in every channel.
bool blend_factor(const DrawState& st, float out[4]) {
  if (!st.blend) return false;
  const uint8_t f[4] = {st.src, st.dst, st.src_a, st.dst_a};
  bool colour = false, alpha = false;
  for (uint8_t b : f) { colour |= b == 12 || b == 13; alpha |= b == 14 || b == 15; }
  if (!colour && !alpha) return false;
  for (int i = 0; i < 4; ++i) out[i] = colour ? st.blend_factor[i] : st.blend_factor[3];
  return true;
}

// Xenos stencil ops (0 keep, 1 zero, 2 replace, 3 incr clamp, 4 decr clamp,
// 5 invert, 6 incr wrap, 7 decr wrap) in Plume's order, which has UNKNOWN first.
RenderStencilOp to_stencil_op(uint32_t o) { return RenderStencilOp((o & 7) + 1); }
RenderBlendOperation to_blend_op(uint8_t o) {
  switch (o) {
    case 1: return RenderBlendOperation::SUBTRACT;
    case 2: return RenderBlendOperation::MIN;
    case 3: return RenderBlendOperation::MAX;
    case 4: return RenderBlendOperation::REV_SUBTRACT;
    default: return RenderBlendOperation::ADD;
  }
}
RenderComparisonFunction to_cmp(uint8_t c) {
  switch (c) {
    case 0: return RenderComparisonFunction::NEVER;
    case 1: return RenderComparisonFunction::LESS;
    case 2: return RenderComparisonFunction::EQUAL;
    case 3: return RenderComparisonFunction::LESS_EQUAL;
    case 4: return RenderComparisonFunction::GREATER;
    case 5: return RenderComparisonFunction::NOT_EQUAL;
    case 6: return RenderComparisonFunction::GREATER_EQUAL;
    default: return RenderComparisonFunction::ALWAYS;
  }
}

// Decodes vcount vertices into out; returns false if guest memory faulted.
// Kept free of C++ objects so it can use SEH.
bool decode_vertices_seh(const Element* els, size_t n_els, const Source* srcs, const uint16_t* keys,
                         size_t n_keys, uint32_t first, uint32_t vcount, uint8_t* out, uint32_t host_stride,
                         const HostFmt* fmts, const uint32_t* offsets) {
  OR_GUARD_BEGIN
    for (uint32_t v = 0; v < vcount; ++v) {
      uint8_t* dst = out + uint64_t(v) * host_stride;
      for (size_t e = 0; e < n_els; ++e) {
        size_t k = 0;
        while (k < n_keys && keys[k] != els[e].stream) ++k;
        const Source& src = srcs[k];
        decode_element(els[e], src.addr + (first + v) * src.stride + els[e].offset, src.endian, dst + offsets[e], fmts[e]);
      }
    }
  OR_GUARD_FAULT
    return false;
  OR_GUARD_END
  return true;
}

// --- frame ------------------------------------------------------------------

void copy_scene_to(RenderTexture* dst);

void bind_target() {
  const bool scene = g.guest_depth != 0 || g.guest_rt == 0;
  if (scene) {
    const uint64_t key = uint64_t(g.guest_rt) << 32 | g.guest_depth;
    const RenderMultisampling want = msaa_for(g.guest_rt, g.guest_depth);
    uint32_t want_w = 0, want_h = 0;
    set_size_for(g.guest_rt, g.guest_depth, want_w, want_h);
    // A set made at another sample count or size (the first set, made before any
    // surface was known, or a new surface at a parked set's addresses): its
    // targets are released once the frames in flight are done with them.
    auto retire_set = [](std::unique_ptr<RenderTexture>& color, std::unique_ptr<RenderTexture>& depth) {
      for (auto& [dest, r] : g.resolved)  // depth resolves not copied from it yet are dropped
        if (r.depth_src == depth.get()) {
          r.depth_src = nullptr;
          r.depth_pending = false;
          std::erase(g.depth_pending, dest);
        }
      if (color) g.retired_textures.push_back({g.frames, std::move(color), 0});
      g.retired_textures.push_back({g.frames, std::move(depth), 0});
    };
    if (!g.scene_key_set) {
      g.scene_key = key;
      g.scene_key_set = true;
      if (want.sampleCount != g.scene_msaa.sampleCount || want_w != g.scene_tw || want_h != g.scene_th) {
        retire_set(g.scene, g.scene_depth);
        create_scene_targets(want, g.guest_rt, want_w, want_h);
        g.bound_fb = nullptr;
      }
    } else if (key == g.scene_key && g.guest_rt && g.guest_rt == g_refl.rt &&
               (want_w != g.scene_tw || want_h != g.scene_th)) {
      // The reflection's set, still bound, at another Reflections size.
      retire_set(g.scene, g.scene_depth);
      create_scene_targets(want, g.guest_rt, want_w, want_h);
      g.bound_fb = nullptr;
    } else if (key != g.scene_key) {
      // Park the bound set, then bring in (or make) this pair's.
      Native::SceneSet& out = g.scene_sets[g.scene_key];
      out.color = std::move(g.scene);
      out.color_ptr = g.scene_color;
      out.depth = std::move(g.scene_depth);
      out.fb = std::move(g.scene_fb);
      out.depth_view = std::move(g.depth_view);
      out.msaa = g.scene_msaa;
      out.w = g.scene_tw;
      out.h = g.scene_th;
      Native::SceneSet& in = g.scene_sets[key];
      if (in.depth && (in.msaa.sampleCount != want.sampleCount || in.w != want_w || in.h != want_h))
        retire_set(in.color, in.depth);
      if (in.depth) {
        g.scene = std::move(in.color);
        g.scene_color = in.color_ptr;
        g.scene_depth = std::move(in.depth);
        g.scene_fb = std::move(in.fb);
        g.depth_view = std::move(in.depth_view);
        g.scene_msaa = in.msaa;
        g.scene_tw = in.w;
        g.scene_th = in.h;
      } else {
        create_scene_targets(want, g.guest_rt, want_w, want_h);
      }
      g.scene_sets.erase(key);
      g.scene_key = key;
      g.bound_fb = nullptr;
    }
    if (g.guest_rt) g.scene_surface = g.guest_rt;
    if (g.bound_fb == g.scene_fb.get()) return;
    // A colour surface drawn alone at this depth surface's EDRAM address (same
    // pitch and samples) since: the depth is rebuilt from it before it is used.
    g.restore_rt = 0;
    if (g.guest_depth)
      if (const auto it = g.edram_color.find(g32(g.guest_depth + 28) & 0xFFF);
          it != g.edram_color.end() && it->second != g.guest_rt &&
          (g32(it->second + 24) & 0x3FFFF) == (g32(g.guest_depth + 24) & 0x3FFFF))
        g.restore_rt = it->second;
    g.cmd->barriers(RenderBarrierStage::GRAPHICS,
                    {RenderTextureBarrier(g.scene_color, RenderTextureLayout::COLOR_WRITE),
                     RenderTextureBarrier(g.scene_depth.get(), RenderTextureLayout::DEPTH_WRITE)});
    g.cmd->setFramebuffer(g.scene_fb.get());
    g.bound_fb = g.scene_fb.get();
    g.bound_color = g.scene_color;
    g.bound_scene = true;
    g.bound_w = g.scene_tw;
    g.bound_h = g.scene_th;
    if (const auto owed = g.clear_on_bind.find(g.scene_key); owed != g.clear_on_bind.end()) {
      const Native::OwedClear c = owed->second;
      g.clear_on_bind.erase(owed);
      if (c.color) hang_op(kHangClearColor), g.cmd->clearColor(0, c.color_value);
      if (c.depth) {
        depth_will_change();
        hang_op(kHangClearDepth), g.cmd->clearDepthStencil(true, true, c.depth_value, 0);
        g.depth_clear = c.depth_value;
        g.depth_written = false;
        ++g.depth_gen;
      }
      NTRACE("  owed resolve clears applied to rt {:08X} depth {:08X}", g.guest_rt, g.guest_depth);
    }
    return;
  }
  Native::ColorTarget& t = color_target(g.guest_rt);
  if (g.bound_fb == t.fb.get()) return;
  // EDRAM aliasing: a surface at the same EDRAM base as the scene starts out
  // holding the scene's pixels on the 360 (the title's post pass blends onto
  // them: without this the never-cleared target smeared old frames). The base
  // is the low 12 bits of the surface's colour info word (+24). A set that
  // draws into this colour target already holds them.
  const uint32_t base_rt = g32(g.guest_rt + 24) & 0xFFF;
  if (g.bound_scene && g.scene_surface && g.scene_color != t.color.get() && g.scene_tw == g_scene_w &&
      g.scene_th == g_scene_h && base_rt == (g32(g.scene_surface + 24) & 0xFFF)) {
    copy_scene_to(t.color.get());
    g.cmd->barriers(RenderBarrierStage::GRAPHICS,
                    {RenderTextureBarrier(g.scene_color, RenderTextureLayout::COLOR_WRITE),
                     RenderTextureBarrier(g.scene_depth.get(), RenderTextureLayout::DEPTH_WRITE)});
  }
  g.cmd->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(t.color.get(), RenderTextureLayout::COLOR_WRITE));
  g.cmd->setFramebuffer(t.fb.get());
  g.bound_fb = t.fb.get();
  g.bound_color = t.color.get();
  g.bound_scene = false;
  g.bound_w = g_scene_w;
  g.bound_h = g_scene_h;
}

void blend_join(double may_wait_ms);
void begin_frame() {
  // (The blend thread's replays end before this frame's first command: blend_join.)
  // (The blend thread's replays of the last frame record alongside this frame's commands, with their own
  // state tracking (ReplayStates); they are all submitted before this frame's list: submit_frame_lists.)
  take_shader_ops();  // (every draw calls this before looking up its shaders)
  if (g.recording) return;
  packs::update();
  if (g.frames == 300 || g.frames == 3600) {
    static uint64_t logged = 0;
    if (logged != g.frames) {
      logged = g.frames;
      std::lock_guard lock(g.shader_ops_mutex);
      REXKRNL_INFO("ORNATIVE shaders: {} created or registered on another thread than the drawing one by frame {}; "
                   "{} blobs changed after their shader was created", g.shader_ops_queued, g.frames, g.blobs_changed);
    }
  }
  g_prof_draws = REXCVAR_GET(gpu_native_frame_stats) > 0 && REXCVAR_GET(gpu_native_long_frame_ms) < 1000.0;
  if (!g.warm.empty() && REXCVAR_GET(gpu_native_warm_shaders)) warm_registered_shaders();
  {
    std::lock_guard<std::mutex> lock(g.warm_mutex);
    for (auto& [key, p] : g.warm_made)
      if (const auto it = g.pipelines.find(key); it == g.pipelines.end()) g.pipelines.emplace(key, std::move(p));
    g.warm_made.clear();
  }
  // The Anti-Aliasing setting changed: wait for the frames in flight, then new
  // scene targets with the new sample count (pipelines are keyed by it, and
  // the depth resolve pass is rebuilt for it).
  if (const RenderSampleCounts want = pick_msaa(); g.scene_color && want != g.msaa.sampleCount) {
    if (g_blend.handed) blend_join(0);  // (its replays name the targets dropped below)
    for (uint32_t i = 0; i < kFrames; ++i) {
      if (!g.pending[i]) continue;
      g.queue->waitForCommandFence(g.fences[i].get());
      g.pending[i] = false;
    }
    // (Frame Rate's in-between frames replay the scene targets after their frame's fence.)
    for (uint32_t i = 0; i < kFrames; ++i)
      for (uint32_t s = 0; s < Interp::kSubMax; ++s)
        if (g_interp.pending[i][s]) {
          g.queue->waitForCommandFence(g_interp.fences[i][s].get());
          g_interp.pending[i][s] = false;
        }
    g.msaa.sampleCount = want;
    g.bound_fb = nullptr;
    g.bound_color = nullptr;
    g.scene_fb.reset();
    g.scene_sets.clear();  // parked passes are remade at the new sample count when next bound
    g.depth_view.reset();
    if (g.scene_key_set) {
      const uint32_t rt = uint32_t(g.scene_key >> 32), depth = uint32_t(g.scene_key);
      uint32_t w = 0, h = 0;
      set_size_for(rt, depth, w, h);
      create_scene_targets(msaa_for(rt, depth), rt, w, h);
    } else
      create_scene_targets(g.msaa);
    for (auto& [dest, r] : g.resolved) {  // full-size depth resolves: made again from the new targets
      if (!g.depth_sets.count(dest) || !r.texture || r.span != 0) continue;
      g.retired_textures.push_back({g.frames, std::move(r.texture), r.slot});
      r.depth_pending = false;
      r.depth_src = nullptr;
    }
    g.depth_pending.clear();
    g.depth_sets.clear();
    REXKRNL_INFO("ORNATIVE anti-aliasing: {}x MSAA", uint32_t(want));
  }
  // A new stage (a level, or the front end) loads its textures where the last
  // one's were: the same fetch constants can then name a different picture
  // (Cradle after a run of levels showed red from an earlier one), and the
  // old ones would stay in video memory. Start the texture cache afresh.
  if (const uint32_t stage = stage_number(); stage != g.textures_stage && !REXCVAR_GET(gpu_native_stage_textures)) {
    // Test (cache kept across stages): how many cached pictures the new stage
    // has overwritten in memory, i.e. would be drawn with the old picture.
    g.textures_stage = stage;
    size_t cached = 0, stale = 0;
    for (const auto& [key, t] : g.textures_by_fetch) {
      if (!t.texture || t.dynamic) continue;
      ++cached;
      uint64_t h = 0;
      if (hash_bytes_seh(t.addr, t.span, &h) && h != t.content) ++stale;
    }
    REXKRNL_INFO("ORNATIVE stage {}: {} cached level textures, {} now hold a different picture", stage, cached, stale);
  } else if (const uint32_t stage = stage_number(); stage != g.textures_stage) {
    g.textures_stage = stage;
    size_t n = 0;
    for (auto& [key, t] : g.textures_by_fetch) {
      if (!t.texture) continue;
      g.retired_textures.push_back({g.frames, std::move(t.texture), t.slot});
      ++n;
    }
    g.textures_by_fetch.clear();  // (a texture still on the worker is dropped with its job)
    if (n) REXKRNL_INFO("ORNATIVE stage {}: {} textures from the last stage released", stage, n);
  }
  if (g_interp.on) {
    g_interp.rec_cur.clear();
    g_interp.next_pending = false;
  }
  g_hang.on = !g_vulkan && outrun::gpu_hang::Enabled();
  g_hang.markers = g_hang.on && outrun::gpu_hang::MarkersWanted();
  if (g_hang.on) {
    if (!g_hang.ring) g_hang.ring = std::make_unique<HangOp[]>(kHangRing);
    std::lock_guard lock(g_hang.where_mutex);
    g_hang.where[(g.frames + 1) % 8] = outrun::player_log::Where();
    g_hang.where_frame[(g.frames + 1) % 8] = g.frames + 1;
  }
  g.cmd->begin();
  hang_list_begun();
  reset_vulkan_queries();
  g.layout_bound = false;
  g.bound_fb = nullptr;
  bind_target();
  if (g.timestamps) hang_op(kHangTimestamp), g.cmd->writeTimestamp(g.timestamps.get(), g.slot * 2);
  g.prof_active = g.prof_pool && REXCVAR_GET(gpu_native_profile_frame) > 0 &&
                  g.frames + 1 == uint64_t(REXCVAR_GET(gpu_native_profile_frame));
  g.prof_labels.clear();
  if (g.prof_active) { hang_op(kHangTimestamp), g.cmd->writeTimestamp(g.prof_pool.get(), 0); g.prof_labels.push_back("start"); }
  g.recording = true;
  g_interp.first_draw_ms = now_ms();
  static thread_local bool placed = false;
  if (!placed) { placed = true; place_thread(true); }
  g.draws = g.skipped = 0;
  g.centre0_draws = g.centre1_draws = 0;
  std::memset(g.skip_reason, 0, sizeof(g.skip_reason));
}

void prof_mark(std::string label) {
  if (!g.prof_active || g.prof_labels.size() >= 4096) return;
  hang_op(kHangTimestamp), g.cmd->writeTimestamp(g.prof_pool.get(), uint32_t(g.prof_labels.size()));
  g.prof_labels.push_back(std::move(label));
}

// The world draws' matrix (c64-c67: model x view x projection, row vectors) is built in 32-bit floats some thousand
// units from the origin, and its depth column is rounded apart from its distance column (w). Their difference, about
// 0.1, is all the depth there is, so two surfaces 1 cm apart can swap: the fork road's tree shadows vanish for a
// picture or two (docs/EXACT-DEPTH.md). For the camera's projection depth is a fixed function of the
// distance, z = a w - b with a = far / (far - near) and b = a near, so the column is rebuilt from w. Any other matrix
// (2D, another projection) is left alone. Edits the device's copy of the constants, which every reader below takes.
struct CameraDepth { double a = 0, b = 0; };  // depth = a x distance - b; a 0: no camera yet
CameraDepth camera_depth() {
  constexpr uint32_t kCameraNear = 0x828C0BC0, kCameraFar = 0x828C0BC4;  // stored by sub_820E0F78
  const double n = std::bit_cast<float>(g32(kCameraNear)), f = std::bit_cast<float>(g32(kCameraFar));
  if (!(n > 0.0 && f > n)) return {};
  return {f / (f - n), f / (f - n) * n};
}
// The depth column for these depth and distance columns (c64-c67's z and w); false: not the camera's.
bool exact_depth(const CameraDepth& d, float (&z)[4], const float (&w)[4]) {
  if (d.a == 0) return false;
  double size = 0;
  for (int i = 0; i < 3; ++i) size += std::abs(double(w[i]));
  if (!(size > 1e-6 && std::isfinite(size) && std::abs(double(w[3])) < 1e6)) return false;
  for (int i = 0; i < 3; ++i)
    if (!(std::abs(z[i] - d.a * w[i]) <= 1e-5 * size)) return false;
  if (!(std::abs(z[3] - (d.a * w[3] - d.b)) <= 0.01)) return false;
  for (int i = 0; i < 4; ++i) z[i] = float(d.a * w[i] - (i == 3 ? d.b : 0.0));
  return true;
}
void exact_depth(uint32_t consts) {  // (guest memory)
  float z[4], w[4];
  for (uint32_t i = 0; i < 4; ++i) {
    z[i] = std::bit_cast<float>(g32(consts + (64 + i) * 16 + 8));
    w[i] = std::bit_cast<float>(g32(consts + (64 + i) * 16 + 12));
  }
  if (!exact_depth(camera_depth(), z, w)) return;
  for (uint32_t i = 0; i < 4; ++i) {
    const uint32_t bits = __builtin_bswap32(std::bit_cast<uint32_t>(z[i]));
    std::memcpy(gptr(consts + (64 + i) * 16 + 8), &bits, 4);
  }
}

void set_common_state(uint32_t dev) {
  // The root signature and the bindless tables stay bound for the whole
  // command list (re-setting them every draw reset all root bindings).
  if (!g.layout_bound) {
    g.cmd->setGraphicsPipelineLayout(g.layout.get());
    g.cmd->setGraphicsDescriptorSet(g.textures.get(), 0);
    g.cmd->setGraphicsDescriptorSet(g.textures.get(), 1);
    g.cmd->setGraphicsDescriptorSet(g.textures.get(), 2);
    g.cmd->setGraphicsDescriptorSet(g.samplers.get(), 3);
    g.layout_bound = true;
  }
  const uint32_t vp = dev + kDevViewport;
  float f[6];
  for (int i = 0; i < 6; ++i) {
    const uint32_t u = g32(vp + i * 4);
    std::memcpy(&f[i], &u, 4);
  }
  if (f[2] <= 0 || f[3] <= 0 || (g32(dev + 10572) & 0x3F) == 0) {
    f[0] = f[1] = 0; f[2] = float(kGuestW); f[3] = float(kGuestH); f[4] = 0; f[5] = 1;
  }
  // Guest pixels -> target pixels: the Render Scale, or the reflection's own (High / Ultra).
  const float target_k = refl_scaled_target() ? float(g_refl.face) / float(g_refl.guest) : float(pair_scale(g.guest_rt, g.guest_depth));
  for (int i = 0; i < 4; ++i) f[i] *= target_k;
  // Perfect Dark sets an inverted depth range (MinZ 1, MaxZ 0: reversed depth,
  // cleared to 0 and tested GREATER_EQUAL); GoldenEye's "MaxZ 1 if not above
  // MinZ" flattened all its depth to 1. Kept as given, within [0, 1].
  const float zmin = std::clamp(f[4], 0.0f, 1.0f), zmax = std::clamp(f[5], 0.0f, 1.0f);
  RenderViewport viewport(f[0], f[1], f[2], f[3], zmin, zmax == zmin ? 1.0f : zmax);
  g.cmd->setViewports(&viewport, 1);
  // The hardware scissor Xenos applies to every draw (the cut-scene letterbox
  // clips the sun's glow with it); the whole target if it is empty.
  {
    const uint32_t tw = g.bound_w ? g.bound_w : g_scene_w, th = g.bound_h ? g.bound_h : g_scene_h;
    RenderRect scissor(0, 0, tw, th);
    const uint32_t tl = g32(dev + kDevWindowScissorTL), br = g32(dev + kDevWindowScissorBR);
    const int32_t l = tl & 0x7FFF, t = (tl >> 16) & 0x7FFF, r = br & 0x7FFF, b = (br >> 16) & 0x7FFF;
    if (r > l && b > t) {
      const int32_t w = int32_t(tw), h = int32_t(th);
      auto px = [&](int32_t v, int32_t most) { return std::min(int32_t(std::lround(float(v) * target_k)), most); };
      scissor = RenderRect(px(l, w), px(t, h), px(r, w), px(b, h));
    }
    g.cmd->setScissors(&scissor, 1);
  }

  // Constants: guest big-endian floats -> little-endian.
  // Each shader's constants are only the bytes it reads (<hash>.cbsize), and a
  // block identical to one already uploaded for this submission is reused:
  // copying full 4 KB + 3.5 KB blocks per draw took ~3.7 ms of GPU time a frame.
  uint8_t* cbase = g.const_ptr + g.slot * kSlotConsts;
  auto swap_copy = [](uint8_t* dst, uint32_t src, uint32_t bytes) {
    const uint8_t* s = gptr(src);
    for (uint32_t i = 0; i < bytes; i += 4) {
      uint32_t w;
      std::memcpy(&w, s + i, 4);
      w = __builtin_bswap32(w);
      std::memcpy(dst + i, &w, 4);
    }
  };
  auto upload_block = [&](uint32_t src, uint32_t bytes) -> uint64_t {
    alignas(16) uint8_t tmp[4096];
    bytes = std::max<uint32_t>(16, std::min<uint32_t>(bytes, 4096));
    const int32_t query_test = REXCVAR_GET(gpu_native_query_test);
    if (!((query_test == 20 || query_test == 21) && src == dev + kDevVsConsts)) {
      // Looked up by the guest bytes as they are (big-endian), and byte-swapped straight into
      // the upload buffer only when not uploaded yet in this submission (swapping every draw's
      // block into a scratch copy first cost ~0.2 ms a race frame, overnight audit).
      const uint64_t key = XXH3_64bits_withSeed(gptr(src), bytes, bytes);
      const auto it = g.const_dedup.find(key);
      if (it != g.const_dedup.end()) return it->second;
      const uint64_t off = const_alloc(bytes);
      if (off != UINT64_MAX) { swap_copy(cbase + off, src, bytes); g.const_dedup[key] = off; }
      return off;
    }
    swap_copy(tmp, src, bytes);  // (the fog tests below edit the swapped copy)
    if (REXCVAR_GET(gpu_native_query_test) == 20 && src == dev + kDevVsConsts && bytes > 98 * 16)  // test: fog off
      std::memset(tmp + 98 * 16, 0, 4);
    if (REXCVAR_GET(gpu_native_query_test) == 21 && src == dev + kDevVsConsts && bytes > 100 * 16) {  // test: red fog
      const float red[4] = {1.0f, 0.0f, 0.0f, 1.0f};
      std::memcpy(tmp + 99 * 16, red, 16);
    }
    const uint64_t key = XXH3_64bits_withSeed(tmp, bytes, bytes ^ 0x8000000000000000ull);  // (apart from the keys above)
    const auto it = g.const_dedup.find(key);
    if (it != g.const_dedup.end()) return it->second;
    const uint64_t off = const_alloc(bytes);
    if (off != UINT64_MAX) { std::memcpy(cbase + off, tmp, bytes); g.const_dedup[key] = off; }
    return off;
  };
  if (REXCVAR_GET(gpu_native_exact_depth) && g_vs_cb_bytes >= 68 * 16) exact_depth(dev + kDevVsConsts);
  const uint64_t vs = upload_block(dev + kDevVsConsts, g_vs_cb_bytes);
  const uint64_t ps = upload_block(dev + kDevPsConsts, g_ps_cb_bytes);
  if (REXCVAR_GET(outrun_test_snapshot_steps) > 0) {  // same-state test: every draw's constants, hashed
    // (c0-c31 in 64-bit words, big-endian as the game wrote them: read from guest memory, not the
    // write-combined upload copy, which is very slow to read)
    const uint8_t* c = gptr(dev + kDevVsConsts);
    uint64_t h = g.snap_hash ^ (uint64_t(g_vs_cb_bytes) << 32);
    for (uint32_t i = 0; i + 8 <= std::min<uint32_t>(g_vs_cb_bytes, 512); i += 8) {
      uint64_t w;
      std::memcpy(&w, c + i, 8);
      h = (h ^ w) * 0x9E3779B97F4A7C15ull;
      h ^= h >> 29;
    }
    g.snap_hash = h;
    ++g.snap_draws;
  }
  if (g_interp.next_pending) {  // Frame Rate: the draw's vertex constants, as uploaded
    const uint32_t bytes = std::max<uint32_t>(16, std::min<uint32_t>(g_vs_cb_bytes, 4096));
    g_interp.next.bytes = bytes;
    g_interp.next.c.resize(bytes / 4);
    // (From guest memory, byte-swapped again: the uploaded copy is in the upload heap, write-combined
    // memory that is very slow to read - copying ~900 blocks from it cost ~5 ms of a race frame.)
    swap_copy(reinterpret_cast<uint8_t*>(g_interp.next.c.data()), dev + kDevVsConsts, bytes);
  }
  if (vs == UINT64_MAX || ps == UINT64_MAX) return;
  alignas(16) uint32_t sh[128] = {};
  for (uint32_t s = 0; s < 16; ++s) {
    sh[s] = texture_slot(g_textures[s]);       // Texture2D descriptor index
    // TextureCube descriptor index (XenosRecomp's shared constants: 2D at s, 3D
    // at 16 + s, cube at 32 + s, sampler at 48 + s): an uploaded cube map, or a
    // resolve into one (a 2D resolve never, whatever the texture object says).
    uint32_t cube_slot = g.white_cube_slot;
    if (g_textures[s] && sh[s]) {
      if (const ResolvedTexture* r = resolved_for(g_textures[s])) {
        if (r->cube) cube_slot = sh[s];
      } else if (((g32(g_textures[s] + 48) >> 9) & 3) == 3) {
        cube_slot = sh[s];
      }
    }
    sh[32 + s] = cube_slot;
    sh[48 + s] = sampler_slot(dev, s, g_textures[s]);  // sampler descriptor index
  }
  // Alpha test: the translated pixel shaders clip(alpha - threshold); only
  // GREATER / GREATER_EQUAL tests map onto that, others draw untested.
  const DrawState st = read_state(dev);
  float threshold = 0.0f;
  if (st.alpha_test && (st.alpha_func == 4 || st.alpha_func == 6)) {
    threshold = st.alpha_ref > 1.0f ? st.alpha_ref / 255.0f : st.alpha_ref;
    if (st.alpha_func == 4) threshold += 1.0f / 512.0f;
  }
  std::memcpy(&sh[68], &threshold, 4);  // g_AlphaThreshold (c17.x)
  if (g_foliage_a2c && REXCVAR_GET(gpu_native_foliage_test) != 2) {  // Smooth foliage: no hard clip; the shader turns alpha into coverage around the threshold
    std::memcpy(&sh[70], &threshold, 4);  // g_NativeA2CThreshold (c17.z)
    const DrawState& fst = g_draw_state;
    const int fwmax = std::clamp(REXCVAR_GET(gpu_native_foliage_fw_max), 0, 65535);
    const bool soft = fst.blend && REXCVAR_GET(gpu_native_foliage_blend) == 2 && !(fst.write_mask & 8);
    sh[71] = uint32_t(g.scene_msaa.sampleCount) | (soft ? 256u : 0u) | (uint32_t(fwmax) << 16);  // g_NativeA2CSamples (c17.w)
    const float none = 0.0f;
    std::memcpy(&sh[68], &none, 4);
  }
  // Car Shadows (c19.x / c19.y): the shadow map's descriptor index when this draw reads it, and the filter
  // (0 Original: the shaders fetch as before; native_shaders.cpp car_shadow_filter).
  sh[76] = 0xFFFFFFFFu;
  if (const int cs = outrun::vehicle_detail::CarShadows(); cs > 0)
    for (uint32_t s = 0; s < 16; ++s)
      if (g_textures[s] && sh[s])
        if (shadow_map_texture(g_textures[s])) {
          sh[76] = sh[s];
          sh[77] = uint32_t(cs);
          break;
        }
  sh[78] = uint32_t(REXCVAR_GET(outrun_sun_highlights));  // g_NativeSunMode (c19.z), g_NativeSunStrength (c19.w)
  const float sun_strength = float(REXCVAR_GET(gpu_native_sun_strength));
  std::memcpy(&sh[79], &sun_strength, 4);
  sh[64] = (g32(dev + kDevVsBools) & 0xFFFF) | ((g32(dev + kDevPsBools) & 0xFFFF) << 16);  // g_Booleans
  sh[65] = 0;  // g_SwappedTexcoords (16-bit components are fixed on upload)
  sh[69] = g_spec_bits | (g_foliage_a2c && REXCVAR_GET(gpu_native_foliage_test) != 2 ? 8u : 0u);  // g_NativeSpecConstants (c17.y; bit 3 Smooth foliage)
  NTRACE("  bools {:08X} alpha ref {} threshold {} sampler0 slot {} fetch d0 {:08X} d3 {:08X}", sh[64], st.alpha_ref,
         threshold, sh[48], g32(dev + 1152), g32(dev + 1152 + 12));
  if (tracing()) {
    const float* c = reinterpret_cast<const float*>(cbase + vs);  // (GoldenEye read the upload ring here)
    std::string guest;
    // OutRun's lighting registers too: c16-c21 (R_DRANGE, EYE, MATERIAL_DIFFUSE/AMBIENT/EMISSIVE, LIGHT_DIFFUSE).
    for (uint32_t i : {0u, 1u, 2u, 3u, 7u, 9u, 16u, 17u, 18u, 19u, 20u, 21u, 26u, 27u, 32u, 37u, 72u, 73u, 74u, 98u, 99u, 100u}) {
      float f4[4];
      for (int k = 0; k < 4; ++k) { const uint32_t u = g32(dev + kDevVsConsts + i * 16 + k * 4); std::memcpy(&f4[k], &u, 4); }
      guest += fmt::format(" c{}[{} {} {} {}]", i, f4[0], f4[1], f4[2], f4[3]);
    }
    NTRACE("  guest vs consts{} ({} bytes uploaded)", guest, g_vs_cb_bytes);
    std::string pguest;
    for (uint32_t i : {3u, 4u, 5u, 6u, 7u, 22u, 23u, 24u, 38u}) {
      float f4[4];
      for (int k = 0; k < 4; ++k) { const uint32_t u = g32(dev + kDevPsConsts + i * 16 + k * 4); std::memcpy(&f4[k], &u, 4); }
      pguest += fmt::format(" c{}[{} {} {} {}]", i, f4[0], f4[1], f4[2], f4[3]);
    }
    NTRACE("  guest ps consts{}", pguest);
    NTRACE("  vs c0-3 [{} {} {} {}] [{} {} {} {}] [{} {} {} {}] [{} {} {} {}]", c[0], c[1], c[2], c[3], c[4], c[5], c[6],
           c[7], c[8], c[9], c[10], c[11], c[12], c[13], c[14], c[15]);
    const float* pc = reinterpret_cast<const float*>(cbase + ps);
    NTRACE("  ps c0-1 [{} {} {} {}] [{} {} {} {}] ({} bytes)", pc[0], pc[1], pc[2], pc[3], pc[4], pc[5], pc[6], pc[7],
           g_ps_cb_bytes);
  }
  // c18: position scale / offset. PA_CL_VTE_CNTL (+10572, written by the
  // VIEWPORTENABLE setter: 0x43F on, 0x400 off). With the viewport transform off
  // the shader outputs window coordinates, mapped here to NDC for the target.
  const bool vte = (g32(dev + 10572) & 0x3F) != 0;
  // With PA_SU_VTX_CNTL's pixel centre at 0 (D3D9) the 360 puts pixel centres
  // on whole coordinates, D3D12 half a pixel on: those draws move right and
  // down by half a pixel, as XenosRecomp's g_HalfPixelOffset intends and the
  // classic renderer does per draw. Draws with the centre at 0.5 already match
  // D3D12 and stay put. (Shifting every draw put the title and menus 1-1.5
  // pixels right and down of Xenos, 4 Nov, so it was turned off for all.)
  const bool half = REXCVAR_GET(gpu_native_half_pixel) && (g32(dev + kDevVtxCntl) & 1) == 0;
  ++((g32(dev + kDevVtxCntl) & 1) ? g.centre1_draws : g.centre0_draws);  // (frame trace: per-centre counts)
  float pos[4] = {1.0f, 1.0f, half ? 1.0f / kGuestW : 0.0f, half ? -1.0f / kGuestH : 0.0f};
  if (!vte) { pos[0] = 2.0f / kGuestW; pos[1] = -2.0f / kGuestH; pos[2] = -1.0f + pos[2]; pos[3] = 1.0f + pos[3]; }
  std::memcpy(&sh[72], pos, sizeof(pos));
  // The shared block (texture and sampler slots, booleans, alpha threshold, position scale) is
  // the same for runs of draws: like the shader constants, a block already in this submission
  // is reused. Each frame's constants are copied to GPU memory before its draws, and these
  // blocks were ~0.5 MB of that copy a race frame (overnight audit).
  uint64_t shared = UINT64_MAX;
  {
    const uint64_t key = XXH3_64bits_withSeed(sh, sizeof(sh), 0x53484152454Dull);  // ("SHAREM": its own keys)
    const auto it = g.const_dedup.find(key);
    if (it != g.const_dedup.end()) shared = it->second;
    else if ((shared = const_alloc(sizeof(sh))) != UINT64_MAX) {
      std::memcpy(cbase + shared, sh, sizeof(sh));
      g.const_dedup[key] = shared;
    }
  }
  if (shared == UINT64_MAX) return;
  if (g_vulkan) {
    const uint64_t at = g.const_gpu[g.slot]->getDeviceAddress();
    const uint64_t addrs[3] = {at + vs, at + ps, at + shared};
    g.cmd->setGraphicsPushConstants(0, addrs, 0, sizeof(addrs));
  } else {
    g.cmd->setGraphicsRootDescriptor(RenderBufferReference(g.const_gpu[g.slot].get(), vs), 0);
    g.cmd->setGraphicsRootDescriptor(RenderBufferReference(g.const_gpu[g.slot].get(), ps), 1);
    g.cmd->setGraphicsRootDescriptor(RenderBufferReference(g.const_gpu[g.slot].get(), shared), 2);
  }
}

// --- pipelines ----------------------------------------------------------------
//
// A pipeline's first creation on a PC costs the driver's compile: 13-29 ms for
// the one to three new pipelines a level shows when it starts or a new effect
// first appears, the only hitches left in play. The driver keeps what it
// compiled in its own disk cache (a pipeline it has seen costs ~0.1 ms), so
// every pipeline's description (shader hashes and state: no game data) goes on
// a list, and at boot a worker thread creates each listed pipeline whose
// shaders are cached; the game thread's own creation then finds it in the
// driver's cache. The list is the shader cache's pipelines.bin (what this PC
// has drawn) plus native_pipelines.bin beside the exe (every level, recorded
// on the developer's PC), so a first play starts warm too.

struct PipeRecord {  // one pipeline as listed (version 1, little-endian, no padding)
  uint64_t vs = 0, ps = 0;  // shader hashes
  uint8_t topo = 0, scene = 0, samples = 1, n_els = 0;
  uint8_t z_enable = 0, z_write = 0, z_func = 0, cull = 0;  // cull: 0 none, 1 front, 2 back
  uint8_t blend = 0, src = 0, dst = 0, op = 0, src_a = 0, dst_a = 0, op_a = 0, write_mask = 0;
  uint8_t alpha_to_mask = 0;
  // Stencil (all zero: off; lists written before it had these bytes zero): on,
  // then clockwise and counter-clockwise faces' func | fail << 3 and
  // pass | zfail << 3 (Xenos values), the read and write masks.
  uint8_t stencil = 0, s_cw = 0, s_cw2 = 0, s_ccw = 0, s_ccw2 = 0, s_mask = 0, s_write = 0;
  struct El {
    uint32_t type = 0;
    uint8_t usage = 0, index = 0;
    int8_t exp = 0;
    uint8_t reserved = 0;
  } els[16];
  // Version 2: depth bias, as Direct3D 12 takes it (D24 steps; slope per pixel).
  int32_t depth_bias = 0;
  float slope_bias = 0.0f;
};
static_assert(sizeof(PipeRecord) == 176, "PipeRecord is stored as it is");
constexpr uint32_t kPipeListMagic = 0x4C504450;  // "PDPL"
constexpr uint32_t kPipeListVersion = 2;
constexpr uint32_t kPipeRecordV1Size = 168;  // version 1 lists (no depth bias) still load

// What reaches the pipeline, nothing else: state the pipeline ignores (blend
// factors with blending off, the depth test with depth off) is zeroed, so it
// doesn't make a second pipeline. Shaders by hash, not by host object: a
// shader the game releases and makes again keeps its pipelines.
PipeRecord make_record(uint64_t vs, uint64_t ps, const std::vector<Element>& els, RenderPrimitiveTopology topo) {
  const DrawState& st = g_draw_state;
  PipeRecord r;
  r.vs = vs;
  r.ps = ps;
  r.topo = uint8_t(topo);
  r.scene = g.bound_scene;
  r.samples = g.bound_scene ? uint8_t(g.scene_msaa.sampleCount) : 1;
  r.n_els = uint8_t(std::min<size_t>(els.size(), std::size(r.els)));
  for (uint32_t e = 0; e < r.n_els; ++e) {
    r.els[e].type = els[e].type;
    r.els[e].usage = els[e].usage;
    r.els[e].index = els[e].index;
    r.els[e].exp = els[e].exp;
  }
  if (r.scene && st.z_enable) { r.z_enable = 1; r.z_write = st.z_write; r.z_func = st.z_func; }
  // PA_SU_SC_MODE_CNTL: bit 0 cull front, bit 1 cull back, bit 2 front faces
  // are clockwise (else counter-clockwise). r.cull: 1 culls clockwise, 2
  // counter-clockwise triangles; bit 2: the front faces are counter-clockwise
  // (the pipeline's front face follows the game, so a pixel shader reading
  // the face sees the 360's: the guard rails' two-sided colour came out as
  // the dark back colour).
  const bool cw_front = (st.cull >> 2) & 1;
  const bool cull_cw = ((st.cull & 2) && !cw_front) || ((st.cull & 1) && cw_front);
  r.cull = uint8_t(((st.cull & 3) == 0 ? 0 : cull_cw ? 1 : 2) | (cw_front ? 0 : 4));
  if (r.scene && st.stencil) {
    // RB_DEPTHCONTROL's first ops are for front faces, the second (two-sided
    // stencil) for back faces; one-sided, the front ops serve both.
    const uint32_t front = st.stencil_ops & 0xFFF, back = st.stencil_bf ? (st.stencil_ops >> 12) & 0xFFF : front;
    const uint32_t cw = cw_front ? front : back, ccw = cw_front ? back : front;
    r.stencil = 1;
    r.s_cw = uint8_t(cw & 0x3F); r.s_cw2 = uint8_t(cw >> 6);
    r.s_ccw = uint8_t(ccw & 0x3F); r.s_ccw2 = uint8_t(ccw >> 6);
    r.s_mask = st.stencil_mask;
    r.s_write = st.stencil_write;
  }
  if (st.blend) {
    r.blend = 1;
    r.src = st.src; r.dst = st.dst; r.op = st.op;
    r.src_a = st.src_a; r.dst_a = st.dst_a; r.op_a = st.op_a;
  }
  r.write_mask = st.write_mask;
  r.alpha_to_mask = r.scene && st.alpha_to_mask && r.samples > 1;
  if (g_foliage_a2c && REXCVAR_GET(gpu_native_foliage_test) != 1) r.alpha_to_mask = 2;  // (its own pipeline: the shader's alpha is the sharpened coverage)
  if (r.scene && r.z_enable && (st.poly_offset != 0.0f || st.poly_scale != 0.0f)) {
    // The Xenos path's conversion (draw_util::GetD3D10IntegerPolygonOffset):
    // the constant in D24 steps, rounded away from zero; the slope from 1/16
    // pixel units (times the Render Scale in describe_pipeline: the record stays
    // the same at every scale, so the shipped list warms them at any).
    const int32_t steps = int32_t(std::ceil(std::abs(st.poly_offset) * float((1u << 24) - 1)));
    r.depth_bias = st.poly_offset < 0 ? -steps : steps;
    r.slope_bias = st.poly_scale * (1.0f / 16.0f);
    if (const SceneScale k = pair_scale(g.guest_rt, g.guest_depth); k.percent != g_scene_scale.percent)
      r.slope_bias *= float(k) / float(g_scene_scale);  // (its own pipeline: a larger shadow map has smaller pixels;
                                                        // warm_pipelines makes these too)
  }
  return r;
}

// The creation description for a record (inputs: storage the description points into).
RenderGraphicsPipelineDesc describe_pipeline(const PipeRecord& r, RenderShader* vs, RenderShader* ps,
                                             std::vector<RenderInputElement>& inputs, RenderInputSlot& slot) {
  inputs.clear();
  uint32_t offset = 0;
  for (uint32_t e = 0; e < r.n_els; ++e) {
    Element el{};
    el.type = r.els[e].type;
    el.usage = r.els[e].usage;
    el.index = r.els[e].index;
    el.exp = r.els[e].exp;
    const HostFmt hf = host_format(el);
    if (el.usage < std::size(kSemantics))
      inputs.emplace_back(kSemantics[el.usage], el.index, vk_location(el.usage, el.index), hf.format, 0, offset);
    offset += hf.size;
  }
  slot = RenderInputSlot(0, offset);
  RenderGraphicsPipelineDesc d;
  d.pipelineLayout = g.layout.get();
  d.vertexShader = vs;
  d.pixelShader = ps;
  d.primitiveTopology = RenderPrimitiveTopology(r.topo);
  d.renderTargetFormat[0] = kSceneFormat;
  d.multisampling = RenderMultisampling(RenderSampleCounts(r.samples));
  d.alphaToCoverageEnabled = r.alpha_to_mask == 1;  // (2: Smooth foliage, the shader's coverage output)
  RenderBlendDesc blend = RenderBlendDesc::Copy();
  blend.blendEnabled = r.blend;
  blend.srcBlend = to_blend(r.src); blend.dstBlend = to_blend(r.dst); blend.blendOp = to_blend_op(r.op);
  blend.srcBlendAlpha = to_blend_alpha(r.src_a); blend.dstBlendAlpha = to_blend_alpha(r.dst_a);
  blend.blendOpAlpha = to_blend_op(r.op_a);
  blend.renderTargetWriteMask = ps ? r.write_mask : 0;  // depth-only draws write no colour
  d.renderTargetBlend[0] = blend;
  d.depthEnabled = r.z_enable;
  d.depthWriteEnabled = r.z_enable && r.z_write;
  d.depthFunction = to_cmp(r.z_func);
  const bool ccw_front = (r.cull & 4) != 0;
  if (r.stencil) {  // the reference is set with each draw (OMSetStencilRef)
    auto face = [](uint8_t a, uint8_t b) {
      RenderStencilFaceDesc f;
      f.compareFunction = to_cmp(a & 7);
      f.failOp = to_stencil_op(a >> 3);
      f.passOp = to_stencil_op(b);
      f.depthFailOp = to_stencil_op(b >> 3);
      return f;
    };
    d.stencilEnabled = true;
    d.stencilReadMask = r.s_mask;
    d.stencilWriteMask = r.s_write;
    const RenderStencilFaceDesc cw = face(r.s_cw, r.s_cw2), ccw = face(r.s_ccw, r.s_ccw2);
    d.stencilFrontFace = ccw_front ? ccw : cw;
    d.stencilBackFace = ccw_front ? cw : ccw;
  }
  d.frontFace = ccw_front ? RenderFrontFace::COUNTER_CLOCKWISE : RenderFrontFace::CLOCKWISE;
  const uint8_t culled = r.cull & 3;  // 1 clockwise, 2 counter-clockwise triangles
  d.cullMode = culled == 0 ? RenderCullMode::NONE
               : (culled == 1) != ccw_front ? RenderCullMode::FRONT : RenderCullMode::BACK;
  d.depthBias = r.depth_bias;
  d.slopeScaledDepthBias = r.slope_bias * float(g_scene_scale);  // (pixels are smaller at a higher Render Scale)
  d.renderTargetCount = 1;
  d.depthTargetFormat = r.scene ? kDepthFormat : RenderFormat::UNKNOWN;
  d.inputSlots = &slot;
  d.inputSlotsCount = 1;
  d.inputElements = inputs.data();
  d.inputElementsCount = uint32_t(inputs.size());
  return d;
}

struct PipeList {
  std::mutex mutex;
  std::unordered_set<uint64_t> listed;  // records in this PC's pipelines.bin
  bool loaded = false;
};
PipeList g_pipe_list;

// (pipelines2.bin since version 2; this PC's version 1 list is still read)
std::wstring user_pipe_list_path() { return outrun::native_shaders::CacheDir() + L"\\pipelines2.bin"; }
std::wstring old_user_pipe_list_path() { return outrun::native_shaders::CacheDir() + L"\\pipelines.bin"; }

std::vector<PipeRecord> read_pipe_list(const std::wstring& path) {
  std::vector<PipeRecord> out;
  FILE* f = _wfopen(path.c_str(), L"rb");
  if (!f) return out;
  uint32_t head[3] = {};
  if (std::fread(head, 4, 3, f) == 3 && head[0] == kPipeListMagic &&
      ((head[1] == kPipeListVersion && head[2] == sizeof(PipeRecord)) || (head[1] == 1 && head[2] == kPipeRecordV1Size))) {
    const size_t size = head[2];
    // Records; a header again in between is skipped (the first test builds
    // wrote one before every record).
    for (;;) {
      uint32_t peek[3] = {};
      const long at = std::ftell(f);
      if (std::fread(peek, 4, 3, f) != 3) break;
      if (std::memcmp(peek, head, sizeof(head)) != 0) std::fseek(f, at, SEEK_SET);
      PipeRecord r;
      if (std::fread(&r, size, 1, f) != 1) break;
      out.push_back(r);
    }
  }
  std::fclose(f);
  return out;
}

// Puts a pipeline the game thread just made on this PC's list (once).
void list_pipeline(const PipeRecord& r, uint64_t key) {
  std::lock_guard<std::mutex> lock(g_pipe_list.mutex);
  if (!g_pipe_list.loaded) {
    for (const PipeRecord& old : read_pipe_list(user_pipe_list_path()))
      g_pipe_list.listed.insert(XXH3_64bits(&old, sizeof(old)));
    g_pipe_list.loaded = true;
  }
  if (!g_pipe_list.listed.insert(key).second) return;
  const std::wstring path = user_pipe_list_path();
  FILE* f = _wfopen(path.c_str(), L"ab");
  if (!f) return;
  std::fseek(f, 0, SEEK_END);  // (append mode reports position 0 until the first write)
  if (std::ftell(f) == 0) {
    const uint32_t head[3] = {kPipeListMagic, kPipeListVersion, uint32_t(sizeof(PipeRecord))};
    std::fwrite(head, 4, 3, f);
  }
  std::fwrite(&r, sizeof(r), 1, f);
  std::fclose(f);
}

// The boot worker: creates every listed pipeline whose shaders are cached (and
// hands it to the renderer), then again for those whose
// shaders were not translated yet: every 3 s at first (OutRun creates nearly
// all its shaders in the first seconds, so on a first run they are translated
// by then), every 10 s after the first half minute, for up to 10 minutes.
void warm_pipelines() {
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
  std::vector<PipeRecord> todo = read_pipe_list(exe_dir() + L"\\native_pipelines.bin");
  const size_t shipped = todo.size();
  for (const PipeRecord& r : read_pipe_list(old_user_pipe_list_path())) todo.push_back(r);
  for (const PipeRecord& r : read_pipe_list(user_pipe_list_path())) todo.push_back(r);
  {
    // Multisampled scene pipelines at the current Anti-Aliasing setting's
    // sample count (it may have changed since they were recorded); passes the
    // 360 draws single-sampled stay at one sample.
    const uint8_t samples = uint8_t(g.msaa.sampleCount);
    std::unordered_set<uint64_t> seen;
    std::vector<PipeRecord> unique;
    for (PipeRecord r : todo) {
      if (r.scene && r.samples > 1) r.samples = samples;
      if (r.samples <= 1) r.alpha_to_mask = 0;
      // Smooth foliage pipelines (alpha_to_mask 2) only while it is on.
      if (r.alpha_to_mask == 2 && (r.samples <= 1 || !REXCVAR_GET(gpu_native_smooth_foliage))) continue;
      if (seen.insert(XXH3_64bits(&r, sizeof(r))).second) unique.push_back(r);
    }
    // The race's shadow map at Vehicle Detail High and Ultra and Car Shadows High and Ultra, where it is drawn larger than
    // the Render Scale (make_record): every size they can ask for. Only its pipelines have a slope bias (the shipped list's 11).
    for (size_t i = 0, n = unique.size(); i < n; ++i) {
      if (unique[i].slope_bias == 0.0f || g_scene_scale.percent < 100) continue;  // (below 1x: see pair_scale)
      for (uint32_t map = 2; map <= 16; map *= 2) {
        PipeRecord r = unique[i];
        r.slope_bias *= float(outrun::vehicle_detail::ShadowMapScaleFor(g_scene_scale.percent / 100, map,
                                                                          outrun::vehicle_detail::LargestMapPossible())) /
                        float(g_scene_scale);
        if (seen.insert(XXH3_64bits(&r, sizeof(r))).second) unique.push_back(r);
      }
    }
    todo = std::move(unique);
  }
  if (todo.empty()) return;
  std::unordered_map<uint64_t, std::unique_ptr<RenderShader>> shaders;
  auto shader = [&](uint64_t hash, bool vertex) -> RenderShader* {
    auto& s = shaders[hash];
    if (!s) {
      HostShader hs;
      hs.hash = hash;
      if (load_cached_shader(hs, vertex)) s = std::move(hs.shader);
    }
    return s.get();
  };
  size_t made = 0;
  double ms = 0;  // (summed over the threads)
  const double start = now_ms();
  uint64_t seen = outrun::native_shaders::TranslationsDone();
  const int threads = REXCVAR_GET(gpu_native_warm_threads) > 0
                          ? std::min(REXCVAR_GET(gpu_native_warm_threads), 3)
                          : int(std::clamp(std::thread::hardware_concurrency() / 4u, 1u, 3u));
  for (int pass = 0; !todo.empty(); ++pass) {
    if (pass) {
      // Again as soon as translations have finished (a waiting pipeline's shader may be among
      // them; a short pause takes in the rest of a batch), or after 10 s, for up to 10 minutes.
      // (Every 3 s before: a race could start in between and make them itself.)
      if (now_ms() - start > 600000.0) break;
      if (outrun::native_shaders::WaitForTranslations(seen, 10000) != seen)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
      seen = outrun::native_shaders::TranslationsDone();
    }
    std::vector<PipeRecord> later;
    struct Ready { PipeRecord r; RenderShader* vs; RenderShader* ps; };
    std::vector<Ready> ready;
    const size_t before = made;
    for (const PipeRecord& r : todo) {
      RenderShader* vs = shader(r.vs, true);
      RenderShader* ps = r.ps ? shader(r.ps, false) : nullptr;
      if (!vs || (r.ps && !ps)) {
        later.push_back(r);
        if (!vs) shaders.erase(r.vs);  // look again next pass
        if (r.ps && !ps) shaders.erase(r.ps);
        continue;
      }
      ready.push_back({r, vs, ps});
    }
    // Made on `threads` threads, in list order (creating pipelines is free-threaded in both APIs): where
    // the driver's own cache doesn't have them yet (a first start, a new driver) each can take
    // milliseconds, and the list is ~500 long. Each is handed to the renderer (begin_frame), keyed as
    // pipeline_for keys it, so the races then make none.
    std::atomic<size_t> next{0};
    std::mutex ms_mutex;
    auto work = [&] {
      double my_ms = 0;
      for (size_t i; (i = next.fetch_add(1)) < ready.size();) {
        const Ready& w = ready[i];
        std::vector<RenderInputElement> inputs;
        RenderInputSlot slot;
        const RenderGraphicsPipelineDesc d = describe_pipeline(w.r, w.vs, w.ps, inputs, slot);
        const double t0 = now_ms();
        std::unique_ptr<RenderPipeline> p = g.device->createGraphicsPipeline(d);
        my_ms += now_ms() - t0;
        if (pipeline_ok(p.get())) {
          std::lock_guard<std::mutex> lock(g.warm_mutex);
          g.warm_made.emplace_back(XXH3_64bits(&w.r, sizeof(w.r)), std::move(p));
        }
      }
      std::lock_guard<std::mutex> lock(ms_mutex);
      ms += my_ms;
    };
    std::vector<std::thread> helpers;
    for (int i = 1; i < threads && ready.size() > 8u * i; ++i)
      helpers.emplace_back([&] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        work();
      });
    work();
    for (std::thread& t : helpers) t.join();
    made += ready.size();
    todo = std::move(later);
    // (A line when it starts, when all are made, and at most every 5 s between: it runs again after
    // each batch of translations, many times while a first run's start translates them.)
    static double logged = -1e9;
    if (pass == 0 || (made != before && (todo.empty() || now_ms() - logged > 5000.0))) {
      logged = now_ms();
      REXKRNL_INFO("ORNATIVE pipeline warm-up: {} of the listed made in {:.0f} ms ({} from the shipped list), {} waiting "
                   "for their shaders ({:.1f} s after it started)", made, ms, shipped, todo.size(),
                   (now_ms() - start) / 1000.0);
    }
  }
}

RenderPipeline* pipeline_for(uint64_t vs_hash, RenderShader* vs, uint64_t ps_hash, RenderShader* ps,
                             const std::vector<Element>& els, RenderPrimitiveTopology topo) {
  const PipeRecord r = make_record(vs_hash, ps_hash, els, topo);
  const uint64_t key = XXH3_64bits(&r, sizeof(r));
  const bool known = g.pipelines.count(key) != 0;
  auto& p = g.pipelines[key];
  if (p || known) return p.get();  // known && !p: creation failed before
  std::vector<RenderInputElement> inputs;
  RenderInputSlot slot;
  const RenderGraphicsPipelineDesc d = describe_pipeline(r, vs, ps, inputs, slot);
  if (REXCVAR_GET(gpu_native_log_creation)) {
    std::string desc;
    for (const RenderInputElement& in : inputs)
      desc += fmt::format(" {}{}:slot{}+{}:fmt{}", in.semanticName, in.semanticIndex, in.slotIndex,
                          in.alignedByteOffset, int(in.format));
    desc += fmt::format(" [slot {} stride {}]", slot.index, slot.stride);
    REXKRNL_INFO("ORNATIVE pipeline {:016X}:{}", key, desc);
  }
  const double t0 = now_ms();
  p = g.device->createGraphicsPipeline(d);
  g.pipe_ms += now_ms() - t0;
  g.pipe_total_ms += now_ms() - t0;
  ++g.pipe_n;
  ++g.pipe_total;
  drain_debug_messages("pipeline");
  if (p && !pipeline_ok(p.get())) {
    std::string desc;
    for (const RenderInputElement& in : inputs)
      desc += fmt::format(" {}{}:slot{}+{}:fmt{}", in.semanticName, in.semanticIndex, in.slotIndex,
                          in.alignedByteOffset, int(in.format));
    REXKRNL_WARN("ORNATIVE pipeline {:016X} failed to create; its draws are skipped (vs {:016X} ps {:016X} topo {} "
                 "samples {} scene {} blend {} {}/{}/{} alpha {}/{}/{} write {:X} depth {}/{}/{} stencil {}; inputs{} "
                 "[stride {}]; at {})",
                 key, vs_hash, ps_hash, r.topo, r.samples, r.scene, r.blend, r.src, r.dst, r.op, r.src_a, r.dst_a, r.op_a,
                 r.write_mask, r.z_enable, r.z_write, r.z_func, r.stencil, desc, slot.stride, outrun::player_log::Where());
    p.reset();
  }
  if (p) {
    // Listed with the alpha-to-coverage the game asked for, whatever the scene's
    // sample count now, so a list recorded at 1x also warms the anti-aliased
    // pipelines (warm_pipelines drops it again at 1x).
    PipeRecord listed = r;
    listed.alpha_to_mask = r.alpha_to_mask == 2 ? 2 : r.scene && g_draw_state.alpha_to_mask;
    if (r.slope_bias != 0.0f) listed.slope_bias = g_draw_state.poly_scale * (1.0f / 16.0f);  // (not the larger map's)
    list_pipeline(listed, XXH3_64bits(&listed, sizeof(listed)));
  }
  return p.get();
}

// One draw. indices == nullptr: non-indexed, `count` vertices from `first`.
// up_data != 0: vertices come from guest memory directly (DrawVerticesUP /
// Begin/EndVertices) with stride up_stride, as stream 0.
// idx_addr != 0: indexed draw, `count` indices from guest memory at idx_addr
// (32-bit when idx_wide, else 16-bit), read only when the cached list is stale.
// Applies a resolve's deferred clears to the scene target (bound here).
void apply_pending_clears() {
  if (!g.pending_clear_color && !g.pending_clear_depth) return;
  g.cmd->barriers(RenderBarrierStage::GRAPHICS,
                  {RenderTextureBarrier(g.scene_color, RenderTextureLayout::COLOR_WRITE),
                   RenderTextureBarrier(g.scene_depth.get(), RenderTextureLayout::DEPTH_WRITE)});
  g.cmd->setFramebuffer(g.scene_fb.get());
  if (g.pending_clear_color) hang_op(kHangClearColor), g.cmd->clearColor(0, g.pending_color);
  if (g.pending_clear_depth) {
    depth_will_change();
    hang_op(kHangClearDepth), g.cmd->clearDepthStencil(true, true, g.pending_depth, 0);
    g.depth_clear = g.pending_depth;
    g.depth_written = false;
    ++g.depth_gen;
  }
  if (g.scene_key != g.pending_src_key)  // still owed to the resolve's source set
    g.clear_on_bind[g.pending_src_key] = {g.pending_clear_color, g.pending_clear_depth, g.pending_color, g.pending_depth};
  g.pending_clear_color = g.pending_clear_depth = false;
  g.bound_fb = nullptr;  // bind whatever the game has set again
  bind_target();
  NTRACE("  deferred resolve clears applied");
}

// Menus in a frame of another aspect than 16:9 (outrun::ultrawide::CentreMenus): the menu UI library
// draws its 640x480 stage stretched over the whole frame, in pixels through an orthographic projection
// (c0.x = 2 / width, c1.y = -2 / height, c3 = (-1, 1)). Its content goes back into the largest centred
// 16:9 area (the middle of a wider frame; a band across a narrower one), as at 16:9: on each axis a
// vertex at or past an edge stays there (backgrounds and bars that run to the edge, items parked off
// screen), every other one is scaled about the centre. Returns false for any other draw.
struct UwMenu {
  float s[2] = {1.0f, 1.0f};  // the 16:9 area's size over the frame's, across and down
  bool at_edge[2] = {false, false};  // something drawn runs to an edge: not cut to the area there
};
bool ultrawide_menu(uint32_t dev, UwMenu& m) {
  static const bool on = outrun::ultrawide::CentreMenus();
  if (!on) return false;
  const float w = float(kGuestW), h = float(kGuestH);
  m.s[0] = std::min(1.0f, h * 16.0f / 9.0f / w);
  m.s[1] = std::min(1.0f, w * 9.0f / 16.0f / h);
  if ((m.s[0] > 0.999f && m.s[1] > 0.999f) || (g32(dev + 10572) & 0x3F) != 0x3F) return false;
  float c[16];
  for (int i = 0; i < 16; ++i) {
    const uint32_t u = g32(dev + kDevVsConsts + i * 4);
    std::memcpy(&c[i], &u, 4);
  }
  auto close_to = [](float a, float b) { return std::abs(a - b) <= std::abs(b) * 1e-3f; };
  return close_to(c[0], 2.0f / w) && c[1] == 0.0f && c[2] == 0.0f && c[4] == 0.0f && close_to(c[5], -2.0f / h) &&
         c[6] == 0.0f && close_to(c[12], -1.0f) && close_to(c[13], 1.0f);
}
// The same draw's scissor, moved with its content; on an axis where nothing drawn reaches an edge it is
// also kept inside the 16:9 area (items the game parks just off a 16:9 screen stay hidden).
void set_ultrawide_scissor(uint32_t dev, const UwMenu& m) {
  const float size[2] = {float(kGuestW), float(kGuestH)};
  const uint32_t tl = g32(dev + kDevWindowScissorTL), br = g32(dev + kDevWindowScissorBR);
  float lo[2] = {float(tl & 0x7FFF), float((tl >> 16) & 0x7FFF)}, hi[2] = {float(br & 0x7FFF), float((br >> 16) & 0x7FFF)};
  if (!(hi[0] > lo[0] && hi[1] > lo[1])) { lo[0] = lo[1] = 0.0f; hi[0] = size[0]; hi[1] = size[1]; }
  for (int a = 0; a < 2; ++a) {
    const float l = size[a], c = l * 0.5f, s = m.s[a];
    auto map = [&](float v) { return v <= 0.0f || v >= l ? v : (v - c) * s + c; };
    lo[a] = map(lo[a]);
    hi[a] = map(hi[a]);
    if (!m.at_edge[a]) {
      lo[a] = std::max(lo[a], c - l * s * 0.5f);
      hi[a] = std::min(hi[a], c + l * s * 0.5f);
    }
  }
  const int32_t tw = int32_t(g.bound_w ? g.bound_w : g_scene_w), th = int32_t(g.bound_h ? g.bound_h : g_scene_h);
  const float k = float(g_scene_scale);
  const int32_t x0 = std::clamp(int32_t(std::floor(lo[0] * k)), 0, tw), x1 = std::clamp(int32_t(std::ceil(hi[0] * k)), 0, tw);
  const int32_t y0 = std::clamp(int32_t(std::floor(lo[1] * k)), 0, th), y1 = std::clamp(int32_t(std::ceil(hi[1] * k)), 0, th);
  RenderRect scissor(x0, y0, std::max(x0, x1), std::max(y0, y1));
  g.cmd->setScissors(&scissor, 1);
}

void native_draw(uint32_t dev, uint32_t prim, uint32_t count, const uint32_t* indices,
                 int32_t base_vertex, uint32_t first, uint32_t up_data, uint32_t up_stride,
                 bool restart_16 = true, uint32_t idx_addr = 0, bool idx_wide = false) {
  if (const int32_t spin = REXCVAR_GET(gpu_native_test_draw_spin_us); spin > 0) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(spin);
    while (std::chrono::steady_clock::now() < until) {
    }
  }
  if (!ensure_device() || count == 0) return;
  if (refl_skipped_face()) return;  // (outrun_reflection_update: a reflection face kept from before)
  begin_frame();
  const double t_start = prof_ms();
  struct Total {
    double t0;
    ~Total() { g.sect[4] += prof_ms() - t0; }
  } total{t_start};
  const uint32_t vs_obj = g32(dev + kDevVertexShader);
  RenderShader* vs = host_shader(vs_obj, true);
  // No pixel shader: a depth-only draw (OutRun's shadow-map and depth passes),
  // drawn with a pipeline that has no pixel stage, as Xenos does.
  const uint32_t ps_obj = g32(dev + kDevPixelShader);
  RenderShader* ps = ps_obj ? host_shader(ps_obj, false) : nullptr;
  if (!vs || (ps_obj && !ps)) {
    NTRACE("skip prim {} n {}: vs {:08X} {} ps {:08X} {}", prim, count, vs_obj, vs != nullptr,
           g32(dev + kDevPixelShader), ps != nullptr);
    {  // OutRun diagnosis: each shader object that can't be used, once (first 24).
      static std::unordered_set<uint32_t> seen;
      const uint32_t bad = !vs ? vs_obj : g32(dev + kDevPixelShader);
      if (bad && seen.size() < 24 && seen.insert(bad).second && readable_seh(bad, bad + 64)) {
        std::string words;
        for (uint32_t i = 0; i < 16; ++i) words += fmt::format(" {:08X}", g32(bad + i * 4));
        const bool v = !vs;
        const uint32_t cont = bad + (v ? 872 : 40);
        REXKRNL_WARN("ORNATIVE unusable {} object {:08X}:{} | blob {} | container@+{} {:08X} {:08X} {:08X}",
                     v ? "vs" : "ps", bad, words, g.created_blobs.count(bad) ? "known" : "none", v ? 872 : 40,
                     readable_seh(cont, cont + 12) ? g32(cont) : 0, readable_seh(cont, cont + 12) ? g32(cont + 4) : 0,
                     readable_seh(cont, cont + 12) ? g32(cont + 8) : 0);
      }
    }
    if (tracing() && ps_obj && !ps && readable_seh(ps_obj, ps_obj + 95)) {
      std::string w;
      for (uint32_t i = 0; i < 24; ++i) w += fmt::format(" {:08X}", g32(ps_obj + i * 4));
      NTRACE("ps object{}", w);
    }
    ++g.skipped; ++g.skip_reason[0]; return;
  }
  {  // gpu_native_hide_vs: leave out draws with that vertex shader (debugging; read every draw)
    const std::string hide_vs = REXCVAR_GET(gpu_native_hide_vs);
    if (!hide_vs.empty() && fmt::format("{:016X}", g.shaders[vs_obj].hash) == hide_vs) return;
  }
  {  // gpu_native_skip_ps: leave out draws with that pixel shader (debugging)
    static const std::string skip = REXCVAR_GET(gpu_native_skip_ps);
    if (!skip.empty() && ps && fmt::format("{:016X}", g.shaders[ps_obj].hash) == skip) return;
  }
  HostShader& vsh = g.shaders[vs_obj];
  if (!vsh.container.empty()) {
    const uint32_t shader_off = __builtin_bswap32(*reinterpret_cast<const uint32_t*>(&vsh.container[24]));
    const uint32_t phys_off = __builtin_bswap32(*reinterpret_cast<const uint32_t*>(&vsh.container[shader_off]));
    const uint32_t live = gpu_view(g32(vs_obj + 32));
    // OutRun's in-race vertex shaders can name microcode that isn't mapped at
    // that address (crash 3 Nov, first race frame): a fault while reading it
    // falls back to the container's own fetches.
    vsh.live_inputs = live && parse_live_inputs_seh(vsh.container, vsh, live + phys_off);
    if (live && !vsh.live_inputs) parse_vertex_inputs(vsh.container, vsh);
  }
  // A shader whose vertex fetches are still templates (format 0: D3D fills them
  // in for the bound declaration, which in hung mode it doesn't do; Perfect
  // Dark's quad and sprite shader) takes its layout from the declaration.
  const bool templ = std::any_of(vsh.inputs.begin(), vsh.inputs.end(),
                                 [](const Element& el) { return (el.type & 0x3F) == 0; });
  // The live microcode's fetches are what the 360 runs (D3D patched them for
  // the bound declaration): the declaration is read instead only for
  // templates, or when the live microcode could not be read.
  const bool use_decl = g32(dev + kDevVertexDecl) &&
                        (templ || !vsh.live_inputs || REXCVAR_GET(gpu_native_prefer_decl));
  const bool from_shader = !vsh.inputs.empty() && !use_decl;
  const double t_parsed = prof_ms();
  g.sect[0] += t_parsed - t_start;
  const uint32_t decl = from_shader ? 0 : g32(dev + kDevVertexDecl);
  static thread_local std::vector<Element> els_buf;  // (reused from draw to draw, as the buffers below)
  std::vector<Element>& els = els_buf;
  if (from_shader) els.assign(vsh.inputs.begin(), vsh.inputs.end());
  else els = read_decl(decl);
  if (els.empty()) {
    static int logged = 0;
    if (logged++ < 4)
      REXKRNL_WARN("ORNATIVE empty decl {:08X}: +0 {:08X} +24 {:08X} +28 {:08X} +52 {:08X} {:08X} {:08X}", decl,
                   decl ? g32(decl) : 0, decl ? g32(decl + 24) : 0, decl ? g32(decl + 28) : 0,
                   decl ? g32(decl + 52) : 0, decl ? g32(decl + 56) : 0, decl ? g32(decl + 60) : 0);
    ++g.skipped; ++g.skip_reason[1]; return;
  }
  // A declaration without some input the shader declares (the traffic's
  // shadow volumes: position only, the shader also takes normal, colour and
  // texcoord): Direct3D 12 makes no pipeline then. On the 360 those fetches
  // stay unpatched and read data nothing uses (no pixel shader); here they
  // read the first element's.
  if (!from_shader)
    for (const Element& in : vsh.inputs)
      if (std::none_of(els.begin(), els.end(),
                       [&](const Element& el) { return el.usage == in.usage && el.index == in.index; })) {
        Element extra = els[0];
        extra.usage = in.usage;
        extra.index = in.index;
        els.push_back(extra);
      }

  UwMenu uw;  // menus in a frame other than 16:9: see ultrawide_menu
  const bool uw_on = ultrawide_menu(dev, uw);
  // Index list (rebased to the vertex range actually used); fans -> lists.
  // Indexed draws keep the converted list on the GPU between frames, checked
  // against an xxHash of the guest indices.
  Native::IndexCacheEntry* ientry = nullptr;
  uint64_t icontent = 0;
  if (idx_addr) {
    const uint32_t bytes = count * (idx_wide ? 4 : 2);
    const uint64_t key = XXH3_64bits_withSeed(&idx_addr, 4, (uint64_t(count) << 32) ^ (uint64_t(prim) << 8) ^ idx_wide) ^
                         uint64_t(uint32_t(base_vertex)) * 0x9E3779B97F4A7C15ull;
    ientry = &g.index_cache[key];
    ientry->last_frame = g.frames;
    if (trust_static(bool(ientry->buffer), ientry->stable, key)) {
      icontent = ientry->content;
    } else {
      if (!hash_bytes_seh(idx_addr, bytes, &icontent)) { ++g.skipped; ++g.skip_reason[3]; return; }
      ientry->stable = ientry->buffer && ientry->content == icontent ? std::min(ientry->stable + 1, 1000u) : 0;
    }
  }
  // A traced frame decodes every draw afresh (the geometry log below needs the indices and vertices).
  const std::string hide = REXCVAR_GET(gpu_native_hide);  // test: see gpu_native_hide
  if (prim == 8) ientry = nullptr;  // rect lists: made-up corners, not cached
  const bool ihit = !tracing() && hide.empty() && ientry && ientry->buffer && ientry->content == icontent;
  // Per-draw scratch buffers are thread_local and only cleared, so their memory is reused
  // from draw to draw (they were ~10 heap allocations a draw, ~1000 draws a frame).
  static thread_local std::vector<uint32_t> idx_buf, rect_src_buf, hidden_tris_buf, list_buf;
  std::vector<uint32_t>& idx = idx_buf;
  idx.clear();
  // Rect lists (primitive 8): three corners per rectangle, the GPU makes the
  // fourth (v1 + v2 - v0). Each rect becomes two triangles whose fourth corner
  // is an extra vertex after the decoded ones (index kRectCorner + n until the
  // indices are rebased). Perfect Dark draws its Perfect Menu blur this way.
  constexpr uint32_t kRectCorner = 0xF0000000u;
  std::vector<uint32_t>& rect_src = rect_src_buf;  // per rect: its three corners' indices
  rect_src.clear();
  uint32_t rects = 0;
  std::vector<uint32_t>& hidden_tris = hidden_tris_buf;  // gpu_native_hide's triangles, traced below
  hidden_tris.clear();
  int64_t lo = 0;
  uint32_t vcount = 0, icount = 0;
  RenderPrimitiveTopology topo = RenderPrimitiveTopology::TRIANGLE_LIST;
  if (ihit) {
    lo = ientry->lo; vcount = ientry->vcount; icount = ientry->count; topo = ientry->topo;
  } else {
  if (idx_addr) {
    idx.resize(count);
    for (uint32_t i = 0; i < count; ++i) idx[i] = idx_wide ? g32(idx_addr + i * 4) : g16(idx_addr + i * 2);
  } else if (indices) idx.assign(indices, indices + count);
  else for (uint32_t i = 0; i < count; ++i) idx.push_back(first + i);
  // Everything becomes a triangle (or point/line) list. Index 0xFFFF / 0xFFFFFFFF
  // is the primitive-restart cut (D3DRS_PRIMITIVERESETINDEX): strips and fans
  // restart there, list triangles touching it are dropped.
  const uint32_t restart = ((indices || idx_addr) && restart_16) ? 0xFFFFu : 0xFFFFFFFFu;
  std::vector<uint32_t>& list = list_buf;
  list.clear();
  switch (prim) {
    case 4:
      for (size_t i = 0; i + 2 < idx.size(); i += 3)
        if (idx[i] != restart && idx[i + 1] != restart && idx[i + 2] != restart)
          list.insert(list.end(), {idx[i], idx[i + 1], idx[i + 2]});
      break;
    case 5: case 6: {  // fan / strip, split at restart
      size_t start = 0;
      for (size_t i = 0; i <= idx.size(); ++i) {
        if (i < idx.size() && idx[i] != restart) continue;
        for (size_t k = start; k + 2 < i; ++k) {
          if (prim == 5) list.insert(list.end(), {idx[start], idx[k + 1], idx[k + 2]});
          else if (((k - start) & 1) == 0) list.insert(list.end(), {idx[k], idx[k + 1], idx[k + 2]});
          else list.insert(list.end(), {idx[k + 1], idx[k], idx[k + 2]});
        }
        start = i + 1;
      }
      break;
    }
    case 13:  // quad list
      for (size_t i = 0; i + 3 < idx.size(); i += 4)
        list.insert(list.end(), {idx[i], idx[i + 1], idx[i + 2], idx[i], idx[i + 2], idx[i + 3]});
      break;
    case 8:  // rect list
      for (size_t i = 0; i + 2 < idx.size(); i += 3) {
        const uint32_t d = kRectCorner + rects++;
        rect_src.insert(rect_src.end(), {idx[i], idx[i + 1], idx[i + 2]});
        list.insert(list.end(), {idx[i], idx[i + 1], idx[i + 2], idx[i + 2], idx[i + 1], d});
      }
      break;
    case 1: topo = RenderPrimitiveTopology::POINT_LIST; list = idx; break;
    case 2: topo = RenderPrimitiveTopology::LINE_LIST; list = idx; break;
    case 3: topo = RenderPrimitiveTopology::LINE_STRIP; list = idx; break;
    default: ++g.skipped; ++g.skip_reason[2]; return;
  }
  idx.swap(list);
  if (idx.empty()) return;
  if (!hide.empty()) {  // gpu_native_hide: "a-b" draws, or "d:a-b" triangles of draw d
    unsigned d = 0, a = 0, b = 0;
    if (std::sscanf(hide.c_str(), "%u:%u-%u", &d, &a, &b) == 3) {
      if (g.draws == d && prim != 1 && prim != 2 && prim != 3) {
        std::vector<uint32_t> kept;
        hidden_tris.clear();
        for (size_t t = 0; t + 2 < idx.size(); t += 3)
          if (t / 3 < a || t / 3 > b) kept.insert(kept.end(), {idx[t], idx[t + 1], idx[t + 2]});
          else hidden_tris.insert(hidden_tris.end(), {idx[t], idx[t + 1], idx[t + 2]});
        if (kept.empty()) { ++g.draws; return; }
        idx.swap(kept);
      }
    } else if (std::sscanf(hide.c_str(), "%u-%u", &a, &b) == 2 && g.draws >= a && g.draws <= b) {
      ++g.draws;
      return;
    }
  }
  lo = INT64_MAX;
  int64_t hi = INT64_MIN;
  for (uint32_t i : idx) {
    if (rects && i >= kRectCorner) continue;
    lo = std::min<int64_t>(lo, int64_t(i) + base_vertex);
    hi = std::max<int64_t>(hi, int64_t(i) + base_vertex);
  }
  if (lo < 0 || hi - lo > 1'000'000) { ++g.skipped; ++g.skip_reason[3]; return; }
  vcount = uint32_t(hi - lo + 1);
  icount = uint32_t(idx.size());
  }
  const double t_indexed = prof_ms();
  g.sect[1] += t_indexed - t_parsed;

  // Sources per fetch slot / stream. The shader path reads the device's vertex
  // fetch constants (device+1152 + slot*8: physical address | type, size |
  // endian); fetch constants hold physical addresses, which the CPU sees at
  // 0xA0000000+. The declaration path uses SetStreamSource; UP draws read
  // up_data. Everything is decoded into one interleaved host stream.
  static thread_local std::vector<uint16_t> keys_buf;
  static thread_local std::vector<Source> sources_buf;
  std::vector<uint16_t>& keys = keys_buf;
  std::vector<Source>& sources = sources_buf;
  keys.clear();
  sources.clear();
  for (const Element& el : els) {
    if (std::find(keys.begin(), keys.end(), el.stream) != keys.end()) continue;
    keys.push_back(el.stream);
    Source src;
    if (up_data) { src.addr = up_data; src.stride = up_stride; src.endian = 2 | 4; }
    else if (from_shader) {
      const uint32_t d0 = g32(dev + 1152 + el.stream * 8), d1 = g32(dev + 1152 + el.stream * 8 + 4);
      const uint32_t phys = d0 & 0x1FFFFFFCu;
      src.endian = d1 & 3;
      const auto st = vsh.strides.find(el.stream);
      src.stride = st != vsh.strides.end() ? st->second : 0;
      // A vfetch with no stride (Perfect Dark's quad shader, whose microcode D3D
      // leaves as the template here): D3D stream s is fetch slot 95 - s, so the
      // stride comes from SetStreamSource.
      if (!src.stride && el.stream >= 80 && el.stream <= 95 && g_streams[95 - el.stream].vb)
        src.stride = g_streams[95 - el.stream].stride;
      src.addr = cpu_view_of_physical(phys, (uint32_t(lo) + vcount) * src.stride);
    } else if (el.stream < 16 && g_streams[el.stream].vb) {
      const uint32_t vb = g_streams[el.stream].vb;
      // (0xE0000000+ buffers: the data is 4 KB on, as for index buffers.)
      src.addr = gpu_view(g32(vb + 24) & ~3u) + g_streams[el.stream].offset;
      src.stride = g_streams[el.stream].stride;
      src.endian = g32(vb + 28) & 3;
    }
    if (!src.addr || !src.stride) {
      NTRACE("skip prim {} n {}: no source for stream {} ({}; vs {:016X} decl {:08X}; fetch {:08X} {:08X}; vb {:08X} "
             "stride {})", prim, count, el.stream, up_data ? "UP" : from_shader ? "fetch" : "decl", vsh.hash, decl,
             g32(dev + 1152 + el.stream * 8), g32(dev + 1152 + el.stream * 8 + 4),
             el.stream < 16 ? g_streams[el.stream].vb : 0, src.stride);
      static int logged = 0;
      if (logged++ < 12)
        REXKRNL_WARN("ORNATIVE no source: prim {} n {} stream {} ({}) vs {:016X} decl {:08X} fetch {:08X} {:08X} vb {:08X} "
                     "stride {} offset {}", prim, count, el.stream, up_data ? "UP" : from_shader ? "fetch" : "decl",
                     vsh.hash, decl, g32(dev + 1152 + el.stream * 8), g32(dev + 1152 + el.stream * 8 + 4),
                     el.stream < 16 ? g_streams[el.stream].vb : 0, src.stride, el.offset);
      ++g.skipped; ++g.skip_reason[4]; return;
    }
    sources.push_back(src);
  }
  static thread_local std::vector<HostFmt> hfmts_buf;
  static thread_local std::vector<uint32_t> hoffsets_buf;
  std::vector<HostFmt>& hfmts = hfmts_buf;
  std::vector<uint32_t>& hoffsets = hoffsets_buf;
  hfmts.clear();
  hoffsets.clear();
  uint32_t host_stride = 0;
  for (const Element& el : els) {
    hfmts.push_back(host_format(el));
    hoffsets.push_back(host_stride);
    host_stride += hfmts.back().size;
  }
  // Textures first (their uploads may flush the ring), then room for this
  // draw's vertices, indices and constants in one go.
  for (uint32_t s = 0; s < 16; ++s) texture_slot(g_textures[s], true);
  // gpu_native_log_hud: each texture cell the HUD sprite shader draws, once
  // (content hash, texture coordinates, screen box): the table's source.
  if (REXCVAR_GET(gpu_native_log_hud) && ps && g.shaders[ps_obj].hash == 0x4FD4F06E1F054D05ull && g_textures[0] &&
      !sources.empty() && sources[0].stride == 28 && vcount == 4) {
    uint32_t f[6];
    for (int i = 0; i < 6; ++i) f[i] = g32(g_textures[0] + 28 + i * 4);
    const auto it = g.textures_by_fetch.find(fnv1a(reinterpret_cast<const uint8_t*>(f), sizeof(f)));
    if (it != g.textures_by_fetch.end()) {
      // Each texture once, as decoded, in native_textures as <hash's high 32 bits>_f<fmt>_<w>x<h>.bmp.
      static std::unordered_set<uint64_t> dumped;
      if (dumped.insert(it->second.content).second) {
        std::vector<uint8_t> rgba;
        uint32_t dw = 0, dh = 0;
        if (hud::decode_base(f, it->second.addr, rgba, dw, dh))
          dump_texture(uint32_t(it->second.content >> 32), f[1] & 0x3F, dw, dh, rgba.data(), dw * 4);
      }
      float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, u0 = 1e9f, u1 = -1e9f, v0 = 1e9f, v1 = -1e9f;
      for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t a = sources[0].addr + uint32_t(lo + i) * 28;
        float x, y, u, v;
        const uint32_t bx = g32(a), by = g32(a + 4), bu = g32(a + 20), bv = g32(a + 24);
        std::memcpy(&x, &bx, 4); std::memcpy(&y, &by, 4); std::memcpy(&u, &bu, 4); std::memcpy(&v, &bv, 4);
        x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
        u0 = std::min(u0, u); u1 = std::max(u1, u); v0 = std::min(v0, v); v1 = std::max(v1, v);
      }
      const uint32_t w = (f[2] & 0x1FFF) + 1, h = ((f[2] >> 13) & 0x1FFF) + 1;
      static std::unordered_set<uint64_t> seen;
      const int cellkey[4] = {int(u0 * w), int(u1 * w), int(v0 * h), int(v1 * h)};
      const uint64_t cell = it->second.content ^ XXH3_64bits(cellkey, sizeof(cellkey));
      if (seen.insert(cell).second)
        REXKRNL_INFO("ORNATIVE HUD cell {:016X} mem {:08X} fmt {} {}x{} texels {:.1f}-{:.1f} x {:.1f}-{:.1f} at {:.1f}-{:.1f} x "
                     "{:.1f}-{:.1f} frame {}",
                     it->second.content, f[1] & 0xFFFFF000u, f[1] & 0x3F, w, h, u0 * w, u1 * w, v0 * h, v1 * h, x0, x1, y0,
                     y1, g.frames + 1);
    }
  }
  for (uint32_t s = 0; s < 16; ++s)
    if (texture_pending(g_textures[s])) { ++g.skipped; ++g.skip_reason[6]; return; }
  ensure_room(uint64_t(host_stride) * vcount + uint64_t(icount) * 4 + 16384);
  // Static geometry is decoded once and kept in a GPU buffer, found again by
  // the draw's layout and source range and checked against an xxHash of the
  // guest bytes (decoding every draw every frame cost ~47 ms a frame in Dam).
  // Data that keeps changing, and UP draws, go through the upload ring.
  const uint64_t vbytes = uint64_t(host_stride) * (vcount + rects);
  uint64_t layout = XXH3_64bits(sources.data(), sources.size() * sizeof(Source));
  for (const Element& el : els)  // field by field: Element has a padding byte
    layout = layout * 0x100000001B3ull ^ (uint64_t(el.stream) | uint64_t(el.offset) << 16 | uint64_t(el.type) << 32) ^
             (uint64_t(el.usage) << 8 | el.index | uint64_t(uint8_t(el.exp)) << 16 | uint64_t(el.swizzle) << 24) *
                 0xC2B2AE3D27D4EB4Full;
  layout ^= (uint64_t(lo) << 32 | vcount) * 0x9E3779B97F4A7C15ull;
  Native::VertexCacheEntry* entry = up_data || rects || uw_on ? nullptr : &g.vertex_cache[layout];
  uint64_t content = 0;
  const double t_h = prof_ms();
  const bool trusted = entry && trust_static(bool(entry->buffer), entry->stable, layout);
  if (trusted) content = entry->content;
  const bool hashed = !entry || trusted || hash_sources_seh(sources.data(), sources.size(), uint32_t(lo), vcount, &content);
  if (entry && !trusted && hashed)
    entry->stable = entry->buffer && entry->content == content ? std::min(entry->stable + 1, 1000u) : 0;
  g.hash_ms += prof_ms() - t_h;
  if (!hashed) {
    ++g.skipped; ++g.skip_reason[4]; return;
  }
  RenderBufferReference vref;
  const bool hit = !tracing() && entry && entry->buffer && entry->content == content;
  if (entry) entry->last_frame = g.frames;
  if (hit) ++g.vcache_hits; else ++g.vcache_misses;
  const uint64_t voff = hit ? 0 : upload_alloc(vbytes, 16);
  if (voff == UINT64_MAX) return;
  const double t_vd = prof_ms();
  const bool decoded = hit || decode_vertices_seh(els.data(), els.size(), sources.data(), keys.data(), keys.size(),
                                                  uint32_t(lo), vcount, g.upload_ptr + voff, host_stride,
                                                  hfmts.data(), hoffsets.data());
  g.vdecode_ms += prof_ms() - t_vd;
  if (!decoded) {
    static int logged = 0;
    if (logged++ < 8)
      REXKRNL_WARN("ORNATIVE vertex read faulted: {} sources, first {:08X} stride {} endian {}, vertices {}..{} ({})",
                   sources.size(), sources[0].addr, sources[0].stride, sources[0].endian, lo, lo + vcount - 1,
                   up_data ? "UP" : from_shader ? "fetch" : "decl");
    ++g.skipped; ++g.skip_reason[4];
    return;
  }
  if (uw_on) {  // menus in a frame other than 16:9: positions into the centred 16:9 area
    size_t pos = els.size();
    for (size_t e = 0; e < els.size() && pos == els.size(); ++e)
      if (els[e].usage == 0 && els[e].index == 0 && hfmts[e].kind == HostKind::kF32 && hfmts[e].size >= 8) pos = e;
    if (pos < els.size()) {
      const float size[2] = {float(kGuestW), float(kGuestH)};
      uint8_t* vb = g.upload_ptr + voff + hoffsets[pos];
      auto at = [&](uint32_t v, int a) {
        float f;
        std::memcpy(&f, vb + uint64_t(v) * host_stride + a * 4, 4);
        return f;
      };
      // On each axis that is scaled, kept where it is: a vertex at or past an edge (bars and
      // backgrounds that run to the edge, items parked off screen), and every corner of a quad that
      // spans the frame (a background, or a screen wipe sliding across). A turned quad (the loading
      // screen's spinning rings) is moved whole unless it is all off screen, so it keeps its shape.
      static thread_local std::vector<uint8_t> keep_buf;
      std::vector<uint8_t>& keep = keep_buf;  // per vertex and axis: 0 move, 1 keep, 2 move (turned quad)
      keep.assign(size_t(vcount) * 2, 0);
      float mn[2] = {1e9f, 1e9f}, mx[2] = {-1e9f, -1e9f};
      for (uint32_t v = 0; v < vcount; ++v)
        for (int a = 0; a < 2; ++a) {
          const float f = at(v, a);
          mn[a] = std::min(mn[a], f);
          mx[a] = std::max(mx[a], f);
          keep[v * 2 + a] = f <= 1.0f || f >= size[a] - 1.0f;
        }
      if (prim == 13) {
        for (size_t q = 0; q + 5 < idx.size(); q += 6) {
          uint32_t c[4] = {idx[q], idx[q + 1], idx[q + 2], idx[q + 5]};
          float a0[2] = {1e9f, 1e9f}, a1[2] = {-1e9f, -1e9f};
          for (int i = 0; i < 4; ++i) {
            c[i] = uint32_t(int64_t(c[i]) + base_vertex - lo);
            for (int a = 0; a < 2; ++a) {
              a0[a] = std::min(a0[a], at(c[i], a));
              a1[a] = std::max(a1[a], at(c[i], a));
            }
          }
          bool square = true;
          for (int i = 0; i < 4 && square; ++i) {  // each corner shares x or y with the next
            const uint32_t n = c[(i + 1) & 3];
            square = std::abs(at(c[i], 0) - at(n, 0)) < 0.01f || std::abs(at(c[i], 1) - at(n, 1)) < 0.01f;
          }
          const bool on_screen = a1[0] > 1.0f && a0[0] < size[0] - 1.0f && a1[1] > 1.0f && a0[1] < size[1] - 1.0f;
          for (int a = 0; a < 2; ++a) {
            if (a1[a] - a0[a] >= size[a] - 2.0f) {
              for (uint32_t i : c) keep[i * 2 + a] = 1;
            } else if (!square && on_screen) {
              for (uint32_t i : c) keep[i * 2 + a] = 2;
              // runs off a 16:9 screen: not cut at 16:9 either
              if (a0[a] <= 1.0f || a1[a] >= size[a] - 1.0f) uw.at_edge[a] = true;
            }
          }
        }
      } else {
        for (int a = 0; a < 2; ++a)
          if (mx[a] - mn[a] >= size[a] - 2.0f)
            for (uint32_t v = 0; v < vcount; ++v) keep[v * 2 + a] = 1;
      }
      for (int a = 0; a < 2; ++a) {
        if (uw.s[a] > 0.999f) continue;
        const float c = size[a] * 0.5f, s = uw.s[a];
        for (uint32_t v = 0; v < vcount; ++v) {
          if (keep[v * 2 + a] == 1) { uw.at_edge[a] = true; continue; }
          const float f = (at(v, a) - c) * s + c;
          std::memcpy(vb + uint64_t(v) * host_stride + a * 4, &f, 4);
        }
      }
      NTRACE("  ultrawide menu draw: x {} .. {} y {} .. {} at edge {} {}", mn[0], mx[0], mn[1], mx[1], uw.at_edge[0],
             uw.at_edge[1]);
    }
  }
  size_t rect_pos = els.size();  // the position element (for the right-angle corner)
  for (size_t e = 0; e < els.size(); ++e)
    if (els[e].usage == 0 && hfmts[e].kind != HostKind::kRaw && hfmts[e].size >= 8 && rect_pos == els.size()) rect_pos = e;
  for (uint32_t r = 0; r < rects; ++r) {
    uint8_t* base = g.upload_ptr + voff;
    uint32_t v[3] = {rect_src[r * 3], rect_src[r * 3 + 1], rect_src[r * 3 + 2]};
    // The corner opposite the longest edge (the diagonal) is the right angle,
    // as xenia finds it; the fourth corner mirrors it across the diagonal.
    if (rect_pos < els.size()) {
      auto xy = [&](uint32_t i, float* f) {
        std::memcpy(f, base + uint64_t(int64_t(i) + base_vertex - lo) * host_stride + hoffsets[rect_pos], 8);
      };
      float p0[2], p1[2], p2[2];
      xy(v[0], p0); xy(v[1], p1); xy(v[2], p2);
      auto d2 = [](const float* x, const float* y) { return (x[0] - y[0]) * (x[0] - y[0]) + (x[1] - y[1]) * (x[1] - y[1]); };
      const float e01 = d2(p0, p1), e02 = d2(p0, p2), e12 = d2(p1, p2);
      if (e02 > e12 && e02 > e01) std::swap(v[0], v[1]);       // corner at v1
      else if (e01 > e12 && e01 > e02) std::swap(v[0], v[2]);  // corner at v2
      idx[r * 6 + 3] = v[2];
      idx[r * 6 + 4] = v[1];
    }
    const uint8_t* a = base + uint64_t(int64_t(v[0]) + base_vertex - lo) * host_stride;
    const uint8_t* b = base + uint64_t(int64_t(v[1]) + base_vertex - lo) * host_stride;
    const uint8_t* c = base + uint64_t(int64_t(v[2]) + base_vertex - lo) * host_stride;
    uint8_t* d = base + uint64_t(vcount + r) * host_stride;
    for (size_t e = 0; e < els.size(); ++e) {
      const uint32_t o = hoffsets[e], n = hfmts[e].size;
      const HostKind k = hfmts[e].kind;
      if ((k == HostKind::kF32 || k == HostKind::kRecord) && !uint_usage(els[e].usage)) {
        for (uint32_t i = 0; i + 4 <= n; i += 4) {
          float fa, fb, fc;
          std::memcpy(&fa, a + o + i, 4); std::memcpy(&fb, b + o + i, 4); std::memcpy(&fc, c + o + i, 4);
          const float fd = fb + fc - fa;
          std::memcpy(d + o + i, &fd, 4);
        }
      } else if (k == HostKind::kU8x4) {
        for (uint32_t i = 0; i < 4; ++i) d[o + i] = uint8_t(std::clamp(int(b[o + i]) + int(c[o + i]) - int(a[o + i]), 0, 255));
      } else {
        std::memcpy(d + o, c + o, n);  // (integers and half floats: the third corner's)
      }
    }
  }
  if (hit) {
    vref = RenderBufferReference(entry->buffer.buffer, entry->buffer.offset);
  } else if (entry && (!entry->buffer || entry->misses < 4)) {
    if (entry->buffer) ++entry->misses;
    // (Filling first: always a new allocation, as an earlier draw of this frame may read the old one.)
    if (!entry->buffer || entry->capacity < vbytes || cache_fill_first()) {
      retire(g.vertex_pool, entry->buffer);
      entry->buffer = pool_alloc(g.vertex_pool, vbytes);
      entry->capacity = class_bytes(entry->buffer.size_class);
    }
    cache_fill(entry->buffer.buffer, entry->buffer.offset, voff, vbytes);
    entry->content = content;
    vref = RenderBufferReference(entry->buffer.buffer, entry->buffer.offset);
  } else {
    vref = RenderBufferReference(g.upload.get(), voff);
  }
  const double t_decoded = prof_ms();
  g.sect[2] += t_decoded - t_indexed;
  const RenderInputSlot slot(0, host_stride);  // (one stream: no per-draw vectors)
  const RenderVertexBufferView view(vref, uint32_t(vbytes));
  RenderBufferReference iref;
  if (ihit) {
    iref = RenderBufferReference(ientry->buffer.buffer, ientry->buffer.offset);
  } else {
    auto rebase = [&](uint32_t i) {
      return rects && i >= kRectCorner ? int64_t(vcount + (i - kRectCorner)) : int64_t(i) + base_vertex - lo;
    };
    const uint64_t ibytes = uint64_t(icount) * (vcount + rects < 0xFFFF ? 2 : 4);
    const uint64_t ioff = upload_alloc(ibytes, 16);
    if (ioff == UINT64_MAX) return;
    if (vcount + rects < 0xFFFF) {  // rebased indices fit 16 bits: half the size and bandwidth
      uint16_t* id = reinterpret_cast<uint16_t*>(g.upload_ptr + ioff);
      for (size_t i = 0; i < idx.size(); ++i) id[i] = uint16_t(rebase(idx[i]));
    } else {
      uint32_t* id = reinterpret_cast<uint32_t*>(g.upload_ptr + ioff);
      for (size_t i = 0; i < idx.size(); ++i) id[i] = uint32_t(rebase(idx[i]));
    }
    if (ientry && (!ientry->buffer || ientry->misses < 4)) {
      if (ientry->buffer) ++ientry->misses;
      if (!ientry->buffer || ientry->capacity < ibytes || cache_fill_first()) {
        retire(g.index_pool, ientry->buffer);
        ientry->buffer = pool_alloc(g.index_pool, ibytes);
        ientry->capacity = class_bytes(ientry->buffer.size_class);
      }
      cache_fill(ientry->buffer.buffer, ientry->buffer.offset, ioff, ibytes);
      ientry->content = icontent; ientry->lo = lo; ientry->vcount = vcount; ientry->count = icount; ientry->topo = topo;
      iref = RenderBufferReference(ientry->buffer.buffer, ientry->buffer.offset);
    } else {
      iref = RenderBufferReference(g.upload.get(), ioff);
    }
  }

  g_spec_bits = 2;
  for (const Element& el : els) {
    uint32_t cb = 4;
    (void)cb;
    if ((el.usage == 3 || el.usage == 6 || el.usage == 7) && ((el.type & 0x3F) == 16 || (el.type & 0x3F) == 17))
      g_spec_bits |= 1;
  }
  g_draw_state = read_state(dev);
  if (REXCVAR_GET(gpu_native_query_test) >= 2 && g_occ.open >= 0) {  // test: show query draws
    g_draw_state.write_mask = 0xF;
    g_draw_state.blend = false;
    const int32_t t = REXCVAR_GET(gpu_native_query_test);
    if (t == 3 || t == 4) g_draw_state.z_enable = false;
    if (t == 3 || t == 5) g_draw_state.cull = 0;
  }
  bind_target();
  {
    const DrawState& st = g_draw_state;
    g_foliage_a2c = ps && REXCVAR_GET(gpu_native_smooth_foliage) && g.bound_scene &&
                    g.scene_msaa.sampleCount > RenderSampleCount::COUNT_1 && st.alpha_test &&
                    (st.alpha_func == 4 || st.alpha_func == 6) && (!st.blend || REXCVAR_GET(gpu_native_foliage_blend) > 0) &&
                    st.write_mask != 0 &&
                    (REXCVAR_GET(gpu_native_foliage_test) != 3 || st.alpha_ref >= 0.25f) &&
                    // A test that passes everything (GREATER_EQUAL 0: road surfaces in National Park and others)
                    // is no cut-out: coverage around it would draw them half see-through.
                    (st.alpha_func == 4 || (st.alpha_ref > 1.0f ? st.alpha_ref / 255.0f : st.alpha_ref) >= 0.5f / 255.0f);
  }
  if (g.bound_scene) {
    apply_pending_clears();
    apply_pending_restore();
    if (!g_paa.done) {
      if (g_draw_state.z_enable) ++g_paa.scene_draws;
      // Full-picture smoothing: the race's first HUD sprite (the 3D picture is finished).
      if (ps && g.shaders[ps_obj].hash == 0x4FD4F06E1F054D05ull && g_paa.scene_draws >= 200 &&
          REXCVAR_GET(gpu_native_post_aa) > 0)
        post_aa_apply();
    }
  } else if (g.guest_rt) {
    g.edram_color[g32(g.guest_rt + 28) & 0xFFF] = g.guest_rt;  // its EDRAM now holds this colour
  }
  g.draws_since_resolve = true;
  if (g.bound_scene && g_draw_state.z_enable && g_draw_state.z_write) {
    depth_will_change();
    g.depth_written = true;
    ++g.depth_gen;
  }
  RenderPipeline* pipe = pipeline_for(g.shaders[vs_obj].hash, vs, ps ? g.shaders[ps_obj].hash : 0, ps, els, topo);
  if (g_foliage_a2c && REXCVAR_GET(gpu_native_foliage_log)) {  // (test: each shader pair Smooth Foliage changes, once)
    static std::unordered_set<uint64_t> seen;
    const DrawState& st = g_draw_state;
    const uint64_t vh = g.shaders[vs_obj].hash, ph = g.shaders[ps_obj].hash;
    if (seen.insert(vh * 31 + ph * 7 + uint64_t(st.alpha_ref * 1000.0f)).second)
      REXKRNL_INFO("ORNATIVE smooth foliage changes: vs {:016X} ps {:016X} ref {} func {} blend {} mask {:X} z {} f{}",
                   vh, ph, st.alpha_ref, st.alpha_func, st.blend, st.write_mask, st.z_enable, st.z_func);
  }
  if (!pipe) { ++g.skipped; ++g.skip_reason[5]; return; }
  g_vs_cb_bytes = g.shaders[vs_obj].cb_bytes;
  g_ps_cb_bytes = ps ? g.shaders[ps_obj].cb_bytes : 16;
  if (g_interp.on) {  // Frame Rate: what pairs this draw with the last frame's
    g_interp.next = {};
    g_interp.next.vs = g.shaders[vs_obj].hash;
    g_interp.next.ps = ps ? g.shaders[ps_obj].hash : 0;
    g_interp.next.prim = prim;
    g_interp.next.count = count;
    g_interp.next.tex0 = g_textures[0];
    g_interp.next.up = up_data != 0;
    uint32_t vph = 0x811C9DC5u;  // (FNV-1a over the viewport's x, y, width, height as the game set them)
    for (uint32_t i = 0; i < 4; ++i) vph = (vph ^ g32(dev + kDevViewport + i * 4)) * 0x01000193u;
    g_interp.next.vp = vph;
    g_interp.next_pending = true;
  }
  set_common_state(dev);
  if (uw_on) set_ultrawide_scissor(dev, uw);
  g_interp.next_pending = false;
  if (tracing()) {
    const DrawState& st = g_draw_state;
    std::string tex;
    for (uint32_t t = 0; t < 8; ++t)
      if (g_textures[t]) tex += fmt::format(" s{}={:08X}->{} sign {:02X} fmt {} dim {} obj {:08X} {:08X} {:08X}{}", t, g_textures[t], texture_slot(g_textures[t]), (g32(dev + 1152 + t * 24) >> 2) & 0xFF, g32(dev + 1152 + t * 24 + 4) & 0x3F,
                                            (g32(dev + 1152 + t * 24 + 20) >> 9) & 3, g32(g_textures[t] + 28), g32(g_textures[t] + 32), g32(g_textures[t] + 48),
                                            // the device's own fetch constant, when it names other memory than the object SetTexture was given
                                            (g32(dev + 1152 + t * 24 + 4) & 0xFFFFF000u) != (g32(g_textures[t] + 32) & 0xFFFFF000u)
                                                ? fmt::format(" DEVICE FETCH {:08X}", g32(dev + 1152 + t * 24 + 4)) : std::string());
    // Fetch constants the game set without SetTexture (a sampler this draw's shader may read).
    for (uint32_t t = 0; t < 16; ++t)
      if (!g_textures[t] && (g32(dev + 1152 + t * 24) & 3) == 2 && (g32(dev + 1152 + t * 24 + 4) & 0xFFFFF000u))
        tex += fmt::format(" s{}=(no SetTexture) fetch {:08X} {:08X}", t, g32(dev + 1152 + t * 24), g32(dev + 1152 + t * 24 + 4));
    NTRACE("draw#{} prim {} n {} verts {} vs {:016X} ps {:016X} z {}{} f{} cull {} blend {} {}/{}/{} mask {:X} at {} {}{}",
           g.draws, prim, count, vcount, g.shaders[vs_obj].hash, (ps ? g.shaders[ps_obj].hash : 0),
           st.z_enable, st.z_write ? "w" : "", st.z_func, st.cull, st.blend, st.src, st.dst, st.op, st.write_mask,
           st.alpha_test, st.alpha_func, tex);
    float vp[6];
    for (int i = 0; i < 6; ++i) { const uint32_t u = g32(dev + kDevViewport + i * 4); std::memcpy(&vp[i], &u, 4); }
    const float* p0 = reinterpret_cast<const float*>(g.upload_ptr + voff);
    NTRACE("  vte {:X} viewport {} {} {} {} {} {} pos0 {} {} {} {} (el0 usage {} fmt {})", g32(dev + 10572), vp[0], vp[1],
           vp[2], vp[3], vp[4], vp[5], p0[0], p0[1], p0[2], p0[3], els[0].usage, els[0].type & 0x3F);
    float vreg[6];  // PA_CL_VPORT_XSCALE, XOFFSET, YSCALE, YOFFSET, ZSCALE, ZOFFSET (D3D_SetViewport_Worker)
    for (int i = 0; i < 6; ++i) { const uint32_t u = g32(dev + 10504 + i * 4); std::memcpy(&vreg[i], &u, 4); }
    NTRACE("  depthcontrol {:08X} stencil {} ref {:02X} mask {:02X} write {:02X} blend factor {} {} {} {} mode {:08X} "
           "scissor {:08X} {:08X} vport {} {} {} {} {} {}",
           g32(dev + 10548), st.stencil, st.stencil_ref, st.stencil_mask, st.stencil_write, st.blend_factor[0],
           st.blend_factor[1], st.blend_factor[2], st.blend_factor[3], g32(dev + 10568), g32(dev + kDevWindowScissorTL),
           g32(dev + kDevWindowScissorBR), vreg[0], vreg[1], vreg[2], vreg[3], vreg[4], vreg[5]);
    if (st.poly_offset != 0.0f || st.poly_scale != 0.0f)
      NTRACE("  polygon offset: scale {} offset {} (depth bias {} steps, slope {})", st.poly_scale, st.poly_offset,
             int32_t(std::ceil(std::abs(st.poly_offset) * float((1u << 24) - 1))) * (st.poly_offset < 0 ? -1 : 1),
             st.poly_scale / 16.0f * float(g_scene_scale));
    float gb[4];  // PA_CL_GB_VERT_CLIP_ADJ.. (guard band, floats)
    for (int i = 0; i < 4; ++i) { const uint32_t u = g32(dev + kDevVtxCntl + 4 + i * 4); std::memcpy(&gb[i], &u, 4); }
    NTRACE("  misc line {:X} aa {:X} vtx_cntl {:X} (centre {}) gb {} {} {} {} | copy {:X} {:08X}", g32(dev + kDevVtxCntl - 8),
           g32(dev + kDevVtxCntl - 4), g32(dev + kDevVtxCntl), (g32(dev + kDevVtxCntl) & 1) ? "0.5" : "0", gb[0], gb[1],
           gb[2], gb[3], g32(dev + kDevVtxCntl + 0x16 * 4), g32(dev + kDevVtxCntl + 0x17 * 4));
    std::string e;
    for (size_t i = 0; i < els.size() * std::min<size_t>(vcount, 4); ++i) {
      const float* v = p0 + i * 4;
      if (i % els.size() == 0 && i) e += " |";
      const Element& el = els[i % els.size()];
      e += fmt::format(" [u{}.{} t{:X} exp{} off{} = {:.3f} {:.3f} {:.3f} {:.3f}]", el.usage, el.index,
                       el.type, int(el.exp), el.offset, v[0], v[1], v[2], v[3]);
    }
    NTRACE("  elements{} {}", e, from_shader ? "fetch" : "decl");
    std::string raw;
    for (uint32_t i = 0; !sources.empty() && i < 8; ++i)
      raw += fmt::format(" {:08X}", g32(sources[0].addr + uint32_t(lo) * sources[0].stride + i * 4));
    NTRACE("  source0 {:08X} stride {} endian {} {} first vertex:{}", sources[0].addr, sources[0].stride,
           sources[0].endian, up_data ? "UP" : "", raw);
    for (size_t k = 1; k < sources.size(); ++k)
      NTRACE("  source{} (slot {}) {:08X} stride {} endian {} lo {} n {}", k, keys[k], sources[k].addr, sources[k].stride,
             sources[k].endian, lo, vcount);
    {
      std::string offs;
      for (const Element& el : els) offs += fmt::format(" u{}.{}@s{}+{}:{:X}", el.usage, el.index, el.stream, el.offset, el.type);
      NTRACE("  layout{}", offs);
      std::string d;
      for (const Element& el : read_decl(g32(dev + kDevVertexDecl)))
        d += fmt::format(" u{}.{}@s{}+{}:{:X}", el.usage, el.index, el.stream, el.offset, el.type);
      NTRACE("  decl{}", d);
    }
    // Stretched triangles (one edge far longer than the draw's usual edge):
    // a vertex out of place in the data, e.g. a spike across the sky.
    size_t pe = els.size();
    for (size_t e = 0; e < els.size(); ++e)
      if (els[e].usage == 0 && hfmts[e].size >= 12 && pe == els.size()) pe = e;
    // A draw inside an occlusion query (or any draw of OutRun's world shader
    // FC6B81D3): where its first vertices land, as position x c64-c67 (its
    // world-view-projection rows), and its triangles' screen winding.
    if ((g_occ.open >= 0 || g.shaders[vs_obj].hash == 0xFC6B81D38A23FD54ull) && pe < els.size()) {
      float m[16];
      for (int i = 0; i < 16; ++i) { const uint32_t u = g32(dev + kDevVsConsts + 64 * 16 + i * 4); std::memcpy(&m[i], &u, 4); }
      std::string clip;
      for (uint32_t v = 0; v < std::min<uint32_t>(vcount, 6); ++v) {
        float p[3];
        std::memcpy(p, g.upload_ptr + voff + uint64_t(v) * host_stride + hoffsets[pe], 12);
        float c[4];
        for (int k = 0; k < 4; ++k) c[k] = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
        clip += fmt::format(" ({:.2f} {:.2f} {:.2f} | clip {:.3f} {:.3f} {:.3f} {:.3f} | ndc {:.3f} {:.3f} {:.5f})", p[0],
                            p[1], p[2], c[0], c[1], c[2], c[3], c[0] / c[3], c[1] / c[3], c[2] / c[3]);
      }
      NTRACE("  query draw vertices{}", clip);
      // Screen-space winding of each converted triangle (y down): cw / ccw / degenerate.
      uint32_t cw = 0, ccw = 0, flat = 0;
      std::string first;
      for (size_t t = 0; t + 2 < idx.size() && !rects; t += 3) {
        float s[3][2];
        for (int k = 0; k < 3; ++k) {
          float p[3];
          std::memcpy(p, g.upload_ptr + voff + uint64_t(int64_t(idx[t + k]) + base_vertex - lo) * host_stride + hoffsets[pe], 12);
          float c[4];
          for (int j = 0; j < 4; ++j) c[j] = p[0] * m[j] + p[1] * m[4 + j] + p[2] * m[8 + j] + m[12 + j];
          s[k][0] = c[0] / c[3];
          s[k][1] = -c[1] / c[3];
        }
        const float cross = (s[1][0] - s[0][0]) * (s[2][1] - s[0][1]) - (s[1][1] - s[0][1]) * (s[2][0] - s[0][0]);
        if (cross > 1e-9f) ++cw; else if (cross < -1e-9f) ++ccw; else ++flat;
        if (t < 18) first += fmt::format(" {}/{}/{}", idx[t], idx[t + 1], idx[t + 2]);
      }
      std::string raw;
      for (uint32_t i = 0; i < std::min<uint32_t>(count, 24) && idx_addr; ++i)
        raw += fmt::format(" {}", idx_wide ? g32(idx_addr + i * 4) : g16(idx_addr + i * 2));
      const uint32_t ibo = g32(dev + 12444);
      NTRACE("  query draw triangles: {} cw, {} ccw, {} flat; first{}; guest indices{} (ib {:08X}: {:08X} {:08X} {:08X} "
             "{:08X}, data at {:08X}, base vertex {})", cw, ccw, flat, first, raw, ibo, ibo ? g32(ibo) : 0,
             ibo ? g32(ibo + 24) : 0, ibo ? g32(ibo + 28) : 0, ibo ? g32(ibo + 32) : 0, idx_addr, base_vertex);
    }
    // Triangles hidden by gpu_native_hide, with their vertices' guest addresses.
    if (pe < els.size() && !sources.empty())
      for (size_t t = 0; t + 2 < hidden_tris.size(); t += 3) {
        uint32_t src_addr = 0, src_stride = 0;
        for (size_t k = 0; k < keys.size(); ++k)
          if (keys[k] == els[pe].stream) { src_addr = sources[k].addr; src_stride = sources[k].stride; }
        std::string vs;
        for (int k = 0; k < 3; ++k) {
          const uint32_t gv = uint32_t(int64_t(hidden_tris[t + k]) + base_vertex);
          const uint32_t ga = src_addr ? src_addr + gv * src_stride + els[pe].offset : 0;
          vs += fmt::format(" v{} at {:08X}: {:08X} {:08X} {:08X}", gv, ga, ga ? g32(ga) : 0, ga ? g32(ga + 4) : 0,
                            ga ? g32(ga + 8) : 0);
        }
        NTRACE("  HIDDEN tri of draw#{}:{}", g.draws, vs);
      }
    if (pe < els.size() && topo == RenderPrimitiveTopology::TRIANGLE_LIST && idx.size() >= 3 && !rects) {
      auto pos = [&](uint32_t i) {
        const float* f = reinterpret_cast<const float*>(g.upload_ptr + voff +
                                                        uint64_t(int64_t(i) + base_vertex - lo) * host_stride +
                                                        hoffsets[pe]);
        return std::array<float, 3>{f[0], f[1], f[2]};
      };
      auto dist = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
        return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
      };
      std::vector<float> edges;
      for (size_t t = 0; t + 2 < idx.size(); t += 3)
        for (int k = 0; k < 3; ++k) edges.push_back(dist(pos(idx[t + k]), pos(idx[t + (k + 1) % 3])));
      std::vector<float> sorted = edges;
      std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
      const float median = std::max(sorted[sorted.size() / 2], 1e-3f);
      int reported = 0;
      uint32_t src_addr = 0, src_stride = 0;
      for (size_t k = 0; k < keys.size(); ++k)
        if (keys[k] == els[pe].stream) { src_addr = sources[k].addr; src_stride = sources[k].stride; }
      for (size_t t = 0; t + 2 < idx.size() && reported < 8; t += 3) {
        const float m = std::max({edges[t], edges[t + 1], edges[t + 2]});
        if (m < median * 8.0f) continue;
        ++reported;
        std::string vs;
        for (int k = 0; k < 3; ++k) {
          const auto q = pos(idx[t + k]);
          const uint32_t gv = uint32_t(int64_t(idx[t + k]) + base_vertex);
          const uint32_t ga = src_addr ? src_addr + gv * src_stride + els[pe].offset : 0;
          vs += fmt::format(" v{} ({:.1f} {:.1f} {:.1f}) at {:08X}: {:08X} {:08X} {:08X}", gv, q[0], q[1], q[2], ga,
                            ga ? g32(ga) : 0, ga ? g32(ga + 4) : 0, ga ? g32(ga + 8) : 0);
        }
        NTRACE("  STRETCHED tri {} of draw#{}: longest edge {:.1f} vs median {:.1f}, fmt {:X}:{}", t / 3, g.draws, m,
               median, els[pe].type, vs);
      }
    }
  }
  g.cmd->setPipeline(pipe);
  {  // dynamic state Plume keeps in the pipeline or not at all: stencil reference, blend factor
    float factor[4] = {};
    const bool has_factor = blend_factor(g_draw_state, factor);
    if (g_vulkan) {  // (dynamic in every Vulkan pipeline: patches/plume.patch; set before each draw)
      const uint32_t ref = g.bound_scene && g_draw_state.stencil ? g_draw_state.stencil_ref : 0;
      const std::array<float, 4> fac{factor[0], factor[1], factor[2], factor[3]};
      cmd_raw([ref, fac](RenderCommandList* c) {  // (kept for Frame Rate's replays)
        const VkCommandBuffer cb = static_cast<VulkanCommandList*>(c)->vk;
        vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, ref);
        vkCmdSetBlendConstants(cb, fac.data());
      });
    } else {
#if OUTRUN_D3D12
      const bool stencil = g.bound_scene && g_draw_state.stencil;
      const uint32_t ref = g_draw_state.stencil_ref;
      const std::array<float, 4> fac{factor[0], factor[1], factor[2], factor[3]};
      if (stencil || has_factor)  // (kept for Frame Rate's replays: part of the picture)
        cmd_raw([stencil, ref, has_factor, fac](RenderCommandList* c) {
          ID3D12GraphicsCommandList* l = static_cast<D3D12CommandList*>(c)->d3d;
          if (stencil) l->OMSetStencilRef(ref);
          if (has_factor) l->OMSetBlendFactor(fac.data());
        });
#endif
    }
  }
  g.cmd->setVertexBuffers(0, &view, 1, &slot);
  const bool narrow = vcount + rects < 0xFFFF;
  RenderIndexBufferView ib(iref, icount * (narrow ? 2 : 4), narrow ? RenderFormat::R16_UINT : RenderFormat::R32_UINT);
  g.cmd->setIndexBuffer(&ib);
  begin_vulkan_query();
  hang_op(kHangDraw, icount, vcount, prim, g.shaders[vs_obj].hash, ps ? g.shaders[ps_obj].hash : 0);
  g.cmd->drawIndexedInstanced(icount, 1, 0, 0, 0);
  if (g.prof_active)
    prof_mark(fmt::format("draw#{} prim {} idx {} verts {} vs {:016X} ps {:016X} blend {}", g.draws, prim, icount, vcount,
                          g.shaders[vs_obj].hash, (ps ? g.shaders[ps_obj].hash : 0), g_draw_state.blend));
  ++g.draws;
}

// Scene -> a single-sampled texture of the same size and format: a copy, or
// a resolve (sample average) when the scene is multisampled.
void copy_scene_to(RenderTexture* dst) {
  if (g.scene_msaa.sampleCount == RenderSampleCount::COUNT_1) {
    g.cmd->barriers(RenderBarrierStage::COPY, {RenderTextureBarrier(g.scene_color, RenderTextureLayout::COPY_SOURCE),
                                               RenderTextureBarrier(dst, RenderTextureLayout::COPY_DEST)});
    hang_op(kHangCopyTexture), g.cmd->copyTexture(dst, g.scene_color);
  } else {
    g.cmd->barriers(RenderBarrierStage::COPY, {RenderTextureBarrier(g.scene_color, RenderTextureLayout::RESOLVE_SOURCE),
                                               RenderTextureBarrier(dst, RenderTextureLayout::RESOLVE_DEST)});
    hang_op(kHangResolve), g.cmd->resolveTexture(dst, g.scene_color);
  }
}

// Paced presents (gpu_native_pace): like the SDK presenter's pacing, each frame
// is presented at a fixed moment instead of whenever the game thread gets to
// Swap. Without a GPU plugin there is no guest vblank tick to anchor to, so the
// moments run on the game's own frame period (smoothed from Swap arrivals) and
// sit gpu_native_pace_margin_us after the typical arrival; a slow phase lock
// keeps them there. Frames arriving after their moment present at once (and
// the schedule re-anchors after a real hitch).
void precise_wait_until(double target_ms) {
#if !defined(_WIN32)
#if defined(__APPLE__)
  // macOS coalesces ordinary sleeps by up to a few milliseconds: spin longer.
  const double ahead = 2.0;
#else
  const double ahead = 0.7;
#endif
  const double now = now_ms();
  if (target_ms - now > ahead) {
    const double ms = target_ms - now - ahead;
    timespec ts{time_t(ms / 1000.0), long(std::fmod(ms, 1000.0) * 1e6)};
#if defined(__APPLE__)
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
    }
#else
    while (clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, &ts) == EINTR) {
    }
#endif
  }
  while (now_ms() < target_ms) std::this_thread::yield();
}
#else
  // One timer per thread: the game thread (pace_present) and the present thread wait at once, and a
  // shared timer's due time would be overwritten by the other (one of them never woken).
  thread_local HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
  const double ahead = 0.7;
  const double now = now_ms();
  if (timer && target_ms - now > ahead) {
    LARGE_INTEGER due;
    due.QuadPart = -int64_t((target_ms - now - ahead) * 10000.0);
    if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, INFINITE);
  }
  while (now_ms() < target_ms) std::this_thread::yield();
}
#endif

void pace_present() {
  const double now = now_ms();
  if (g.pace_last_arrival > 0) {
    const double iv = now - g.pace_last_arrival;
    if (iv > 12.0 && iv < 22.0) g.pace_period += (iv - g.pace_period) * 0.01;
  }
  g.pace_last_arrival = now;
  if (!REXCVAR_GET(gpu_native_pace)) { g.pace_waited_ms = 0; return; }
  const double margin = REXCVAR_GET(gpu_native_pace_margin_us) / 1000.0;
  double target = g.pace_next;
  if (target <= 0 || now > target + g.pace_period * 0.5 || target - now > g.pace_period * 1.5) {
    target = now + margin;  // (re)anchor
  } else {
    target += (now + margin - target) * 0.02;  // keep the moment `margin` after the usual arrival
  }
  g.pace_waited_ms = std::max(0.0, target - now);
  if (target > now) precise_wait_until(target);
  g.pace_next = std::max(target, now) + g.pace_period;
}

// Present-to-present intervals and the game's sim steps per frame, for the
// frame stats line (double steps as in the 0.9.6c "ge frames" line).
void note_present() {
  const double now = now_ms();
  if (g.pace_last_present > 0) g.present_intervals.push_back(now - g.pace_last_present);
  g.pace_last_present = now;
  g.pace_wait_sum += g.pace_waited_ms;
}

// The game's steps this pass, counted at its Swap (game thread): passes that ran
// more than one 60 Hz step (a catch-up: the picture jumps ahead, as GoldenEye's
// double steps) or none (the same picture again), and where the step count's
// carried remainder (accum 0x82687FE0, FPS-NOTES.md) sat, in tenths of a step:
// near 0 or 1, the game's clock reading lands on a step edge and a little timing
// noise makes 0/2-step pairs.
void note_steps() {
  static uint64_t last_steps = 0;
  const uint64_t steps = g_game_steps.load(std::memory_order_relaxed);
  const uint64_t ran = last_steps ? steps - last_steps : 1;  // this pass's steps
  last_steps = steps;
  if (ran > 1) g.double_steps += uint32_t(ran - 1);
  if (ran == 0) ++g.zero_steps;
  uint8_t* a = gptr(0x82687FE0u);
  uint64_t accum = 0;
  for (int i = 0; i < 8; ++i) accum = (accum << 8) | a[i];
  const uint64_t freq = rex::chrono::Clock::guest_tick_frequency();
  const double f = double(accum) * 60.0 / double(freq);
  ++g.step_phase[f < 0 ? 0 : f >= 1.0 ? 10 : int(f * 10.0)];
  // Step edge in the middle (outrun_step_edge_center). The game reads its clock
  // once a pass, just after the vblank, and runs one step for each 1/60 s since
  // the last; the carried remainder `f` says where that reading falls in a step.
  // It stays put while the game keeps up (one clock with the vblank), but where
  // depends on when the boot's loading happened to end: near 0 or 1, a reading a
  // millisecond or two late or early runs 2 steps and then 0 (the picture jumps,
  // then repeats). Moving the remainder to half a step gives 8 ms either way and
  // changes no step's outcome (the next pass still runs one). Only after two
  // seconds of single steps with the edge close, and never while the same-state
  // test holds the game's own one-step switch.
  static int steady = 0, close = 0, moves = 0;
  steady = ran == 1 ? steady + 1 : 0;
  close = (f > 0.01 && f < 0.25) || (f > 0.75 && f < 1.0) ? close + 1 : 0;
  static bool test_done = false;
  if (const double t = REXCVAR_GET(outrun_test_step_edge); t >= 0 && t < 1 && !test_done && steady >= 120 && freq) {
    const uint64_t v = uint64_t(t * double(freq) / 60.0);
    for (int i = 0; i < 8; ++i) a[i] = uint8_t(v >> (56 - 8 * i));
    test_done = true;
    close = 0;
    REXKRNL_INFO("Step timing test: the game's step remainder put at {:.2f} of a step", t);
  }
  if (REXCVAR_GET(outrun_step_edge_center) && !REXCVAR_GET(outrun_test_one_step) && steady >= 120 && close >= 120 &&
      freq) {
    const uint64_t half = freq / 120;
    for (int i = 0; i < 8; ++i) a[i] = uint8_t(half >> (56 - 8 * i));
    close = 0;
    if (++moves <= 5)
      REXKRNL_INFO("Step timing: the game's clock reading sat {:.2f} of a step past the edge; moved to the middle", f);
  }
}

// Test (gpu_native_test_timer): the race countdown, found in the game's data
// (0x82000000-0x84000000) as a value falling steadily over two two-second
// windows with 10 to 99 seconds left; it is a 32-bit count of frames (at
// 82851A70 in a race, 60 a second). Then kept above half a minute.
struct TimerCand { uint32_t addr; uint8_t kind; float v, d; };  // kind 0 u16, 1 u32, 2 f32

float timer_read(uint32_t a, uint8_t kind) {
  return kind == 0 ? float(g16(a)) : kind == 1 ? float(g32(a)) : std::bit_cast<float>(g32(a));
}

size_t timer_scan_seh(uint32_t base, uint32_t bytes, std::vector<TimerCand>& out) {
  const size_t before = out.size();
  OR_GUARD_BEGIN
    for (uint32_t a = base; a < base + bytes; a += 2) {
      const float h = float(g16(a));
      if (h >= 1 && h <= 65535) out.push_back({a, 0, h, 0});
      if (a & 2) continue;
      const uint32_t w = g32(a);
      if (w >= 1 && w <= 1000000) out.push_back({a, 1, float(w), 0});
      const float f = std::bit_cast<float>(w);
      if (f >= 1.0f && f <= 100000.0f) out.push_back({a, 2, f, 0});
    }
  OR_GUARD_FAULT
  OR_GUARD_END
  return out.size() - before;
}

uint64_t g_xenos_test_frame = 0;  // Swaps seen (either renderer; tests)

// Test freeze ("freeze=<name>" in outrun_test_script, test_script.h): the game held on one frame
// while the renderer keeps drawing it, shot once for each outrun_test_freeze_ai value (AI textures
// switched live), then let go. The step count (sub_820F35C8, FPS-NOTES.md) runs
// N = (accum + clock delta) x 60 / freq steps, a signed divide: with accum = last reading - now - half
// a step at Swap, the next pass's N is 0 (the reading comes within a frame of Swap), so the update
// block (pads, script, physics) does not run and the same picture is drawn again. The byte that forces
// one step (outrun_test_one_step) is cleared meanwhile. Shots: <name>-off, <name>-ai2, <name>-ai4,
// a repeated value gets a 2 (<name>-off2: the same as <name>-off if the hold is exact).
bool test_freeze() {
  static bool active = false;
  static std::string name;
  static std::vector<std::pair<int, std::string>> plan;  // (value, shot name); value + 100: with the texture pack
  static std::vector<std::string> flag_values;            // (each value as written, for outrun_test_freeze_flag)
  static bool packs = false;  // (a "p" value in the list: the pack row switched too)
  static uint32_t frame = 0, done = 0;
  static uint64_t steps0 = 0;
  if (!active) {
    if (!outrun::test_script::TakeFreezeRequest(name)) return false;
    plan.clear();
    flag_values.clear();
    std::string list = REXCVAR_GET(outrun_test_freeze_ai);
    for (size_t p = 0; p <= list.size();) {
      const size_t q = std::min(list.find(',', p), list.size());
      const std::string token = list.substr(p, q - p);
      const bool pack = token.find('p') != std::string::npos;
      const int v = std::atoi(token.c_str()) + (pack ? 100 : 0);
      std::string label = (v % 100 ? "ai" + std::to_string(v % 100) : "off") + (pack ? "-pack" : "");
      int seen = 0;
      for (const auto& e : plan) seen += e.first == v;
      if (!REXCVAR_GET(outrun_test_freeze_flag).empty()) {  // (another setting's values: named by their text)
        label = token;
        seen = int(std::count(flag_values.begin(), flag_values.end(), token));
      }
      flag_values.push_back(token);
      if (seen) label += std::to_string(seen + 1);
      plan.emplace_back(v, name + "-" + label);
      p = q + 1;
    }
    packs = false;
    for (const auto& e : plan) packs |= e.first >= 100;
    active = true;
    frame = done = 0;
    steps0 = g_game_steps.load(std::memory_order_relaxed);
    REXKRNL_INFO("Test freeze {}: held for {} shots", name, plan.size());
  }
  // Hold: no forced step, and the remainder set so the next reading makes 0 steps.
  const uint64_t freq = rex::chrono::Clock::guest_tick_frequency();
  uint8_t* a = gptr(0x82687FE0u);
  const uint8_t* last = gptr(0x82687FA8u);  // (the step count's last clock reading)
  uint64_t prev = 0;
  for (int i = 0; i < 8; ++i) prev = (prev << 8) | last[i];
  const uint64_t now = rex::chrono::Clock::QueryGuestTickCount();
  *gptr(0x82687F96u) = 1;
  const bool release = done >= plan.size() && frame >= 10;
  const uint64_t v = release ? 0 : prev - now - freq / 120;
  for (int i = 0; i < 8; ++i) a[i] = uint8_t(v >> (56 - 8 * i));
  // Each value: set at its first frame, shot 30 frames later the first time, 240 after a switch.
  if (!release) {
    if (frame == 0 && done < plan.size() && !REXCVAR_GET(outrun_test_freeze_flag).empty()) {
      rex::cvar::SetFlagByName(REXCVAR_GET(outrun_test_freeze_flag), flag_values[done]);
    } else if (frame == 0 && done < plan.size()) {
      rex::cvar::SetFlagByName("outrun_ai_textures", std::to_string(plan[done].first % 100));
      if (packs) rex::cvar::SetFlagByName("outrun_custom_textures", plan[done].first >= 100 ? "true" : "false");
    }
    if (done < plan.size() && frame == (done ? 240u : 30u)) {
      outrun::test_script::Shot(plan[done].second);
      ++done;
      frame = 0;
      return true;
    }
    ++frame;
    return true;
  }
  active = false;
  REXKRNL_INFO("Test freeze {}: let go; {} game steps ran while held", name,
               g_game_steps.load(std::memory_order_relaxed) - steps0);
  return true;
}

// Called at every Swap, with either renderer (the frame count is Swaps).
void test_timer() {
  if (static bool sped = false; !sped) {
    sped = true;
    const double speed = std::clamp(REXCVAR_GET(gpu_native_test_speed), 1.0, 4.0);
    if (speed != 1.0) {
      rex::chrono::Clock::set_guest_time_scalar(speed);
      REXKRNL_INFO("ORNATIVE test: game clock {}x", speed);
    }
  }
  static std::vector<TimerCand> cands;
  static int phase = 0;
  static uint64_t next = 0;
  static double t_prev = 0;  // game seconds at the last look (the windows are timed in game time)
  const double t_now = double(rex::chrono::Clock::QueryGuestTickCount()) / double(rex::chrono::Clock::guest_tick_frequency());
  const int32_t start = REXCVAR_GET(gpu_native_test_timer);
  if (start <= 0 || g_xenos_test_frame < uint64_t(start) || g_xenos_test_frame < next) return;
  if (phase == 0) {
    for (uint32_t c = 0x82000000u; c < 0x84000000u; c += 0x10000)
      if (readable_seh(c, c + 0xFFFF)) timer_scan_seh(c, 0x10000, cands);
    REXKRNL_INFO("ORNATIVE test timer: {} values", cands.size());
  } else if (phase <= 2) {
    const float span = float(std::max(0.25, t_now - t_prev)) / 2;  // (in two-second units)
    std::erase_if(cands, [span](TimerCand& c) {
      if (!readable_seh(c.addr, c.addr + 3)) return true;
      const float v = timer_read(c.addr, c.kind), d = (v - c.v) / span;
      bool keep = false;
      // (two-second windows: a whole-second counter steps by 1 or 2 in one)
      if (phase == 1) {
        for (const float rate : {1.0f, 60.0f, 100.0f, 1000.0f})
          if (std::abs(d + 2 * rate) <= rate * 0.6f && v / rate >= 10 && v / rate <= 99) keep = true;
        c.d = d / 2;
      } else {
        keep = std::abs(d / 2 - c.d) <= std::abs(c.d) * 0.3f;
      }
      c.v = v;
      return !keep;
    });
    REXKRNL_INFO("ORNATIVE test timer: {} values after {} s", cands.size(), phase);
    if (phase == 2)  // the countdown: an integer count of 1/60 s (82851A70 or 8278F474 in a race; the address varies)
      std::erase_if(cands, [](const TimerCand& c) { return c.kind == 2 || c.d > -55 || c.d < -65; });
    if (phase >= 1)
      for (size_t i = 0; i < cands.size() && i < 40; ++i)
        REXKRNL_INFO("ORNATIVE test timer: {:08X} {} value {} per second {}", cands[i].addr,
                     cands[i].kind == 0 ? "u16" : cands[i].kind == 1 ? "u32" : "f32", cands[i].v, cands[i].d);
  } else if (cands.empty()) {  // not in a race yet: look again in a few seconds
    phase = 0;
    next = g_xenos_test_frame + 300;
    return;
  } else if (cands.size() <= 8) {  // hold (a few at most: a wrong guess must not write widely)
    static double stage_t0 = 0;
    static float last = -1;
    const float v0 = timer_read(cands[0].addr, cands[0].kind);
    if (g_test_checkpoints.load() < 0) {
      // The first stage starts with 100 s on the clock (HUD: total time + time left).
      g_test_checkpoints = 0;
      stage_t0 = t_now - std::max(0.0, 100.0 - double(v0 / -cands[0].d));
      REXKRNL_INFO("ORNATIVE test timer: holding {:08X} from {} s left", cands[0].addr, v0 / -cands[0].d);
    } else if (last >= 0 && v0 > last && t_now - stage_t0 > 20) {  // Extend Time (the hold's own writes set `last`)
      REXKRNL_INFO("ORNATIVE test timer: checkpoint {} after {:.1f} game seconds", g_test_checkpoints.load() + 1,
                   t_now - stage_t0);
      ++g_test_checkpoints;
      stage_t0 = t_now;
    }
    g_test_stage_seconds = t_now - stage_t0;
    for (const TimerCand& c : cands) {
      const float rate = -c.d, v = timer_read(c.addr, c.kind);
      if (v >= 30 * rate) continue;
      const float set = 60 * rate;
      if (c.kind == 0) { const uint16_t be = __builtin_bswap16(uint16_t(set)); std::memcpy(gptr(c.addr), &be, 2); }
      else {
        const uint32_t be = __builtin_bswap32(c.kind == 1 ? uint32_t(set) : std::bit_cast<uint32_t>(set));
        std::memcpy(gptr(c.addr), &be, 4);
      }
    }
    last = timer_read(cands[0].addr, cands[0].kind);
    return;
  } else {
    return;
  }
  ++phase;
  t_prev = t_now;
  next = g_xenos_test_frame + 120;
}

// --- Frame Rate: pairing, blending and the replay (see RecList) ---------------------------

// OutRun's main loop (sub_820F3688, FPS-NOTES.md section 1): the 60 Hz steps it ran this pass.
constexpr uint32_t kGameStepsThisPass = 0x828BDB6Cu;

// Tyre check (gpu_native_interp_debug_near): the frame with a near draw blended between two places
// far apart (dumped when the setting is 2), how many, and the largest on-screen gap a jumped near draw
// left this frame, with a histogram of it.
uint64_t g_near_flag_frame = 0;
uint32_t g_near_bad = 0, g_near_spun = 0, g_near_guard_logs = 0;
float g_near_jump_px = 0;
uint32_t g_near_jump_hist[10] = {};
uint32_t g_near_spun_hist[8] = {};  // (spun pairs' on-screen moves: under 2, 4, 8 ... 128 px, more)

// Whether one register changed too much to blend (a turn of about 30 degrees of a matrix row, or a
// step of 300 units that is also over half its distance): its newer value is used as it is. On OutRun's matrix registers that makes the
// whole draw a jump (drawn as recorded, and counted for the cut rule); elsewhere only that register
// steps (c7 is a 10-frame cross-fade weight [a, 1 - a] that wraps from 0.1 to 1; c17 the eye in the
// model's space). The matrices, from a two-frame trace of a race (gpu_native_interp_debug_frame):
// c64-c67 and c80-c82 per model, c84-c95 the camera's, shared by every world draw.
bool g_interp_far_relative = true;  // (gpu_native_interp_far_relative, read once a frame by interp_pair_frame)
inline bool interp_reg_jump(const float* pa, const float* pb, float* turn = nullptr, float* move = nullptr) {
  float d2 = 0, ma = 0, mb = 0;
  for (int c = 0; c < 3; ++c) {
    const float d = pb[c] - pa[c];
    d2 += d * d;
    ma += pa[c] * pa[c];
    mb += pb[c] * pb[c];
  }
  const float d = std::sqrt(d2), m = std::sqrt(std::max(ma, mb)), dw = std::fabs(pb[3] - pa[3]);
  if (!std::isfinite(d) || !std::isfinite(dw)) return false;  // (garbage lanes: taken from the newer)
  if (turn && m > 1e-6f) *turn = std::max(*turn, d / m);
  if (move) *move = std::max(*move, dw);
  if (d > 0.5f * m && d > 0.25f) return true;
  // A far step: over 300 units and (gpu_native_interp_far_relative, as GoldenEye's December fix) over half
  // its distance - for xyz the test above. In a race a course section about 1000 units off steps 300-650
  // in one frame of plain driving (frame 4356 of the scripted drive): blended now; a crash's steps are
  // over half (still cuts).
  if (!g_interp_far_relative) return d > 300.0f || dw > 300.0f;
  return dw > 300.0f && dw > 0.5f * std::max(std::fabs(pa[3]), std::fabs(pb[3]));
}
inline bool interp_matrix_reg(uint32_t r) { return (r >= 64 && r <= 67) || (r >= 80 && r <= 82) || (r >= 84 && r <= 95); }
constexpr uint32_t kCamFirst = 84, kCamRegs = 12;  // the camera's registers (cut rule)

uint64_t interp_key(const InterpDraw& d) {
  uint64_t k = d.vs * 0x9E3779B97F4A7C15ull ^ (d.ps + 0x632BE59BD9B4E019ull);
  k ^= (uint64_t(d.prim) << 56) ^ (uint64_t(d.count) << 24) ^ uint64_t(d.tex0) * 0xC2B2AE3D27D4EB4Full;
  k ^= uint64_t(d.vp) * 0x165667B19E3779F9ull;  // (draws pair only within their own viewport)
  return d.up ? ~k : k;  // (UP draws never pair with the others)
}

// How far apart two draws' model matrices are (OutRun: c64-c67 and c80-c82; Perfect Dark used c0-c8,
// which in OutRun are the same for every draw, so instances of one model - wheels, signs, palms -
// crossed partners). For draws that share a key.
// Mostly where each model is: c67, the translation row of its world-view-projection (c64-c66 are the
// model's axes), and the w of c80-c82. The axes only break ties (a 64th of the weight): a spinning wheel's
// axes turn by up to half a turn a frame, so with full weight a wheel's hub parts (one key for all four
// wheels) paired with another wheel's whenever their spins differed - from the first drift on, ~3 a
// frame - and in-between pictures drew them half-way between two wheels (a tyre glitch seen while drifting).
float interp_distance(const InterpDraw& a, const InterpDraw& b) {
  if (a.c.size() != b.c.size()) return std::numeric_limits<float>::infinity();
  float place = 0, axes = 0;
  for (size_t r = 64; r <= 82; ++r) {
    if (r == 68) r = 80;
    for (size_t j = r * 4; j < r * 4 + 4 && j < a.c.size(); ++j) {
      const float d = b.c[j] - a.c[j];
      if (!std::isfinite(d)) continue;
      (r == 67 || (r >= 80 && j % 4 == 3) ? place : axes) += d * d;
    }
  }
  return place + axes * (1.0f / 64.0f);
}

// Each of this frame's draws' partner in the last frame (UINT32_MAX: none), by key. A key's only draw
// pairs with the last frame's only one; when several draws share a key (traffic cars of one model,
// roadside objects), they pair by the nearest places (interp_distance; greedy: the closest pairs first), not by draw
// order - one of them culled or added earlier in the order would otherwise shift every later one onto
// another's partner. (Over 64 x 64 draws in a key: draw order.) Reused buffers: no allocation a frame.
// group: where each draw's key is in g_interp_pk, the last frame's draws by key (first << 32 | end).
std::vector<std::pair<uint64_t, uint32_t>> g_interp_pk;  // (key, index), sorted
void interp_match(std::vector<uint32_t>& partner, std::vector<uint8_t>& loose, std::vector<uint64_t>& group) {
  Interp& I = g_interp;
  std::vector<std::pair<uint64_t, uint32_t>>& pk = g_interp_pk;
  static std::vector<std::pair<uint64_t, uint32_t>> ck;
  static std::vector<std::tuple<float, uint32_t, uint32_t>> cand;
  static std::vector<uint8_t> taken;
  pk.clear();
  ck.clear();
  for (uint32_t i = 0; i < I.prev.size(); ++i) pk.emplace_back(interp_key(I.prev[i]), i);
  for (uint32_t i = 0; i < I.cur.size(); ++i) ck.emplace_back(interp_key(I.cur[i]), i);
  std::sort(pk.begin(), pk.end());
  std::sort(ck.begin(), ck.end());
  partner.assign(I.cur.size(), UINT32_MAX);
  loose.assign(I.cur.size(), 0);
  group.assign(I.cur.size(), 0);
  taken.assign(I.prev.size(), 0);
  size_t p = 0;
  for (size_t c = 0; c < ck.size();) {
    const uint64_t k = ck[c].first;
    size_t c_end = c;
    while (c_end < ck.size() && ck[c_end].first == k) ++c_end;
    while (p < pk.size() && pk[p].first < k) ++p;
    size_t p_end = p;
    while (p_end < pk.size() && pk[p_end].first == k) ++p_end;
    const size_t nc = c_end - c, np = p_end - p;
    for (size_t j = c; j < c_end; ++j) group[ck[j].second] = uint64_t(p) << 32 | p_end;
    if (np == 0) {
    } else if ((nc == 1 && np == 1) || nc * np > 64 * 64) {  // (in order)
      for (size_t j = 0; j < nc && j < np; ++j) {
        partner[ck[c + j].second] = pk[p + j].second;
        loose[ck[c + j].second] = nc > 1;  // (a big group's order: its jumps don't count towards a cut)
      }
    } else {
      cand.clear();
      for (size_t a = p; a < p_end; ++a)
        for (size_t b = c; b < c_end; ++b)
          cand.emplace_back(interp_distance(I.prev[pk[a].second], I.cur[ck[b].second]), pk[a].second, ck[b].second);
      std::sort(cand.begin(), cand.end());
      size_t left = std::min(nc, np);
      for (const auto& [d, ai, bi] : cand) {
        if (!left) break;
        if (taken[ai] || partner[bi] != UINT32_MAX || !std::isfinite(d)) continue;
        taken[ai] = 1;
        partner[bi] = ai;
        --left;
      }
    }
    c = c_end;
    p = p_end;
  }
}

// Whether this frame's draw bi is plainly its partner ai's: no other of the last frame's draws of its key
// (a copy of the partner drawn in the same place aside) is under twice as far from it. A key's only
// pair: yes; a big group paired in order: no.
bool interp_partner_plain(const std::vector<uint8_t>& loose, const std::vector<uint64_t>& group, uint32_t bi, uint32_t ai) {
  const Interp& I = g_interp;
  if (loose[bi]) return false;
  const InterpDraw& a = I.prev[ai];
  const InterpDraw& b = I.cur[bi];
  const float near4 = interp_distance(a, b) * 4;
  for (size_t k = size_t(group[bi] >> 32); k < uint32_t(group[bi]); ++k) {
    const InterpDraw& o = I.prev[g_interp_pk[k].second];
    if (g_interp_pk[k].second == ai || interp_distance(o, b) >= near4) continue;
    if (interp_distance(o, a) > 0) return false;  // (another one, not a copy of the partner)
  }
  return true;
}

// Pairs this frame's draws with the last frame's into g_interp.pairs: the pairs whose vertex constants
// differ and didn't jump. A register whose xyz changed by more than half its length (a turn of about
// 30 degrees) or whose w moved more than 300 units makes the draw a jump (drawn as recorded), except
// a model's axes (c64-c66) turning while its place (c67) moves smoothly: a spinning wheel, blended
// where it is and turned as the newer frame has it (spun, interp_replay), so it stays on the car;
// false on a cut (the frame is shown as it is) or when nothing paired.
bool interp_pair_frame() {
  Interp& I = g_interp;
  I.pairs.clear();
  I.spun.clear();
  g_interp_far_relative = REXCVAR_GET(gpu_native_interp_far_relative);
  if (!I.prev_ok || I.prev.empty() || I.cur.empty()) return false;
  static std::vector<uint32_t> partner;
  static std::vector<uint8_t> loose;
  static std::vector<uint64_t> group;
  interp_match(partner, loose, group);
  uint32_t loose_jumps = 0;
  uint32_t paired = 0, jumped = 0;
  float max_turn = 0, max_move = 0;
  static std::vector<float> cam;
  cam.clear();
  const int32_t dbg_frame = REXCVAR_GET(gpu_native_interp_debug_frame);
  const bool dbg = REXCVAR_GET(gpu_native_interp_debug) == 2 || (dbg_frame > 0 && g.frames + 1 == uint64_t(dbg_frame));
  // (gpu_native_interp_debug_frame: the 12 frames from it, a line per jumped draw)
  const bool dbg_jumps = dbg_frame > 0 && g.frames + 1 >= uint64_t(dbg_frame) && g.frames + 1 < uint64_t(dbg_frame) + 12;
  if (REXCVAR_GET(gpu_native_interp_debug) == 2) rex::cvar::SetFlagByName("gpu_native_interp_debug", "0");  // (one frame)
  if (const std::string want = REXCVAR_GET(gpu_native_interp_debug_regs); (dbg || dbg_jumps) && !want.empty()) {
    // (Tyre check: the draws with one of these first textures, both frames, with the registers that move.)
    auto regs_line = [&](const char* which, uint32_t i, const InterpDraw& d) {
      if (want.find(fmt::format("{:016X}", d.ps)) == std::string::npos) return;
      std::string s;
      for (const uint32_t r : {7u, 17u, 37u, 64u, 65u, 66u, 67u, 80u, 81u, 82u, 83u, 84u, 85u, 86u, 87u})
        if (r * 4 + 3 < d.c.size())
          s += fmt::format(" c{}=[{:.4f} {:.4f} {:.4f} {:.4f}]", r, d.c[r * 4], d.c[r * 4 + 1], d.c[r * 4 + 2], d.c[r * 4 + 3]);
      REXKRNL_INFO("ORNATIVE interp regs frame {} {} draw {} n {} tex {:08X} partner {}:{}", g.frames + 1, which, i, d.count,
                   d.tex0, which[0] == 'c' && partner[i] != UINT32_MAX ? int64_t(partner[i]) : -1, s);
    };
    for (uint32_t i = 0; i < I.prev.size(); ++i) regs_line("prev", i, I.prev[i]);
    for (uint32_t i = 0; i < I.cur.size(); ++i) regs_line("cur", i, I.cur[i]);
  }
  for (uint32_t i = 0; i < I.cur.size(); ++i) {
    const InterpDraw& b = I.cur[i];
    const uint32_t ai = partner[i];
    if (ai == UINT32_MAX) {
      if (dbg)
        REXKRNL_INFO("ORNATIVE interp draw {} vs {:016X} ps {:016X} prim {} n {} tex {:08X}{}: no partner", i, b.vs, b.ps,
                     b.prim, b.count, b.tex0, b.up ? " UP" : "");
      continue;
    }
    const InterpDraw& a = I.prev[ai];
    if (a.bytes != b.bytes || a.c.size() != b.c.size()) continue;
    ++paired;
    bool jump = false, differs = false, spun = false;
    uint32_t changed = 0, first_changed = UINT32_MAX;
    std::string changed_list;
    // (Most of a frame's draws in menus and many in a race are unchanged: one compare of the block.)
    const uint32_t regs = std::memcmp(a.c.data(), b.c.data(), b.c.size() * 4) == 0 ? 0 : b.bytes / 16;
    for (uint32_t r = 0; r < regs && !jump; ++r) {
      const float* pa = &a.c[r * 4];
      const float* pb = &b.c[r * 4];
      if (std::memcmp(pa, pb, 16) == 0) continue;
      differs = true;
      ++changed;
      first_changed = std::min(first_changed, r);
      if (dbg && changed_list.size() < 120) changed_list += fmt::format(" c{}", r);
      if (!interp_reg_jump(pa, pb, &max_turn, &max_move)) continue;
      if (dbg || dbg_jumps)
        REXKRNL_INFO("ORNATIVE interp frame {} draw {} vs {:016X} prim {} n {} c{} jumped{}: [{} {} {} {}] -> [{} {} {} {}]",
                     g.frames + 1, i, b.vs, b.prim, b.count, r,
                     r >= 64 && r <= 66 ? " (axes: spun)" : interp_matrix_reg(r) ? "" : " (steps alone)", pa[0], pa[1],
                     pa[2], pa[3], pb[0], pb[1], pb[2], pb[3]);
      if (r >= 64 && r <= 66) spun = true;  // (its axes; a jump if its place or the camera's rows jump too)
      else if (interp_matrix_reg(r)) jump = true;
    }
    // (Spun only when its partner is plainly its own (interp_partner_plain). When the car swings hard -
    // ~100 px in a frame - two wheels' hub parts can pair crosswise; drawn as recorded then, as before,
    // not blended between two wheels.)
    if (spun && !jump && b.c.size() >= 68 * 4 && !interp_partner_plain(loose, group, i, ai) &&
        REXCVAR_GET(gpu_native_interp_debug_near) > 0 && g_near_guard_logs < 40) {
      ++g_near_guard_logs;
      const float* t = &b.c[67 * 4];
      REXKRNL_INFO("ORNATIVE interp near frame {} draw {} n {} ps {:016X} tex {:08X}: spun but its partner {} ({:.4f} "
                   "away) isn't plainly its own{} (at {:.0f},{:.0f} w {:.1f})", g.frames + 1, i, b.count, b.ps, b.tex0, ai,
                   std::sqrt(interp_distance(a, b)), loose[i] ? " (loose)" : "", (t[0] / t[3] + 1) * 640,
                   (1 - t[1] / t[3]) * 360, t[3]);
    }
    if (spun && (jump || b.c.size() < 68 * 4 || !interp_partner_plain(loose, group, i, ai))) {
      jump = true;
      spun = false;
    }
    if (dbg)
      REXKRNL_INFO("ORNATIVE interp draw {} vs {:016X} ps {:016X} prim {} n {} tex {:08X}{}: paired with {}, {} regs, "
                   "{} changed:{}{}", i, b.vs, b.ps, b.prim, b.count, b.tex0, b.up ? " UP" : "", ai, regs, changed,
                   changed_list, jump ? " JUMP" : spun ? " blended (spun: newer axes)" : differs ? " blended" : " same");
    if (!b.up && b.c.size() >= (kCamFirst + kCamRegs) * 4) {  // (how much the camera's rows changed, relative to their size)
      float diff = 0, size = 1e-3f;
      for (uint32_t j = kCamFirst * 4; j < (kCamFirst + kCamRegs) * 4; ++j)
        if (std::isfinite(a.c[j]) && std::isfinite(b.c[j])) {
          diff += std::fabs(b.c[j] - a.c[j]);
          size += std::fabs(a.c[j]);
        }
      cam.push_back(diff / size);
    }
    if (REXCVAR_GET(gpu_native_interp_debug_near) > 0 && differs && !b.up && b.c.size() >= 68 * 4) {
      // (Tyre check, draws near the camera with their model origin on screen: c67 is the translation row
      // of the world-view-projection (c64-c66 the model's axes). Screen point of a block's origin.)
      auto origin = [](const InterpDraw& d, float& x, float& y) {
        const float* t = &d.c[67 * 4];
        if (!(t[3] > 1.0f && t[3] < 30.0f)) return false;
        x = (t[0] / t[3] + 1) * 640;
        y = (1 - t[1] / t[3]) * 360;
        return x > -200 && x < 1480 && y > -200 && y < 920;
      };
      float ax, ay, bx, by;
      if (origin(a, ax, ay) && origin(b, bx, by)) {
        const float px = std::hypot(bx - ax, by - ay);
        // Blended with a partner whose origin is far from this draw's while another of the last frame's
        // draws with the same key sat much closer: paired with another object's part (a wheel's hub with
        // another wheel's).
        if (!jump && px > 6.0f) {
          const uint64_t key = interp_key(b);
          float best = px;
          uint32_t best_i = UINT32_MAX;
          for (uint32_t k = 0; k < I.prev.size(); ++k) {
            float kx, ky;
            if (k == ai || I.prev[k].c.size() != b.c.size() || interp_key(I.prev[k]) != key || !origin(I.prev[k], kx, ky))
              continue;
            const float d = std::hypot(bx - kx, by - ky);
            if (d < best) { best = d; best_i = k; }
          }
          if (best_i != UINT32_MAX && best * 3 < px) {
            g_near_flag_frame = g.frames + 1;
            ++g_near_bad;
            REXKRNL_INFO("ORNATIVE interp near frame {} draw {} n {} ps {:016X} at {:.0f},{:.0f} blended with {} at {:.0f},{:.0f} "
                         "({:.0f} px away); {} was {:.0f} px away{}", g.frames + 1, i, b.count, b.ps, bx, by, ai, ax, ay, px,
                         best_i, best, loose[i] ? " (loose)" : "");
          }
        }
        // Jumped for its axes alone (a wheel's spin) with its origin moving smoothly: drawn where the newer
        // frame has it, half its on-screen move away from the blended car around it.
        if (spun) g_near_spun_hist[std::min(7, px < 2 ? 0 : int(std::log2(px)))]++;
        if (jump && !interp_reg_jump(&a.c[67 * 4], &b.c[67 * 4]))
          g_near_jump_px = std::max(g_near_jump_px, px * 0.5f);
      }
    }
    if (jump) {
      ++jumped;
      loose_jumps += loose[i];
      continue;
    }
    if (differs) {
      I.pairs.emplace_back(i, ai);
      I.spun.push_back(spun);
      g_near_spun += spun;
    }
  }
  if (REXCVAR_GET(gpu_native_interp_debug_near) > 0 && g_near_jump_px > 1.0f) {
    if (g_near_jump_px > 2.0f)
      REXKRNL_INFO("ORNATIVE interp near frame {}: a near draw that jumped is {:.1f} px from where the blend would put it",
                   g.frames + 1, g_near_jump_px);
    g_near_jump_hist[std::min<int>(int(g_near_jump_px), 9)]++;
  }
  g_near_jump_px = 0;
  I.draws += I.cur.size();
  I.paired += paired;
  I.blended += I.pairs.size();
  I.jumped += jumped;
  // A cut: a quarter of the pairs jumped, or most of this frame's draws (UP ones aside) have no partner
  // at all; the frame after a cut is one too from a tenth.
  uint32_t solid = 0;
  for (const InterpDraw& d : I.cur) solid += d.up ? 0 : 1;
  const bool after_cut = I.last_cut + 1 == g.frames;
  // A view switch moves the camera far more than any frame of driving does (the camera otherwise
  // follows the car smoothly): the median change of the draws' camera rows against the usual one.
  float cam_change = 0;
  if (!cam.empty()) {
    std::nth_element(cam.begin(), cam.begin() + cam.size() / 2, cam.end());
    cam_change = cam[cam.size() / 2];
  }
  const double ratio = REXCVAR_GET(gpu_native_interp_cam_ratio);
  // (View switches: 0.19-0.7; driving: under 0.1, 0.09 at most in a hard steer or scraping a wall. The usual
  // change has a floor, gpu_native_interp_cam_floor: 0.03 x 5 puts the line at 0.15.)
  const double usual = std::max(I.cam_ema, REXCVAR_GET(gpu_native_interp_cam_floor));
  const bool cam_cut = ratio > 0 && I.cam_ema > 0 && cam_change > 0.1f && cam_change > ratio * usual;
  // (Draws of a big group paired in order - over 64 x 64 instances of one model: foliage, crowds - may
  // have crossed partners; their jumps step those draws but don't make a cut.)
  const uint32_t firm_jumps = jumped - loose_jumps;
  const bool cut = paired == 0 || firm_jumps * 4 > paired || paired * 2 < solid ||
                   (after_cut && firm_jumps * 10 > paired) || cam_cut;
  if (!cut) I.cam_ema = I.cam_ema > 0 ? I.cam_ema + (cam_change - I.cam_ema) * 0.1 : cam_change;
  if (cut) I.last_cut = g.frames;
  if (REXCVAR_GET(gpu_native_interp_debug) == 3)
    REXKRNL_INFO("ORNATIVE interp frame {}: {} draws ({} not UP), {} paired, {} jumped, {} blended; largest row change "
                 "{:.3f}, step {:.1f}; camera change {:.4f} (usual {:.4f}){}", g.frames + 1, I.cur.size(), solid, paired,
                 jumped, I.pairs.size(), max_turn, max_move, cam_change, I.cam_ema, cut ? cam_cut ? ": CUT (camera)" : ": CUT" : "");
  if (cut) {
    ++I.cuts;
    return false;
  }
  return true;
}
bool interp_pair() {  // (timed: the game thread's pairing time counts in its budget, interp_budget_subs)
  const double t0 = now_ms();
  const bool ok = interp_pair_frame();
  g_interp.pair_ms = now_ms() - t0;
  g_interp.pair_sum += g_interp.pair_ms;
  return ok;
}

// The copies interp_keep_resolves keeps this frame's colour resolves in, made or remade at their size (on the
// game thread, before the frame's replays: it makes and retires textures).
void interp_prepare_resolves() {
  Interp& I = g_interp;
  for (const Interp::Written& w : I.written) {
    Interp::Saved* s = nullptr;
    for (auto& e : I.saved)
      if (e.tex == w.tex) { s = &e; break; }
    if (!s) {
      I.saved.push_back({w.tex, nullptr, 0, 0});
      s = &I.saved.back();
    }
    if (!s->copy || s->w != w.w || s->h != w.h) {
      if (s->copy) g.retired_textures.push_back({g.frames, std::move(s->copy), 0});
      s->copy = g.device->createTexture(RenderTextureDesc::Texture2D(w.w, w.h, 1, kSceneFormat));
      s->w = w.w;
      s->h = w.h;
    }
  }
}

// The real frame's colour resolves copied (save) before the first replay, and back (!save) after each
// replay, in list l: the replays rewrite them, and a later frame may sample them.
void interp_keep_resolves(RenderCommandList* l, bool save) {
  Interp& I = g_interp;
  for (const Interp::Written& w : I.written) {
    Interp::Saved* s = nullptr;
    for (auto& e : I.saved)
      if (e.tex == w.tex) { s = &e; break; }
    if (!s || !s->copy || s->w != w.w || s->h != w.h) continue;
    RenderTexture* from = save ? w.tex : s->copy.get();
    RenderTexture* to = save ? s->copy.get() : w.tex;
    const RenderTextureBarrier pre[2] = {RenderTextureBarrier(from, RenderTextureLayout::COPY_SOURCE),
                                         RenderTextureBarrier(to, RenderTextureLayout::COPY_DEST)};
    replay_barriers(l, RenderBarrierStage::COPY, nullptr, 0, pre, 2);
    l->copyTexture(to, from);
    const RenderTextureBarrier post[2] = {RenderTextureBarrier(from, RenderTextureLayout::SHADER_READ),
                                          RenderTextureBarrier(to, RenderTextureLayout::SHADER_READ)};
    replay_barriers(l, RenderBarrierStage::GRAPHICS, nullptr, 0, post, 2);
  }
}

// The presented frame's front buffer (what its pictures are copied from), or null.
RenderTexture* interp_front() {
  const auto front = g.resolved.find(g.front_buffer);
  return front == g.resolved.end() ? nullptr : front->second.texture.get();
}

#if OUTRUN_D3D12
// --- The blend thread's own Direct3D 12 state tracking ---
// Plume keeps each texture's and buffer's state on the object itself, changed as barriers are recorded. The
// blend thread records the presented frame's replays while the game thread records the next frame, so the
// replays keep their own: every resource the frame's barriers named, its front buffer, resolves and their
// saved copies, each with the state Plume had for it at the hand-off (keep: its state on the GPU once the
// frame's list has run, `home`). A replay starts from home and ends (finish) with each back at home, so the
// next frame's list, recorded from Plume's own states and submitted after the replays, finds them so.
// (As Plume's D3D12CommandList::barriers, without programmable sample positions, which OutRun doesn't use.)
D3D12_RESOURCE_STATES replay_buffer_state(RenderBarrierStages stages, RenderBufferAccessBits access, RenderBufferFlags flags) {
  if (flags & RenderBufferFlag::ACCELERATION_STRUCTURE) return D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE;
  if (stages == RenderBarrierStage::COPY) {
    if (access == RenderBufferAccess::WRITE) return D3D12_RESOURCE_STATE_COPY_DEST;
    if (access == RenderBufferAccess::READ) return D3D12_RESOURCE_STATE_COPY_SOURCE;
  }
  if ((access & RenderBufferAccess::WRITE) && (flags & RenderBufferFlag::UNORDERED_ACCESS))
    return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  if (stages == (RenderBarrierStage::GRAPHICS | RenderBarrierStage::COMPUTE) && access == RenderBufferAccess::READ)
    return D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
  if (stages == RenderBarrierStage::GRAPHICS && access == RenderBufferAccess::READ) {
    if (flags & (RenderBufferFlag::VERTEX | RenderBufferFlag::CONSTANT)) return D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    if (flags & RenderBufferFlag::INDEX) return D3D12_RESOURCE_STATE_INDEX_BUFFER;
    return D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  }
  return D3D12_RESOURCE_STATE_COMMON;
}

D3D12_RESOURCE_STATES replay_texture_state(RenderBarrierStages stages, RenderTextureLayout layout, RenderTextureFlags flags) {
  switch (layout) {
  case RenderTextureLayout::GENERAL:
    return (flags & RenderTextureFlag::UNORDERED_ACCESS) ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS : D3D12_RESOURCE_STATE_COMMON;
  case RenderTextureLayout::SHADER_READ:
    return stages == RenderBarrierStage::GRAPHICS  ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE
           : stages == RenderBarrierStage::COMPUTE ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                                                   : D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
  case RenderTextureLayout::COLOR_WRITE: return D3D12_RESOURCE_STATE_RENDER_TARGET;
  case RenderTextureLayout::DEPTH_WRITE: return D3D12_RESOURCE_STATE_DEPTH_WRITE;
  case RenderTextureLayout::DEPTH_READ: return D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_DEPTH_READ;
  case RenderTextureLayout::COPY_SOURCE: return D3D12_RESOURCE_STATE_COPY_SOURCE;
  case RenderTextureLayout::COPY_DEST: return D3D12_RESOURCE_STATE_COPY_DEST;
  case RenderTextureLayout::RESOLVE_SOURCE: return D3D12_RESOURCE_STATE_RESOLVE_SOURCE;
  case RenderTextureLayout::RESOLVE_DEST: return D3D12_RESOURCE_STATE_RESOLVE_DEST;
  case RenderTextureLayout::PRESENT: return D3D12_RESOURCE_STATE_PRESENT;
  default: return D3D12_RESOURCE_STATE_COMMON;
  }
}

struct ReplayStates {
  struct Entry { const void* key; ID3D12Resource* d3d; D3D12_RESOURCE_STATES home, cur; bool uav; };
  std::vector<Entry> all;  // textures and buffers, sorted by key (the Plume object)
  std::vector<D3D12_RESOURCE_BARRIER> out;
  uint64_t unknown = 0;    // barriers on a resource not kept (blend thread; logged with the 600-frame line)

  // (Game thread, at the hand-off.)
  void keep(RenderTexture* front) {
    const Interp& I = g_interp;
    all.clear();
    auto tex = [&](RenderTexture* t) {
      if (!t) return;
      auto* d = static_cast<D3D12Texture*>(t);
      all.push_back({d, d->d3d, d->resourceStates, d->resourceStates, bool(d->desc.flags & RenderTextureFlag::UNORDERED_ACCESS)});
    };
    for (RenderTexture* t : I.tex_touched) tex(t);
    tex(front);
    for (const auto& w : I.written) tex(w.tex);
    for (const auto& s : I.saved) tex(s.copy.get());
    for (RenderBuffer* b : I.buf_touched) {
      if (!b) continue;
      auto* d = static_cast<D3D12Buffer*>(b);
      const bool uav = d->desc.flags & (RenderBufferFlag::UNORDERED_ACCESS | RenderBufferFlag::ACCELERATION_STRUCTURE);
      all.push_back({d, d->d3d, d->resourceStates, d->resourceStates, uav});
    }
    std::sort(all.begin(), all.end(), [](const Entry& a, const Entry& b) { return a.key < b.key; });
    all.erase(std::unique(all.begin(), all.end(), [](const Entry& a, const Entry& b) { return a.key == b.key; }), all.end());
  }
  Entry* find(const void* key) {
    auto it = std::lower_bound(all.begin(), all.end(), key, [](const Entry& e, const void* k) { return e.key < k; });
    return it != all.end() && it->key == key ? &*it : nullptr;
  }
  void start() {
    for (Entry& e : all) e.cur = e.home;
  }
  void to(Entry* e, ID3D12Resource* d3d, D3D12_RESOURCE_STATES& cur, D3D12_RESOURCE_STATES after, bool uav) {
    (void)e;
    D3D12_RESOURCE_BARRIER b{};
    if (cur != after) {
      b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      b.Transition.pResource = d3d;
      b.Transition.StateBefore = cur;
      b.Transition.StateAfter = after;
      b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
      out.push_back(b);
    } else if (uav) {
      b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
      b.UAV.pResource = d3d;
      out.push_back(b);
    }
    cur = after;
  }
  void barriers(ID3D12GraphicsCommandList* dl, RenderBarrierStages s, const RenderBufferBarrier* b, uint32_t nb,
                const RenderTextureBarrier* t, uint32_t nt) {
    out.clear();
    for (uint32_t i = 0; i < nb; ++i) {
      auto* d = static_cast<D3D12Buffer*>(b[i].buffer);
      Entry* e = find(d);
      if (!e) {  // (not named by the frame's barriers: kept from now on, from Plume's state)
        ++unknown;
        const bool uav = d->desc.flags & (RenderBufferFlag::UNORDERED_ACCESS | RenderBufferFlag::ACCELERATION_STRUCTURE);
        all.push_back({d, d->d3d, d->resourceStates, d->resourceStates, uav});
        std::sort(all.begin(), all.end(), [](const Entry& x, const Entry& y) { return x.key < y.key; });
        e = find(d);
      }
      to(e, e->d3d, e->cur, replay_buffer_state(s, b[i].accessBits, d->desc.flags), e->uav);
    }
    for (uint32_t i = 0; i < nt; ++i) {
      auto* d = static_cast<D3D12Texture*>(t[i].texture);
      Entry* e = find(d);
      if (!e) {
        ++unknown;
        all.push_back({d, d->d3d, d->resourceStates, d->resourceStates, bool(d->desc.flags & RenderTextureFlag::UNORDERED_ACCESS)});
        std::sort(all.begin(), all.end(), [](const Entry& x, const Entry& y) { return x.key < y.key; });
        e = find(d);
      }
      to(e, e->d3d, e->cur, replay_texture_state(s, t[i].layout, d->desc.flags), e->uav);
    }
    if (!out.empty()) dl->ResourceBarrier(UINT(out.size()), out.data());
  }
  // Every resource back in its state at the hand-off (the end of a replay).
  void finish(ID3D12GraphicsCommandList* dl) {
    out.clear();
    for (Entry& e : all) {
      if (e.cur == e.home) continue;
      D3D12_RESOURCE_BARRIER b{};
      b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      b.Transition.pResource = e.d3d;
      b.Transition.StateBefore = e.cur;
      b.Transition.StateAfter = e.home;
      b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
      out.push_back(b);
      e.cur = e.home;
    }
    if (!out.empty()) dl->ResourceBarrier(UINT(out.size()), out.data());
  }
};
ReplayStates g_replay_states;
thread_local ReplayStates* t_replay_states = nullptr;  // (set while the blend thread records a replay)
#endif

void replay_barriers(RenderCommandList* l, RenderBarrierStages s, const RenderBufferBarrier* b, uint32_t nb,
                     const RenderTextureBarrier* t, uint32_t nt) {
#if OUTRUN_D3D12
  if (ReplayStates* r = t_replay_states) {
    r->barriers(static_cast<D3D12CommandList*>(l)->d3d, s, b, nb, t, nt);
    return;
  }
#endif
  l->barriers(s, b, nb, t, nt);
}

// Replays this frame's recording (Interp::ops) into in-between frame `sub`'s list of frame slot s with
// every pair's constants blended `alpha` of the way from the last frame's to this frame's, and copies
// its picture from `src` (the front buffer) into shared frame k. False: nothing was made. With `cancel`
// (the blend thread): when it is set mid-way (the game thread starting the next frame's commands), the
// list is left unsubmitted and *abandoned set.
bool interp_replay(uint32_t sub, float alpha, uint32_t k, uint32_t s, RenderTexture* src,
                   const std::atomic<bool>* cancel = nullptr, bool* abandoned = nullptr) {
  Interp& I = g_interp;
  const double t0 = now_ms();
  if (!src) return false;
  const uint64_t part = (uint64_t(s) * Interp::kSubMax + sub) * kInterpConsts;
  uint8_t* base = I.consts_ptr + part;
  uint64_t at = 0;
  if (I.pending[s][sub]) {  // (this part of the constants is read by its replay three frames ago until then)
#if OUTRUN_D3D12
    if (cancel && !g_vulkan) {  // (the blend thread doesn't wait: the GPU is behind, the picture left out)
      auto* f = static_cast<D3D12CommandFence*>(I.fences[s][sub].get());
      if (f->d3d->GetCompletedValue() + 1 < f->fenceValue) {
        ++g_blend.behind;
        return false;
      }
    }
#endif
    g.queue->waitForCommandFence(I.fences[s][sub].get());
    I.pending[s][sub] = false;
  }
  static std::vector<uint64_t> at_op;  // op -> its blended block's offset; reused (one thread at a time)
  static std::vector<uint32_t> op_draw;  // (Vulkan: op -> its draw, for the other two addresses)
  at_op.assign(I.ops.size(), UINT64_MAX);
  op_draw.resize(I.ops.size());
  const CameraDepth depth = REXCVAR_GET(gpu_native_exact_depth) ? camera_depth() : CameraDepth{};
  for (size_t p = 0; p < I.pairs.size(); ++p) {
    const auto [bi, ai] = I.pairs[p];
    const InterpDraw& a = I.prev[ai];
    const InterpDraw& b = I.cur[bi];
    const bool spun = p < I.spun.size() && I.spun[p];
    at = (at + 255) & ~255ull;
    if (at + b.bytes > kInterpConsts) {  // (the rest are drawn as recorded)
      static bool logged = false;
      if (!logged) {
        REXKRNL_WARN("ORNATIVE frame rate: {} draws' constants fill its {} MB part; the rest step", I.pairs.size(),
                     kInterpConsts >> 20);
        logged = true;
      }
      ++I.overflow;
      break;
    }
    float* out = reinterpret_cast<float*>(base + at);
    // The newer block, then the registers that changed blended.
    std::memcpy(out, b.c.data(), b.c.size() * 4);
    for (size_t r = 0; r + 4 <= b.c.size(); r += 4) {
      float turn = 0;
      if (spun) {  // (its place blended - c67 and the w of c80-c82, interp_distance's - the rest the newer's)
        const size_t reg = r / 4;
        if (reg != 67 && (reg < 80 || reg > 82)) continue;
        for (size_t j = reg == 67 ? r : r + 3; j < r + 4; ++j) {
          const float x = a.c[j], y = b.c[j];
          if (std::isfinite(x) && std::isfinite(y) && std::fabs(x) < 1e7f && std::fabs(y) < 1e7f) out[j] = x + (y - x) * alpha;
        }
        continue;
      }
      if (std::memcmp(&a.c[r], &b.c[r], 16) == 0 || interp_reg_jump(&a.c[r], &b.c[r], &turn)) continue;  // (the newer's)
      // (Carried forward (gpu_native_interp_extrapolate): a register that turned more than ~10 degrees,
      // a wheel's spin, would grow the model; the newer's.)
      if (alpha > 1.0f && turn > 0.18f) continue;
      for (size_t j = r; j < r + 4; ++j) {
        const float x = a.c[j], y = b.c[j];
        if (std::isfinite(x) && std::isfinite(y) && std::fabs(x) < 1e7f && std::fabs(y) < 1e7f) out[j] = x + (y - x) * alpha;
      }
    }
    if (depth.a != 0 && b.c.size() >= 68 * 4) {  // (blending rounds the two columns apart again)
      float z[4], w[4];
      for (size_t i = 0; i < 4; ++i) {
        z[i] = out[(64 + i) * 4 + 2];
        w[i] = out[(64 + i) * 4 + 3];
      }
      if (exact_depth(depth, z, w))
        for (size_t i = 0; i < 4; ++i) out[(64 + i) * 4 + 2] = z[i];
    }
    if (b.op < at_op.size()) {
      at_op[b.op] = part + at;
      op_draw[b.op] = bi;
    }
    at += b.bytes;
  }
  g_interp_consts_most = std::max(g_interp_consts_most, at);
  RenderCommandList* l = I.lists[s][sub].get();
#if OUTRUN_D3D12
  // (The blend thread: its own state tracking, from the states at the hand-off.)
  ReplayStates* const rs = cancel && !g_vulkan ? &g_replay_states : nullptr;
  if (rs) rs->start();
  t_replay_states = rs;
#endif
  l->begin();
  const bool timed = !g_vulkan && I.gpu_times;  // (Direct3D 12: its GPU time, for the lead and Unlimited)
  if (timed) l->writeTimestamp(I.gpu_times.get(), (s * Interp::kSubMax + sub) * 2);
  if (sub == 0) interp_keep_resolves(l, true);
  for (uint32_t i = 0; i < I.ops.size(); ++i) {
#if OUTRUN_D3D12
    if (cancel && (i & 63) == 0 && cancel->load(std::memory_order_relaxed) && !g_vulkan) {
      l->end();  // (never submitted; its states were its own)
      t_replay_states = nullptr;
      if (abandoned) *abandoned = true;
      return false;
    }
#endif
    const uint64_t off = at_op[i];
    if (off == UINT64_MAX) {
      I.ops[i](l);
    } else if (g_vulkan) {  // the blended block's address in place of the vertex constants'
      const uint64_t push[3] = {I.consts->getDeviceAddress() + off, I.cur[op_draw[i]].push[1], I.cur[op_draw[i]].push[2]};
      l->setGraphicsPushConstants(0, push, 0, sizeof(push));
    } else {
      l->setGraphicsRootDescriptor(RenderBufferReference(I.consts.get(), off), 0);
    }
  }
  if (g_vulkan) {
    // Into readback k (Vulkan's output goes through system memory: native_vk_output.h); the present
    // thread waits for the replay, copies the pixels to the presenter and shows them at their moment.
    const bool copied = record_vk_readback(l, src, k);
    interp_keep_resolves(l, false);
    l->end();
    const RenderCommandList* vlists[] = {l};
    g.queue->executeCommandLists(vlists, 1, nullptr, 0, nullptr, 0, I.fences[s][sub].get());
    I.pending[s][sub] = true;
    vk_settings(k);
    // (The present thread waits, then copies; g_vk_async: on a fence of its own.)
    g_vk_wait[k] = g_vk_async ? vk_picture_fence() : static_cast<VulkanCommandFence*>(I.fences[s][sub].get())->vk;
    I.replay_ms += now_ms() - t0;
    return copied && g_vk_wait[k];
  }
#if OUTRUN_D3D12
  const RenderTextureBarrier src_copy(src, RenderTextureLayout::COPY_SOURCE);
  replay_barriers(l, RenderBarrierStage::COPY, nullptr, 0, &src_copy, 1);
  ID3D12GraphicsCommandList* dl = static_cast<D3D12CommandList*>(l)->d3d;
  D3D12_RESOURCE_BARRIER b = transition(g.out.tex[k], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
  dl->ResourceBarrier(1, &b);
  if (const UINT hs = REXCVAR_GET(gpu_native_hide_left_edge) ? kHiddenEdgeColumns * g_scene_scale : 0) {
    // As copy_to_presenter_texture: columns [s, w) in place and [s, 2s) again over [0, s).
    D3D12_TEXTURE_COPY_LOCATION to{}, from{};
    to.pResource = g.out.tex[k];
    to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    from.pResource = static_cast<D3D12Texture*>(src)->d3d;
    from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    const D3D12_BOX rest{hs, 0, 0, g_scene_w, g_scene_h, 1}, edge{hs, 0, 0, 2 * hs, g_scene_h, 1};
    dl->CopyTextureRegion(&to, hs, 0, 0, &from, &rest);
    dl->CopyTextureRegion(&to, 0, 0, 0, &from, &edge);
  } else {
    dl->CopyResource(g.out.tex[k], static_cast<D3D12Texture*>(src)->d3d);
  }
  b = transition(g.out.tex[k], D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
  dl->ResourceBarrier(1, &b);
  const RenderTextureBarrier src_read(src, RenderTextureLayout::SHADER_READ);
  replay_barriers(l, RenderBarrierStage::GRAPHICS, nullptr, 0, &src_read, 1);
  interp_keep_resolves(l, false);
  if (rs) rs->finish(dl);  // (every resource back in its state at the hand-off)
  t_replay_states = nullptr;
  if (timed) {
    l->writeTimestamp(I.gpu_times.get(), (s * Interp::kSubMax + sub) * 2 + 1);
    I.timed[s] = std::max(I.timed[s], sub + 1);
  }
  l->end();
  ID3D12CommandQueue* q = static_cast<D3D12CommandQueue*>(g.queue.get())->d3d;
  const double t_submit = now_ms();
  if (g.out.tex_done[k]) q->Wait(g.out.done, g.out.tex_done[k]);  // the presenter has read it
  const RenderCommandList* lists[] = {l};
  g.queue->executeCommandLists(lists, 1, nullptr, 0, nullptr, 0, I.fences[s][sub].get());
  I.pending[s][sub] = true;
  q->Signal(g.out.ready, ++g.out.ready_value);
  g.out.tex_ready[k] = g.out.ready_value;
  if (cancel) {  // (the blend thread: a submit the driver held, its queue full - the GPU or presenter behind)
    g_blend.last_submit_ms = now_ms() - t_submit;
    g_blend.submit_max = std::max(g_blend.submit_max, g_blend.last_submit_ms);
  }
  I.replay_ms += now_ms() - t0;
  return true;
#else
  return false;
#endif
}

// The refresh rate of the screen the game's window is on, looked up every 2 s on a thread of its own
// (EnumWindows and EnumDisplaySettings can take milliseconds: never on the game thread). 60 until the
// first look. Also keeps that screen (g_game_monitor) for VblankClock.
#if defined(_WIN32)
std::atomic<HMONITOR> g_game_monitor{nullptr};
std::atomic<HWND> g_game_hwnd{nullptr};  // (the game's window, for output_box_factor)
#endif
double display_refresh_hz_lookup() {
  static double hz = 0;
  double got = 60.0;
#if defined(_WIN32)
  struct Find { DWORD pid; HWND best; LONG area; } find{GetCurrentProcessId(), nullptr, 0};
  EnumWindows([](HWND h, LPARAM lp) -> BOOL {
    auto* f = reinterpret_cast<Find*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    RECT r;
    if (pid == f->pid && IsWindowVisible(h) && GetWindowRect(h, &r)) {
      const LONG area = (r.right - r.left) * (r.bottom - r.top);
      if (area > f->area) { f->area = area; f->best = h; }
    }
    return TRUE;
  }, reinterpret_cast<LPARAM>(&find));
  g_game_hwnd.store(find.best, std::memory_order_relaxed);
  MONITORINFOEXW mi{};
  mi.cbSize = sizeof(mi);
  DEVMODEW dm{};
  dm.dmSize = sizeof(dm);
  const HMONITOR mon = find.best ? MonitorFromWindow(find.best, MONITOR_DEFAULTTONEAREST)
                                 : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
  g_game_monitor.store(mon, std::memory_order_relaxed);
  if (GetMonitorInfoW(mon, &mi) && EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) &&
      dm.dmDisplayFrequency > 1)
    got = double(dm.dmDisplayFrequency);
#else  // (SDL: the display the game's window is on)
  if (SDL_Window* w = outrun::compat::GameWindow())
    if (const SDL_DisplayMode* m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(w)); m && m->refresh_rate > 1)
      got = double(m->refresh_rate);
#endif
  if (got != hz) REXKRNL_INFO("ORNATIVE frame rate: the game's screen refreshes at {} Hz", got);
  hz = got;
  return hz;
}
double display_refresh_hz() {
  static std::atomic<double> hz{0.0};
  static std::once_flag started;
  std::call_once(started, [] {
    std::thread([] {
#if defined(_WIN32)
      SetThreadDescription(GetCurrentThread(), L"OutRun Plume refresh rate");
#endif
      for (;;) {
        hz.store(display_refresh_hz_lookup(), std::memory_order_relaxed);
        std::this_thread::sleep_for(std::chrono::seconds(2));
      }
    }).detach();
  });
  const double v = hz.load(std::memory_order_relaxed);
  return v > 0 ? v : 60.0;
}
// (The refresh Unlimited chooses its rates for: outrun_test_screen_hz in a test.)
double unlimited_screen_hz() {
  const double t = REXCVAR_GET(outrun_test_screen_hz);
  return t > 0 ? t : display_refresh_hz();
}

#if defined(_WIN32)
// The screen's refreshes, for Frame Rate at the screen's own rate: a thread waits for each vertical
// blank of the output the game's window is on (IDXGIOutput::WaitForVBlank; any graphics API, it is
// DXGI's view of the display) and keeps a refresh's time (phase-locked: its own wake-up delays are
// smoothed out) and the period. Started when first wanted; it idles while no setting uses it.
struct VblankClock {
  std::atomic<double> phase{0};   // a refresh's time (now_ms)
  std::atomic<double> period{0};  // ms; 0 until steady (or no output found)
  std::atomic<bool> wanted{false};
  std::once_flag started;
} g_vblank;
void vblank_thread_main() {
  SetThreadDescription(GetCurrentThread(), L"OutRun Plume vblanks");
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
  IDXGIFactory1* factory = nullptr;
  IDXGIOutput* output = nullptr;
  HMONITOR monitor = nullptr;
  double next_look = 0, phase = 0, period = 0, last = 0;
  uint32_t steady = 0, fast = 0;
  auto reset = [&] {
    phase = period = last = 0;
    steady = fast = 0;
    g_vblank.period.store(0);
  };
  for (;;) {
    if (!g_vblank.wanted.load(std::memory_order_relaxed)) {
      if (last > 0) reset();
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      continue;
    }
    const double t = now_ms();
    if (t >= next_look) {  // (the window may have moved to another screen, or the screens changed)
      next_look = t + 2000;
      if (factory && !factory->IsCurrent()) {
        if (output) output->Release();
        output = nullptr;
        monitor = nullptr;
        factory->Release();
        factory = nullptr;
      }
      if (!factory && FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) factory = nullptr;
      const HMONITOR m = g_game_monitor.load(std::memory_order_relaxed);
      if (factory && m && m != monitor) {
        if (output) output->Release();
        output = nullptr;
        IDXGIAdapter1* adapter = nullptr;
        for (UINT a = 0; !output && factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
          IDXGIOutput* o = nullptr;
          for (UINT i = 0; !output && adapter->EnumOutputs(i, &o) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_OUTPUT_DESC d{};
            if (SUCCEEDED(o->GetDesc(&d)) && d.Monitor == m) output = o;
            else o->Release();
          }
          adapter->Release();
        }
        monitor = output ? m : nullptr;
        reset();
        REXKRNL_INFO("ORNATIVE frame rate: {} the screen's refreshes", output ? "following" : "could not follow");
      }
    }
    if (!output || FAILED(output->WaitForVBlank())) {
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      continue;
    }
    const double v = now_ms();
    const double nominal = 1000.0 / display_refresh_hz();
    if (period <= 0) period = nominal;
    if (last > 0 && v - last < period * 0.5) {  // (returned at once: no real refreshes to follow)
      if (++fast > 8) {
        steady = 0;
        g_vblank.period.store(0);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
      continue;
    }
    fast = 0;
    if (last > 0) {
      const double iv = v - last;
      if (std::fabs(iv - period) < period * 0.25) period += (iv - period) * 0.02;
    }
    last = v;
    const double predicted = phase > 0 ? phase + std::round((v - phase) / period) * period : v;
    const double err = v - predicted;
    if (phase > 0 && std::fabs(err) < period * 0.25) {
      phase = predicted + err * 0.05;
      ++steady;
    } else {
      phase = v;
      steady = 0;
    }
    g_vblank.phase.store(phase, std::memory_order_relaxed);
    // (Only a period near the screen's own: a variable-refresh screen or a missed wake-up otherwise.)
    g_vblank.period.store(steady >= 60 && std::fabs(period - nominal) < nominal * 0.05 ? period : 0.0,
                          std::memory_order_relaxed);
  }
}
#endif

// The game's own frame rate: its 60 Hz step (the guest vblank, from the host clock).
double game_rate_hz() { return 60.0; }

// Follow the screen's refreshes (VblankClock's thread, started when first wanted).
void refresh_follow() {
#if defined(_WIN32)
  std::call_once(g_vblank.started, [] { std::thread(vblank_thread_main).detach(); });
  g_vblank.wanted.store(true, std::memory_order_relaxed);
#endif
}

// The screen's followed refreshes (VblankClock): a refresh's time and the period, false until steady
// (or off Windows, or a variable-refresh screen).
bool refresh_grid(double* phase, double* period) {
#if defined(_WIN32)
  *period = g_vblank.period.load(std::memory_order_relaxed);
  *phase = g_vblank.phase.load(std::memory_order_relaxed);
  return *period > 0 && *phase > 0;
#else
  (void)phase;
  (void)period;
  return false;
#endif
}

// outrun_present_on_refreshes (game frames only on a screen that isn't a whole multiple of 60 Hz): each
// game frame presented a set time before one of the screen's refreshes, through the present thread.
struct RefreshPace {
  double lead = 0;       // from a frame's moment to its GPU work done (in 0.5 ms steps)
  double submit = 0;     // the game thread's submit, from the frame's moment (smoothed)
  // Direct3D 12: the lead follows each frame's GPU work end (its timestamp) from its moment: up at once (by 2 ms
  // at most a frame) when one would have ended within 1 ms of its refresh, down every 2 s towards the most the
  // last 2 s needed. (Vulkan: no timestamps; the same from when the present thread had each frame's pixels in a
  // presenter buffer and its present call done, PresentQueue::paced_ends.)
  bool timed = false;
  double margin = 3.0;   // (the margin last used)
  double recent_hi = 0;  // (the most the lead needed in the last 2 s)
  uint32_t recent_n = 0;
  uint64_t raised = 0;
  double slot_moment[kFrames] = {};  // (each frame slot's last paced frame's moment)
  bool sticky_late = false;
  double sticky_at = 0;  // (a frame near the choice of two refreshes: the last choice, kept for 1 s)
  uint64_t frames = 0, close = 0, late = 0;
} g_rp;

// Whether outrun_present_on_refreshes applies now (Frame Rate 60 or a 60 Hz Display Refresh Rate).
bool refresh_pace_wanted() {
#if defined(_WIN32)
  // (Vulkan: with its present thread (gpu_native_vk_present_thread), which waits for each picture's GPU work,
  // copies it into a presenter buffer and presents it at its time; the lead follows when that was done
  // (PresentQueue::paced_ends). Without it pictures are presented on the game thread: as before.)
  if (!REXCVAR_GET(outrun_present_on_refreshes) || !g.out.presenter || (g_vulkan && !g_vk_async)) return false;
  // (Tearing: presents aren't held for a refresh at all. Off: V-Sync off, or tearing asked for.)
  if (rex::cvar::GetFlagByName("vsync") != "true" || rex::cvar::GetFlagByName("outrun_present_allow_tearing") == "true")
    return false;
  const double hz = display_refresh_hz();
  if (hz < 30.0) return false;
  const double r = hz / game_rate_hz();
  // (60, 120, 180, 240 Hz, and 59 or 119 as Windows may list a 59.94 Hz mode: as before)
  return !(std::lround(r) >= 1 && std::fabs(r - std::round(r)) < 0.025 * std::round(r));
#else
  return false;
#endif
}

// A paced frame's GPU work ended `s` ms after its moment (Direct3D 12 timestamps; game thread).
void refresh_pace_note_end(double s) {
  RefreshPace& R = g_rp;
  R.timed = true;
  const double need = std::max(1.0, s - R.margin + 1.0);
  R.recent_hi = std::max(R.recent_hi, need);
  if (need > R.lead) {
    R.lead = std::min(std::ceil(need * 2.0) / 2.0, R.lead + 2.0);
    ++R.raised;
  }
  if (++R.recent_n >= 120) {
    const double target = std::ceil(R.recent_hi * 2.0) / 2.0;
    if (target < R.lead - 0.75)  // (half the way, 1 ms at least)
      R.lead = std::max(target, R.lead - std::max(1.0, std::round(R.lead - target) / 2.0));
    R.recent_hi = 0;
    R.recent_n = 0;
  }
}

// The time to present a game frame whose moment (guest vblank) is `moment`, submitted at `submitted`.
double refresh_pace_time(double moment, double submitted) {
  const double now = now_ms();
  double phase = 0, period = 0;
  if (!refresh_grid(&phase, &period)) return now;
  RefreshPace& R = g_rp;
  const double cvar = REXCVAR_GET(gpu_native_refresh_margin_ms);
  const double margin = std::min(cvar > 0 ? cvar : std::clamp(period * 0.3, 1.5, 4.0), period * 0.6);
  const double anchor = phase - margin;
  // The lead: from the frame's moment to its GPU work done, less the margin but 1 ms (presented before its GPU
  // work is done, a picture is shown once it is); in 0.5 ms steps, so which refresh a frame gets doesn't wobble.
  R.margin = margin;
  const double sub = submitted - moment;
  if (sub >= 0 && sub < 20.0) R.submit = R.submit > 0 ? R.submit + (sub - R.submit) * 0.05 : sub;
  if (!R.timed) {  // (until GPU end times come, and on Vulkan)
    const double want = std::clamp(R.submit + g_interp.real_gpu_ms + 0.5 + (g_vulkan ? 2.0 : 0.0), 1.0, period);
    if (R.lead <= 0 || std::fabs(want - R.lead) > 0.75) R.lead = std::round(want * 2.0) / 2.0;
  }
  const double to = moment + R.lead;
  const double G = anchor + std::round((to - anchor) / period) * period;  // (the grid time nearest `to`)
  const double s = to - G;
  constexpr double kEps = 0.4;  // (ms either side of a grid time: either refresh would do)
  bool late;
  if (s < -kEps) {
    late = false;
  } else if (s > kEps) {
    late = true;
  } else {
    ++R.close;
    late = now - R.sticky_at < 1000.0 ? R.sticky_late : s > 0;
    R.sticky_late = late;
    R.sticky_at = now;
  }
  ++R.frames;
  const double at = late ? G + period : G;
  if (at < now) ++R.late;
  return at;
}

// gpu_native_refresh_log: where presents land between the screen's refreshes. Each frame is taken as
// shown on the first refresh after it was ready: presented and its GPU work done (Direct3D 12: the frame's
// end timestamp), plus 0.2 ms for the presenter's copy; a frame's hold is the refreshes until the next one's.
// With n frames over a span, held evenly, any w frames in a row hold floor(w x ratio) or ceil(w x ratio) refreshes (ratio = the
// refreshes a game frame); a run of 2-6 frames outside that is an uneven hold (the stutter).
struct RefreshLog {
  std::mutex mutex;
  double last_line = 0, last_summary = 0;
  double last_edge = 0;  // (the refresh the last present was shown on)
  uint32_t holds[8] = {};
  uint32_t nholds = 0;
  // Frames waiting for their present time and GPU end (Direct3D 12: its end timestamp), by g_rseq.
  struct Frame { uint64_t seq = 0; double t = 0, gpu = 0, moment = 0; } ring[64];
  uint64_t next = 0, latest = 0;
  // per second, and per summary
  uint32_t s_n = 0, s_close = 0, s_uneven = 0, s_pending = 0;
  uint64_t n = 0, close = 0, uneven = 0, pending = 0, hist[10] = {};
  double to_edge_lo = 1e9, to_edge_sum = 0, shown_sum = 0;  // (shown: from the frame's moment)
  uint64_t shown_n = 0;
} g_rlog;

// One frame, in order (under g_rlog.mutex): presented at `t`, ready to show at `ready`.
void refresh_account(double t, double ready, bool gpu_pending, double phase, double period, double moment) {
  RefreshLog& L = g_rlog;
  const double k = std::ceil((ready - phase) / period);
  const double edge_at = phase + k * period;
  const double to_edge = edge_at - ready;  // (0..period: how long before the refresh it was ready)
  const double ratio = 1000.0 / game_rate_hz() / period;  // (refreshes a game frame: only game frames are counted)
  bool uneven = false;
  const int64_t hold = L.last_edge > 0 ? int64_t(std::llround((edge_at - L.last_edge) / period)) : -1;
  if (hold >= 0 && hold < 16) {
    for (uint32_t i = 7; i > 0; --i) L.holds[i] = L.holds[i - 1];
    L.holds[0] = uint32_t(hold);
    L.nholds = std::min(L.nholds + 1, 8u);
    uint32_t sum = 0;
    for (uint32_t w = 1; w <= std::min(L.nholds, 6u); ++w) {
      sum += L.holds[w - 1];
      if (w >= 2 && (sum < uint32_t(std::floor(w * ratio + 1e-6)) || sum > uint32_t(std::ceil(w * ratio - 1e-6)))) uneven = true;
    }
    if (L.holds[0] == 0) uneven = true;  // (two frames on one refresh: the first never shown)
  } else {
    L.nholds = 0;
  }
  L.last_edge = edge_at;
  const bool close = to_edge < 1.0;
  ++L.n;
  ++L.s_n;
  L.close += close;
  L.s_close += close;
  L.uneven += uneven;
  L.s_uneven += uneven;
  L.pending += gpu_pending;
  L.s_pending += gpu_pending;
  ++L.hist[std::clamp(int(to_edge / period * 10.0), 0, 9)];
  L.to_edge_lo = std::min(L.to_edge_lo, to_edge);
  L.to_edge_sum += to_edge;
  if (moment > 0 && edge_at - moment < 100.0) {
    L.shown_sum += edge_at - moment;
    ++L.shown_n;
  }
  if (L.last_line <= 0) L.last_line = L.last_summary = t;
  if (t - L.last_line >= 1000.0) {
    REXKRNL_INFO("ORNATIVE refresh log: {} presents, {} ready within 1 ms of a refresh, {} uneven holds, {} GPU work not "
                 "done at the present ({}; screen {:.3f} Hz)",
                 L.s_n, L.s_close, L.s_uneven, L.s_pending,
                 g_refresh_pace_on ? "presented before refreshes" : "presented at once", 1000.0 / period);
    L.s_n = L.s_close = L.s_uneven = L.s_pending = 0;
    L.last_line = t;
  }
  if (t - L.last_summary >= 1000.0 * std::max(1, REXCVAR_GET(gpu_native_refresh_log)) && L.n) {
    std::string h;
    for (uint32_t i = 0; i < 10; ++i) h += fmt::format("{}{:.1f}", i ? " " : "", 100.0 * double(L.hist[i]) / double(L.n));
    REXKRNL_INFO("ORNATIVE refresh summary: {} presents over {:.0f} s; ready before the refresh: {:.2f} ms on average, "
                 "{:.2f} at least, {:.1f}% within 1 ms; uneven holds {} ({:.2f}%); GPU not done {:.1f}%; shown {:.2f} ms "
                 "after the frame's moment on average; per tenth of a refresh before it (%): {}; pacing {} (lead "
                 "{:.1f} ms, raised {} times, {} of {} frames near two refreshes, {} late)",
                 L.n, (t - L.last_summary) / 1000.0, L.to_edge_sum / double(L.n), L.to_edge_lo,
                 100.0 * double(L.close) / double(L.n), L.uneven, 100.0 * double(L.uneven) / double(L.n),
                 100.0 * double(L.pending) / double(L.n), L.shown_n ? L.shown_sum / double(L.shown_n) : 0.0, h,
                 g_refresh_pace_on ? "on" : "off", g_rp.lead, g_rp.raised, g_rp.close, g_rp.frames, g_rp.late);
    L.n = L.close = L.uneven = L.pending = 0;
    for (auto& v : L.hist) v = 0;
    L.to_edge_lo = 1e9;
    L.to_edge_sum = L.shown_sum = 0;
    L.shown_n = 0;
    L.last_summary = t;
    g_rp.close = g_rp.frames = g_rp.late = g_rp.raised = 0;
  }
}

// Frames whose present time and GPU end are both known, in order (under g_rlog.mutex). A frame never
// presented (dropped) or never timed is passed over once 32 later ones have come.
void refresh_flush() {
  RefreshLog& L = g_rlog;
  double phase = 0, period = 0;
  if (!refresh_grid(&phase, &period)) return;
#if OUTRUN_D3D12
  const bool gpu_known = !g_vulkan && g.timestamps;
#else
  const bool gpu_known = false;
#endif
  while (L.next && L.next <= L.latest) {
    RefreshLog::Frame& r = L.ring[L.next % 64];
    if (r.seq == L.next && r.t > 0 && (r.gpu > 0 || !gpu_known)) {
      const double ready = std::max(r.t, r.gpu) + 0.2;
      refresh_account(r.t, ready, r.gpu > r.t, phase, period, r.moment);
    } else if (L.latest - L.next < 32) {
      break;
    }
    ++L.next;
  }
}
RefreshLog::Frame& refresh_frame(uint64_t seq) {
  RefreshLog& L = g_rlog;
  RefreshLog::Frame& r = L.ring[seq % 64];
  if (r.seq != seq) r = {seq, 0, 0};
  if (!L.next) L.next = seq;
  L.latest = std::max(L.latest, seq);
  return r;
}
void refresh_note_present(uint64_t seq, double t, double moment) {
  refresh_follow();  // (followed for the log)
  std::lock_guard<std::mutex> lock(g_rlog.mutex);
  RefreshLog::Frame& r = refresh_frame(seq);
  r.t = t;
  r.moment = moment;
  refresh_flush();
}
void refresh_note_gpu(uint64_t seq, double gpu_end) {
  if (!seq || gpu_end <= 0) return;
  std::lock_guard<std::mutex> lock(g_rlog.mutex);
  refresh_frame(seq).gpu = gpu_end;
  refresh_flush();
}

// Most pictures a game frame: gpu_native_interp_max_pictures (8: 480 a second); Vulkan 2 (each
// picture comes back through system memory, native_vk_output.h, and needs a staging slot).
// 0.9.3b's pacing (Interp::calm, interp_park, Unlimited's 2 s steps): kept where the in-between pictures cost
// the game thread most on a slow CPU (the Linux build and the Steam Deck, Proton), or by the setting.
bool interp_legacy_pacing() {
#if defined(_WIN32)
  static const bool platform = outrun::graphics_api::RunningUnderWine() || outrun::graphics_api::SteamDeckEnvironment();
#else
  static const bool platform = true;
#endif
  return platform || REXCVAR_GET(gpu_native_interp_legacy_pacing);
}

uint32_t unlimited_cap();
bool unlimited_good(uint32_t n);
void interp_unlimited_steady();

uint32_t interp_most_pictures() {
  if (g_vulkan) return 2u;
  return uint32_t(std::clamp(REXCVAR_GET(gpu_native_interp_max_pictures), 2, int(Interp::kSubMax)));
}

// What Frame Rate (outrun_frame_rate) asks for now, set in g_interp (mode, pictures a frame, grid);
// returns the most pictures a game frame (1: none blended, as at 60). The SDK presenter presents with
// sync interval 0 (no V-Sync setting in this port: windowed, Windows' compositor shows the newest
// picture at each refresh; fullscreen tears where the screen has no variable refresh), so a rate
// above the screen's is drawn but not all of it seen.
uint32_t interp_mode() {
  Interp& I = g_interp;
  I.target_hz = 60;
  if (I.failed || !g.out.presenter) return 1;
  const int setting = REXCVAR_GET(outrun_frame_rate);
  if (setting != 0 && setting != 1 && setting <= 60) return 1;
  const double refresh = display_refresh_hz();
  const double game = game_rate_hz();
  const uint32_t most = interp_most_pictures();
  // Unlimited outside 0.9.3b's pacing: its rate settled by interp_unlimited_steady, up to the screen's
  // refresh; at the top (as many pictures a frame as the refresh needs) timed as Display Refresh Rate, on
  // the screen's refreshes (a 90 Hz or faster screen; on a 60 or 75 Hz one 120 a second as before).
  const bool steady = setting == 0 && !interp_legacy_pacing();
  const uint32_t unl_cap = unlimited_cap();
  const uint32_t unl = steady ? std::clamp(I.unlimited_n, 2u, std::min(most, unl_cap)) : 0;
  // (Not Vulkan: one blended picture a frame there, too few for a 100 Hz screen's refreshes; evenly spaced.)
  const bool unl_display =
      steady && unl == unl_cap && refresh >= 90.0 && !g_vulkan && REXCVAR_GET(outrun_test_screen_hz) <= 0;
  // Display Refresh Rate, or a rate the screen's own (within 3%): on its refreshes.
  const bool display = setting == 1 || unl_display || (setting > 1 && std::fabs(setting - refresh) < refresh * 0.03);
  bool want_vblank = false;
  uint32_t pictures = 1;
  if (steady && !unl_display) {
    I.mode = Interp::kEven;
    I.vblank_grid = false;
    I.frame_n = unl;
    I.target_hz = game * I.frame_n;
    pictures = I.frame_n;
  } else if (setting == 0 && !steady) {  // Unlimited (0.9.3b's pacing): as many as fit (adapted, interp_adapt)
    I.mode = Interp::kEven;
    I.vblank_grid = false;
    I.frame_n = std::clamp(I.unlimited_n, 2u, most);
    I.target_hz = game * I.frame_n;
    pictures = I.frame_n;
  } else {
    const double rate = std::min(display ? refresh : double(setting), game * most);
    if (rate < game * 1.1) {  // (a 60 Hz screen at Display Refresh Rate: nothing to add)
#if defined(_WIN32)
      // (Still followed for outrun_present_on_refreshes or its log: a 62 Hz screen, say.)
      g_vblank.wanted.store(refresh_pace_wanted() || REXCVAR_GET(gpu_native_refresh_log) > 0, std::memory_order_relaxed);
#endif
      return 1;
    }
    I.target_hz = rate;
    const double ratio = rate / game;
    const uint32_t n = uint32_t(std::lround(ratio));
#if defined(_WIN32)
    if (display && REXCVAR_GET(gpu_native_interp_follow_vblank)) {
      // On the screen's refreshes. A whole multiple of the game's rate (a 120/180/240 Hz screen):
      // snapped, n a frame. Otherwise mapped onto them (a 100 or 144 Hz screen).
      want_vblank = true;
      std::call_once(g_vblank.started, [] { std::thread(vblank_thread_main).detach(); });
      const double period = g_vblank.period.load(std::memory_order_relaxed);
      if (period > 0 && 1000.0 / period <= game * most * 1.01) {
        I.vblank_grid = true;
        I.step_ms = period;
        I.grid_anchor = g_vblank.phase.load(std::memory_order_relaxed) + period * REXCVAR_GET(gpu_native_interp_vblank_phase);
        const double r = 1000.0 / period / game;
        if (std::fabs(r - std::round(r)) < 0.002 * r && std::lround(r) >= 2) {
          I.mode = Interp::kSnapped;
          I.frame_n = uint32_t(std::lround(r));
        } else {
          I.mode = Interp::kMapped;
        }
        I.target_hz = 1000.0 / period;
        pictures = uint32_t(std::ceil(1000.0 / game / period - 1e-6));
      } else {
        I.vblank_grid = false;
      }
    }
#endif
    if (!want_vblank || !I.vblank_grid) {
      I.vblank_grid = false;
      if (std::fabs(ratio - n) < 0.01 * ratio && n >= 2) {  // 120, 180, 240 (a whole multiple)
        I.mode = Interp::kEven;
        I.frame_n = std::min(n, most);
        pictures = I.frame_n;
      } else {  // 90, 144, 165, 100 ...: mapped onto a grid of 1 / rate
        I.mode = Interp::kMapped;
        I.step_ms = 1000.0 / rate;
        I.grid_anchor = 0;
        pictures = uint32_t(std::ceil(ratio - 1e-6));
      }
    }
  }
#if defined(_WIN32)
  g_vblank.wanted.store(want_vblank, std::memory_order_relaxed);
#endif
  return std::clamp(pictures, 2u, most);
}

// The grid's first time at or after t, and its time nearest t.
double grid_at_or_after(double t) {
  const Interp& I = g_interp;
  return I.grid_anchor + std::ceil((t - I.grid_anchor) / I.step_ms - 1e-6) * I.step_ms;
}
double grid_nearest(double t) {
  const Interp& I = g_interp;
  return I.grid_anchor + std::round((t - I.grid_anchor) / I.step_ms) * I.step_ms;
}

// This frame's pictures in time order: each picture's time and blend amount (alpha 1: the real frame);
// at most `replays` blended ones (the CPU / GPU budget). `blend` false (held: loading, no step, a late
// frame...): the real one only, at the time it maps to (the picture times stay even). Returns how
// many (at least 1); keeps the window for the next frame.
// Keep cadence, over the budget: which `keep` of a frame's `ok` times (blend amounts `alpha`, rising)
// get blended pictures, each other time showing the next one made after it (the real frame, 1, after
// the last): the choice that shows the least of the game's time too early (the sum of the amounts
// shown), and on a tie the earlier times, so the real frame covers the later ones.
void interp_pick_kept(const float* alpha, uint32_t ok, uint32_t keep, bool* kept) {
  if (keep == 0 || ok == 0) return;
  keep = std::min({keep, ok, Interp::kSubMax});
  // best[c][j]: the least sum over times 0..j with c kept, the last at j; from[c][j]: the one before.
  float best[Interp::kSubMax + 1][64];
  uint8_t from[Interp::kSubMax + 1][64];
  for (uint32_t j = 0; j < ok; ++j) best[1][j] = float(j + 1) * alpha[j];
  for (uint32_t c = 2; c <= keep; ++c)
    for (uint32_t j = c - 1; j < ok; ++j) {
      best[c][j] = 1e30f;
      for (uint32_t p = c - 2; p < j; ++p) {
        const float v = best[c - 1][p] + float(j - p) * alpha[j];
        if (v < best[c][j] - 1e-5f) {
          best[c][j] = v;
          from[c][j] = uint8_t(p);
        }
      }
    }
  uint32_t last = keep - 1;
  float lo = 1e30f;
  for (uint32_t j = keep - 1; j < ok; ++j) {
    const float v = best[keep][j] + float(ok - 1 - j);
    if (v < lo - 1e-5f) {
      lo = v;
      last = j;
    }
  }
  for (uint32_t c = keep; c >= 1; --c) {
    kept[last] = true;
    if (c > 1) last = from[c][last];
  }
}

uint32_t interp_schedule(double moment, bool blend, uint32_t replays, Interp::Picture* pics) {
  Interp& I = g_interp;
  const double P = 1000.0 / game_rate_hz();
  const double now = now_ms();
  // (A frame after a gap, or the first: its window is one frame long.)
  const bool joined = I.last_moment > 0 && moment - I.last_moment > P * 0.4 && moment - I.last_moment < P * 3.0;
  const double prev_moment = joined ? I.last_moment : moment - P;
  I.last_moment = moment;
  // (gpu_native_interp_extrapolate, an experiment: the pictures after the newest frame instead.)
  const bool extrapolate = REXCVAR_GET(gpu_native_interp_extrapolate);
  // Keep cadence: every time of this frame still ahead gets a picture (below). Not with Vulkan's
  // older hand-off without the present thread (a readback is presented once there).
  const bool cadence = !extrapolate && REXCVAR_GET(gpu_native_interp_keep_cadence) && (!g_vulkan || g_vk_async);
  struct Slot { double at; float alpha; };
  Slot slots[64];
  uint32_t count = 0;
  double end = -1;     // the real picture's time (kMapped: -1 if no grid time lands on it)
  double latency = 0;  // from the moment to when the game as it was then is shown
  switch (I.mode) {
    case Interp::kEven: {
      const uint32_t n = I.frame_n;
      if (extrapolate) {  // (the real picture first, the rest carried forward a 1/n of a frame each)
        end = std::max(moment + I.lead_ms, I.window_end + 0.05);
        for (uint32_t i = 1; i < n; ++i) slots[count++] = {end + P * i / n, 1.0f + float(i) / float(n)};
        latency = I.lead_ms;
        break;
      }
      end = moment + P * (n - 1) / n + I.lead_ms;
      const double start = joined && I.window_end > 0 && end - I.window_end > P * 0.4 && end - I.window_end < P * 3.0
                               ? I.window_end : end - P;
      for (uint32_t i = 1; i < n; ++i) slots[count++] = {start + (end - start) * i / n, float(i) / float(n)};
      latency = end - moment;
      break;
    }
    case Interp::kSnapped: {
      const uint32_t n = I.frame_n;
      if (extrapolate) {
        end = grid_at_or_after(std::max(moment + I.lead_ms, I.window_end + I.step_ms * 0.5));
        for (uint32_t i = 1; i < n; ++i) slots[count++] = {end + I.step_ms * i, 1.0f + float(i) / float(n)};
        latency = end - moment;
        break;
      }
      const double want = moment + P * (n - 1) / n + I.lead_ms;
      // Keep the last frame's spacing (n refreshes on) while that isn't too early or over a refresh
      // late for this frame; otherwise snap anew (the moments moved).
      const double cand = I.window_end > 0 ? grid_nearest(I.window_end + n * I.step_ms) : 0;
      end = joined && cand >= want - 0.25 * I.step_ms && cand <= want + I.step_ms * 1.25 ? cand : grid_at_or_after(want);
      const double start = joined && I.window_end > 0 && end - I.window_end > P * 0.4 && end - I.window_end < P * 3.0
                               ? grid_nearest(I.window_end) : end - n * I.step_ms;
      for (double t = start + I.step_ms; t < end - I.step_ms * 0.5 && count < 63; t += I.step_ms)
        slots[count++] = {t, float((t - start) / (end - start))};
      latency = end - moment;
      break;
    }
    case Interp::kMapped: {
      // Grid times in (last moment, moment] + D, each showing the game D earlier. D = a frame + the
      // lead: the earliest is due at least the lead after this frame came.
      const double D = extrapolate ? I.lead_ms : P + I.lead_ms;
      const double to = moment + D;
      latency = D;
      if (extrapolate && blend) {  // grid times in [moment, moment + a frame) + D, carried forward
        const double from = std::max(to, I.window_end + I.step_ms * 0.5);
        for (double t = grid_at_or_after(from); t < to + P - 1e-6 && count < 63; t += I.step_ms) {
          const float alpha = float(1.0 + std::clamp((t - D - moment) / P, 0.0, 0.99));
          if (alpha <= 1.03f && end < 0) end = t;  // (shown as the real frame)
          else slots[count++] = {t, alpha};
        }
        break;
      }
      if (!blend) {
        end = grid_at_or_after(std::max(to, I.window_end + I.step_ms * 0.5));
        if (cadence)  // (the grid times before it: the real frame on them too, below)
          for (double t = grid_at_or_after(std::max(prev_moment + D + 0.01, I.window_end + I.step_ms * 0.5));
               t < end - I.step_ms * 0.5 && count < 63; t += I.step_ms)
            slots[count++] = {t, 1.0f};
        break;
      }
      // (Half a step past the last picture: the screen's grid moves a little as it is followed.)
      const double from = std::max(prev_moment + D + 0.01, I.window_end + I.step_ms * 0.5);
      for (double t = grid_at_or_after(from); t <= to + 1e-6 && count < 63; t += I.step_ms) {
        const float alpha = float(std::clamp((t - D - prev_moment) / (moment - prev_moment), 0.0, 1.0));
        if (alpha >= 0.97f) {  // (all but the real frame: shown as it)
          end = t;
          break;
        }
        slots[count++] = {t, alpha};
      }
      break;
    }
  }
  // Blended pictures: only those still ahead, at most `replays` (spread evenly when fewer; with keep
  // cadence, interp_pick_kept).
  uint32_t n = 0;
  uint32_t idx[64];
  uint32_t ok = 0;
  for (uint32_t i = 0; i < count; ++i) {
    if (slots[i].at < now + 0.3) {
      if (blend) ++I.pics_skipped_late;
      continue;
    }
    idx[ok++] = i;
  }
  bool kept[64] = {};
  if (blend) {
    const uint32_t keep = std::min({ok, replays, Interp::kSubMax});
    I.pics_trimmed += ok - keep;
    if (keep == ok) {
      for (uint32_t j = 0; j < ok; ++j) kept[j] = true;
    } else if (cadence) {
      float alpha[64];
      for (uint32_t j = 0; j < ok; ++j) alpha[j] = slots[idx[j]].alpha;
      interp_pick_kept(alpha, ok, keep, kept);
    } else {
      for (uint32_t j = 0; j < keep; ++j) kept[((2 * j + 1) * ok) / (2 * keep)] = true;
    }
  }
  // Keep cadence (GoldenEye's fix, December 2026): a time still ahead without a blended picture (the
  // frame held, a cut, the menus, loading, paused, or over the budget) shows the next picture made
  // after it again, the game's frame after the last one: a picture at every time the rate asks for,
  // never an older one after a newer. Without it the time was left empty, so a VRR screen refreshed
  // late (a game frame on screen for two or three times its share) and a fixed one showed the frame
  // before for one more refresh. (No GPU work: a picture presented again.)
  uint32_t filled = 0;
  for (uint32_t j = 0; j < ok && n + 2 < Interp::kPicMax; ++j) {
    const Slot& s = slots[idx[j]];
    if (kept[j]) {
      pics[n++] = {s.at, s.alpha, 0, false};
    } else if (cadence) {
      pics[n++] = {s.at, s.alpha, 0, false, 0, true};
      ++filled;
    }
  }
  if (end < 0 && n > 0 && pics[n - 1].fill) {  // (kMapped: no time of the real frame's own; the last time shows it)
    pics[n - 1] = {pics[n - 1].at, 1.0f, 0, true};
    --filled;
  }
  I.pics_filled += filled;
  if (end < 0 && n == 0)  // (nothing else this frame: the real one at the next free time)
    end = I.mode == Interp::kEven ? std::max(now + 0.3, I.window_end + 0.5)
                                  : grid_at_or_after(std::max(now + 0.3, I.window_end + I.step_ms * 0.5));
  if (end >= 0) pics[n++] = {end, 1.0f, 0, true};
  if (extrapolate)  // (the real picture comes first then: time order)
    std::stable_sort(pics, pics + n, [](const Interp::Picture& a, const Interp::Picture& b) { return a.at < b.at; });
  I.window_end = pics[n - 1].at;
  // (Never before a picture already queued: the present thread shows them in order.)
  for (uint32_t i = 0; i < n; ++i) {
    if (pics[i].at < I.last_scheduled + 0.05) pics[i].at = I.last_scheduled + 0.05;
    I.last_scheduled = pics[i].at;
  }
  I.latency_sum += latency;
  return n;
}

// A GPU timestamp of the game's queue (Plume's nanoseconds, Direct3D 12) on now_ms()'s clock
// (ID3D12CommandQueue::GetClockCalibration, taken again every second). 0 if unknown.
double gpu_ns_to_ms(uint64_t ns) {
#if OUTRUN_D3D12
  static double cal_ns = 0, cal_ms = 0, cal_at = 0;
  const double now = now_ms();
  if (!g_vulkan && (cal_at == 0 || now - cal_at > 1000.0)) {
    ID3D12CommandQueue* q = static_cast<D3D12CommandQueue*>(g.queue.get())->d3d;
    UINT64 freq = 0, gpu = 0, cpu = 0;
    LARGE_INTEGER qf;
    QueryPerformanceFrequency(&qf);
    if (SUCCEEDED(q->GetTimestampFrequency(&freq)) && freq && SUCCEEDED(q->GetClockCalibration(&gpu, &cpu))) {
      cal_ns = double(gpu) / double(freq) * 1e9;  // (as Plume's queryResults)
      cal_ms = double(cpu) * 1000.0 / double(qf.QuadPart);
      cal_at = now;
    }
  }
  return cal_at > 0 ? cal_ms + (double(ns) - cal_ns) / 1e6 : 0.0;
#else
  (void)ns;
  return 0.0;
#endif
}

// A picture's GPU work ended at `end_ns` (its timestamp); it was due at `due` with the slot's lead
// then: the lead it needed (its end less its time without the lead), kept for interp_adapt.
void interp_note_need(uint64_t end_ns, double due) {
  Interp& I = g_interp;
  if (due <= 0) return;
  const double end = gpu_ns_to_ms(end_ns);
  if (end <= 0) return;
  const double need = end - due + I.due_lead[g.slot];
  if (need < -50.0 || need > 100.0) return;  // (a clock jump)
  I.needs.add(need);
}

// Unlimited's rates (outside 0.9.3b's pacing): n pictures a game frame, from 2 up to the screen's refresh (with
// V-Sync on more is never seen); on a screen at a whole multiple of the game's rate only an n that divides it
// evenly (60n a divisor or a multiple of the refresh: 120 or 240 on a 240 Hz screen, not 180), so every game
// frame gets the same number of refreshes.
uint32_t unlimited_cap() {
  const double r = unlimited_screen_hz() / game_rate_hz();
  return std::clamp(uint32_t(std::ceil(r - 0.03)), 2u, interp_most_pictures());
}
// (Pictures a second Unlimited shows at n a frame: the screen's refresh at the top.)
double unlimited_rate(uint32_t n) {
  const double hz = unlimited_screen_hz();
  return n >= unlimited_cap() && hz >= 90.0 ? std::min(hz, game_rate_hz() * n) : game_rate_hz() * n;
}
bool unlimited_good(uint32_t n) {
  const double r = unlimited_screen_hz() / game_rate_hz();
  const long m = std::lround(r);
  if (m < 2 || std::fabs(r - double(m)) > 0.01 * r) return true;  // (100, 144, 165 Hz: any n)
  return m % long(n) == 0 || long(n) % m == 0;
}

// Unlimited settles on one rate it can hold (outside 0.9.3b's pacing): every second it looks at how many
// in-between pictures the frames that blended had room for (Interp::fit). Down at once to the next even rate
// that fitted when over 5% of the last second's frames had no room for the current one, or on other trouble
// (the GPU still busy, the presenter dropping pictures, the lead too long); that rate is then not tried again
// for 30 s (twice as long each time it fails again within a minute of coming back, 4 minutes at most). Up only
// after 10 s (3 s the first time) in which 99.5% of the frames had room for the next even rate and nothing went
// wrong. A load-length frame or held frames don't count (they never blend).
void interp_unlimited_steady() {
  Interp& I = g_interp;
  const uint32_t cap = unlimited_cap();
  ++I.unl_since;
  uint32_t n = std::clamp(I.unlimited_n, 2u, cap);
  if (!unlimited_good(n)) {  // (the screen changed: the next even rate down)
    while (n > 2 && !unlimited_good(n)) --n;
    I.unlimited_n = n;
    I.unl_since = 0;
  }
  I.unlimited_n = n;
  if (++I.adapt_frames < 60) return;
  // (Pictures the present thread dropped, behind: the presenter can't show more a second. Not counted in a
  // test at another screen's refresh, outrun_test_screen_hz: this screen's presenter can't show that many.)
  const uint64_t dropped = g_pq.dropped_total.load(std::memory_order_relaxed);
  if (dropped - I.adapt_dropped > 3 && REXCVAR_GET(outrun_test_screen_hz) <= 0) I.adapt_bad += 3;
  I.adapt_dropped = dropped;
  const bool trouble = I.adapt_bad > 2;
  I.unl_trouble = (I.unl_trouble << 1) | (trouble ? 1u : 0u);
  I.adapt_frames = I.adapt_bad = 0;
  // (Of the last `frames` frames that blended: how many had room for fewer than k in-between pictures.)
  auto short_of = [&](uint32_t k, uint32_t frames) {
    const uint32_t m = std::min({frames, I.fit_count, Interp::kFitN});
    uint32_t c = 0;
    for (uint32_t i = 0; i < m; ++i)
      if (I.fit[(I.fit_pos + Interp::kFitN - 1 - i) % Interp::kFitN] < k) ++c;
    return std::pair<uint32_t, uint32_t>(c, m);
  };
  const double now = now_ms();
  const auto [miss, seen] = short_of(n - 1, 60);
  if (n > 2 && (trouble || (seen >= 30 && miss * 20 > seen))) {
    uint32_t to = n - 1;
    for (; to > 2; --to) {
      if (!unlimited_good(to)) continue;
      const auto [m2, s2] = short_of(to - 1, 120);
      if (m2 * 50 <= s2) break;  // (room in 98% of the last 2 s)
    }
    double& hold = I.unl_hold_ms[n];
    hold = I.unl_up_at[n] > 0 && now - I.unl_up_at[n] < 60000.0 && hold > 0 ? std::min(hold * 2.0, 240000.0) : 30000.0;
    I.unl_hold_until[n] = now + hold;
    REXKRNL_INFO("ORNATIVE frame rate: Unlimited down to {:.0f} pictures a second ({} of the last {} frames had no "
                 "room for {} a second{}); {:.0f} again in {:.0f} s at the earliest (at {})",
                 unlimited_rate(to), miss, seen, unlimited_rate(n), trouble ? ", or the GPU or presenter fell behind" : "",
                 unlimited_rate(n), hold / 1000.0, outrun::player_log::Where());
    I.unlimited_n = to;
    I.unl_since = 0;
    return;
  }
  uint32_t up = n + 1;
  while (up <= cap && !unlimited_good(up)) ++up;
  const uint64_t wait = I.unl_ups == 0 ? 180 : 600;
  if (up > cap || I.unl_since < wait || (I.unl_trouble & 0x3FF) || now < I.unl_hold_until[up]) return;
  const auto [m3, s3] = short_of(up - 1, uint32_t(std::min<uint64_t>(I.unl_since, Interp::kFitN)));
  if (s3 < wait / 2 || m3 * 200 > s3) return;  // (room in 99.5% of them)
  REXKRNL_INFO("ORNATIVE frame rate: Unlimited up to {:.0f} pictures a second (room in {} of the last {} frames)",
               unlimited_rate(up), s3 - m3, s3);
  I.unlimited_n = up;
  I.unl_up_at[up] = now;
  I.unl_since = 0;
  ++I.unl_ups;
}

// Once a frame: the lead (a frame's moment to its first picture): the lead that covered
// gpu_native_interp_lead_pct of the last pictures (Direct3D 12: from their GPU timestamps; Vulkan:
// when the present thread had each copied out of system memory), plus 0.5 ms for the presenter's own
// work (up at once, down a fifth of the way at a time). A picture past it is shown a little late (its
// present waits on the GPU), which costs far less than a longer lead for every picture. With the
// percentage 0, the lead follows how many pictures came
// before their GPU work was done (the present thread checks each): over 1% of 600 pictures, a
// little more; at most 1 in 1200, a little less (down to the measured GPU and CPU work). A rare late
// picture (the GPU held up by something else) shows only a moment late, so it isn't chased.
// Unlimited's pictures a frame follow what fits.
void interp_adapt() {
  Interp& I = g_interp;
  const double fixed = REXCVAR_GET(gpu_native_interp_lead_ms);
  // (Vulkan: the present thread also copies each picture out of system memory before its time.)
  const double floor = std::clamp(I.real_gpu_ms + I.replay_gpu_ms + I.per_sub_ms + 0.75 + (g_vulkan ? 2.0 : 0.0), 1.5, 10.0);
  const uint64_t late = g_pq.gpu_late.load(std::memory_order_relaxed);
  const uint64_t shown = g_pictures.load(std::memory_order_relaxed);
  const double pct = REXCVAR_GET(gpu_native_interp_lead_pct);
  if (g_vulkan) {  // (the present thread's measures: PresentQueue::needs)
    std::lock_guard<std::mutex> lock(g_pq.mutex);
    for (const float v : g_pq.needs) I.needs.add(v);
    g_pq.needs.clear();
  }
  if (pct > 0 && (g_vulkan || I.gpu_times)) {
    if (I.needs.n >= 120 && I.needs.fresh >= 120) {
      I.needs.fresh = 0;
      const double want = std::clamp(I.needs.pct(std::min(pct, 100.0)) + 0.5, 1.0, 12.0);
      I.lead_ms = want > I.lead_ms ? want : I.lead_ms + (want - I.lead_ms) * 0.2;
      if (want > 1000.0 / game_rate_hz() * 0.6) ++I.adapt_bad;  // (Unlimited: the GPU is behind)
    }
    I.lead_shown0 = shown;
    I.late_seen = late;
  } else if (I.lead_shown0 == 0 || shown < I.lead_shown0) {
    I.lead_shown0 = shown;
    I.late_seen = late;
  } else if (shown - I.lead_shown0 >= 600) {
    const uint64_t l = late - I.late_seen;
    if (l > 6) {
      I.lead_ms = std::min(I.lead_ms + 0.5 * double(std::min<uint64_t>(l / 6, 4)), 12.0);
      I.lead_ok = 0;
      ++I.adapt_bad;
    } else if (l <= 1 && ++I.lead_ok >= 2) {  // (faster from far above the floor: after a stall)
      I.lead_ms = std::max(floor, I.lead_ms - std::max(0.25, (I.lead_ms - floor) * 0.2));
      I.lead_ok = 1;
    } else if (l > 1) {
      I.lead_ok = 0;
    }
    I.lead_shown0 = shown;
    I.late_seen = late;
  }
  if (I.lead_ms < floor && (pct <= 0 || (!g_vulkan && !I.gpu_times))) I.lead_ms = floor;
  if (fixed > 0) I.lead_ms = fixed;
  if (REXCVAR_GET(outrun_frame_rate) == 0 && !interp_legacy_pacing()) {
    interp_unlimited_steady();
    return;
  }
  // Unlimited (0.9.3b's pacing): one more picture a frame after 2 s without trouble if the GPU and the game
  // thread have room for it; one fewer at once on trouble (the GPU still busy, pictures over the budget or late).
  if (REXCVAR_GET(outrun_frame_rate) == 0 && I.mode == Interp::kEven) {
    const double P = 1000.0 / game_rate_hz();
    const uint32_t most = interp_most_pictures();
    if (++I.adapt_frames >= 60) {
      // (Pictures the present thread dropped, behind: the presenter can't show more a second.)
      const uint64_t dropped = g_pq.dropped_total.load(std::memory_order_relaxed);
      if (dropped - I.adapt_dropped > 3) I.adapt_bad += 3;
      I.adapt_dropped = dropped;
      ++I.unlimited_failed_age;
      if (I.adapt_bad > 2 && I.unlimited_n > 2) {
        I.unlimited_failed = I.unlimited_n;
        I.unlimited_failed_age = 0;
        --I.unlimited_n;
        I.adapt_good = 0;
      } else if (I.adapt_bad == 0 && ++I.adapt_good >= 2 && I.unlimited_n < most &&
                 (I.unlimited_n + 1 < I.unlimited_failed || I.unlimited_failed_age >= 30) &&  // (30 s before a retry)
                 I.real_gpu_ms + I.replay_gpu_ms * I.unlimited_n < P * 0.7 &&
                 I.work_ms + I.pair_ms + I.per_sub_ms * I.unlimited_n < 9.0) {
        ++I.unlimited_n;
        I.adapt_good = 0;
      } else if (I.adapt_bad) {
        I.adapt_good = 0;
      }
      I.adapt_frames = I.adapt_bad = 0;
    }
  }
}

// Its lists, constant buffer and timestamps, made the first time it's wanted.
bool interp_ensure() {
  Interp& I = g_interp;
  if (I.ready) return true;
  if (I.failed) return false;
  bool made = true;
  for (uint32_t i = 0; i < kFrames; ++i)
    for (uint32_t s = 0; s < Interp::kSubMax; ++s) {
      I.lists[i][s] = g.queue->createCommandList();
      hang_name_list(I.lists[i][s].get(), L"OutRun in-between picture " + std::to_wstring(i) + L"." + std::to_wstring(s));
      I.fences[i][s] = g.device->createCommandFence();
      made = made && I.lists[i][s] && I.fences[i][s];
    }
  I.consts = g.device->createBuffer(RenderBufferDesc::UploadBuffer(kInterpConsts * kFrames * Interp::kSubMax,
      g_vulkan ? RenderBufferFlag::DEVICE_ADDRESSABLE : RenderBufferFlag::NONE));
  I.consts_ptr = I.consts ? static_cast<uint8_t*>(I.consts->map()) : nullptr;
  if (!g_vulkan) I.gpu_times = g.device->createQueryPool(kFrames * Interp::kSubMax * 2);
  if (!made || !I.consts_ptr || !g.out.presenter) {
    I.failed = true;
    REXKRNL_WARN("ORNATIVE frame rate: could not make its buffers; staying at 60");
    return false;
  }
  I.ready = true;
  REXKRNL_INFO("ORNATIVE frame rate: blending ready");
  return true;
}

// Enough shared frames (Direct3D 12) or readback buffers (Vulkan) for `pictures` a frame (made as
// needed, kept): a frame's own, the last frame's still queued, the one being shown. False if too few
// could be made (Frame Rate stays at 60).
bool interp_ensure_frames(uint32_t pictures) {
  const uint32_t cap = g_vulkan ? Native::Out::kVkOutMax : Native::Out::kOutMax;
  const uint32_t want = std::min(cap, pictures * 2 + 3);
  if (g.out.count >= want) return true;
  if (g_blend.handed) blend_join(0);  // (the blend thread picks among them)
  const uint32_t had = g.out.count;
#if OUTRUN_D3D12
  if (g_vulkan) make_vk_readbacks(want);
  else make_shared_frames(want);
#else
  make_vk_readbacks(want);
#endif
  if (g.out.count != had) REXKRNL_INFO("ORNATIVE frame rate: {} shared frames", g.out.count);
  return g.out.count >= std::min(want, pictures + 3);
}

// After each frame: its draws become the ones the next frame pairs with (the blend thread did that if it
// had the frame: `moved`); lines every 600 frames.
void interp_frame_done(bool moved) {
  Interp& I = g_interp;
  if (!moved) {
    I.written.clear();
    if (!I.on) return;
    I.prev = std::move(I.cur);
    I.cur.clear();
    I.prev_ok = true;
  }
  if (++I.frames % 600 == 0) {
    if (BlendThread& B = g_blend; B.jobs || B.waits) {
      REXKRNL_INFO("ORNATIVE frame rate: blend thread {:.2f} ms a frame (most {:.2f}) for {} frames, {} cut short by "
                   "the next frame's present ({} replays abandoned), {} pictures too late to make, {} left out with the "
                   "GPU or presenter behind (a submit held {:.2f} ms at most); the game thread waited for it {} times, "
                   "{:.3f} ms at most{}",
                   B.jobs ? B.busy_sum / B.jobs : 0.0, B.busy_max, B.jobs, B.cut_short, B.abandoned, B.late, B.behind,
                   B.submit_max, B.waits, B.wait_max,
#if OUTRUN_D3D12
                   g_replay_states.unknown ? fmt::format("; {} replay barriers on resources not kept", g_replay_states.unknown) :
#endif
                   std::string());
      B.busy_sum = B.busy_max = B.wait_sum = B.wait_max = 0;
      B.jobs = B.cut_short = B.abandoned = B.waits = B.late = B.behind = 0;
      B.submit_max = 0;
    }
    if (REXCVAR_GET(gpu_native_interp_debug_near) > 0) {
      std::string h;
      for (int k = 1; k < 10; ++k) h += fmt::format(" {}{}:{}", k, k == 9 ? "+" : "", g_near_jump_hist[k]);
      REXKRNL_INFO("ORNATIVE interp near: {} draws blended between places far apart; {} spun (blended in place, newer "
                   "axes); frames whose near jumped draws sat N px off the blend (px:frames):{}", g_near_bad, g_near_spun, h);
      g_near_bad = 0;
      g_near_spun = 0;
      g_near_guard_logs = 0;
      for (auto& v : g_near_jump_hist) v = 0;
      std::string sh;
      for (int k = 0; k < 8; ++k) sh += fmt::format(" {}{}:{}", k == 7 ? ">" : "<", 2 << std::min(k, 6), g_near_spun_hist[k]);
      REXKRNL_INFO("ORNATIVE interp near: spun pairs' moves (px:pairs):{}", sh);
      for (auto& v : g_near_spun_hist) v = 0;
    }
    REXKRNL_INFO("ORNATIVE interp: {} of {} frames had blended pictures ({} cuts, {} not replayable, {} held: loading "
                 "or late, {} GPU busy, {} no game step, {} frames trimmed to the CPU/GPU budget); draws {} a frame, "
                 "{:.1f}% paired, {:.1f}% blended, {:.1f}% jumped; replay {:.2f} ms a frame on the CPU, pairing {:.3f} "
                 "ms; game thread {:.2f} ms a frame (most {:.2f}; {:.2f} before its first draw, least {:.2f}); blended "
                 "constants {:.2f} MB a picture at most{}",
                 I.shown, 600, I.cuts, I.bad, I.held, I.busy, I.still, I.trimmed, I.draws / 600,
                 I.draws ? 100.0 * I.paired / I.draws : 0.0, I.draws ? 100.0 * I.blended / I.draws : 0.0,
                 I.draws ? 100.0 * I.jumped / I.draws : 0.0, I.shown ? I.replay_ms / I.shown : 0.0, I.pair_sum / 600.0,
                 I.work_sum / 600.0, I.work_max, I.gap_n ? I.gap_sum / I.gap_n : 0.0, I.gap_n ? I.gap_lo : 0.0,
                 g_interp_consts_most / 1048576.0,
                 I.overflow ? fmt::format(", {} pictures over the constants part", I.overflow) : std::string());
    {  // pictures made and shown, and their timing
      static double last_t = 0;
      static uint64_t last_pics = 0;
      const double t = now_ms();
      const uint64_t pics = g_pictures.load(std::memory_order_relaxed);
      if (last_t > 0)
        REXKRNL_INFO("ORNATIVE frame rate: {:.1f} pictures a second shown ({:.1f} game frames), {} blended made, {} "
                     "not made (due already: {}, over the budget: {}), {} times shown with the next picture again "
                     "(keep cadence), lead {:.2f} ms, game shown {:.2f} ms after "
                     "its moment on average; GPU {:.2f} ms a frame + {:.2f} a blended picture{}",
                     (pics - last_pics) * 1000.0 / (t - last_t), 600 * 1000.0 / (t - last_t), I.pics_made,
                     I.pics_skipped_late + I.pics_trimmed, I.pics_skipped_late, I.pics_trimmed, I.pics_filled, I.lead_ms,
                     I.latency_sum / 600.0, I.real_gpu_ms, I.replay_gpu_ms,
                     REXCVAR_GET(outrun_frame_rate) == 0 ? fmt::format(", Unlimited at {} a frame", I.unlimited_n)
                                                         : std::string());
      if (I.needs.n)
        REXKRNL_INFO("ORNATIVE frame rate: lead the last {} pictures needed (GPU timestamps): half {:.2f} ms, 90% "
                     "{:.2f}, 95% {:.2f}, 99% {:.2f}, all {:.2f}; the GPU began a frame {:.2f} ms after its submit "
                     "(half), 90% {:.2f}, 99% {:.2f}",
                     I.needs.n, I.needs.pct(50), I.needs.pct(90), I.needs.pct(95), I.needs.pct(99), I.needs.pct(100),
                     I.start_delay.pct(50), I.start_delay.pct(90), I.start_delay.pct(99));
      if (I.room_n)
        REXKRNL_INFO("ORNATIVE frame rate: first picture queued {:.2f} ms before its time on average ({:.2f} at "
                     "least); {} of {} frames under 3 ms",
                     I.room_sum / I.room_n, I.room_lo, I.room_short, I.room_n);
      last_t = t;
      last_pics = pics;
      I.pics_made = I.pics_skipped_late = I.pics_trimmed = I.pics_filled = 0;
      I.latency_sum = 0;
      I.room_sum = 0;
      I.room_lo = 1e9;
      I.room_n = I.room_short = 0;
    }
    if (I.loads || I.parks)
      REXKRNL_INFO("ORNATIVE frame rate: {} load-length frames (over 100 ms), {} frames held after them; {} parks "
                   "(game frames only){}", I.loads, I.held_after_loads, I.parks,
                   interp_legacy_pacing() ? " (0.9.3b pacing)" : "");
    I.loads = I.held_after_loads = I.parks = 0;
    I.shown = I.cuts = I.bad = I.held = I.busy = I.still = I.trimmed = I.draws = I.paired = I.blended = I.jumped = 0;
    I.overflow = 0;
    I.replay_ms = I.pair_sum = I.work_sum = I.work_max = 0;
    I.gap_sum = 0;
    I.gap_lo = 1e9;
    I.gap_n = 0;
  }
}

// How many blended pictures fit this frame: the game thread's own work last frame plus the replays'
// measured CPU cost must stay under 11 ms of the 16.7 (a heavy frame is never made late by blending;
// the picture count drops instead), and the GPU's frame plus replays under 85% of a frame.
uint32_t interp_budget_subs() {
  Interp& I = g_interp;
  const double P = 1000.0 / game_rate_hz();
  // (Room for how many, at most kSubMax: Unlimited's history, Interp::fit.)
  uint32_t fit = Interp::kSubMax;
  while (fit > 0 && I.work_ms + I.pair_ms + I.per_sub_ms * fit > 11.0) --fit;
  while (fit > 1 && I.real_gpu_ms + I.replay_gpu_ms * fit > P * 0.85) --fit;
  I.fit[I.fit_pos] = uint8_t(fit);
  I.fit_pos = (I.fit_pos + 1) % Interp::kFitN;
  I.fit_count = std::min(I.fit_count + 1, Interp::kFitN);
  const uint32_t subs = std::min(I.subs, fit);
  if (subs < I.subs) {
    ++I.trimmed;
    if (interp_legacy_pacing() || REXCVAR_GET(outrun_frame_rate) != 0) ++I.adapt_bad;
  }
  return subs;
}

// Frame Rate's recording stops for a while (game frames only, as at 60): see Interp::no_room.
void interp_park() {
  Interp& I = g_interp;
  I.park_until_ms = now_ms() + I.park_ms;
  I.park_last_ms = 0;
  I.no_room = 0;
  ++I.parks;
  REXKRNL_INFO("ORNATIVE frame rate: no room on the game thread for in-between pictures (its own work {:.1f} ms a "
               "frame): game frames only for {:.0f} s, then it tries again", I.work_avg, I.park_ms / 1000.0);
  I.park_ms = std::min(I.park_ms * 2.0, 240000.0);
}

// Called once a frame while Frame Rate is above 60: whether the recording is parked (interp_park).
bool interp_parked() {
  Interp& I = g_interp;
  if (I.park_until_ms <= 0) return false;
  const double now = now_ms();
  const bool load = I.park_last_ms > 0 && now - I.park_last_ms > 100.0;  // (a race ending, a menu loading)
  I.park_last_ms = now;
  if (load) I.park_ms = 30000.0;
  if (!load && now < I.park_until_ms) return true;
  I.park_until_ms = 0;
  REXKRNL_INFO("ORNATIVE frame rate: trying in-between pictures again{}", load ? " (after a load)" : "");
  return false;
}

// Whether this frame's blended pictures are left out, so the extra work can never make the game late
// (OutRun catches a late frame up with two steps; Frame Rate must never be the cause): for 2 s after
// it comes on or after a load-length frame (over 100 ms: a stage or menu loading shaders and
// textures), a frame that came late (over 20 ms after the last one), a frame where the game took no
// step (nothing moved: paused, or the game ahead of its clock), or while the GPU hasn't finished the
// last frame's pictures yet.
bool interp_hold() {
  Interp& I = g_interp;
  const double now = now_ms();
  I.frame_interval_ms = I.last_frame_ms > 0 ? now - I.last_frame_ms : 0;
  I.work_ms = I.present_end_ms > 0 && I.swap_arrive_ms > I.present_end_ms ? I.swap_arrive_ms - I.present_end_ms : 0;
  I.work_ms = std::max(0.0, I.work_ms - g_blend.frame_wait);  // (its own work: not the wait for the blend thread)
  g_blend.frame_wait = 0;
  I.last_frame_ms = now;
  I.work_sum += I.work_ms;
  I.work_max = std::max(I.work_max, I.work_ms);
  if (I.present_end_ms > 0 && I.first_draw_ms > I.present_end_ms && I.frame_interval_ms <= 100.0) {
    const double gap = I.first_draw_ms - I.present_end_ms;
    I.gap_sum += gap;
    I.gap_lo = std::min(I.gap_lo, gap);
    ++I.gap_n;
    I.gap_last = gap;
    I.gap_ema += (gap - I.gap_ema) * (gap < I.gap_ema ? 0.3 : 0.02);
  }
  // No room for one in-between picture (interp_budget_subs's test): counted, leaking away twice as fast on
  // frames with room, so a stretch where most frames have none parks the recording after about 2 s. Outside
  // 0.9.3b's pacing (interp_legacy_pacing) only a game thread whose own work nearly fills a frame counts (a
  // slow CPU: the recording itself is then too much); a frame without room otherwise just has no blended
  // picture (keep cadence shows the real one at its times).
  const bool legacy = interp_legacy_pacing();
  if (I.frame_interval_ms <= 100.0) {
    I.work_avg += (I.work_ms - I.work_avg) * 0.05;
    if (legacy ? I.work_ms + I.pair_ms + I.per_sub_ms > 11.0 : I.work_ms > 13.5) {
      ++I.no_room;
      I.room_frames = 0;
    } else {
      I.no_room = I.no_room > 2 ? I.no_room - 2 : 0;
      if (++I.room_frames >= 600) I.park_ms = 30000.0;  // (10 s with room: the next wait starts from 30 s)
    }
    if (I.no_room >= 120) interp_park();
  }
  // After a load-length frame (a stage change, a menu loading): 0.9.3b held 2 s. Now the hitch is a cut:
  // no picture blends across it, and blending resumes after a few steady frames (each frame over 20 ms is
  // held anyway).
  const uint32_t calm_need = legacy ? 120u : 3u;
  if (I.frame_interval_ms > 100.0) {
    I.calm = 0;
    ++I.loads;
    I.load_at_ms = now;
    I.load_ms = I.frame_interval_ms;
    I.load_held = 0;
  }
  if (I.calm < calm_need) ++I.calm;
  if (I.calm < calm_need || I.frame_interval_ms > 20.0) {
    ++I.held;
    if (I.load_at_ms > 0) ++I.load_held;
    return true;
  }
  if (I.load_at_ms > 0) {  // (blending again after a load: a line, at most one every 2 s)
    I.held_after_loads += I.load_held;
    static double logged = 0;
    if (now - logged > 2000.0) {
      logged = now;
      REXKRNL_INFO("ORNATIVE frame rate: blending again {:.0f} ms after a {:.0f} ms frame ({} frames held) at {}",
                   now - I.load_at_ms, I.load_ms, I.load_held, outrun::player_log::Where());
    }
    I.load_at_ms = 0;
  }
  if (g32(kGameStepsThisPass) == 0) { ++I.still; return true; }
  // Only on spare GPU time: if the last frame's pictures aren't finished yet, blending more would make the
  // GPU fall behind and, three frames on, hold up the game thread (the frame-slot wait): a late frame.
  if (RenderCommandFence* f = I.last_fence) {
#if OUTRUN_D3D12
    const bool done = g_vulkan
        ? vkGetFenceStatus(static_cast<VulkanDevice*>(g.device.get())->vk, static_cast<VulkanCommandFence*>(f)->vk) == VK_SUCCESS
        : static_cast<D3D12CommandFence*>(f)->d3d->GetCompletedValue() + 1 >= static_cast<D3D12CommandFence*>(f)->fenceValue;  // (Plume signals fenceValue, then adds 1)
#else
    const bool done =
        vkGetFenceStatus(static_cast<VulkanDevice*>(g.device.get())->vk, static_cast<VulkanCommandFence*>(f)->vk) == VK_SUCCESS;
#endif
    if (!done) {
      ++I.busy;
      ++I.adapt_bad;
      return true;
    }
  }
  return false;
}

// A line when what Frame Rate does changes.
void interp_log_mode(uint32_t want) {
  const Interp& I = g_interp;
  // (Logged when the way or the setting changes, or the rate by over 0.5%: a followed screen's period
  // wanders by a few microseconds.)
  static std::string logged_key;
  static double logged_hz = 0;
  const std::string key = want <= 1 ? fmt::format("off {} {:.0f}", REXCVAR_GET(outrun_frame_rate), display_refresh_hz())
                                    : fmt::format("{} {} {} {} {} {:.0f}", int(I.mode), I.frame_n, I.vblank_grid,
                                                  REXCVAR_GET(outrun_frame_rate), g_vulkan, display_refresh_hz());
  const double hz = want <= 1 ? 0.0 : I.target_hz;
  if (key == logged_key && std::fabs(hz - logged_hz) <= logged_hz * 0.005) return;
  logged_key = key;
  logged_hz = hz;
  std::string s;
  if (want <= 1) {
    s = fmt::format("game frames only (setting {}, screen {:.2f} Hz)", REXCVAR_GET(outrun_frame_rate),
                    display_refresh_hz());
  } else {
    const std::string how =
        I.mode == Interp::kEven      ? fmt::format("{} pictures a game frame, evenly spaced", I.frame_n)
        : I.mode == Interp::kSnapped ? fmt::format("{} pictures a game frame on the screen's refreshes", I.frame_n)
                                     : fmt::format("a picture every {:.2f} ms{}, each the game a fixed time before",
                                                   I.step_ms, I.vblank_grid ? " (the screen's refreshes)" : "");
    s = fmt::format("{:.0f} pictures a second: {} (setting {}, screen {:.2f} Hz, {}, game {:.3f} Hz)", I.target_hz, how,
                    REXCVAR_GET(outrun_frame_rate), display_refresh_hz(), g_vulkan ? "Vulkan" : "Direct3D 12",
                    game_rate_hz());
  }
  REXKRNL_INFO("ORNATIVE frame rate: {}", s);
}

// Frame Rate test (gpu_native_interp_dump = N): the pictures of frames with blended ones, read back
// and saved as <exe>\screenshots\interp-<frame>-<i>-a<alpha x 1000>.bmp (real one: a1000), each
// logged with its alpha and time, until N are saved. Waits for the GPU (a test only; Direct3D 12).
void interp_dump(const Interp::Picture* pics, uint32_t n, double moment) {
#if OUTRUN_D3D12
  const int left = REXCVAR_GET(gpu_native_interp_dump);
  if (left <= 0 || g_vulkan || !g.out.presenter || n < 2) return;
  if (REXCVAR_GET(gpu_native_interp_debug_near) == 2 && g_near_flag_frame != g.frames + 1) return;  // (flagged frames only)
  if (g.frames + 1 < uint64_t(std::max(0, REXCVAR_GET(gpu_native_interp_dump_from))) ||
      (g.frames + 1) % uint64_t(std::max(1, REXCVAR_GET(gpu_native_interp_dump_every))) != 0)
    return;
  static std::unique_ptr<RenderCommandList> list;
  static std::unique_ptr<RenderCommandFence> fence;
  static std::unique_ptr<RenderBuffer> bufs[Interp::kSubMax + 2];
  static uint64_t buf_bytes = 0;
  if (!list) {
    list = g.queue->createCommandList();
    fence = g.device->createCommandFence();
  }
  const uint32_t w = g_scene_w, h = g_scene_h, row = (w + 63) & ~63u;
  const uint64_t bytes = uint64_t(row) * h * 4;
  if (buf_bytes != bytes) {
    for (auto& buf : bufs) buf.reset();
    buf_bytes = bytes;
  }
  list->begin();
  ID3D12GraphicsCommandList* dl = static_cast<D3D12CommandList*>(list.get())->d3d;
  uint32_t m = 0;
  uint32_t which[Interp::kSubMax + 2];
  for (uint32_t i = 0; i < n && m < Interp::kSubMax + 2; ++i) {
    if (pics[i].k == UINT32_MAX || pics[i].fill) continue;
    if (!bufs[m]) bufs[m] = g.device->createBuffer(RenderBufferDesc::ReadbackBuffer(bytes));
    ID3D12Resource* tex = g.out.tex[pics[i].k];
    D3D12_RESOURCE_BARRIER rb = transition(tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
    dl->ResourceBarrier(1, &rb);
    D3D12_TEXTURE_COPY_LOCATION dst{}, from{};
    dst.pResource = static_cast<D3D12Buffer*>(bufs[m].get())->d3d;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Footprint = {DXGI_FORMAT_B8G8R8A8_UNORM, w, h, 1, row * 4};
    from.pResource = tex;
    from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dl->CopyTextureRegion(&dst, 0, 0, 0, &from, nullptr);
    rb = transition(tex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
    dl->ResourceBarrier(1, &rb);
    which[m++] = i;
  }
  list->end();
  const RenderCommandList* lists[] = {list.get()};
  g.queue->executeCommandLists(lists, 1, nullptr, 0, nullptr, 0, fence.get());
  g.queue->waitForCommandFence(fence.get());
  const std::wstring dir = exe_dir() + L"\\screenshots";
  CreateDirectoryW(dir.c_str(), nullptr);
  for (uint32_t j = 0; j < m; ++j) {
    const Interp::Picture& pic = pics[which[j]];
    const int a = int(std::lround(pic.alpha * 1000.0f));
    const std::string name = fmt::format("interp-{}-{}-a{}", g.frames + 1, j, a);
    const std::wstring path = dir + L"\\" + std::wstring(name.begin(), name.end()) + L".bmp";
    const uint8_t* px = static_cast<const uint8_t*>(bufs[j]->map());
    bool saved = false;
    if (px) {
      if (FILE* f = _wfopen(path.c_str(), L"wb")) {  // (B8G8R8A8 rows top down, as a BMP with a negative height)
        const uint32_t image = w * h * 4;
        uint8_t hd[54] = {'B', 'M'};
        auto put = [&](int at, uint32_t v) { std::memcpy(hd + at, &v, 4); };
        put(2, 54 + image); put(10, 54); put(14, 40); put(18, w); put(22, uint32_t(-int32_t(h)));
        hd[26] = 1; hd[28] = 32; put(34, image);
        saved = std::fwrite(hd, 1, 54, f) == 54;
        for (uint32_t y = 0; y < h && saved; ++y) saved = std::fwrite(px + size_t(y) * row * 4, 1, w * 4, f) == w * 4;
        std::fclose(f);
      }
      bufs[j]->unmap();
    }
    REXKRNL_INFO("ORNATIVE frame rate dump: {} {} (alpha {:.3f}, {}, due {:.2f} ms after the frame's moment)", name,
                 saved ? "saved" : "FAILED", pic.alpha, pic.real ? "the game's frame" : "blended", pic.at - moment);
  }
  rex::cvar::SetFlagByName("gpu_native_interp_dump", std::to_string(std::max(0, left - int(m))));
#else
  (void)pics;
  (void)n;
  (void)moment;
#endif
}

// This frame's pictures (Frame Rate above 60): times from interp_schedule; the blended ones replayed
// into free shared frames (Direct3D 12) or readback buffers (Vulkan) not in `taken`; the real one is
// in `real_k`. A picture whose replay failed gets k = UINT32_MAX (left out).
uint32_t interp_make_pictures(double moment, bool held, Interp::Picture* pics, uint32_t real_k, uint32_t taken,
                              uint32_t* made, uint32_t* last_sub) {
  Interp& I = g_interp;
  const bool blend = !held && I.subs > 0 && !g_rec.bad && !I.ops.empty() && interp_pair();
  if (!held && g_rec.bad) ++I.bad;
  const uint32_t n = interp_schedule(moment, blend, blend ? interp_budget_subs() : 0, pics);
  const double fixed = REXCVAR_GET(gpu_native_interp_alpha);  // (a test: every blended picture at it)
  RenderTexture* const front = interp_front();
  if (blend) interp_prepare_resolves();
  uint32_t sub = 0;
  for (uint32_t i = 0; i < n; ++i) {
    Interp::Picture& pic = pics[i];
    if (pic.fill) continue;  // (below)
    if (pic.real) {
      pic.k = real_k;
      continue;
    }
    const double t_sub = now_ms();
    const uint32_t k = free_frame((real_k + 1 + sub) % g.out.count, taken);
    taken |= 1u << k;
    const float alpha = fixed > 0.0 ? float(std::min(fixed, 1.0)) : pic.alpha;
    if (sub >= Interp::kSubMax || !interp_replay(sub, alpha, k, g.slot, front)) {
      pic.k = UINT32_MAX;
      continue;
    }
    pic.k = k;
    pic.sub = sub;
    *last_sub = sub;
    ++sub;
    I.per_sub_ms += (now_ms() - t_sub - I.per_sub_ms) * 0.05;
  }
  // Keep cadence: each fill shows the next picture after it that was made (a replay that failed is left
  // out); none after it (only when the real frame isn't shown): left out too.
  uint32_t next_k = UINT32_MAX;
  bool next_real = false;
  double next_at = 0;
  for (uint32_t i = n; i-- > 0;) {
    Interp::Picture& pic = pics[i];
    if (!pic.fill) {
      if (pic.k != UINT32_MAX) {
        next_k = pic.k;
        next_real = pic.real;
        next_at = pic.at;
      }
      continue;
    }
    pic.k = next_k;
    pic.real = next_real;
    pic.due = next_at;
  }
  *made = sub;
  if (sub) ++I.shown;
  I.pics_made += sub;
  if (sub) interp_dump(pics, n, moment);
  return n;
}

// --- The blend thread (Frame Rate above 60, Direct3D 12, outside 0.9.3b's pacing; gpu_native_interp_thread) ---
//
// In 0.9.3b the game thread paired each frame's draws with the last frame's and replayed it once per
// in-between picture before going on (about 1 ms a picture on an i7-8700K, plus pairing), so a heavy race
// stretch left room for one in-between picture (120 a second). Now the game thread schedules the pictures
// (interp_plan_pictures) and hands the frame to this thread, which pairs, replays and queues them
// (interp_run_job) while the game thread runs and records the next frame. The replays keep their own
// resource states (ReplayStates: Plume's are the game thread's), their lists, fences and constant parts are
// their own (per slot and picture), and a scene framebuffer replaced meanwhile is kept until the job is
// done (BlendThread::old_fbs). The game thread joins the job before it submits anything (submit_frame_lists,
// present_frame), so the GPU runs a frame, its in-between pictures, then the next frame: a replay still
// being recorded then is abandoned (never submitted) and its time shows the next picture made (keep cadence).
// A picture whose time comes before it could be made is left out the same way.

bool blend_thread_wanted() {
#if OUTRUN_D3D12
  return !g_vulkan && REXCVAR_GET(gpu_native_interp_thread) && !interp_legacy_pacing();
#else
  return false;
#endif
}

// Keep cadence for a frame's pictures: each fill (and each in-between picture not made) shows the next
// picture after it that was made; none after it: left out.
void interp_resolve_fills(Interp::Picture* pics, uint32_t n) {
  uint32_t next_k = UINT32_MAX;
  bool next_real = false;
  double next_at = 0;
  for (uint32_t i = n; i-- > 0;) {
    Interp::Picture& pic = pics[i];
    if (!pic.fill) {
      if (pic.k != UINT32_MAX) {
        next_k = pic.k;
        next_real = pic.real;
        next_at = pic.at;
      }
      continue;
    }
    pic.k = next_k;
    pic.real = next_real;
    pic.due = next_at;
  }
}

// The blend thread's work for one frame (see BlendThread): pairs it, replays each in-between picture still
// wanted, and queues every picture of the frame at its time on the present thread (fills showing the next
// picture made); then this frame's draws become the ones the next frame pairs with.
void interp_run_job(BlendThread::Job& job) {
  BlendThread& B = g_blend;
  Interp& I = g_interp;
  const double t0 = now_ms();
  Interp::Picture* pics = job.pics;
  const uint32_t n = job.n;
  const bool cadence = REXCVAR_GET(gpu_native_interp_keep_cadence);
  const double fixed = REXCVAR_GET(gpu_native_interp_alpha);  // (a test: every blended picture at it)
  const bool ok = !B.cancel.load(std::memory_order_relaxed) && interp_pair();
  uint32_t taken = job.taken, sub = 0, last_sub = 0, queued = 0, last_k = job.real_k;
  bool cut_short = false, gpu_full = false;
  B.last_submit_ms = 0;
  const bool debug_blended_only = REXCVAR_GET(gpu_native_interp_debug) == 1;
  // (Queues pictures [queued, upto): each fill shows the next picture made after it, `pics` resolved so far.)
  auto queue_upto = [&](uint32_t upto, bool final_pass) {
    if (final_pass) interp_resolve_fills(pics, n);
    for (; queued < upto; ++queued) {
      Interp::Picture& pic = pics[queued];
      if (pic.k == UINT32_MAX || (pic.real && debug_blended_only && sub > 0)) continue;
      present_at(pic.at, pic.k, job.moment, pic.real, float(job.lead), pic.fill ? pic.due : 0.0);
      last_k = pic.k;
    }
  };
  for (uint32_t i = 0; i < n; ++i) {
    Interp::Picture& pic = pics[i];
    if (pic.fill || pic.real) continue;
    bool abandoned = false;
    const bool stop = !ok || B.cancel.load(std::memory_order_relaxed) || sub >= Interp::kSubMax || gpu_full;
    if (gpu_full && ok) ++B.behind;
    uint32_t k = UINT32_MAX;
    const double t_sub = now_ms();
    // (Too late: its time has passed before its replay began; its time shows the next one. The lead, learned
    // from the GPU timestamps, keeps the rest early enough, as on the game thread.)
    const bool late = !stop && now_ms() > pic.at;
    if (late) ++B.late;
    if (!stop && !late) {
      // (Never waits: no free shared frame, or the GPU still on this part's last use, leaves the picture out,
      // so the game thread never waits behind it.)
      k = free_frame((job.real_k + 1 + sub) % g.out.count, taken, false);
      const float alpha = fixed > 0.0 ? float(std::min(fixed, 1.0)) : pic.alpha;
      if (k == UINT32_MAX) ++B.behind;
      else if (!interp_replay(sub, alpha, k, job.slot, job.front, &B.cancel, &abandoned)) k = UINT32_MAX;
    }
    if (k == UINT32_MAX) {  // (not made: its time shows the next picture made, keep cadence)
      if (ok && (stop || abandoned)) cut_short = true;
      if (abandoned) ++B.abandoned;
      if (cadence) {
        pic.fill = true;
        ++I.pics_filled;
      }
      pic.k = UINT32_MAX;
      continue;
    }
    taken |= 1u << k;
    pic.k = k;
    pic.sub = sub;
    last_sub = sub;
    // (A submit held over 2 ms: the driver's queue is full, the GPU or presenter behind; the rest of this
    // frame's pictures are left out rather than held up behind it, the game thread's next submit with them.)
    if (B.last_submit_ms > 2.0) gpu_full = true;
    I.due_sub[job.slot][sub] = pic.at;
    ++sub;
    I.per_sub_ms += (now_ms() - t_sub - I.per_sub_ms) * 0.05;
    // (Everything up to it can go now: the fills before it show it.)
    for (uint32_t j = queued; j < i; ++j)
      if (pics[j].fill) {
        pics[j].k = k;
        pics[j].real = false;
        pics[j].due = pic.at;
      }
    queue_upto(i + 1, false);
  }
  queue_upto(n, true);
  g.out.next = (last_k + 1) % g.out.count;
  I.last_fence = sub ? I.fences[job.slot][last_sub].get() : job.real_fence;
  if (sub) ++I.shown;
  I.pics_made += sub;
  if (sub) interp_dump(pics, n, job.moment);
  I.prev = std::move(I.cur);
  I.cur.clear();
  I.prev_ok = true;
  I.written.clear();
  const double ms = now_ms() - t0;
  B.busy_sum += ms;
  B.busy_max = std::max(B.busy_max, ms);
  ++B.jobs;
  if (cut_short) ++B.cut_short;
}

void blend_thread_main() {
#if defined(_WIN32)
  SetThreadDescription(GetCurrentThread(), L"OutRun Plume blend");
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
#endif
  BlendThread& B = g_blend;
  std::unique_lock<std::mutex> lock(B.m);
  for (;;) {
    B.cv.wait(lock, [&] { return B.has_job; });
    B.has_job = false;
    B.busy = true;
    BlendThread::Job job = B.job;
    lock.unlock();
    interp_run_job(job);
    lock.lock();
    B.busy = false;
    B.cv.notify_all();
  }
}

void blend_hand_off(const BlendThread::Job& job) {
  BlendThread& B = g_blend;
  {
    std::lock_guard<std::mutex> lock(B.m);
    if (!B.started) {
      B.started = true;
      std::thread(blend_thread_main).detach();
    }
    B.job = job;
    B.cancel.store(false, std::memory_order_relaxed);
    B.has_job = true;
    B.handed = true;
  }
  B.cv.notify_all();
}

void interp_next_frame_setup();


// (Game thread.) The last frame's blend job finished: waited for up to `may_wait_ms`, then what it hasn't
// recorded yet is cancelled (the game thread is about to submit); its 600-frame lines.
void blend_join(double may_wait_ms = 0) {
  BlendThread& B = g_blend;
  if (B.handed) {
    B.handed = false;
    const double t0 = now_ms();
    std::unique_lock<std::mutex> lock(B.m);
    if (B.has_job || B.busy) {
      auto done = [&] { return !B.has_job && !B.busy; };
      if (may_wait_ms > 0) B.cv.wait_for(lock, std::chrono::microseconds(int64_t(may_wait_ms * 1000.0)), done);
      if (!done()) {
        B.cancel.store(true, std::memory_order_relaxed);
        B.cv.wait(lock, done);
      }
      const double w = now_ms() - t0;
      B.wait_sum += w;
      B.wait_max = std::max(B.wait_max, w);
      B.frame_wait += w;
      ++B.waits;
    }
    lock.unlock();
    interp_frame_done(true);
  }
}

// The blend thread's budget: how many in-between pictures it can record before the next frame is presented
// (about one game frame after this frame's moment, less a margin), and how many the GPU has room for (as
// interp_budget_subs).
uint32_t interp_budget_thread(double moment) {
  Interp& I = g_interp;
  const double P = 1000.0 / game_rate_hz();
  const double window = std::clamp(moment + P - now_ms() - 1.0, 0.0, P);
  uint32_t fit = Interp::kSubMax;
  while (fit > 0 && I.pair_ms + I.per_sub_ms * fit > window) --fit;
  while (fit > 1 && I.real_gpu_ms + I.replay_gpu_ms * fit > P * 0.85) --fit;
  I.fit[I.fit_pos] = uint8_t(fit);
  I.fit_pos = (I.fit_pos + 1) % Interp::kFitN;
  I.fit_count = std::min(I.fit_count + 1, Interp::kFitN);
  const uint32_t subs = std::min(I.subs, fit);
  if (subs < I.subs) {
    ++I.trimmed;
    if (REXCVAR_GET(outrun_frame_rate) != 0) ++I.adapt_bad;
  }
  return subs;
}

// (Game thread, thread path.) This frame's picture times (interp_schedule) with the real one in shared frame
// real_k; if any in-between picture is wanted, the frame goes to the blend thread (handed set), which makes
// and queues them all; otherwise each time shows the real frame (keep cadence) and the caller queues them.
uint32_t interp_plan_pictures(double moment, bool held, Interp::Picture* pics, uint32_t real_k, uint32_t taken,
                              RenderCommandFence* real_fence, bool* handed) {
  Interp& I = g_interp;
  *handed = false;
  const bool blend = !held && I.subs > 0 && !g_rec.bad && !I.ops.empty() && I.prev_ok && !I.prev.empty() && !I.cur.empty();
  if (!held && g_rec.bad) ++I.bad;
  const uint32_t n = interp_schedule(moment, blend, blend ? interp_budget_thread(moment) : 0, pics);
  bool any = false;
  for (uint32_t i = 0; i < n; ++i) {
    if (pics[i].real) pics[i].k = real_k;
    else if (!pics[i].fill) any = true;
  }
  RenderTexture* const front = blend ? interp_front() : nullptr;
  if (!any || !front) {
    for (uint32_t i = 0; i < n; ++i)
      if (!pics[i].real && !pics[i].fill) {
        pics[i].k = UINT32_MAX;
        if (REXCVAR_GET(gpu_native_interp_keep_cadence)) pics[i].fill = true;
      }
    interp_resolve_fills(pics, n);
    return n;
  }
  interp_prepare_resolves();
  BlendThread::Job job;
  job.slot = g.slot;
  job.n = n;
  job.real_k = real_k;
  job.taken = taken;
  job.moment = moment;
  job.lead = I.lead_ms;
  job.front = front;
  job.real_fence = real_fence;
  std::copy(pics, pics + n, job.pics);
#if OUTRUN_D3D12
  g_replay_states.keep(front);
#endif
  blend_hand_off(job);
  *handed = true;
  return n;
}

// A frame's moment: the guest vblank its Swap waited for (the SDK's vsync worker reports one every
// 1/60 s from the host clock, the clock the game steps by), so moments are evenly spaced even when
// a Swap comes late. Now if there is none recent (no presenter wait, or a stall).
double frame_moment() {
  const double now = now_ms();
  const double v = g_vblank_at_ms.load(std::memory_order_relaxed);
  return v > 0 && v <= now + 0.1 && now - v < 50.0 ? v : now;
}

// The frame just recorded becomes the one its pictures are made from (Interp::rec_cur and the rest).
void interp_take_frame() {
  Interp& I = g_interp;
  I.cur = std::move(I.rec_cur);
  I.rec_cur.clear();
  I.written = std::move(I.rec_written);
  I.rec_written.clear();
  I.ops.swap(g_rec.ops);  // (g_rec's old vector is cleared when the next frame begins)
  I.tex_touched.swap(g_rec.tex_touched);
  I.buf_touched.swap(g_rec.buf_touched);
}

void present_frame_finish(double p0, double p1, double p2, double p3);

void present_frame() {
  if (g_blend.handed) blend_join(0);
  g_blend.job_fbs.clear();
  g_blend.job_fbs.swap(g_blend.old_fbs);
  if (!ensure_device()) return;
  if (g.front_buffer && g.front_buffer != g_paa.fronts[0]) {
    g_paa.fronts[1] = g_paa.fronts[0];
    g_paa.fronts[0] = g.front_buffer;
  }
  g_paa.done = false;
  g_paa.scene_draws = 0;
  const bool interp_held = g_interp.on && interp_hold();
  NTRACE("---- end of frame {} ({} draws; pixel centre 0: {}, 0.5: {})", g.frames + 1, g.draws, g.centre0_draws,
         g.centre1_draws);
  if (REXCVAR_GET(gpu_native_trace_frame) == -1)  // the test pipe's TRACE: the next frame
    rex::cvar::SetFlagByName("gpu_native_trace_frame", std::to_string(g.frames + 2));
  if (REXCVAR_GET(gpu_native_profile_frame) == -1)  // (test scripts: profile the next frame)
    rex::cvar::SetFlagByName("gpu_native_profile_frame", std::to_string(g.frames + 2));
  if (g_mark_trace_file && g.frames + 1 > g_mark_trace_frame) {  // the marked frame is written
    std::fclose(g_mark_trace_file);
    g_mark_trace_file = nullptr;
    rex::cvar::SetFlagByName("gpu_native_trace_frame", "0");
    REXKRNL_INFO("Player mark frame trace: {} (frame {}, {} draws, {} lines, {} KB{})", g_mark_trace_path,
                 g_mark_trace_frame, g_mark_trace_draws, g_mark_trace_lines, g_mark_trace_bytes / 1024,
                 g_mark_trace_bytes >= kMarkTraceCap ? ", cut at the size cap" : "");
  }
  {
    std::string path;
    {
      std::lock_guard lock(g_mark_trace_mutex);
      path.swap(g_mark_trace_request);
    }
    if (!path.empty() && !g_mark_trace_file) {
      if ((g_mark_trace_file = _wfopen(std::filesystem::path(path).c_str(), L"wb")) != nullptr) {
        g_mark_trace_path = path;
        g_mark_trace_frame = g.frames + 2;
        g_mark_trace_bytes = 0;
        g_mark_trace_lines = g_mark_trace_draws = 0;
        const std::string head = fmt::format(
            "# OutRun player mark frame trace: frame {} (Plume, {}), render scale {}x, msaa {}. Per draw: draw#, prim, "
            "vs/ps shader hashes, z enable/write(w)/func, cull, blend src/dst/op, write mask, alpha test, textures "
            "(sN=guest texture/fetch); then viewport, depthcontrol (RB_DEPTHCONTROL), stencil, blend factor, guest "
            "constants (vs c17 = eye/camera), vertex layout. Resolves name their render target and depth surface.{}",
            g_mark_trace_frame, g_vulkan ? "Vulkan" : "Direct3D 12", outrun::ActiveRenderScale(),
            rex::cvar::GetFlagByName("gpu_native_msaa"), char(10));
        std::fwrite(head.data(), 1, head.size(), g_mark_trace_file);
        rex::cvar::SetFlagByName("gpu_native_trace_count", "1");
        rex::cvar::SetFlagByName("gpu_native_trace_frame", std::to_string(g_mark_trace_frame));
      } else {
        REXKRNL_WARN("Player mark frame trace: cannot write {}", path);
      }
    }
  }
  if (REXCVAR_GET(gpu_native_f9_trace)) {  // F9 with the game window in front: trace the next two frames into the log (testers)
    static bool was_down = false;
    const bool down = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    if (down && !was_down) {
      DWORD pid = 0;
      GetWindowThreadProcessId(GetForegroundWindow(), &pid);
      if (pid == GetCurrentProcessId()) {
        rex::cvar::SetFlagByName("gpu_native_trace_count", "2");
        rex::cvar::SetFlagByName("gpu_native_trace_frame", std::to_string(g.frames + 2));
        REXKRNL_INFO("ORNATIVE F9: tracing frames {} and {}", g.frames + 2, g.frames + 3);
      }
    }
    was_down = down;
  }
#if OUTRUN_D3D12
  if (!g_vulkan && outrun::gpu_hang::Enabled()) outrun::gpu_hang::CheckNow("the frame check");  // (each frame)
  if (!g_vulkan && (g.frames % 60) == 0) {  // the GPU device lost (driver reset, TDR): once, with the place
    static bool reported = false;
    ID3D12Device8* d3d = g.device ? static_cast<D3D12Device*>(g.device.get())->d3d : nullptr;
    const HRESULT hr = d3d && !reported ? d3d->GetDeviceRemovedReason() : S_OK;
    if (hr != S_OK) {
      reported = true;
      REXKRNL_ERROR("ORNATIVE GPU device removed (reason {:08X}) at {}", uint32_t(hr), outrun::player_log::Where());
      rex::FlushLogging();
    }
  }
#endif
  begin_frame();
  const int32_t debug = REXCVAR_GET(gpu_native_debug_clear);
  if (g.draws == 0 && debug) {
    const uint32_t c = uint32_t(debug);
    hang_op(kHangClearColor), g.cmd->clearColor(0, RenderColor(((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f, 1.0f));
  }
  bool have_image = false;
  // Frame Rate above 60: this frame's pictures (blended ones and the real one), timed by interp_schedule
  // from the frame's moment; each in a shared frame (Direct3D 12) or readback buffer (Vulkan).
  Interp::Picture pics[Interp::kPicMax];
  uint32_t npics = 0;
  bool scheduled = false;
  double moment = 0;
  uint32_t interp_made_n = 0;  // blended pictures made
  uint32_t last_sub = 0;       // (the last one's list, whose fence ends this frame's GPU work)
  uint32_t real_k = 0;         // (the real frame's shared frame)
  bool via_thread = false;     // (presented through the present thread)
  bool handed = false;         // (its pictures made and queued by the blend thread: interp_plan_pictures)
  const double p0 = now_ms();
  double p1 = p0, p2 = p0, p3 = p0;
  {
    // Frame Rate above 60: the shared frames written are ones nothing queued or showing uses (the
    // game thread never waits for the presenter). At 60: as before it.
    via_thread = present_via_thread();
    const uint32_t k = via_thread ? free_frame(g.out.next, 0) : g.out.next;
    real_k = k;
    if (g_vulkan && g.frames + 1 == uint64_t(REXCVAR_GET(gpu_native_dump_resolves))) record_resolve_dumps();
    have_image = copy_to_presenter_texture(k);
    close_open_query();
    g.edram_color.clear();  // (EDRAM aliasing within a frame only)
    g.restore_rt = 0;
    if (g.timestamps) hang_op(kHangTimestamp), g.cmd->writeTimestamp(g.timestamps.get(), g.slot * 2 + 1);
    g.cmd->end();
    g_hang.open = false;
    g.recording = false;
    if (g_interp.on) interp_take_frame();
    p1 = p2 = now_ms();
    if (g_vulkan) {
      submit_frame_lists(nullptr, 0, nullptr, 0);
      if (g_vk_async && have_image && via_thread) {  // (the present thread waits for this frame on its own fence)
        vk_settings(k);
        g_vk_wait[k] = vk_picture_fence();
      }
    } else {
#if OUTRUN_D3D12
      ID3D12CommandQueue* q = static_cast<D3D12CommandQueue*>(g.queue.get())->d3d;
      if (have_image && g.out.tex_done[k]) q->Wait(g.out.done, g.out.tex_done[k]);  // the presenter has read it
      submit_frame_lists(nullptr, 0, nullptr, 0);
      if (have_image) {
        q->Signal(g.out.ready, ++g.out.ready_value);
        g.out.tex_ready[k] = g.out.ready_value;
      }
#endif
    }
    if (have_image && via_thread && g_interp.on) {
      moment = frame_moment();
      scheduled = true;
      if (blend_thread_wanted())
        npics = interp_plan_pictures(moment, interp_held, pics, k, 1u << k, g.fence, &handed);
      else
        npics = interp_make_pictures(moment, interp_held, pics, k, 1u << k, &interp_made_n, &last_sub);
    }
    p3 = now_ms();
    if (scheduled) {  // (for the lead each picture needed, from its GPU timestamps: interp_note_needs)
      for (uint32_t i = 0; i < npics; ++i) {
        if (pics[i].k == UINT32_MAX || pics[i].fill || (handed && !pics[i].real)) continue;  // (handed: the blend thread's)
        if (pics[i].real) g_interp.due_real[g.slot] = pics[i].at;
        else g_interp.due_sub[g.slot][pics[i].sub] = pics[i].at;
      }
      g_interp.due_lead[g.slot] = g_interp.lead_ms;
    }
    g_interp.submitted[g.slot] = p2;
    if (scheduled && npics) {
      const double room = pics[0].at - p3;
      g_interp.room_sum += room;
      g_interp.room_lo = std::min(g_interp.room_lo, room);
      ++g_interp.room_n;
      if (room < 3.0) ++g_interp.room_short;
    }
  }
  g.pending[g.slot] = true;
  if (g.prof_active) {  // wait for this frame now and log where its GPU time went
    g.queue->waitForCommandFence(g.fence);
    g.pending[g.slot] = false;
    g.prof_pool->queryResults();
    const uint64_t* ts = g.prof_pool->getResults();
    std::vector<std::pair<double, size_t>> ops;
    std::unordered_map<std::string, std::pair<double, int>> kinds;
    for (size_t i = 1; i < g.prof_labels.size(); ++i) {
      const double ms = ts[i] > ts[i - 1] ? double(ts[i] - ts[i - 1]) / 1e6 : 0.0;
      ops.emplace_back(ms, i);
      const std::string& l = g.prof_labels[i];
      std::string kind = l.rfind("draw#", 0) == 0 ? l.substr(l.find(" vs ")) : l.substr(0, l.find(' '));
      kinds[kind].first += ms;
      ++kinds[kind].second;
    }
    const double total = g.prof_labels.size() > 1 ? double(ts[g.prof_labels.size() - 1] - ts[0]) / 1e6 : 0.0;
    REXKRNL_INFO("ORNATIVE profile frame {}: {} operations, {:.3f} ms GPU", g.frames + 1, ops.size(), total);
    std::sort(ops.begin(), ops.end(), [](auto& a, auto& b) { return a.first > b.first; });
    for (size_t i = 0; i < ops.size() && i < 25; ++i)
      REXKRNL_INFO("ORNATIVE profile op {:.3f} ms {}", ops[i].first, g.prof_labels[ops[i].second]);
    std::vector<std::pair<double, std::string>> ks;
    for (auto& [k, v] : kinds) ks.emplace_back(v.first, fmt::format("{} x{}", k, v.second));
    std::sort(ks.begin(), ks.end(), [](auto& a, auto& b) { return a.first > b.first; });
    for (size_t i = 0; i < ks.size() && i < 20; ++i)
      REXKRNL_INFO("ORNATIVE profile kind {:.3f} ms {}", ks[i].first, ks[i].second);
    g.prof_active = false;
  }
  if (have_image && !interp_made_n && REXCVAR_GET(gpu_native_interp_dump) > 0) {  // (a test: no blended ones, the game's frame)
    Interp::Picture one[2]{};
    one[0].k = real_k;
    one[0].alpha = 1.0f;
    one[0].real = true;
    one[1].k = UINT32_MAX;
    interp_dump(one, 2, 0);
  }
  if (have_image) {
    g_rslot_seq[g.slot] = ++g_rseq;  // (gpu_native_refresh_log: this frame, and its slot's end timestamp)
    pace_present();
    // (The Xenos vsync worker keeps reporting vblanks to the presenter's pacing,
    // unlike GoldenEye's port, which had to report them from here.)
    // (Above 60 every picture goes through the present thread, the frame of this Swap included: nothing
    // is held back for the deferred present then.)
    // (gpu_native_interp_debug 1, a test: blended pictures only.)
    const bool show_real = REXCVAR_GET(gpu_native_interp_debug) != 1 || interp_made_n == 0;
    if (g_vulkan && via_thread) g.out.vk_held = false;
    if (g_vulkan && !via_thread && REXCVAR_GET(gpu_native_vk_deferred_present) && g_resolve_dumps.empty()) {
      // The previous frame: its fence is normally signalled by now.
      Native::Out& o = g.out;
      if (o.vk_held) {
        if (g.pending[o.vk_held_slot]) {
          g.queue->waitForCommandFence(g.fences[o.vk_held_slot].get());
          g.pending[o.vk_held_slot] = false;
        }
        present_vulkan(o.vk_held_k);
      }
      o.vk_held = true;
      o.vk_held_slot = g.slot;
      o.vk_held_k = g.out.next;
      g.out.next = (g.out.next + 1) % 3;
      note_picture();
    } else if (g_vulkan && !via_thread) {
      // The frame comes back through system memory: wait for it here (the
      // GPU's part of a frame is ~1-2 ms; the slot is then free at once).
      if (g.pending[g.slot]) {
        g.queue->waitForCommandFence(g.fence);
        g.pending[g.slot] = false;
      }
      if (!g_resolve_dumps.empty()) write_resolve_dumps();
      present_vulkan(g.out.next);
      g.out.next = (g.out.next + 1) % 3;
      note_picture();
    } else if (via_thread) {
      bool staged = true;
      if (g_vulkan && g_vk_async) {  // (the present thread waits for it, copies and presents it)
        if (!g_resolve_dumps.empty()) {  // (a test: the frame's resolves, waited for here)
          if (g.pending[g.slot]) {
            g.queue->waitForCommandFence(g.fence);
            g.pending[g.slot] = false;
          }
          write_resolve_dumps();
        }
        staged = g_vk_wait[real_k] != VK_NULL_HANDLE;
      } else if (g_vulkan) {  // (the real frame through system memory: done before it is staged)
        if (g.pending[g.slot]) {
          g.queue->waitForCommandFence(g.fence);
          g.pending[g.slot] = false;
        }
        if (!g_resolve_dumps.empty()) write_resolve_dumps();
        staged = vk_stage(real_k);
      }
      // On the present thread, each picture at its time (interp_schedule). Back at 60 with pictures
      // still queued: the real frame at its moment, after them.
      uint32_t last_k = real_k;
      if (handed) {
        // (The blend thread queues this frame's pictures and moves g.out.next on: interp_run_job.)
      } else if (scheduled) {
        for (uint32_t i = 0; i < npics; ++i) {
          const Interp::Picture& pic = pics[i];
          if (pic.k == UINT32_MAX || (pic.real && (!show_real || !staged))) continue;
          // (A fill: Vulkan learns the lead from the picture's own time, `due`; the first present of a
          // readback waits for its GPU work.)
          present_at(pic.at, pic.k, moment, pic.real, float(g_interp.lead_ms), pic.fill ? pic.due : 0.0);
          last_k = pic.k;
        }
      } else if (staged && g_refresh_pace_on) {  // (outrun_present_on_refreshes: before a refresh)
        const double m = frame_moment();
        g_rp.slot_moment[g.slot] = m;
        g_interp.last_scheduled = std::max(refresh_pace_time(m, p2), g_interp.last_scheduled + 0.05);
        present_at(g_interp.last_scheduled, real_k, m, true, -1, 0, g_rseq);
      } else if (staged) {
        g_interp.last_scheduled = std::max(now_ms(), g_interp.last_scheduled + 0.05);
        present_at(g_interp.last_scheduled, real_k, 0, true, -1, 0, g_rseq);
      }
      if (!handed) g.out.next = (last_k + 1) % g.out.count;
      if (g_vk_async) {  // (a picture left out above: its fence to the dropped ones)
        std::lock_guard<std::mutex> lock(g_pq.mutex);
        for (uint32_t i = 0; i < g.out.count; ++i)
          if (g_vk_wait[i]) {
            vk_fence_dropped(g_vk_wait[i]);
            g_vk_wait[i] = VK_NULL_HANDLE;
          }
      }
    } else {
#if OUTRUN_D3D12
      if (REXCVAR_GET(gpu_native_refresh_log) > 0)
        refresh_note_present(g_rseq, now_ms(), frame_moment());
      present_to_presenter(g.out.next);
#endif
      g.out.next = (g.out.next + 1) % g.out.ring;  // (3, at 60 as before Frame Rate)
      note_picture();
    }
    note_present();
  }
  if (const int32_t every = REXCVAR_GET(outrun_test_snapshot_steps); every > 0) {
    const uint64_t steps = g_game_steps.load(std::memory_order_relaxed);
    static uint64_t last_steps = 0, frames_none = 0, frames_more = 0;  // (frames with no step / catch-up steps)
    if (last_steps && steps == last_steps) ++frames_none;
    if (last_steps && steps > last_steps + 1) ++frames_more;
    last_steps = steps;
    if (!g.snap_next) g.snap_next = uint64_t(every);
    if (steps >= g.snap_next) {
      REXKRNL_INFO("[snapshot] step {} frame {} draws {} hash {:016X} (frame rate {}, {:.0f} pictures a second; since "
                   "the last: {} frames with no step, {} with catch-up steps)", steps, g.frames + 1, g.snap_draws,
                   g.snap_hash, REXCVAR_GET(outrun_frame_rate), g_interp.on ? g_interp.target_hz : 60.0, frames_none,
                   frames_more);
      frames_none = frames_more = 0;
      while (g.snap_next <= steps) g.snap_next += uint64_t(every);
    }
    g.snap_hash = 0xCBF29CE484222325ull;
    g.snap_draws = 0;
  }
  // (What the next frame checks before blending: this frame's last submission.)
  // (Vulkan without g_vk_async: the real frame's fence was waited for, and reset, above: nothing to check.)
  if (!handed)  // (handed: the blend thread sets it)
    g_interp.last_fence = !g_interp.on ? nullptr
                          : interp_made_n ? g_interp.fences[g.slot][last_sub].get()
                          : g_vulkan && !g_vk_async ? nullptr : g.fence;
  g_interp.present_end_ms = now_ms();
  if (!handed) interp_frame_done(false);
  // Next frame records into the next slot once the GPU is done with the frame
  // that used it last (kFrames frames ago): the game thread doesn't wait for
  // this frame's GPU work, nor for one GPU clock stall.
  g.slot = (g.slot + 1) % kFrames;
  g.cmd = g.cmds[g.slot].get();
  // Frame Rate for the next frame (handed: once the blend thread is done with this one, blend_join).
  // (Handed: its job runs on while the next frame is recorded: interp_ensure_frames waits for it before it
  // makes more shared frames.)
  interp_next_frame_setup();
  g.fence = g.fences[g.slot].get();
  present_frame_finish(p0, p1, p2, p3);
}

// Frame Rate for the next frame: recorded through g_rec while it's above 60 (game thread).
void interp_next_frame_setup() {
  {
    uint32_t want = interp_mode();
    if (want <= 1) {  // (60, or a 60 Hz screen: a parked recording starts afresh when it comes on again)
      g_interp.park_until_ms = 0;
      g_interp.park_ms = 30000.0;
      g_interp.no_room = 0;
    } else if (interp_parked()) {
      want = 1;
#if defined(_WIN32)
      g_vblank.wanted.store(false, std::memory_order_relaxed);
#endif
    }
    interp_log_mode(want);
    const bool rec = want > 1 && interp_ensure() && interp_ensure_frames(want);
    if (rec && !g_interp.on) {
      g_interp.prev_ok = false;  // (last frame's draws weren't kept)
      g_interp.last_frame_ms = 0;  // (no interval across the time it was off: not a load-length frame)
      g_interp.calm = 0;
      g_interp.last_moment = g_interp.window_end = 0;
    }
    if (rec) interp_adapt();
    g_interp.subs = !rec ? 0 : std::min(Interp::kSubMax, g_interp.mode == Interp::kMapped ? want + 1 : want - 1);
    if (g_vulkan) g_interp.subs = std::min(g_interp.subs, uint32_t(REXCVAR_GET(gpu_native_interp_vk_blended)));
    g_pq.spacing.store(!rec ? 1000.0 / game_rate_hz()
                       : g_interp.mode == Interp::kEven ? 1000.0 / game_rate_hz() / g_interp.frame_n
                                                        : g_interp.step_ms,
                       std::memory_order_relaxed);
    g_interp.on = rec;
    g_rec.rec = rec;
    if (rec) {
      g_rec.real = g.cmd;
      g.cmd = &g_rec;
    }
    // Game frames only on a screen that isn't a whole multiple of 60 Hz: outrun_present_on_refreshes.
    const bool pace = !rec && refresh_pace_wanted();
    if (pace || REXCVAR_GET(gpu_native_refresh_log) > 0) refresh_follow();
    double phase = 0, period = 0;
    const bool on = pace && refresh_grid(&phase, &period);
    if (on != g_refresh_pace_on)
      REXKRNL_INFO("ORNATIVE frame rate: game frames {} (screen {:.2f} Hz)",
                   on ? fmt::format("each presented {:.1f} ms before one of the screen's refreshes",
                                    std::min(REXCVAR_GET(gpu_native_refresh_margin_ms) > 0
                                                 ? REXCVAR_GET(gpu_native_refresh_margin_ms)
                                                 : std::clamp(period * 0.3, 1.5, 4.0),
                                             period * 0.6))
                      : std::string("presented as soon as ready"),
                   on ? 1000.0 / period : display_refresh_hz());
    g_refresh_pace_on = on;
  }
}

// The end of present_frame: the next slot's last GPU work waited for, its timestamps and statistics.
void present_frame_finish(double p0, double p1, double p2, double p3) {
  const bool finished = g.pending[g.slot];
  const double p4 = now_ms();
  if (finished) { g.queue->waitForCommandFence(g.fence); g.pending[g.slot] = false; }
  // (The slot's blended frames read its upload ring and constants after the real list.)
  for (uint32_t s = 0; s < Interp::kSubMax; ++s)
    if (g_interp.pending[g.slot][s]) {
      g.queue->waitForCommandFence(g_interp.fences[g.slot][s].get());
      g_interp.pending[g.slot][s] = false;
    }
  if (g_interp.timed[g.slot] && g_interp.gpu_times) {  // the in-between pictures' GPU time (Direct3D 12)
    g_interp.gpu_times->queryResults();
    const uint64_t* ts = g_interp.gpu_times->getResults() + g.slot * Interp::kSubMax * 2;  // nanoseconds
    for (uint32_t s = 0; s < g_interp.timed[g.slot]; ++s) {
      const double ms = ts[2 * s + 1] > ts[2 * s] ? double(ts[2 * s + 1] - ts[2 * s]) / 1e6 : -1.0;
      if (ms >= 0 && ms < 50.0) g_interp.replay_gpu_ms += (ms - g_interp.replay_gpu_ms) * 0.05;
      if (ms >= 0) interp_note_need(ts[2 * s + 1], g_interp.due_sub[g.slot][s]);
      g_interp.due_sub[g.slot][s] = 0;
    }
    g_interp.timed[g.slot] = 0;
  }
  if (g_vulkan && g_vk_async) {  // outrun_present_on_refreshes' lead on Vulkan: from the present thread
    static std::vector<float> ends;
    {
      std::lock_guard<std::mutex> lock(g_pq.mutex);
      ends.swap(g_pq.paced_ends);
    }
    for (const float e : ends)
      if (e > -5.0f && e < 50.0f) refresh_pace_note_end(e);
    ends.clear();
  }
  if (finished || !g.pending[g.slot]) harvest_queries(g.slot);
  if (!g.pending[g.slot]) refl_harvest_time(g.slot);
  g.present_ms[0] = p1 - p0; g.present_ms[1] = p3 - p2; g.present_ms[2] = p4 - p3; g.present_ms[3] = now_ms() - p4;
  g.const_used = 0;
  g.const_dedup.clear();
  drain_debug_messages("frame");
  // GPU time of that finished frame's work (submitted at once, so no CPU gaps
  // inside), logged like the Xenos backend's "ge gpu time" line every 600 frames.
  if (g.timestamps && finished) {
    g.timestamps->queryResults();
    const uint64_t* ts = g.timestamps->getResults() + g.slot * 2;  // nanoseconds
    const double ms = ts[1] > ts[0] ? double(ts[1] - ts[0]) / 1e6 : 0.0;
    if (ms > 0 && ms < 50.0) g_interp.real_gpu_ms += (ms - g_interp.real_gpu_ms) * 0.05;
    if (ms > 0 && g_interp.on) interp_note_need(ts[1], g_interp.due_real[g.slot]);
    if (ms > 0 && REXCVAR_GET(gpu_native_refresh_log) > 0) refresh_note_gpu(g_rslot_seq[g.slot], gpu_ns_to_ms(ts[1]));
    if (const double m = g_rp.slot_moment[g.slot]; ms > 0 && m > 0 && !g_vulkan) {  // (outrun_present_on_refreshes' lead)
      if (const double end = gpu_ns_to_ms(ts[1]); end > 0 && end - m > -5.0 && end - m < 50.0) refresh_pace_note_end(end - m);
    }
    g_rp.slot_moment[g.slot] = 0;
    g_interp.due_real[g.slot] = 0;
    if (const double began = gpu_ns_to_ms(ts[0]); ms > 0 && began > 0 && g_interp.submitted[g.slot] > 0)
      g_interp.start_delay.add(began - g_interp.submitted[g.slot]);
    const uint64_t copy_start = g.timestamps->getResults()[2 * kFrames + g.slot];  // constants copy, just before the frame
    g.copy_ms_sum += ts[0] > copy_start && ts[0] - copy_start < 100000000ull ? double(ts[0] - copy_start) / 1e6 : 0.0;
    g.gpu_ms_sum += ms;
    g.gpu_ms_max = std::max(g.gpu_ms_max, ms);
    if (outrun::gpu_hang::Enabled()) {  // GPU hang diagnostics: the GPU's time per frame every ~10 s of a race
      if (outrun::player_log::RaceSeconds() >= 0) {
        if (g_hang.race_n == 0) g_hang.race_t0 = now_ms();
        g_hang.race_ms_sum += ms;
        g_hang.race_ms_max = std::max(g_hang.race_ms_max, ms);
        if (++g_hang.race_n >= 600) {
          const double secs = (now_ms() - g_hang.race_t0) / 1000.0;
          REXKRNL_INFO("GPU hang watch: race GPU time per frame {:.2f} ms (max {:.2f}) over {} frames, {:.1f} fps, at {}",
                       g_hang.race_ms_sum / g_hang.race_n, g_hang.race_ms_max, g_hang.race_n,
                       secs > 0 ? g_hang.race_n / secs : 0.0, outrun::player_log::Where());
          g_hang.race_ms_sum = g_hang.race_ms_max = 0;
          g_hang.race_n = 0;
        }
      } else {
        g_hang.race_ms_sum = g_hang.race_ms_max = 0;
        g_hang.race_n = 0;
      }
    }
    if (REXCVAR_GET(gpu_native_frame_stats) > 0 && ms > double(REXCVAR_GET(gpu_native_long_frame_ms)))
      REXKRNL_INFO("ORNATIVE long GPU frame {:.1f} ms (frame {})", ms, g.frames);
    if (++g.gpu_frames >= uint32_t(REXCVAR_GET(gpu_native_gpu_time_frames))) {
      REXKRNL_INFO("ORNATIVE gpu time per frame: {:.2f} ms (max {:.2f}) + constants copy {:.2f} ms",
                   g.gpu_ms_sum / g.gpu_frames, g.gpu_ms_max, g.copy_ms_sum / g.gpu_frames);
      g.gpu_ms_sum = g.gpu_ms_max = g.copy_ms_sum = 0;
      g.gpu_frames = 0;
    }
  }
  g.upload_used = 0;
  for (int i = 0; i < 5; ++i) { g.last_sect[i] = g.sect[i]; g.sect[i] = 0; }
  g.last_vdecode_ms = g.vdecode_ms; g.vdecode_ms = 0;
  g.last_flush_ms = g.flush_ms; g.last_alloc_ms = g.alloc_ms; g.last_hash_ms = g.hash_ms; g.flush_ms = g.alloc_ms = g.hash_ms = 0; g.last_flushes = g.flushes; g.flushes = 0;
  g.last_rehash_ms = g.rehash_ms; g.last_rehash_mb = g.rehash_mb; g.last_rehash_n = g.rehash_n; g.rehash_ms = g.rehash_mb = 0; g.rehash_n = 0;
  g.last_tex_decode_ms = g.tex_decode_ms; g.last_tex_mip_ms = g.tex_mip_ms; g.tex_decode_ms = g.tex_mip_ms = 0;
  g.last_vcache_hits = g.vcache_hits; g.last_vcache_misses = g.vcache_misses; g.vcache_hits = g.vcache_misses = 0;
  // Buffers dropped two or more frames ago are no longer used by the GPU.
  std::erase_if(g.retired_textures, [](const auto& r) {
    if (r.frame + kFrames > g.frames) return false;
    if (r.slot) g.free_slots.push_back(r.slot);
    return true;
  });
  std::erase_if(g.retired_sets, [](const auto& r) { return r.frame + kFrames <= g.frames; });
  std::erase_if(g_refl.retired, [](const auto& r) { return r.frame + kFrames <= g.frames; });
  std::erase_if(g.retired, [](const auto& r) {
    if (r.frame + kFrames > g.frames) return false;
    r.pool->free_lists[r.alloc.size_class].push_back(r.alloc);
    return true;
  });
  if ((g.frames % 600) == 0)
    for (auto it = g.vertex_cache.begin(); it != g.vertex_cache.end();) {
      if (g.frames - it->second.last_frame <= 600) { ++it; continue; }
      retire(g.vertex_pool, it->second.buffer);
      it = g.vertex_cache.erase(it);
    }
  if ((g.frames % 600) == 0)
    for (auto it = g.index_cache.begin(); it != g.index_cache.end();) {
      if (g.frames - it->second.last_frame <= 600) { ++it; continue; }
      retire(g.index_pool, it->second.buffer);
      it = g.index_cache.erase(it);
    }
  // Textures not drawn for 30 s give back their slot and memory (they decode
  // again if drawn later); ones that could not be prepared are tried again.
  // Kept for good, a long session (car select, a race into its later stages)
  // used up the descriptor slots.
  if ((g.frames % 600) == 300 && REXCVAR_GET(gpu_native_query_test) != 43)  // (test 43: kept for good, as before)
    for (auto it = g.textures_by_fetch.begin(); it != g.textures_by_fetch.end();) {
      ResolvedTexture& t = it->second;
      if (t.job) { ++it; continue; }
      if (t.texture && t.checked_frame + 1800 < g.frames) {
        g.retired_textures.push_back({g.frames, std::move(t.texture), t.slot});
        it = g.textures_by_fetch.erase(it);
      } else if (!t.texture && t.slot == UINT32_MAX) {
        it = g.textures_by_fetch.erase(it);
      } else {
        ++it;
      }
    }
  g.last_pipe_ms = g.pipe_ms; g.last_tex_ms = g.tex_ms; g.last_pipe_n = g.pipe_n; g.last_tex_n = g.tex_n;
  // The countdown's first picture (the loading screen gives way to it) brings ~115 textures at once: made there, as a
  // level load. The rest of the countdown spreads them like driving (the camera cut to the start line, ~65 more, cost
  // a 340 ms frame in the middle of the count with 5 ms a texture). After a retry most textures are still there and the
  // first picture asks for few (5 on the added courses): then the vertex buffers of a whole scene tell it (440 and more;
  // the loading screen has about 12). Looked at once the frame is done, so the first picture itself is always whole.
  constexpr uint32_t kSceneBuffers = 200;
  if (!outrun::player_log::Countdown()) {
    g.countdown_shown = false;
  } else if (const uint32_t buffers = g.last_vcache_hits + g.last_vcache_misses;
             !g.countdown_shown && (g.tex_requests >= 24 || buffers >= kSceneBuffers)) {
    g.countdown_shown = true;
    REXKRNL_INFO("ORNATIVE start countdown: first picture at frame {} ({} new textures, {} vertex buffers); textures are "
                 "spread from here", g.frames, g.tex_requests, buffers);
  }
  g.pipe_ms = g.tex_ms = 0; g.pipe_n = g.tex_n = 0; g.tex_requests = 0;
  g.tex_commit_ms = 0; g.last_tex_waiting = g.tex_waiting; g.tex_waiting = 0;
  if ((g.frames % kStatsFrames) == kStatsFrames - 1) {
    auto used = [](const BufferPool& p) {
      uint64_t free_bytes = 0;
      for (uint32_t c = 0; c < kSizeClasses; ++c) free_bytes += p.free_lists[c].size() * class_bytes(c);
      return fmt::format("{} chunks, {:.1f} MB free-listed, {:.1f} MB bump left", p.chunks.size(), free_bytes / 1048576.0,
                         p.bump == UINT64_MAX ? 0.0 : (p.chunk - std::min(p.bump, p.chunk)) / 1048576.0);
    };
    REXKRNL_INFO("ORNATIVE pools: vertex {} ({} entries); index {} ({} entries); upload ring peak {:.1f} of {:.0f} MB, "
                 "constants peak {:.2f} of {:.0f} MB, {} mid-frame flushes (last minute); texture slots {} of {} ({} free), "
                 "{} cached textures; samplers {} of {}; {} cache fills before the frame list so far",
                 used(g.vertex_pool), g.vertex_cache.size(), used(g.index_pool), g.index_cache.size(),
                 g.upload_peak / 1048576.0, kSlotUpload / 1048576.0, g.const_peak / 1048576.0, kSlotConsts / 1048576.0,
                 g.flushes_600, g.next_slot, kTextureSlots, g.free_slots.size(), g.textures_by_fetch.size(),
                 g.sampler_objects.size() + 1, kSamplerSlots, g.cache_fills_total);
    g.upload_peak = g.const_peak = 0;
    g.flushes_600 = 0;
    // Video memory this process uses on the adapter (local: VRAM, or the iGPU's
    // carve-out; non-local: system memory the GPU reads), and the render-target sets.
#if OUTRUN_D3D12
    IDXGIAdapter3* adapter3 = nullptr;
    if (IDXGIAdapter1* adapter = g_vulkan ? nullptr : static_cast<D3D12Device*>(g.device.get())->adapter;
        adapter && SUCCEEDED(adapter->QueryInterface(IID_PPV_ARGS(&adapter3)))) {
      DXGI_QUERY_VIDEO_MEMORY_INFO local{}, nonlocal{};
      adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local);
      adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonlocal);
      adapter3->Release();
      auto texels = [](const RenderTexture* t) {
        const RenderTextureDesc& d = static_cast<const D3D12Texture*>(t)->desc;
        return uint64_t(d.width) * d.height * uint32_t(d.multisampling.sampleCount);
      };
      uint64_t sets = 0;  // depth-stencil and own colour (multisampled sets), 4 bytes per sample
      for (const auto& [key, s] : g.scene_sets)
        if (s.depth) sets += ((s.color ? texels(s.color.get()) : 0) + texels(s.depth.get())) * 4;
      if (g.scene_depth) sets += ((g.scene ? texels(g.scene.get()) : 0) + texels(g.scene_depth.get())) * 4;
      REXKRNL_INFO("ORNATIVE video memory: {:.0f} MB local, {:.0f} MB non-local; {} target sets ~{:.0f} MB, {} colour targets "
                   "~{:.0f} MB", local.CurrentUsage / 1048576.0, nonlocal.CurrentUsage / 1048576.0, g.scene_sets.size() + 1,
                   sets / 1048576.0, g.color_targets.size(),
                   g.color_targets.size() * double(g_scene_w) * g_scene_h * 4 / 1048576.0);
    }
#endif
  }
  if (++g.frames == 1 || (g.frames % kStatsFrames) == 0) {
    REXKRNL_INFO("ORNATIVE frame {}: {} draws, {} skipped (shader {} decl {} prim {} range {} stream {} pipeline {}), "
                 "{} depth copies in all; occlusion queries {} begun, {} read, {} objects",
                 g.frames, g.draws, g.skipped, g.skip_reason[0], g.skip_reason[1], g.skip_reason[2],
                 g.skip_reason[3], g.skip_reason[4], g.skip_reason[5], g.depth_copies, g_occ.begins, g_occ.reads,
                 g_occ.slot_of.size());
    g_occ.begins = g_occ.reads = 0;
  }
}

// Submits what has been recorded this frame, waits, and carries on with an
// empty upload ring (level loads upload far more texture data than fits).
void flush_mid_frame() {
  if (!g.recording) { g.upload_used = 0; return; }
  const double t0 = now_ms();
  struct T { double t0; ~T() { g.flush_ms += now_ms() - t0; } } timer{t0};
  close_open_query();
  g.cmd->end();
  g_hang.open = false;
  submit_frame_lists(nullptr, 0, nullptr, 0);
  g.queue->waitForCommandFence(g.fence);
  g.upload_used = 0;
  g.const_used = 0;
  g.const_dedup.clear();
  g.cmd->begin();
  hang_list_begun();
  g_rec.bad = true;  // (Frame Rate: the first part is gone; this frame isn't replayed)
  g.layout_bound = false;
  g.bound_fb = nullptr;
  bind_target();
  ++g.flushes;
  ++g.flushes_600;
}

// Depth resolve (D3DRESOLVE_DEPTHSTENCIL, flag 0x4): the scene's depth into an
// R32F texture the game samples (the ZSprite pass reads it back as depth).
// Sample 0 of each pixel, as the game asks for one fragment. While nothing has
// written depth since its last clear, a 1x1 texture of the clear value is
// enough (and cheaper); otherwise a compute pass copies the whole target.
constexpr char kDepthCopyShader[] = R"(
#ifdef MSAA
Texture2DMS<float> src : register(t0);
#else
Texture2D<float> src : register(t0);
#endif
RWTexture2D<float> dst : register(u1);
[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID) {
  uint w, h;
  dst.GetDimensions(w, h);
  if (id.x >= w || id.y >= h) return;
#ifdef MSAA
  dst[id.xy] = src.Load(int2(id.xy), 0);
#else
  dst[id.xy] = src.Load(int3(id.xy, 0));
#endif
}
)";

// The depth copy for a single-sampled or a multisampled depth target (passes
// the 360 draws at 1x have 1x targets here).
bool ensure_depth_pass(bool msaa) {
  if (g.depth_pipe[msaa]) return true;
  if (g.depth_pass_failed) return false;
  g.depth_pass_failed = true;  // until it is up
  std::string source = kDepthCopyShader;
  if (msaa) source = "#define MSAA 1\n" + source;
  std::vector<uint8_t> dxil;
  std::string errors;
  if (!outrun::native_shaders::CompileDxil(source, L"cs_6_0", dxil, errors)) {
    REXKRNL_WARN("ORNATIVE depth copy shader: {}", errors.substr(0, 300));
    return false;
  }
  if (!g.depth_layout) {
    RenderDescriptorSetBuilder sb;
    sb.begin();
    sb.addTexture(0);
    sb.addReadWriteTexture(1);
    sb.end();
    RenderPipelineLayoutBuilder lb;
    lb.begin();
    lb.addDescriptorSet(sb);
    lb.end();
    g.depth_layout = lb.create(g.device.get());
  }
  g.depth_shader[msaa] = g.device->createShader(dxil.data(), dxil.size(), "main",
                                               g_vulkan ? RenderShaderFormat::SPIRV : RenderShaderFormat::DXIL);
  g.depth_pipe[msaa] =
      g.device->createComputePipeline(RenderComputePipelineDesc(g.depth_layout.get(), g.depth_shader[msaa].get(), 8, 8, 1));
  if (!g.depth_pipe[msaa]) return false;
  g.depth_pass_failed = false;
  return true;
}

void native_depth_resolve(uint32_t dest) {
  if (g.bound_scene) {
    apply_pending_clears();
    apply_pending_restore();
  }
  ResolvedTexture& r = g.resolved[dest];
  r.is_depth = true;
  r.shadow_map = is_shadow_pair(g.guest_rt, g.guest_depth);
  // Other guest textures over its memory (an A8R8G8B8 view of the words) find it.
  if (const uint32_t base = g32(dest + 32) & 0xFFFFF000u) g.resolved_base[base] = dest;
  if (!g.depth_written || !depth_copy_on()) {  // every texel is the clear value
    const float value = g.depth_clear;
    r.depth_pending = false;
    if (r.texture && r.span == 1 && r.content == uint64_t(std::bit_cast<uint32_t>(value))) return;
    if (r.texture) g.retired_textures.push_back({g.frames, std::move(r.texture), r.slot});
    r.texture = g.device->createTexture(RenderTextureDesc::Texture2D(1, 1, 1, RenderFormat::R32_FLOAT));
    r.slot = alloc_texture_slot();
    r.span = 1;
    r.content = std::bit_cast<uint32_t>(value);
    ensure_room(512);
    const uint64_t off = upload_alloc(256, 512);
    if (off == UINT64_MAX) return;
    std::memcpy(g.upload_ptr + off, &value, 4);
    g.cmd->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(r.texture.get(), RenderTextureLayout::COPY_DEST));
    hang_op(kHangCopyTexture), g.cmd->copyTextureRegion(RenderTextureCopyLocation::Subresource(r.texture.get(), 0),
                             RenderTextureCopyLocation::PlacedFootprint(g.upload.get(), RenderFormat::R32_FLOAT, 1, 1, 1, 64, off));
    g.cmd->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(r.texture.get(), RenderTextureLayout::SHADER_READ));
    g.textures->setTexture(r.slot, r.texture.get(), RenderTextureLayout::SHADER_READ);
    g.bound_fb = nullptr;
    bind_target();
    return;
  }
  const bool msaa = g.scene_msaa.sampleCount != RenderSampleCount::COUNT_1;
  if (!ensure_depth_pass(msaa)) return;
  RenderTexture* src = g.scene_depth.get();
  // The destination texture's own size (fetch dword 2 at +36), within the
  // depth target: the shadow map is 1024x1024, the scene's depth 1280x720.
  const uint32_t d2 = g32(dest + 36);
  const SceneScale k = pair_scale(g.guest_rt, g.guest_depth);
  const uint32_t tw = std::min(g.scene_tw, ((d2 & 0x1FFF) + 1) * k);
  const uint32_t th = std::min(g.scene_th, (((d2 >> 13) & 0x1FFF) + 1) * k);
  if (r.texture && r.span == 0 && r.w == tw && r.h == th && r.content == g.depth_gen && r.depth_src == src)
    return;  // already holds this depth
  if (!r.texture || r.span != 0 || r.w != tw || r.h != th) {  // full size
    if (r.texture) g.retired_textures.push_back({g.frames, std::move(r.texture), r.slot});
    r.texture = g.device->createTexture(RenderTextureDesc::Texture2D(tw, th, 1, RenderFormat::R32_FLOAT, kStorageFlags));
    r.slot = alloc_texture_slot();
    r.span = 0;
    r.w = tw;
    r.h = th;
    r.depth_src = nullptr;
    if (r.shadow_map) {  // (each new size once: Vehicle Detail, Car Shadows and the Render Scale pick it)
      static std::set<uint32_t> sizes;
      if (sizes.insert(tw).second) REXKRNL_INFO("ORNATIVE car shadows: shadow map {}x{} (Car Shadows {})", tw, th, outrun::vehicle_detail::CarShadows());
    }
  }
  if (r.depth_src != src) {
    // A set reading this depth target (a resolve from another pass's depth
    // gets a new one: the old may still be read by a frame in flight).
    RenderDescriptorSetBuilder sb;
    sb.begin();
    sb.addTexture(0);
    sb.addReadWriteTexture(1);
    sb.end();
    std::unique_ptr<RenderDescriptorSet>& set = g.depth_sets[dest];
    if (set) g.retired_sets.push_back({g.frames, std::move(set)});
    set = sb.create(g.device.get());
    if (!g.depth_view)  // a pass set swapped in (bind_target) has its own view, made here
      g.depth_view = src->createTextureView(RenderTextureViewDesc::Texture2D(kDepthFormat));
    set->setTexture(0, src, RenderTextureLayout::SHADER_READ, g.depth_view.get());
    set->setTexture(1, r.texture.get(), RenderTextureLayout::GENERAL);
    r.depth_src = src;
    r.depth_src_msaa = msaa;
    r.content = 0;
  }
  if (!r.depth_pending) {
    r.depth_pending = true;
    g.depth_pending.push_back(dest);
  }
}

// The copy of a recorded depth resolve: the scene depth as it is now.
void copy_pending_depth(uint32_t dest, ResolvedTexture& r) {
  r.depth_pending = false;
  std::erase(g.depth_pending, dest);
  if (r.content == g.depth_gen || !r.depth_src) return;
  // The depth target the resolve read (its set's, bound or parked now).
  g.cmd->barriers(RenderBarrierStage::COMPUTE, {RenderTextureBarrier(r.depth_src, RenderTextureLayout::SHADER_READ),
                                                RenderTextureBarrier(r.texture.get(), RenderTextureLayout::GENERAL)});
  g.cmd->setComputePipelineLayout(g.depth_layout.get());
  g.cmd->setPipeline(g.depth_pipe[r.depth_src_msaa].get());
  g.cmd->setComputeDescriptorSet(g.depth_sets[dest].get(), 0);
  hang_op(kHangDispatch), g.cmd->dispatch((r.w + 7) / 8, (r.h + 7) / 8, 1);
  r.content = g.depth_gen;
  ++g.depth_copies;
  g.cmd->barriers(RenderBarrierStage::GRAPHICS, {RenderTextureBarrier(r.depth_src, RenderTextureLayout::DEPTH_WRITE),
                                                 RenderTextureBarrier(r.texture.get(), RenderTextureLayout::SHADER_READ)});
  g.textures->setTexture(r.slot, r.texture.get(), RenderTextureLayout::SHADER_READ);
  g.bound_fb = nullptr;
  bind_target();
}

// Before a draw or clear changes the scene depth: recorded depth resolves are
// copied now if their texture has been sampled lately (so it gets the depth as
// it was at the resolve); the rest stay recorded and cost nothing unless a
// draw samples them later (then they get the depth of that moment).
void depth_will_change() {
  for (size_t i = 0; i < g.depth_pending.size();) {
    const uint32_t dest = g.depth_pending[i];
    ResolvedTexture& r = g.resolved[dest];
    if (r.depth_used_frame && r.depth_used_frame + 120 > g.frames + 1)
      copy_pending_depth(dest, r);  // erases it from the list
    else
      ++i;
  }
}

// A depth resolve sampled through a k_8_8_8_8 texture (A8R8G8B8 swizzle) reads
// the D24S8 words the 360 resolved: R depth bits 8-15, G bits 0-7, B the
// stencil (0 here), A bits 16-23. The race copies them into a colour surface
// that shares EDRAM with a depth surface, which then holds that depth again.
constexpr char kDepthWordsShader[] = R"(
Texture2D<float> src : register(t0);
[[vk::image_format("rgba8")]] RWTexture2D<float4> dst : register(u1);  // (SPIR-V: the R8G8B8A8 target's format)
[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID) {
  uint w, h, sw, sh;
  dst.GetDimensions(w, h);
  if (id.x >= w || id.y >= h) return;
  src.GetDimensions(sw, sh);
  // round(), not + 0.5: 16777215.5 rounds to 2^24 in a float, so depth 1 lost its top byte.
  const uint d = min(uint(round(saturate(src.Load(int3(min(id.xy, uint2(sw - 1, sh - 1)), 0))) * 16777215.0)), 0xFFFFFFu);
  dst[id.xy] = float4((d >> 8) & 0xFF, d & 0xFF, 0, d >> 16) / 255.0;
}
)";

bool ensure_words_pass() {
  if (g.words_pipe) return true;
  if (!g.depth_layout && !ensure_depth_pass(false)) return false;
  static bool failed = false;
  if (failed) return false;
  failed = true;  // until it is up
  std::vector<uint8_t> dxil;
  std::string errors;
  if (!outrun::native_shaders::CompileDxil(kDepthWordsShader, L"cs_6_0", dxil, errors)) {
    REXKRNL_WARN("ORNATIVE depth words shader: {}", errors.substr(0, 300));
    return false;
  }
  g.words_shader = g.device->createShader(dxil.data(), dxil.size(), "main",
                                         g_vulkan ? RenderShaderFormat::SPIRV : RenderShaderFormat::DXIL);
  g.words_pipe =
      g.device->createComputePipeline(RenderComputePipelineDesc(g.depth_layout.get(), g.words_shader.get(), 8, 8, 1));
  if (!g.words_pipe) return false;
  failed = false;
  return true;
}

// The words of depth resolve `dest`, made again when its depth has changed.
uint32_t depth_words_slot(uint32_t dest, ResolvedTexture& r, bool may_commit) {
  if (!may_commit) return r.words ? r.words_slot : r.slot;
  r.depth_used_frame = g.frames + 1;
  if (r.depth_pending) copy_pending_depth(dest, r);
  if (!ensure_words_pass()) return r.slot;
  const uint32_t ww = r.span == 0 ? r.w : g_scene_w, wh = r.span == 0 ? r.h : g_scene_h;  // the depth's size
  if (!r.words || r.words_w != ww || r.words_h != wh) {
    if (r.words) g.retired_textures.push_back({g.frames, std::move(r.words), 0});
    r.words = g.device->createTexture(RenderTextureDesc::Texture2D(ww, wh, 1, RenderFormat::R8G8B8A8_UNORM, kStorageFlags));
    if (!r.words_slot) {
      r.words_slot = alloc_texture_slot();
      REXKRNL_INFO("ORNATIVE depth resolve {:08X} read as D24S8 words: slot {}", dest, r.words_slot);
    }
    g.textures->setTexture(r.words_slot, r.words.get(), RenderTextureLayout::SHADER_READ);
    r.words_w = ww;
    r.words_h = wh;
    r.words_src = nullptr;  // a set for the new texture
  }
  if (r.words_src == r.texture.get() && r.words_span == r.span && r.words_content == r.content) return r.words_slot;
  if (r.words_src != r.texture.get()) {  // a new depth texture: a set for it (the old one may be in flight)
    RenderDescriptorSetBuilder sb;
    sb.begin();
    sb.addTexture(0);
    sb.addReadWriteTexture(1);
    sb.end();
    if (r.words_set) g.retired_sets.push_back({g.frames, std::move(r.words_set)});
    r.words_set = sb.create(g.device.get());
    r.words_set->setTexture(0, r.texture.get(), RenderTextureLayout::SHADER_READ);
    r.words_set->setTexture(1, r.words.get(), RenderTextureLayout::GENERAL);
  }
  g.cmd->barriers(RenderBarrierStage::COMPUTE, {RenderTextureBarrier(r.texture.get(), RenderTextureLayout::SHADER_READ),
                                                RenderTextureBarrier(r.words.get(), RenderTextureLayout::GENERAL)});
  g.cmd->setComputePipelineLayout(g.depth_layout.get());
  g.cmd->setPipeline(g.words_pipe.get());
  g.cmd->setComputeDescriptorSet(r.words_set.get(), 0);
  hang_op(kHangDispatch), g.cmd->dispatch((r.words_w + 7) / 8, (r.words_h + 7) / 8, 1);
  g.cmd->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(r.words.get(), RenderTextureLayout::SHADER_READ));
  r.words_src = r.texture.get();
  r.words_span = r.span;
  r.words_content = r.content;
  return r.words_slot;
}

// EDRAM colour -> depth: a depth surface bound at the EDRAM address of a colour
// surface drawn there alone since holds that colour's words as D24S8 (depth in
// the upper 24 bits of R | G << 8 | B << 16 | A << 24), with the two 40-sample
// halves of each 80-sample tile row swapped, as Xenos lays depth out in EDRAM.
constexpr char kRestoreVertexShader[] = R"(
float4 main(uint id : SV_VertexID) : SV_Position {
  const float2 p = float2((id << 1) & 2, id & 2);
  return float4(p * float2(2, -2) + float2(-1, 1), 0, 1);
}
)";
constexpr char kRestorePixelShader[] = R"(
Texture2D<float4> src : register(t0);
float main(float4 pos : SV_Position) : SV_Depth {
  const int x = int(pos.x), y = int(pos.y);
  int xs = (x % 80) < 40 ? x + 40 : x - 40;
  // A frame whose width is not whole 80-sample tiles (ultrawide 1720: 21.5 tiles): the first half of
  // its last tile row has its words past the surface, where nothing was drawn (on the 360 the pitch
  // runs on to the tile's end). It takes the depth 40 samples to its left (words at x - 80), not
  // 0, which put a "near" strip down the frame's right edge (the sun's rays stopped 40 px short).
  uint w, h;
  src.GetDimensions(w, h);
  if (xs >= int(w)) xs = max(x - 80, 0);
  const uint4 b = uint4(round(saturate(src.Load(int3(xs, y, 0))) * 255.0));
  return float(b.g | (b.b << 8) | (b.a << 16)) / 16777215.0;
}
)";

RenderPipeline* restore_pipeline(RenderSampleCounts samples) {
  const uint32_t i = std::min<uint32_t>(uint32_t(samples), 4);
  if (g.restore_pipe[i]) return g.restore_pipe[i].get();
  if (g.restore_failed) return nullptr;
  if (!g.restore_layout) {
    g.restore_failed = true;  // until it is up
    std::vector<uint8_t> vs, ps;
    std::string errors;
    if (!outrun::native_shaders::CompileDxil(kRestoreVertexShader, L"vs_6_0", vs, errors) ||
        !outrun::native_shaders::CompileDxil(kRestorePixelShader, L"ps_6_0", ps, errors)) {
      REXKRNL_WARN("ORNATIVE depth restore shaders: {}", errors.substr(0, 300));
      return nullptr;
    }
    const RenderShaderFormat format = g_vulkan ? RenderShaderFormat::SPIRV : RenderShaderFormat::DXIL;
    g.restore_vs = g.device->createShader(vs.data(), vs.size(), "main", format);
    g.restore_ps = g.device->createShader(ps.data(), ps.size(), "main", format);
    RenderDescriptorSetBuilder sb;
    sb.begin();
    sb.addTexture(0);
    sb.end();
    RenderPipelineLayoutBuilder lb;
    lb.begin();
    lb.addDescriptorSet(sb);
    lb.end();
    g.restore_layout = lb.create(g.device.get());
    g.restore_failed = false;
  }
  RenderGraphicsPipelineDesc d;
  d.pipelineLayout = g.restore_layout.get();
  d.vertexShader = g.restore_vs.get();
  d.pixelShader = g.restore_ps.get();
  d.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
  d.renderTargetFormat[0] = kSceneFormat;
  d.renderTargetCount = 1;
  RenderBlendDesc blend = RenderBlendDesc::Copy();
  blend.renderTargetWriteMask = 0;
  d.renderTargetBlend[0] = blend;
  d.multisampling = RenderMultisampling(samples);
  d.depthTargetFormat = kDepthFormat;
  d.depthEnabled = true;
  d.depthWriteEnabled = true;
  d.depthFunction = RenderComparisonFunction::ALWAYS;
  d.cullMode = RenderCullMode::NONE;
  g.restore_pipe[i] = g.device->createGraphicsPipeline(d);
  if (g.restore_pipe[i] && !pipeline_ok(g.restore_pipe[i].get())) {
    REXKRNL_WARN("ORNATIVE depth restore pipeline failed to create");
    g.restore_pipe[i].reset();
    g.restore_failed = true;
  }
  return g.restore_pipe[i].get();
}

// Runs a restore bind_target found for the bound set (after the deferred
// resolve clears, which came first on the 360).
void apply_pending_restore() {
  if (!g.restore_rt || !g.bound_scene || !g.guest_depth) return;
  const uint32_t rt = g.restore_rt;
  g.restore_rt = 0;
  g.edram_color.erase(g32(g.guest_depth + 28) & 0xFFF);
  if (REXCVAR_GET(gpu_native_query_test) == 41) return;  // test: no rebuild
  RenderPipeline* pipe = restore_pipeline(g.scene_msaa.sampleCount);
  if (!pipe) return;
  RenderTexture* src = color_target(rt).color.get();
  std::unique_ptr<RenderDescriptorSet>& set = g.restore_sets[rt];
  if (!set) {
    RenderDescriptorSetBuilder sb;
    sb.begin();
    sb.addTexture(0);
    sb.end();
    set = sb.create(g.device.get());
    set->setTexture(0, src, RenderTextureLayout::SHADER_READ);
  }
  depth_will_change();  // resolves of the old depth that are still to be copied
  g.cmd->barriers(RenderBarrierStage::GRAPHICS,
                  {RenderTextureBarrier(src, RenderTextureLayout::SHADER_READ),
                   RenderTextureBarrier(g.scene_color, RenderTextureLayout::COLOR_WRITE),
                   RenderTextureBarrier(g.scene_depth.get(), RenderTextureLayout::DEPTH_WRITE)});
  g.cmd->setFramebuffer(g.scene_fb.get());
  g.bound_fb = g.scene_fb.get();
  g.cmd->setGraphicsPipelineLayout(g.restore_layout.get());
  g.cmd->setPipeline(pipe);
  g.cmd->setGraphicsDescriptorSet(set.get(), 0);
  const RenderViewport viewport(0, 0, float(g.scene_tw), float(g.scene_th), 0, 1);
  g.cmd->setViewports(&viewport, 1);
  const RenderRect scissor(0, 0, g.scene_tw, g.scene_th);
  g.cmd->setScissors(&scissor, 1);
  hang_op(kHangDrawFull), g.cmd->drawInstanced(3, 1, 0, 0);
  g.layout_bound = false;  // the next draw binds the game's layout again
  g.depth_written = true;
  ++g.depth_gen;
  NTRACE("  depth {:08X} rebuilt from colour {:08X} (EDRAM {:03X})", g.guest_depth, rt, g32(g.guest_depth + 28) & 0xFFF);
}

// --- Full-picture smoothing (gpu_native_post_aa, more-aa) ------------------------------------
// Once the 3D picture of a race frame is finished (glare, sun and lens flare included), just
// before the first HUD sprite is drawn over it, the scene is resolved and smoothed by an
// FXAA-style pass written back into the scene target; the HUD and its text then draw on top,
// sharp. Frames with little 3D (menus) are left alone. A frame whose HUD never comes (HUD Off)
// is smoothed just before its resolve to the front buffer.
constexpr char kPostAaPixelShader[] = R"(
struct Params { float2 rcp; float2 size; };
[[vk::push_constant]] ConstantBuffer<Params> g_p : register(b0);
Texture2D<float4> src : register(t0);
SamplerState lin : register(s1);
float luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
float at(int2 p) { return luma(src.Load(int3(clamp(p, int2(0, 0), int2(g_p.size) - 1), 0)).rgb); }
float lin_luma(float2 uv) { return luma(src.SampleLevel(lin, uv, 0).rgb); }
float4 main(float4 pos : SV_Position) : SV_Target {
  const int2 ip = int2(pos.xy);
  const float2 uv = pos.xy * g_p.rcp;
  const float4 cM = src.Load(int3(ip, 0));
  const float lM = luma(cM.rgb);
  const float lN = at(ip + int2(0, -1)), lS = at(ip + int2(0, 1)), lW = at(ip + int2(-1, 0)), lE = at(ip + int2(1, 0));
  const float lMax = max(lM, max(max(lN, lS), max(lW, lE))), lMin = min(lM, min(min(lN, lS), min(lW, lE)));
  const float range = lMax - lMin;
  [branch] if (range < max(0.0312, lMax * 0.125)) return cM;
  const float lNW = at(ip + int2(-1, -1)), lNE = at(ip + int2(1, -1)), lSW = at(ip + int2(-1, 1)), lSE = at(ip + int2(1, 1));
  // Which way the edge runs: a horizontal edge changes most from top to bottom.
  const float vert = 2.0 * abs(lN + lS - 2.0 * lM) + abs(lNW + lSW - 2.0 * lW) + abs(lNE + lSE - 2.0 * lE);
  const float horz = 2.0 * abs(lW + lE - 2.0 * lM) + abs(lNW + lNE - 2.0 * lN) + abs(lSW + lSE - 2.0 * lS);
  const bool horizontal = vert >= horz;
  // Sub-pixel: how far this pixel stands out from its 3x3 neighbourhood.
  const float avg = (2.0 * (lN + lS + lW + lE) + (lNW + lNE + lSW + lSE)) / 12.0;
  float sub = saturate(abs(avg - lM) / range);
  sub = sub * sub * (3.0 - 2.0 * sub);
  sub = sub * sub * 0.75;
  // The side of the pixel the edge lies on.
  const float l1 = horizontal ? lN : lW, l2 = horizontal ? lS : lE;
  const float g1 = abs(l1 - lM), g2 = abs(l2 - lM);
  float step = horizontal ? g_p.rcp.y : g_p.rcp.x;
  float lEdge, grad;
  if (g1 >= g2) { step = -step; lEdge = 0.5 * (l1 + lM); grad = g1; }
  else { lEdge = 0.5 * (l2 + lM); grad = g2; }
  float2 uvE = uv;
  if (horizontal) uvE.y += 0.5 * step; else uvE.x += 0.5 * step;
  const float2 off = horizontal ? float2(g_p.rcp.x, 0.0) : float2(0.0, g_p.rcp.y);
  const float gradScaled = 0.25 * grad;
  // Walk along the edge both ways until its contrast ends.
  float2 p1 = uvE - off, p2 = uvE + off;
  float d1 = lin_luma(p1) - lEdge, d2 = lin_luma(p2) - lEdge;
  bool r1 = abs(d1) >= gradScaled, r2 = abs(d2) >= gradScaled;
  static const float q[10] = {1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 4.0, 8.0};
  [loop] for (int i = 0; i < 10 && !(r1 && r2); ++i) {
    if (!r1) { p1 -= off * q[i]; d1 = lin_luma(p1) - lEdge; r1 = abs(d1) >= gradScaled; }
    if (!r2) { p2 += off * q[i]; d2 = lin_luma(p2) - lEdge; r2 = abs(d2) >= gradScaled; }
  }
  const float dist1 = horizontal ? uv.x - p1.x : uv.y - p1.y;
  const float dist2 = horizontal ? p2.x - uv.x : p2.y - uv.y;
  const bool closer1 = dist1 < dist2;
  const float dmin = min(dist1, dist2), len = dist1 + dist2;
  const bool right_way = ((closer1 ? d1 : d2) < 0.0) != (lM < lEdge);
  const float edge = right_way ? 0.5 - dmin / len : 0.0;
  const float f = max(edge, sub);
  float2 uvF = uv;
  if (horizontal) uvF.y += f * step; else uvF.x += f * step;
  return float4(src.SampleLevel(lin, uvF, 0).rgb, cM.a);
}
)";


void post_aa_builder(RenderDescriptorSetBuilder& sb) {
  sb.begin();
  sb.addTexture(0);
  sb.addImmutableSampler(1, g_paa.sampler.get());
  sb.end();
}

RenderPipeline* post_aa_pipeline(RenderSampleCounts samples) {
  const uint32_t i = std::min<uint32_t>(uint32_t(samples), 4);
  if (g_paa.pipe[i]) return g_paa.pipe[i].get();
  if (g_paa.failed) return nullptr;
  if (!g_paa.layout) {
    g_paa.failed = true;  // until it is up
    std::vector<uint8_t> vs, ps;
    std::string errors;
    if (!outrun::native_shaders::CompileDxil(kRestoreVertexShader, L"vs_6_0", vs, errors) ||
        !outrun::native_shaders::CompileDxil(kPostAaPixelShader, L"ps_6_0", ps, errors)) {
      REXKRNL_WARN("ORNATIVE full-picture smoothing shaders: {}", errors.substr(0, 300));
      return nullptr;
    }
    const RenderShaderFormat format = g_vulkan ? RenderShaderFormat::SPIRV : RenderShaderFormat::DXIL;
    g_paa.vs = g.device->createShader(vs.data(), vs.size(), "main", format);
    g_paa.ps = g.device->createShader(ps.data(), ps.size(), "main", format);
    RenderSamplerDesc sd;
    sd.minFilter = RenderFilter::LINEAR;
    sd.magFilter = RenderFilter::LINEAR;
    sd.mipmapMode = RenderMipmapMode::NEAREST;
    sd.addressU = sd.addressV = sd.addressW = RenderTextureAddressMode::CLAMP;
    g_paa.sampler = g.device->createSampler(sd);
    RenderDescriptorSetBuilder sb;
    post_aa_builder(sb);
    RenderPipelineLayoutBuilder lb;
    lb.begin();
    lb.addPushConstant(0, 0, 16, RenderShaderStageFlag::PIXEL);
    lb.addDescriptorSet(sb);
    lb.end();
    g_paa.layout = lb.create(g.device.get());
    g_paa.failed = false;
  }
  RenderGraphicsPipelineDesc d;
  d.pipelineLayout = g_paa.layout.get();
  d.vertexShader = g_paa.vs.get();
  d.pixelShader = g_paa.ps.get();
  d.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
  d.renderTargetFormat[0] = kSceneFormat;
  d.renderTargetCount = 1;
  d.renderTargetBlend[0] = RenderBlendDesc::Copy();
  d.multisampling = RenderMultisampling(samples);
  d.depthTargetFormat = kDepthFormat;
  d.depthEnabled = false;
  d.depthWriteEnabled = false;
  d.cullMode = RenderCullMode::NONE;
  g_paa.pipe[i] = g.device->createGraphicsPipeline(d);
  if (g_paa.pipe[i] && !pipeline_ok(g_paa.pipe[i].get())) {
    REXKRNL_WARN("ORNATIVE full-picture smoothing pipeline failed to create");
    g_paa.pipe[i].reset();
    g_paa.failed = true;
  }
  return g_paa.pipe[i].get();
}

// Smooths the bound scene target's picture in place (it stays bound).
void post_aa_apply() {
  g_paa.done = true;
  if (!g.bound_scene || !g.scene_color || !g.scene_fb) return;
  const bool smaa = REXCVAR_GET(gpu_native_post_aa) == 2;  // Smooth Picture = SMAA
  RenderPipeline* pipe = smaa ? nullptr : post_aa_pipeline(g.scene_msaa.sampleCount);
  if (smaa ? !smaa_setup() : !pipe) return;
  const uint32_t w = g.scene_tw, h = g.scene_th;
  if (!g_paa.src || g_paa.w != w || g_paa.h != h) {
    if (g_paa.src) g.retired_textures.push_back({g.frames, std::move(g_paa.src), 0});
    if (g_paa.set) g.retired_sets.push_back({g.frames, std::move(g_paa.set)});
    g_paa.src = g.device->createTexture(RenderTextureDesc::ColorTarget(w, h, kSceneFormat, RenderMultisampling()));
    if (!g_paa.src) return;
    g_paa.w = w;
    g_paa.h = h;
  }
  if (!smaa && !g_paa.set) {
    RenderDescriptorSetBuilder sb;
    post_aa_builder(sb);
    g_paa.set = sb.create(g.device.get());
    g_paa.set->setTexture(0, g_paa.src.get(), RenderTextureLayout::SHADER_READ);
  }
  copy_scene_to(g_paa.src.get());
  if (smaa) {
    smaa_apply();
    return;
  }
  g.cmd->barriers(RenderBarrierStage::GRAPHICS,
                  {RenderTextureBarrier(g_paa.src.get(), RenderTextureLayout::SHADER_READ),
                   RenderTextureBarrier(g.scene_color, RenderTextureLayout::COLOR_WRITE),
                   RenderTextureBarrier(g.scene_depth.get(), RenderTextureLayout::DEPTH_WRITE)});
  g.cmd->setFramebuffer(g.scene_fb.get());
  g.bound_fb = g.scene_fb.get();
  g.cmd->setGraphicsPipelineLayout(g_paa.layout.get());
  g.cmd->setPipeline(pipe);
  g.cmd->setGraphicsDescriptorSet(g_paa.set.get(), 0);
  const float push[4] = {1.0f / float(w), 1.0f / float(h), float(w), float(h)};
  g.cmd->setGraphicsPushConstants(0, push, 0, sizeof(push));
  const RenderViewport viewport(0, 0, float(w), float(h), 0, 1);
  g.cmd->setViewports(&viewport, 1);
  const RenderRect scissor(0, 0, w, h);
  g.cmd->setScissors(&scissor, 1);
  hang_op(kHangDrawFull), g.cmd->drawInstanced(3, 1, 0, 0);
  g.layout_bound = false;  // the next draw binds the game's layout again
  ++g_paa.passes;
  NTRACE("  full-picture smoothing of the scene ({}x{}, {} samples) before the HUD", w, h, uint32_t(g.scene_msaa.sampleCount));
}

// --- Smooth Picture = SMAA (gpu_native_post_aa 2; third_party/smaa, MIT) -----------------------
// The same moment as the FXAA-style pass (the finished 3D picture, before the first HUD sprite), in
// SMAA 1x's three passes at the High preset: luma edges on the picture as stored (gamma-space colour,
// what the eye sees), blending weights from the edges with SMAA's area and search tables, then each
// pixel blended with its neighbours, written back into the scene target. Alpha is kept as it was.
constexpr char kSmaaPrelude[] = R"(
struct SmaaParams { float4 metrics; };
[[vk::push_constant]] ConstantBuffer<SmaaParams> g_s : register(b0);
#define SMAA_RT_METRICS g_s.metrics
#define SMAA_CUSTOM_SL 1
#define SMAA_PRESET_HIGH 1
#define SMAATexture2D(tex) Texture2D tex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex, coord) tex.SampleLevel(LinearSampler, coord, 0)
#define SMAASampleLevelZeroPoint(tex, coord) tex.SampleLevel(PointSampler, coord, 0)
#define SMAASampleLevelZeroOffset(tex, coord, offset) tex.SampleLevel(LinearSampler, coord, 0, offset)
#define SMAASample(tex, coord) tex.SampleLevel(LinearSampler, coord, 0)
#define SMAASamplePoint(tex, coord) tex.SampleLevel(PointSampler, coord, 0)
#define SMAASampleOffset(tex, coord, offset) tex.SampleLevel(LinearSampler, coord, 0, offset)
#define SMAA_FLATTEN [flatten]
#define SMAA_BRANCH [branch]
#define SMAATexture2DMS2(tex) Texture2DMS<float4, 2> tex
#define SMAALoad(tex, pos, sample) tex.Load(pos, sample)
#define SMAAGather(tex, coord) tex.Gather(LinearSampler, coord, 0)
)";
// Pass sources after SMAA.hlsl. Each pass: one vertex shader (full-screen triangle, SMAA's offsets)
// and one pixel shader; the registers are each pass's own descriptor set.
constexpr char kSmaaVs[] = R"(
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; float2 pix : TEXCOORD1;
           float4 o0 : TEXCOORD2; float4 o1 : TEXCOORD3; float4 o2 : TEXCOORD4; };
V main(uint id : SV_VertexID) {
  V v;
  const float2 p = float2((id << 1) & 2, id & 2);
  v.pos = float4(p * float2(2, -2) + float2(-1, 1), 0, 1);
  v.uv = float2(p.x, SMAA_FLIP_Y ? 1.0 - p.y : p.y);  // (Vulkan's clip space runs downward)
  float4 o[3];
#if SMAA_PASS == 1
  SMAAEdgeDetectionVS(v.uv, o);
  v.pix = 0;
#elif SMAA_PASS == 2
  SMAABlendingWeightCalculationVS(v.uv, v.pix, o);
#else
  SMAANeighborhoodBlendingVS(v.uv, o[0]);
  o[1] = 0; o[2] = 0; v.pix = 0;
#endif
  v.o0 = o[0]; v.o1 = o[1]; v.o2 = o[2];
  return v;
}
)";
constexpr char kSmaaPs1[] = R"(
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0, float2 pix : TEXCOORD1,
            float4 o0 : TEXCOORD2, float4 o1 : TEXCOORD3, float4 o2 : TEXCOORD4) : SV_Target {
  float4 o[3] = {o0, o1, o2};
  return float4(SMAALumaEdgeDetectionPS(uv, o, colorTex), 0, 0);
}
)";
constexpr char kSmaaPs2[] = R"(
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0, float2 pix : TEXCOORD1,
            float4 o0 : TEXCOORD2, float4 o1 : TEXCOORD3, float4 o2 : TEXCOORD4) : SV_Target {
  float4 o[3] = {o0, o1, o2};
  return SMAABlendingWeightCalculationPS(uv, pix, o, edgesTex, areaTex, searchTex, float4(0, 0, 0, 0));
}
)";
constexpr char kSmaaPs3[] = R"(
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0, float2 pix : TEXCOORD1,
            float4 o0 : TEXCOORD2, float4 o1 : TEXCOORD3, float4 o2 : TEXCOORD4) : SV_Target {
  const float4 c = SMAANeighborhoodBlendingPS(uv, o0, colorTex, blendTex);
  return float4(c.rgb, colorTex.Load(int3(pos.xy, 0)).a);
}
)";
// Each pass's textures and samplers (registers = binding numbers of its set).
constexpr const char* kSmaaBindings[3] = {
    "Texture2D colorTex : register(t0);\nSamplerState LinearSampler : register(s1);\nSamplerState PointSampler : register(s2);\n",
    "Texture2D edgesTex : register(t0);\nTexture2D areaTex : register(t1);\nTexture2D searchTex : register(t2);\n"
    "SamplerState LinearSampler : register(s3);\nSamplerState PointSampler : register(s4);\n",
    "Texture2D colorTex : register(t0);\nTexture2D blendTex : register(t1);\n"
    "SamplerState LinearSampler : register(s2);\nSamplerState PointSampler : register(s3);\n"};
constexpr uint32_t kSmaaTextures[3] = {1, 3, 2};

struct Smaa {
  std::unique_ptr<RenderShader> vs[3], ps[3];
  std::unique_ptr<RenderSampler> linear, point;
  std::unique_ptr<RenderPipelineLayout> layout[3];
  std::unique_ptr<RenderPipeline> pipe1, pipe2, pipe3[5];  // pass 3 by scene sample count
  std::unique_ptr<RenderTexture> area, search, edges, blend;
  std::unique_ptr<RenderFramebuffer> edges_fb, blend_fb;
  std::unique_ptr<RenderDescriptorSet> set[3];
  uint32_t w = 0, h = 0;
  bool failed = false, tables = false;
  uint64_t passes = 0;
} g_smaa;

void smaa_builder(RenderDescriptorSetBuilder& sb, uint32_t pass) {
  sb.begin();
  for (uint32_t i = 0; i < kSmaaTextures[pass]; ++i) sb.addTexture(i);
  sb.addImmutableSampler(kSmaaTextures[pass], g_smaa.linear.get());
  sb.addImmutableSampler(kSmaaTextures[pass] + 1, g_smaa.point.get());
  sb.end();
}

bool smaa_setup() {
  if (g_smaa.layout[2]) return true;
  if (g_smaa.failed) return false;
  g_smaa.failed = true;  // until it is up
  std::string body;
  for (const char* p : kSmaaHlslPieces) body += p;
  const RenderShaderFormat format = g_vulkan ? RenderShaderFormat::SPIRV : RenderShaderFormat::DXIL;
  for (uint32_t pass = 0; pass < 3; ++pass) {
    const std::string head = std::string(kSmaaPrelude) + "#define SMAA_PASS " + std::to_string(pass + 1) + "\n" +
                             "#define SMAA_FLIP_Y " + (g_vulkan ? "1" : "0") + "\n" + kSmaaBindings[pass];
    std::vector<uint8_t> vs, ps;
    std::string errors;
    const char* pss[3] = {kSmaaPs1, kSmaaPs2, kSmaaPs3};
    if (!outrun::native_shaders::CompileDxil((head + "#define SMAA_INCLUDE_PS 0\n" + body + kSmaaVs).c_str(), L"vs_6_0",
                                             vs, errors) ||
        !outrun::native_shaders::CompileDxil((head + "#define SMAA_INCLUDE_VS 0\n" + body + pss[pass]).c_str(), L"ps_6_0",
                                             ps, errors)) {
      REXKRNL_WARN("ORNATIVE SMAA pass {} shaders: {}", pass + 1, errors.substr(0, 400));
      return false;
    }
    g_smaa.vs[pass] = g.device->createShader(vs.data(), vs.size(), "main", format);
    g_smaa.ps[pass] = g.device->createShader(ps.data(), ps.size(), "main", format);
  }
  RenderSamplerDesc sd;
  sd.minFilter = sd.magFilter = RenderFilter::LINEAR;
  sd.mipmapMode = RenderMipmapMode::NEAREST;
  sd.addressU = sd.addressV = sd.addressW = RenderTextureAddressMode::CLAMP;
  g_smaa.linear = g.device->createSampler(sd);
  sd.minFilter = sd.magFilter = RenderFilter::NEAREST;
  g_smaa.point = g.device->createSampler(sd);
  for (uint32_t pass = 0; pass < 3; ++pass) {
    RenderDescriptorSetBuilder sb;
    smaa_builder(sb, pass);
    RenderPipelineLayoutBuilder lb;
    lb.begin();
    lb.addPushConstant(0, 0, 16, RenderShaderStageFlag::VERTEX | RenderShaderStageFlag::PIXEL);
    lb.addDescriptorSet(sb);
    lb.end();
    g_smaa.layout[pass] = lb.create(g.device.get());
    if (!g_smaa.layout[pass]) return false;
  }
  auto make = [](uint32_t pass, RenderFormat fmt, RenderSampleCounts samples, bool depth) {
    RenderGraphicsPipelineDesc d;
    d.pipelineLayout = g_smaa.layout[pass].get();
    d.vertexShader = g_smaa.vs[pass].get();
    d.pixelShader = g_smaa.ps[pass].get();
    d.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
    d.renderTargetFormat[0] = fmt;
    d.renderTargetCount = 1;
    d.renderTargetBlend[0] = RenderBlendDesc::Copy();
    d.multisampling = RenderMultisampling(samples);
    if (depth) d.depthTargetFormat = kDepthFormat;
    d.depthEnabled = false;
    d.depthWriteEnabled = false;
    d.cullMode = RenderCullMode::NONE;
    std::unique_ptr<RenderPipeline> p = g.device->createGraphicsPipeline(d);
    if (p && !pipeline_ok(p.get())) p.reset();
    return p;
  };
  g_smaa.pipe1 = make(0, RenderFormat::R8G8_UNORM, RenderSampleCount::COUNT_1, false);
  g_smaa.pipe2 = make(1, RenderFormat::R8G8B8A8_UNORM, RenderSampleCount::COUNT_1, false);
  if (!g_smaa.pipe1 || !g_smaa.pipe2) {
    REXKRNL_WARN("ORNATIVE SMAA pipelines failed to create");
    g_smaa.layout[2].reset();
    return false;
  }
  g_smaa.area = g.device->createTexture(RenderTextureDesc::Texture2D(AREATEX_WIDTH, AREATEX_HEIGHT, 1, RenderFormat::R8G8_UNORM));
  g_smaa.search =
      g.device->createTexture(RenderTextureDesc::Texture2D(SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 1, RenderFormat::R8_UNORM));
  if (!g_smaa.area || !g_smaa.search) {
    g_smaa.layout[2].reset();
    return false;
  }
  g_smaa.failed = false;
  REXKRNL_INFO("ORNATIVE SMAA ready (High preset, luma edges)");
  return true;
}

// Uploads SMAA's area and search tables (once; rows padded to 256 bytes).
bool smaa_upload_tables() {
  if (g_smaa.tables) return true;
  constexpr uint32_t kAreaPitch = 512, kSearchPitch = 256;
  const uint64_t size = uint64_t(kAreaPitch) * AREATEX_HEIGHT + uint64_t(kSearchPitch) * SEARCHTEX_HEIGHT + 1024;
  ensure_room(size);
  const uint64_t a = upload_alloc(uint64_t(kAreaPitch) * AREATEX_HEIGHT, 512);
  const uint64_t s = upload_alloc(uint64_t(kSearchPitch) * SEARCHTEX_HEIGHT, 512);
  if (a == UINT64_MAX || s == UINT64_MAX) return false;
  for (uint32_t y = 0; y < AREATEX_HEIGHT; ++y)
    std::memcpy(g.upload_ptr + a + uint64_t(y) * kAreaPitch, areaTexBytes + y * AREATEX_PITCH, AREATEX_PITCH);
  for (uint32_t y = 0; y < SEARCHTEX_HEIGHT; ++y)
    std::memcpy(g.upload_ptr + s + uint64_t(y) * kSearchPitch, searchTexBytes + y * SEARCHTEX_PITCH, SEARCHTEX_PITCH);
  g.cmd->barriers(RenderBarrierStage::COPY, {RenderTextureBarrier(g_smaa.area.get(), RenderTextureLayout::COPY_DEST),
                                             RenderTextureBarrier(g_smaa.search.get(), RenderTextureLayout::COPY_DEST)});
  hang_op(kHangCopyTexture), g.cmd->copyTextureRegion(RenderTextureCopyLocation::Subresource(g_smaa.area.get(), 0),
                           RenderTextureCopyLocation::PlacedFootprint(g.upload.get(), RenderFormat::R8G8_UNORM, AREATEX_WIDTH,
                                                                      AREATEX_HEIGHT, 1, kAreaPitch / 2, a));
  hang_op(kHangCopyTexture), g.cmd->copyTextureRegion(RenderTextureCopyLocation::Subresource(g_smaa.search.get(), 0),
                           RenderTextureCopyLocation::PlacedFootprint(g.upload.get(), RenderFormat::R8_UNORM, SEARCHTEX_WIDTH,
                                                                      SEARCHTEX_HEIGHT, 1, kSearchPitch, s));
  g.cmd->barriers(RenderBarrierStage::GRAPHICS, {RenderTextureBarrier(g_smaa.area.get(), RenderTextureLayout::SHADER_READ),
                                                 RenderTextureBarrier(g_smaa.search.get(), RenderTextureLayout::SHADER_READ)});
  g_smaa.tables = true;
  return true;
}

// SMAA over the bound scene target's picture (the FXAA pass's copy of it in g_paa.src); the scene
// stays bound afterwards.
void smaa_apply() {
  if (!smaa_setup()) return;
  const RenderSampleCounts samples = g.scene_msaa.sampleCount;
  const uint32_t si = std::min<uint32_t>(uint32_t(samples), 4);
  if (!g_smaa.pipe3[si]) {
    RenderGraphicsPipelineDesc d;
    d.pipelineLayout = g_smaa.layout[2].get();
    d.vertexShader = g_smaa.vs[2].get();
    d.pixelShader = g_smaa.ps[2].get();
    d.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
    d.renderTargetFormat[0] = kSceneFormat;
    d.renderTargetCount = 1;
    d.renderTargetBlend[0] = RenderBlendDesc::Copy();
    d.multisampling = RenderMultisampling(samples);
    d.depthTargetFormat = kDepthFormat;
    d.depthEnabled = false;
    d.depthWriteEnabled = false;
    d.cullMode = RenderCullMode::NONE;
    g_smaa.pipe3[si] = g.device->createGraphicsPipeline(d);
    if (g_smaa.pipe3[si] && !pipeline_ok(g_smaa.pipe3[si].get())) g_smaa.pipe3[si].reset();
    if (!g_smaa.pipe3[si]) {
      REXKRNL_WARN("ORNATIVE SMAA blending pipeline failed to create");
      g_smaa.failed = true;
      g_smaa.layout[2].reset();
      return;
    }
  }
  if (!smaa_upload_tables()) return;
  const uint32_t w = g_paa.w, h = g_paa.h;
  if (!g_smaa.edges || g_smaa.w != w || g_smaa.h != h) {
    if (g_smaa.edges) g.retired_textures.push_back({g.frames, std::move(g_smaa.edges), 0});
    if (g_smaa.blend) g.retired_textures.push_back({g.frames, std::move(g_smaa.blend), 0});
    for (auto& s : g_smaa.set)
      if (s) g.retired_sets.push_back({g.frames, std::move(s)});
    static std::vector<std::unique_ptr<RenderFramebuffer>> old_fbs;  // (kept: Vulkan frames in flight may use them)
    if (g_smaa.edges_fb) old_fbs.push_back(std::move(g_smaa.edges_fb));
    if (g_smaa.blend_fb) old_fbs.push_back(std::move(g_smaa.blend_fb));
    g_smaa.edges = g.device->createTexture(RenderTextureDesc::ColorTarget(w, h, RenderFormat::R8G8_UNORM));
    g_smaa.blend = g.device->createTexture(RenderTextureDesc::ColorTarget(w, h, RenderFormat::R8G8B8A8_UNORM));
    if (!g_smaa.edges || !g_smaa.blend) return;
    const RenderTexture* e = g_smaa.edges.get();
    const RenderTexture* b = g_smaa.blend.get();
    g_smaa.edges_fb = g.device->createFramebuffer(RenderFramebufferDesc(&e, 1));
    g_smaa.blend_fb = g.device->createFramebuffer(RenderFramebufferDesc(&b, 1));
    RenderTexture* const tex[3][3] = {{g_paa.src.get()},
                                      {g_smaa.edges.get(), g_smaa.area.get(), g_smaa.search.get()},
                                      {g_paa.src.get(), g_smaa.blend.get()}};
    for (uint32_t pass = 0; pass < 3; ++pass) {
      RenderDescriptorSetBuilder sb;
      smaa_builder(sb, pass);
      g_smaa.set[pass] = sb.create(g.device.get());
      for (uint32_t i = 0; i < kSmaaTextures[pass]; ++i)
        g_smaa.set[pass]->setTexture(i, tex[pass][i], RenderTextureLayout::SHADER_READ);
    }
    g_smaa.w = w;
    g_smaa.h = h;
  }
  const float push[4] = {1.0f / float(w), 1.0f / float(h), float(w), float(h)};
  const RenderViewport viewport(0, 0, float(w), float(h), 0, 1);
  const RenderRect scissor(0, 0, w, h);
  auto pass = [&](uint32_t i, RenderPipeline* pipe) {
    g.cmd->setGraphicsPipelineLayout(g_smaa.layout[i].get());
    g.cmd->setPipeline(pipe);
    g.cmd->setGraphicsDescriptorSet(g_smaa.set[i].get(), 0);
    g.cmd->setGraphicsPushConstants(0, push, 0, sizeof(push));
    g.cmd->setViewports(&viewport, 1);
    g.cmd->setScissors(&scissor, 1);
    hang_op(kHangDrawFull), g.cmd->drawInstanced(3, 1, 0, 0);
  };
  // 1: edges.
  g.cmd->barriers(RenderBarrierStage::GRAPHICS, {RenderTextureBarrier(g_paa.src.get(), RenderTextureLayout::SHADER_READ),
                                                 RenderTextureBarrier(g_smaa.edges.get(), RenderTextureLayout::COLOR_WRITE)});
  g.cmd->setFramebuffer(g_smaa.edges_fb.get());
  hang_op(kHangClearColor), g.cmd->clearColor(0, RenderColor(0, 0, 0, 0));
  pass(0, g_smaa.pipe1.get());
  // 2: blending weights.
  g.cmd->barriers(RenderBarrierStage::GRAPHICS, {RenderTextureBarrier(g_smaa.edges.get(), RenderTextureLayout::SHADER_READ),
                                                 RenderTextureBarrier(g_smaa.blend.get(), RenderTextureLayout::COLOR_WRITE)});
  g.cmd->setFramebuffer(g_smaa.blend_fb.get());
  hang_op(kHangClearColor), g.cmd->clearColor(0, RenderColor(0, 0, 0, 0));
  pass(1, g_smaa.pipe2.get());
  // 3: blended picture back into the scene.
  g.cmd->barriers(RenderBarrierStage::GRAPHICS, {RenderTextureBarrier(g_smaa.blend.get(), RenderTextureLayout::SHADER_READ),
                                                 RenderTextureBarrier(g.scene_color, RenderTextureLayout::COLOR_WRITE),
                                                 RenderTextureBarrier(g.scene_depth.get(), RenderTextureLayout::DEPTH_WRITE)});
  g.cmd->setFramebuffer(g.scene_fb.get());
  g.bound_fb = g.scene_fb.get();
  pass(2, g_smaa.pipe3[si].get());
  g.layout_bound = false;  // the next draw binds the game's layout again
  ++g_smaa.passes;
  NTRACE("  SMAA of the scene ({}x{}, {} samples) before the HUD", w, h, uint32_t(samples));
}

// --- Car reflections: the pass (docs/REFLECTIONS.md) -----------------------------------------
// One face of the reflection, from the colour target it was drawn in into the mipmapped cube
// (Reflections High / Ultra): each 16x16 group takes a 64x64 tile; each thread copies a 4x4 block
// to level 0 and averages it into levels 1 (2x2) and 2 (1x1); the group then averages its 16x16
// level-2 texels into levels 3-6 in shared memory, and leaves the tile's average in `tiles` for
// the tail pass. A box filter, as mipmap chains usually are.
constexpr char kReflFaceShader[] = R"(
struct Params { uint face; uint pad0; uint pad1; uint pad2; };
[[vk::push_constant]] ConstantBuffer<Params> g_params : register(b0);
Texture2D<float4> src : register(t0);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> m0 : register(u1);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> m1 : register(u2);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> m2 : register(u3);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> m3 : register(u4);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> m4 : register(u5);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> m5 : register(u6);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> m6 : register(u7);
RWStructuredBuffer<float4> tiles : register(u8);
groupshared float4 s_px[16][16];
#define REDUCE(N, DST) { \
  float4 r = 0; \
  const bool on = tid.x < N && tid.y < N; \
  if (on) r = 0.25 * (s_px[tid.y * 2][tid.x * 2] + s_px[tid.y * 2][tid.x * 2 + 1] + \
                      s_px[tid.y * 2 + 1][tid.x * 2] + s_px[tid.y * 2 + 1][tid.x * 2 + 1]); \
  GroupMemoryBarrierWithGroupSync(); \
  if (on) { s_px[tid.y][tid.x] = r; DST[uint3(gid.xy * N + tid.xy, f)] = r; } \
  GroupMemoryBarrierWithGroupSync(); }
[numthreads(16, 16, 1)] void main(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID) {
  const uint f = g_params.face;
  const uint2 p = gid.xy * 64 + tid.xy * 4;
  float4 c[4][4];
  [unroll] for (uint y = 0; y < 4; ++y)
    [unroll] for (uint x = 0; x < 4; ++x) {
      c[y][x] = src.Load(int3(p + uint2(x, y), 0));
      m0[uint3(p + uint2(x, y), f)] = c[y][x];
    }
  float4 v = 0;
  [unroll] for (uint by = 0; by < 2; ++by)
    [unroll] for (uint bx = 0; bx < 2; ++bx) {
      const float4 q = 0.25 * (c[by * 2][bx * 2] + c[by * 2][bx * 2 + 1] + c[by * 2 + 1][bx * 2] + c[by * 2 + 1][bx * 2 + 1]);
      m1[uint3(p / 2 + uint2(bx, by), f)] = q;
      v += 0.25 * q;
    }
  m2[uint3(p / 4, f)] = v;
  s_px[tid.y][tid.x] = v;
  GroupMemoryBarrierWithGroupSync();
  REDUCE(8, m3)
  REDUCE(4, m4)
  REDUCE(2, m5)
  REDUCE(1, m6)
  if (tid.x == 0 && tid.y == 0) tiles[f * 4096 + gid.y * 64 + gid.x] = s_px[0][0];
}
)";

// The rest of a face's chain, one group: from the face pass's tile averages (n x n, n = face / 64,
// at most 64) to 1x1; level sizes halve and round down, as the texture's own. t1.. are levels 7..
// (count of them; the slots past the last hold the last again and are never written).
constexpr char kReflTailShader[] = R"(
struct Params { uint face; uint n; uint count; uint pad; };
[[vk::push_constant]] ConstantBuffer<Params> g_params : register(b0);
Texture2D<float4> src : register(t0);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> t1 : register(u1);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> t2 : register(u2);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> t3 : register(u3);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> t4 : register(u4);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> t5 : register(u5);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> t6 : register(u6);
[[vk::image_format("rgba8")]] RWTexture2DArray<float4> t7 : register(u7);
RWStructuredBuffer<float4> tiles : register(u8);
groupshared float4 s_px[32][32];
void put(uint k, uint3 p, float4 v) {
  switch (k) {
    case 1: t2[p] = v; break;
    case 2: t3[p] = v; break;
    case 3: t4[p] = v; break;
    case 4: t5[p] = v; break;
    default: t6[p] = v; break;
  }
}
[numthreads(16, 16, 1)] void main(uint3 tid : SV_GroupThreadID) {
  const uint f = g_params.face, n = g_params.n, base = g_params.face * 4096;
  const uint s = max(n / 2, 1u);
  [unroll] for (uint by = 0; by < 2; ++by)
    [unroll] for (uint bx = 0; bx < 2; ++bx) {
      const uint2 o = tid.xy * 2 + uint2(bx, by);
      if (o.x < s && o.y < s) {
        const uint2 a = min(o * 2, n - 1), b = min(o * 2 + 1, n - 1);
        const float4 q = 0.25 * (tiles[base + a.y * 64 + a.x] + tiles[base + a.y * 64 + b.x] +
                                 tiles[base + b.y * 64 + a.x] + tiles[base + b.y * 64 + b.x]);
        t1[uint3(o, f)] = q;
        s_px[o.y][o.x] = q;
      }
    }
  GroupMemoryBarrierWithGroupSync();
  uint prev = s;
  for (uint k = 1; k < g_params.count; ++k) {
    const uint m = max(prev / 2, 1u);
    const bool on = tid.x < m && tid.y < m;
    float4 r = 0;
    if (on) {
      const uint2 a = min(tid.xy * 2, prev - 1), b = min(tid.xy * 2 + 1, prev - 1);
      r = 0.25 * (s_px[a.y][a.x] + s_px[a.y][b.x] + s_px[b.y][a.x] + s_px[b.y][b.x]);
    }
    GroupMemoryBarrierWithGroupSync();
    if (on) { s_px[tid.y][tid.x] = r; put(k, uint3(tid.xy, f), r); }
    GroupMemoryBarrierWithGroupSync();
    prev = m;
  }
}
)";

// (Filled in place: the builder's description points into its own range list.)
void refl_set_builder(RenderDescriptorSetBuilder& sb) {
  sb.begin();
  sb.addTexture(0);
  for (uint32_t i = 1; i <= kReflFaceLevels; ++i) sb.addReadWriteTexture(i);
  sb.addReadWriteStructuredBuffer(1 + kReflFaceLevels);
  sb.end();
}

bool ensure_refl_pass() {
  if (g_refl.pipe) return true;
  if (g_refl.failed) return false;
  g_refl.failed = true;  // until it is up
  std::vector<uint8_t> code;
  std::string errors;
  if (!outrun::native_shaders::CompileDxil(kReflFaceShader, L"cs_6_0", code, errors)) {
    REXKRNL_WARN("ORNATIVE reflection face shader: {}", errors.substr(0, 300));
    return false;
  }
  g_refl.tiles = g.device->createBuffer(RenderBufferDesc::DefaultBuffer(
      6 * 4096 * 16, RenderBufferFlag::STORAGE | RenderBufferFlag::UNORDERED_ACCESS));
  if (!g_refl.tiles) {
    REXKRNL_WARN("ORNATIVE reflection face pass: no tile buffer (Reflections High / Ultra drawn without mipmaps)");
    return false;
  }
  RenderDescriptorSetBuilder sb;
  refl_set_builder(sb);
  RenderPipelineLayoutBuilder lb;
  lb.begin();
  lb.addPushConstant(0, 0, 16, RenderShaderStageFlag::COMPUTE);
  lb.addDescriptorSet(sb);
  lb.end();
  g_refl.layout = lb.create(g.device.get());
  const RenderShaderFormat format = g_vulkan ? RenderShaderFormat::SPIRV : RenderShaderFormat::DXIL;
  g_refl.shader = g.device->createShader(code.data(), code.size(), "main", format);
  g_refl.pipe = g.device->createComputePipeline(
      RenderComputePipelineDesc(g_refl.layout.get(), g_refl.shader.get(), 16, 16, 1));
  if (!g_refl.pipe) {
    REXKRNL_WARN("ORNATIVE reflection face pass: no pipeline (Reflections High / Ultra drawn without mipmaps)");
    return false;
  }
  code.clear();
  if (outrun::native_shaders::CompileDxil(kReflTailShader, L"cs_6_0", code, errors)) {
    g_refl.tail_shader = g.device->createShader(code.data(), code.size(), "main", format);
    g_refl.tail_pipe = g.device->createComputePipeline(
        RenderComputePipelineDesc(g_refl.layout.get(), g_refl.tail_shader.get(), 16, 16, 1));
  } else {
    REXKRNL_WARN("ORNATIVE reflection tail shader: {}", errors.substr(0, 300));
  }
  if (!g_refl.tail_pipe)
    REXKRNL_WARN("ORNATIVE reflection tail pass: none (the mipmaps stop at 1/64 of the face)");
  g_refl.failed = false;
  return true;
}

// Mip levels of a mipmapped reflection cube with faces `face` (a multiple of 64): the whole chain
// to 1x1 (bit_width: 1024 -> 11), or the face pass's seven without the tail pass.
uint32_t refl_mip_levels(uint32_t face) {
  return g_refl.tail_pipe ? std::min<uint32_t>(std::bit_width(face), kReflFaceLevels + kReflTailLevels)
                          : kReflFaceLevels;
}

// Face `face` of the mipmapped cube r, from src (the face's colour target, r.w x r.h).
void refl_write_face(ResolvedTexture& r, RenderTexture* src, uint32_t face) {
  const bool tail = r.levels > kReflFaceLevels && g_refl.tail_pipe;
  if (!r.refl_set || r.refl_src != src || r.refl_src_made != g_refl.targets_made) {
    static const RenderBufferStructuredView kTiles(16);
    RenderDescriptorSetBuilder sb;
    refl_set_builder(sb);
    if (r.refl_set) g.retired_sets.push_back({g.frames, std::move(r.refl_set)});
    if (r.refl_tail_set) g.retired_sets.push_back({g.frames, std::move(r.refl_tail_set)});
    r.refl_set = sb.create(g.device.get());
    r.refl_set->setTexture(0, src, RenderTextureLayout::SHADER_READ);
    for (uint32_t l = 0; l < kReflFaceLevels; ++l)
      r.refl_set->setTexture(1 + l, r.texture.get(), RenderTextureLayout::GENERAL, r.level_views[l].get());
    r.refl_set->setBuffer(1 + kReflFaceLevels, g_refl.tiles.get(), 0, &kTiles);
    if (tail) {
      r.refl_tail_set = sb.create(g.device.get());
      r.refl_tail_set->setTexture(0, src, RenderTextureLayout::SHADER_READ);
      for (uint32_t k = 0; k < kReflFaceLevels; ++k) {
        const uint32_t l = std::min(kReflFaceLevels + k, r.levels - 1);
        r.refl_tail_set->setTexture(1 + k, r.texture.get(), RenderTextureLayout::GENERAL, r.level_views[l].get());
      }
      r.refl_tail_set->setBuffer(1 + kReflFaceLevels, g_refl.tiles.get(), 0, &kTiles);
    }
    r.refl_src = src;
    r.refl_src_made = g_refl.targets_made;
  }
  // (The tile buffer: the face pass writes this face's part, the tail pass reads it; the barrier
  // also orders it after the last pass's reads.)
  const RenderBufferBarrier tiles_rw(g_refl.tiles.get(), RenderBufferAccess::READ | RenderBufferAccess::WRITE);
  g.cmd->barriers(RenderBarrierStage::COMPUTE, {tiles_rw},
                  {RenderTextureBarrier(src, RenderTextureLayout::SHADER_READ),
                   RenderTextureBarrier(r.texture.get(), RenderTextureLayout::GENERAL)});
  g.cmd->setComputePipelineLayout(g_refl.layout.get());
  g.cmd->setPipeline(g_refl.pipe.get());
  g.cmd->setComputeDescriptorSet(r.refl_set.get(), 0);
  const uint32_t params[4] = {face, 0, 0, 0};
  g.cmd->setComputePushConstants(0, params, 0, sizeof(params));
  hang_op(kHangDispatch), g.cmd->dispatch(r.w / 64, r.h / 64, 1);
  if (tail && r.refl_tail_set) {
    g.cmd->barriers(RenderBarrierStage::COMPUTE, tiles_rw);
    g.cmd->setPipeline(g_refl.tail_pipe.get());
    g.cmd->setComputeDescriptorSet(r.refl_tail_set.get(), 0);
    const uint32_t tail_params[4] = {face, r.w / 64, r.levels - kReflFaceLevels, 0};
    g.cmd->setComputePushConstants(0, tail_params, 0, sizeof(tail_params));
    hang_op(kHangDispatch), g.cmd->dispatch(1, 1, 1);
  }
  g.cmd->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(r.texture.get(), RenderTextureLayout::SHADER_READ));
}

// sub_820F1688 begins: what this pass draws (face size, mipmaps, which faces), and its start time.
void refl_begin_pass() {
  g_refl.in_pass = true;
  g_refl.face_index = 0;
  g_refl.timing_now = false;
  g_refl.cube = g32(kReflObject + 4);
  g_refl.depth = g32(kReflObject + 16);
  g_refl.rt = g32(kReflObject + 20);
  const bool known = g_refl.cube && g_refl.rt && g_refl.depth && ((g32(g_refl.cube + 48) >> 9) & 3) == 3;
  if (!known) {
    static bool logged = false;
    if (!logged) {
      logged = true;
      REXKRNL_WARN("ORNATIVE reflections: no cube map at {:08X} (cube {:08X} rt {:08X} depth {:08X}): drawn as the game's",
                   kReflObject, g_refl.cube, g_refl.rt, g_refl.depth);
    }
    g_refl.custom = false;
    g_refl.host_levels = 1;
    g_refl.draw_mask = 0x3F;
    return;
  }
  g_refl.cube_base = g32(g_refl.cube + 32) & 0xFFFFF000u;
  g_refl.guest = (g32(g_refl.cube + 36) & 0x1FFF) + 1;
  const uint32_t original = std::min(g_scene_w, g_refl.guest * g_scene_scale);  // (as native_resolve_copy sizes it)
  const int32_t preset = std::clamp(REXCVAR_GET(outrun_reflections), 0, 2);
  const int32_t size = REXCVAR_GET(gpu_native_reflection_size);
  uint32_t face = original;
  if (size > 0)
    face = std::clamp<uint32_t>((uint32_t(size) + 32) / 64 * 64, 64, 4096);
  else if (preset > 0)
    face = std::max(original, std::min(original * (preset == 1 ? 2u : 4u), kReflMaxFace));
  const int32_t mips = REXCVAR_GET(gpu_native_reflection_mips);
  bool want_mips = mips == 1 || (mips == -1 && preset > 0);
  if (want_mips && (face % 64 || !ensure_refl_pass())) want_mips = false;
  bool custom = face != original || want_mips;
  if (custom && msaa_for(g_refl.rt, g_refl.depth).sampleCount != RenderSampleCount::COUNT_1) {
    static bool logged = false;
    if (!logged) {
      logged = true;
      REXKRNL_WARN("ORNATIVE reflections: the face target is multisampled: drawn as the game's");
    }
    custom = false;
    face = original;
    want_mips = false;
  }
  const uint32_t levels = want_mips ? refl_mip_levels(face) : 1;
  g_refl.custom = custom;
  g_refl.face = face;
  g_refl.levels = levels;
  if (face != g_refl.last_face || levels != g_refl.last_levels) {
    static constexpr const char* kNames[] = {"Original", "High", "Ultra"};
    REXKRNL_INFO("ORNATIVE reflections: {}{}: {}x{} faces, {} level{} (the game's {}x{}, Render Scale {}); "
                 "cube {:08X} target {:08X} depth {:08X}",
                 kNames[preset], size > 0 || mips != -1 ? " (test size/mips)" : "", face, face, levels,
                 levels == 1 ? "" : "s", g_refl.guest, g_refl.guest, float(g_scene_scale), g_refl.cube, g_refl.rt,
                 g_refl.depth);
    g_refl.last_face = face;
    g_refl.last_levels = levels;
  }
  // Experimental: some faces a frame (outrun_reflection_update), the rest kept from before. All six
  // while the host cube is new or another size, while Frame Rate records (its in-between pictures
  // replay the frame's draws, faces included), or after the faces came out of order.
  const auto it = g.resolved.find(g_refl.cube);
  const bool kept = it != g.resolved.end() && it->second.texture && it->second.cube && it->second.w == face &&
                    it->second.levels == levels;
  const int32_t per = std::clamp(REXCVAR_GET(outrun_reflection_update), 1, 6);
  if (per >= 6 || !kept || g_interp.on || g_refl.face_mismatch) {
    g_refl.draw_mask = 0x3F;
  } else {
    uint32_t mask = 0;
    if (g_refl.passes % uint32_t(std::clamp(REXCVAR_GET(outrun_reflection_every), 1, 8)) == 0) {
      for (int32_t i = 0; i < per; ++i) mask |= 1u << ((g_refl.cursor + uint32_t(i)) % 6);
      g_refl.cursor = (g_refl.cursor + uint32_t(per)) % 6;
    }
    g_refl.draw_mask = mask;
  }
  ++g_refl.passes;
  // GPU time (Direct3D 12 timestamps, as the frame's).
  if (REXCVAR_GET(gpu_native_reflection_stats) > 0 && !g_vulkan) {
    if (!g_refl.times) g_refl.times = g.device->createQueryPool(2 * kFrames);
    begin_frame();
    if (g_refl.times && g.recording) {
      hang_op(kHangTimestamp), g.cmd->writeTimestamp(g_refl.times.get(), g.slot * 2);
      g_refl.flushes_at_begin = g.flushes;
      g_refl.timing_now = true;
    }
  }
}

void refl_end_pass() {
  g_refl.in_pass = false;
  if (g_refl.timing_now && g_refl.face_index > 0 && g.recording && g.flushes == g_refl.flushes_at_begin) {
    hang_op(kHangTimestamp), g.cmd->writeTimestamp(g_refl.times.get(), g.slot * 2 + 1);
    g_refl.timed[g.slot] = true;
  }
  g_refl.timing_now = false;
}

// After waiting for frame slot s's fence: the reflection pass's GPU time, if it was timed.
void refl_harvest_time(uint32_t s) {
  if (!g_refl.timed[s] || !g_refl.times) return;
  g_refl.timed[s] = false;
  g_refl.times->queryResults();
  const uint64_t* ts = g_refl.times->getResults() + s * 2;  // nanoseconds
  if (ts[1] <= ts[0] || ts[1] - ts[0] > 100000000ull) return;
  const double ms = double(ts[1] - ts[0]) / 1e6;
  g_refl.ms_sum += ms;
  g_refl.ms_max = std::max(g_refl.ms_max, ms);
  const int32_t every = REXCVAR_GET(gpu_native_reflection_stats);
  if (++g_refl.ms_n >= uint32_t(std::max(every, 1))) {
    REXKRNL_INFO("ORNATIVE reflection pass gpu time: {:.3f} ms (max {:.3f}) over {} frames, {}x{} faces, {} level{}, "
                 "faces {:02X}",
                 g_refl.ms_sum / g_refl.ms_n, g_refl.ms_max, g_refl.ms_n, g_refl.face, g_refl.face, g_refl.levels,
                 g_refl.levels == 1 ? "" : "s", g_refl.draw_mask);
    g_refl.ms_sum = g_refl.ms_max = 0;
    g_refl.ms_n = 0;
  }
}

// Resolve: the bound target's colour into a texture keyed by the guest
// destination (depth: native_depth_resolve); the game resolves each EDRAM tile
// separately, so repeats with no draws in between are skipped. Flags (XDK):
// 0x4 depth/stencil, 0x8 all fragments, 0x10.. one fragment, 0x100 / 0x200
// clear colour / depth afterwards (the game clears explicitly as well).
// dest_point: D3DPOINT (x, y) in the destination, or 0; face: DestSliceOrFace,
// the cube face a resolve into a cube map writes (D3DCUBEMAP_FACES order, as
// Direct3D 12's array slices).
void native_resolve_copy(uint32_t dest, uint32_t flags, uint32_t src_rect, uint32_t dest_point, uint32_t face) {
  if (!dest || !ensure_device() || REXCVAR_GET(gpu_native_skip_resolves)) return;
  // Full-picture smoothing in a frame with no HUD: before the picture goes to the front buffer.
  if (!(flags & 0x4) && !g_paa.done && g.bound_scene && g.recording && g_paa.scene_draws >= 200 &&
      (dest == g_paa.fronts[0] || dest == g_paa.fronts[1]) && REXCVAR_GET(gpu_native_post_aa) > 0)
    post_aa_apply();
  NTRACE("  resolve copy {:08X}: last {:08X} draws since {} bound scene {} rt {:08X} rect {} point {} face {}", dest,
         g.last_resolve_dest, g.draws_since_resolve, g.bound_scene, g.guest_rt,
         src_rect ? fmt::format("{},{}-{},{}", int32_t(g32(src_rect)), int32_t(g32(src_rect + 4)),
                                int32_t(g32(src_rect + 8)), int32_t(g32(src_rect + 12)))
                  : std::string("-"),
         dest_point ? fmt::format("{},{}", int32_t(g32(dest_point)), int32_t(g32(dest_point + 4))) : std::string("-"),
         face);
  if (flags & 0x4) {
    begin_frame();
    native_depth_resolve(dest);
    return;
  }
  begin_frame();
  bind_target();
  const bool cube = ((g32(dest + 48) >> 9) & 3) == 3;
  face = cube ? std::min<uint32_t>(face, 5) : 0;
  if (dest == g.last_resolve_dest && face == g.last_resolve_face && !g.draws_since_resolve) return;
  // The car reflection drawn larger or mipmapped (Reflections High / Ultra): a face of the whole
  // target, which is a face's size.
  bool refl = cube && g_refl.custom && dest == g_refl.cube && refl_scaled_target();
  if (refl && (!g.bound_scene || g.scene_tw != g_refl.face || g.scene_th != g_refl.face ||
               g.scene_msaa.sampleCount != RenderSampleCount::COUNT_1)) {
    static bool logged = false;
    if (!logged) {
      logged = true;
      REXKRNL_WARN("ORNATIVE reflections: face target {}x{} (scene {}), not {}x{}: resolved as the game's",
                   g.scene_tw, g.scene_th, g.bound_scene, g_refl.face, g_refl.face);
    }
    refl = false;
  }
  const uint32_t levels = refl ? g_refl.levels : 1;
  if (g.bound_scene) apply_pending_clears();
  g.last_resolve_dest = dest;
  g.last_resolve_face = face;
  g.draws_since_resolve = false;
  // The destination's size (its fetch constant, at the Render Scale), filled
  // from the source rectangle's corner: the Perfect Menu's blur passes draw into
  // the top-left 256x256 and 128x128 of a target and resolve just that. A
  // full-size 2D destination is the whole target (predicated tiles: the first
  // resolve). A cube map is that size per face.
  const uint32_t d2 = g32(dest + 36);
  const uint32_t dw = refl ? g_refl.face : std::min(g_scene_w, ((d2 & 0x1FFF) + 1) * g_scene_scale);
  const uint32_t dh = refl ? g_refl.face : std::min(g_scene_h, (((d2 >> 13) & 0x1FFF) + 1) * g_scene_scale);
  const bool full = !cube && dw == g_scene_w && dh == g_scene_h;
  uint32_t sx = 0, sy = 0, w = dw, h = dh, dx = 0, dy = 0;
  if (!full && !refl) {
    if (dest_point) {
      dx = std::min(uint32_t(std::max(0, int32_t(g32(dest_point)))) * g_scene_scale, dw - 1);
      dy = std::min(uint32_t(std::max(0, int32_t(g32(dest_point + 4)))) * g_scene_scale, dh - 1);
    }
    if (src_rect) {
      const int32_t x1 = int32_t(g32(src_rect)), y1 = int32_t(g32(src_rect + 4));
      const int32_t x2 = int32_t(g32(src_rect + 8)), y2 = int32_t(g32(src_rect + 12));
      sx = uint32_t(std::max(0, x1)) * g_scene_scale;
      sy = uint32_t(std::max(0, y1)) * g_scene_scale;
      if (x2 > x1 && y2 > y1) { w = uint32_t(x2 - x1) * g_scene_scale; h = uint32_t(y2 - y1) * g_scene_scale; }
    }
    w = std::min(w, dw - dx);
    h = std::min(h, dh - dy);
    sx = std::min(sx, g_scene_w - w);
    sy = std::min(sy, g_scene_h - h);
  }
  ResolvedTexture& r = g.resolved[dest];
  // (Frame Rate: the 2D textures this frame resolves into, saved around its replays.)
  struct NoteWritten {
    ResolvedTexture& r;
    ~NoteWritten() {
      if (!g_interp.on || !r.texture || r.cube) return;
      for (const auto& w : g_interp.rec_written)
        if (w.tex == r.texture.get()) return;
      g_interp.rec_written.push_back({r.texture.get(), r.w, r.h});
    }
  } note_written{r};
  if (r.texture && r.span == 0 && (r.w != dw || r.h != dh || r.cube != cube || r.levels != levels) &&
      !g.depth_sets.count(dest)) {
    if (!r.level_views.empty()) {  // a mipmapped reflection cube: its views and set go with it
      Reflections::Retired old{g.frames, std::move(r.texture), std::move(r.level_views), std::move(r.refl_set),
                               std::move(r.refl_tail_set)};
      old.views.push_back(std::move(r.view));
      g_refl.retired.push_back(std::move(old));
      r.level_views.clear();
      r.refl_src = nullptr;
    } else {
      g.retired_textures.push_back({g.frames, std::move(r.texture), 0});
    }
    r.swizzled.clear();
    r.view.reset();
  }
  if (!r.texture) {
    if (cube && levels > 1) {  // the reflection, mipmapped: written by refl_write_face (R8G8B8A8: typed stores)
      constexpr RenderFormat kFormat = RenderFormat::R8G8B8A8_UNORM;
      r.texture = g.device->createTexture(RenderTextureDesc::Texture(RenderTextureDimension::TEXTURE_2D, dw, dh, 1,
                                                                     levels, 6, kFormat,
                                                                     RenderTextureFlag::CUBE | kStorageFlags));
      RenderTextureViewDesc vd = RenderTextureViewDesc::TextureCube(kFormat);
      vd.arraySize = 6;
      vd.mipLevels = levels;
      r.view = r.texture->createTextureView(vd);
      for (uint32_t l = 0; l < levels; ++l) {
        RenderTextureViewDesc lv = RenderTextureViewDesc::Texture2D(kFormat);
        lv.mipSlice = l;
        lv.mipLevels = 1;
        lv.arrayIndex = 0;
        lv.arraySize = 6;
        r.level_views.push_back(r.texture->createTextureView(lv));
      }
    } else if (cube) {
      r.texture = g.device->createTexture(RenderTextureDesc::Texture(RenderTextureDimension::TEXTURE_2D, dw, dh, 1, 1, 6,
                                                                     kSceneFormat, RenderTextureFlag::CUBE));
      RenderTextureViewDesc vd = RenderTextureViewDesc::TextureCube(kSceneFormat);
      vd.arraySize = 6;
      vd.mipLevels = 1;
      r.view = r.texture->createTextureView(vd);
    } else {
      r.texture = g.device->createTexture(RenderTextureDesc::Texture2D(dw, dh, 1, kSceneFormat));
    }
    r.cube = cube;
    r.w = dw;
    r.h = dh;
    r.levels = levels;
    if (cube && dest == g_refl.cube) g_refl.host_levels = levels;
    if (!r.slot) r.slot = alloc_texture_slot();
    g.textures->setTexture(r.slot, r.texture.get(), RenderTextureLayout::SHADER_READ, r.view.get());
    const uint32_t d1 = g32(dest + 32), d2 = g32(dest + 36);
    if (const uint32_t base = d1 & 0xFFFFF000u) g.resolved_base[base] = dest;
    REXKRNL_INFO("ORNATIVE resolve destination {:08X}: memory {:08X}, {}x{}{}{}", dest, d1 & 0xFFFFF000u, (d2 & 0x1FFF) + 1,
                 ((d2 >> 13) & 0x1FFF) + 1, cube ? " cube" : "",
                 refl ? fmt::format(" (reflection: {}x{}, {} levels)", dw, dh, levels) : std::string());
    if (recording_trace()) dump_trace_ring("new resolve destination");
  }
  RenderTexture* src = g.bound_scene ? g.scene_color : g.bound_color;
  {
    static std::unordered_map<uint32_t, uint32_t> logged;  // the first resolves to each destination
    if (logged[dest]++ < (cube ? 6u : 4u))
      REXKRNL_INFO("ORNATIVE resolve {:08X} {}x{} from {},{} of {} to {},{} face {} (rt {:08X} depth {:08X}), frame {} draw {}",
                   dest, w, h, sx, sy, g.bound_scene ? "scene" : "target", dx, dy, face, g.guest_rt, g.guest_depth,
                   g.frames + 1, g.draws);
  }
  if (refl && levels > 1) {
    refl_write_face(r, src, face);
  } else if (full) {
    if (g.bound_scene) {
      copy_scene_to(r.texture.get());
    } else {
      g.cmd->barriers(RenderBarrierStage::COPY, {RenderTextureBarrier(src, RenderTextureLayout::COPY_SOURCE),
                                                 RenderTextureBarrier(r.texture.get(), RenderTextureLayout::COPY_DEST)});
      hang_op(kHangCopyTexture), g.cmd->copyTexture(r.texture.get(), src);
    }
  } else if (g.bound_scene && g.scene_msaa.sampleCount != RenderSampleCount::COUNT_1) {
    g.cmd->barriers(RenderBarrierStage::COPY, {RenderTextureBarrier(src, RenderTextureLayout::RESOLVE_SOURCE),
                                               RenderTextureBarrier(r.texture.get(), RenderTextureLayout::RESOLVE_DEST)});
    // Plume resolves into subresource 0 only: a cube face is array slice `face`.
    if (g_vulkan) {
      VkImageResolve region{};
      region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.srcOffset = {int32_t(sx), int32_t(sy), 0};
      region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, face, 1};
      region.dstOffset = {int32_t(dx), int32_t(dy), 0};
      region.extent = {w, h, 1};
      const VkImage from = static_cast<VulkanTexture*>(src)->vk, to = static_cast<VulkanTexture*>(r.texture.get())->vk;
      cmd_raw([from, to, region](RenderCommandList* c) {  // (kept for Frame Rate's replays)
        vkCmdResolveImage(static_cast<VulkanCommandList*>(c)->vk, from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
      });
    } else {
#if OUTRUN_D3D12
      const D3D12_RECT rect{LONG(sx), LONG(sy), LONG(sx + w), LONG(sy + h)};
      ID3D12Resource* to = static_cast<D3D12Texture*>(r.texture.get())->d3d;
      ID3D12Resource* from = static_cast<D3D12Texture*>(src)->d3d;
      hang_op(kHangResolve);
      cmd_raw([to, from, face, dx, dy, rect](RenderCommandList* c) {  // (kept for Frame Rate's replays)
        D3D12_RECT rr = rect;
        static_cast<D3D12CommandList*>(c)->d3dV1->ResolveSubresourceRegion(to, face, dx, dy, from, 0, &rr,
                                                                          DXGI_FORMAT_B8G8R8A8_UNORM,
                                                                          D3D12_RESOLVE_MODE_AVERAGE);
      });
#endif
    }
  } else {
    g.cmd->barriers(RenderBarrierStage::COPY, {RenderTextureBarrier(src, RenderTextureLayout::COPY_SOURCE),
                                               RenderTextureBarrier(r.texture.get(), RenderTextureLayout::COPY_DEST)});
    RenderBox box;
    box.left = int32_t(sx); box.top = int32_t(sy); box.front = 0;
    box.right = int32_t(sx + w); box.bottom = int32_t(sy + h); box.back = 1;
    hang_op(kHangCopyTexture), g.cmd->copyTextureRegion(RenderTextureCopyLocation::Subresource(r.texture.get(), 0, face),
                             RenderTextureCopyLocation::Subresource(src), dx, dy, 0, &box);
  }
  g.cmd->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(r.texture.get(), RenderTextureLayout::SHADER_READ));
  g.bound_fb = nullptr;  // the source left COLOR_WRITE: bind it again
  bind_target();
  prof_mark(fmt::format("resolve {:08X}", dest));
  // Test 16: does anything read a 640x360 resolve's memory (the bloom)? Fill it white.
  if (REXCVAR_GET(gpu_native_query_test) == 16 && dw == 640u * g_scene_scale && dh == 360u * g_scene_scale)
    if (const uint32_t mem = g32(dest + 32) & 0xFFFFF000u; mem && readable_seh(mem, mem + 640 * 384 * 4 - 1))
      std::memset(gptr(mem), 0xFF, 640 * 384 * 4);
}

// Resolve, then the clears it asks for (D3DRESOLVE_CLEARRENDERTARGET 0x100,
// D3DRESOLVE_CLEARDEPTHSTENCIL 0x200) with its pClearColor (a D3DVECTOR4 of
// big-endian floats) and ClearZ: Perfect Dark clears its targets this way,
// not with Clear (GoldenEye also called Clear, so its port ignored these).
void native_resolve(uint32_t dest, uint32_t flags, uint32_t src_rect, uint32_t dest_point, uint32_t face,
                    uint32_t clear_color, double clear_z) {
  // The car reflection's faces, in order (sub_820F1688's loop): one this pass keeps from before
  // (outrun_reflection_update) is skipped, as its draws and clears were.
  if (g_refl.in_pass && dest == g_refl.cube && !(flags & 0x4)) {
    const uint32_t i = g_refl.face_index++;
    if (i < 6 && face != i && !g_refl.face_mismatch) {
      g_refl.face_mismatch = true;
      REXKRNL_WARN("ORNATIVE reflections: resolve {} of the pass was face {}: every face drawn each frame", i, face);
    }
    if (i < 6 && !((g_refl.draw_mask >> i) & 1)) return;
  }
  native_resolve_copy(dest, flags, src_rect, dest_point, face);
  if (!(flags & 0x300) || !ensure_device()) return;
  // No clear colour given: D3D clears with its constant vector at 0x82001830
  // (the race's glare buffer: without it, the depth words copied there stayed
  // in its alpha and the glare composite blended the whole buffer).
  if (!clear_color) clear_color = 0x82001830;
  if (!g.bound_scene) {  // a target without depth (OutRun's glare passes): cleared now, it is bound
    if ((flags & 0x100) && clear_color && g.recording) {
      float c[4];
      for (int i = 0; i < 4; ++i) { const uint32_t u = g32(clear_color + i * 4); std::memcpy(&c[i], &u, 4); }
      hang_op(kHangClearColor), g.cmd->clearColor(0, RenderColor(c[0], c[1], c[2], c[3]));
      NTRACE("  resolve clear of target {:08X}: {} {} {} {}", g.guest_rt, c[0], c[1], c[2], c[3]);
    }
    return;
  }
  if ((flags & 0x100) && clear_color) {
    float c[4];
    for (int i = 0; i < 4; ++i) { const uint32_t u = g32(clear_color + i * 4); std::memcpy(&c[i], &u, 4); }
    g.pending_color = RenderColor(c[0], c[1], c[2], c[3]);
    g.pending_clear_color = true;
  }
  if (flags & 0x200) {
    g.pending_depth = float(clear_z);
    g.pending_clear_depth = true;
  }
  g.pending_src_key = g.scene_key;
  // (Not counted as new drawing: the game resolves each predicated tile to the
  // same texture with these clears, and a repeat resolve must not copy the
  // cleared target over the picture.)
  NTRACE("  resolve clears {:X} deferred, color {:08X} = {:08X} {:08X} {:08X} {:08X} z {}", flags & 0x300, clear_color,
         clear_color ? g32(clear_color) : 0, clear_color ? g32(clear_color + 4) : 0, clear_color ? g32(clear_color + 8) : 0,
         clear_color ? g32(clear_color + 12) : 0, clear_z);
}

// --- occlusion queries (the flares) -----------------------------------------
//
// Perfect Dark tests each flare with a point draw inside a query and reads the
// result at once (D3DQuery_GetData 0x82295310; the flare code 0x82267468 only
// asks whether any sample passed). Under Xenos that read waited for the GPU to
// finish the frame so far (HANDOVER 4be/4bg: the stutter on Intel hybrid PCs).
// Here each query is a real D3D12 occlusion query around the native draws
// (counted, not binary: OutRun's sun glare scales with the sample count), and
// GetData answers at once with the last result the GPU has finished for that
// query object (kFrames frames old): no wait.

// Vulkan: a pass ending with a query begun in it ends the query first (its
// count so far stands).
void end_query_before_pass_end(VulkanCommandList* l) {
  if (g_occ.open < 0 || !g_occ.vk_begun || l != g.cmd) return;
  vkCmdEndQuery(l->vk, g_occ.vk_pool, g_occ.vk_index);
  g_occ.vk_ended[g.slot].push_back({uint32_t(g_occ.open), int32_t(g_occ.vk_index)});
  g_occ.open = -1;
  g_occ.vk_begun = false;
}

bool ensure_occlusion() {
  if (g_occ.heap || g_occ.vk_pool) return true;
  if (g_occ.failed || !g.device) return false;
  g_occ.failed = true;  // until it is up
  if (g_vulkan) {
    VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qi.queryType = VK_QUERY_TYPE_OCCLUSION;
    qi.queryCount = kMaxQueries * kFrames;
    if (vkCreateQueryPool(static_cast<VulkanDevice*>(g.device.get())->vk, &qi, nullptr, &g_occ.vk_pool) != VK_SUCCESS) {
      REXKRNL_WARN("ORNATIVE occlusion queries could not be set up: flares stay visible");
      return false;
    }
    for (uint32_t i = 0; i < kFrames; ++i)
      static_cast<VulkanCommandList*>(g.cmds[i].get())->beforeEndRenderPass = end_query_before_pass_end;
    g_occ.failed = false;  // (used from the next frame: its range is reset when the frame starts)
    return true;
  }
#if !OUTRUN_D3D12
  return false;
#else
  ID3D12Device* dev = static_cast<D3D12Device*>(g.device.get())->d3d;
  D3D12_QUERY_HEAP_DESC qd{};
  qd.Type = D3D12_QUERY_HEAP_TYPE_OCCLUSION;
  qd.Count = kMaxQueries * kFrames;
  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = D3D12_HEAP_TYPE_READBACK;
  D3D12_RESOURCE_DESC bd{};
  bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  bd.Width = uint64_t(kMaxQueries) * kFrames * 8;
  bd.Height = 1;
  bd.DepthOrArraySize = 1;
  bd.MipLevels = 1;
  bd.SampleDesc.Count = 1;
  bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  void* mapped = nullptr;
  if (FAILED(dev->CreateQueryHeap(&qd, IID_PPV_ARGS(&g_occ.heap))) ||
      FAILED(dev->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                          IID_PPV_ARGS(&g_occ.readback))) ||
      FAILED(g_occ.readback->Map(0, nullptr, &mapped))) {
    REXKRNL_WARN("ORNATIVE occlusion queries could not be set up: flares stay visible");
    return false;
  }
  g_occ.mapped = static_cast<const uint64_t*>(mapped);
  g_occ.failed = false;
  return true;
#endif
}

uint32_t query_slot(uint32_t object) {
  const auto it = g_occ.slot_of.find(object);
  if (it != g_occ.slot_of.end()) return it->second;
  uint32_t slot;
  if (g_occ.owner.size() < kMaxQueries) {
    slot = uint32_t(g_occ.owner.size());
    g_occ.owner.push_back(object);
    g_occ.samples.push_back(UINT32_MAX);  // no result yet: GetData says "not ready"
    g_occ.factor.push_back(1.0f);
  } else {
    // All taken (the game makes new query objects as it goes: 360 in 80 s of
    // the attract scenes): hand the oldest slot on. A result still in flight
    // for it lands on the new owner once, which only delays its flare a frame.
    slot = g_occ.next_reuse;
    g_occ.next_reuse = (g_occ.next_reuse + 1) % kMaxQueries;
    if (g_occ.open == int32_t(slot)) return UINT32_MAX;
    g_occ.slot_of.erase(g_occ.owner[slot]);
    g_occ.owner[slot] = object;
    g_occ.samples[slot] = UINT32_MAX;
  }
  g_occ.slot_of[object] = slot;
  return slot;
}

// Ends a query left open when the list is closed (frame end, mid-frame flush):
// a D3D12 query must begin and end in one command list.
void close_open_query() {
  if (g_occ.open < 0) return;
  if (g_vulkan) {  // (a begun query ended with its pass; one not begun had no draws)
    if (g_occ.vk_begun) end_query_before_pass_end(static_cast<VulkanCommandList*>(real_cmd()));
    g_occ.open = -1;
    return;
  }
#if OUTRUN_D3D12
  const UINT index = g.slot * kMaxQueries + uint32_t(g_occ.open);
  static_cast<D3D12CommandList*>(real_cmd())->d3d->EndQuery(g_occ.heap, D3D12_QUERY_TYPE_OCCLUSION, index);
#endif
  g_occ.open = -1;  // (not resolved: its old result stays)
  static uint32_t logged = 0;
  if (logged++ < 4) REXKRNL_INFO("ORNATIVE occlusion query cut short by a list submission (frame {})", g.frames + 1);
}

void query_begin(uint32_t object) {
  if (!ensure_device() || !ensure_occlusion()) return;
  begin_frame();
  close_open_query();
  const uint32_t q = query_slot(object);
  if (q == UINT32_MAX) return;
  if (g_vulkan) {
    if (!g_occ.vk_reset[g.slot] || g_occ.vk_next[g.slot] >= kMaxQueries) {
      // No pool index this frame (the pool's first frame, before its range was
      // reset; or all taken): 0 samples. Left "not ready", the game waited on
      // this query for ever and the sun glare never showed (issue #3).
      g_occ.vk_ended[g.slot].push_back({q, -1});
      return;
    }
    g_occ.vk_index = g.slot * kMaxQueries + g_occ.vk_next[g.slot]++;
    g_occ.vk_begun = false;  // (begins at the next draw, inside its render pass)
  } else {
#if OUTRUN_D3D12
    static_cast<D3D12CommandList*>(real_cmd())->d3d->BeginQuery(g_occ.heap, D3D12_QUERY_TYPE_OCCLUSION,
                                                           g.slot * kMaxQueries + q);
#endif
  }
  g_occ.open = int32_t(q);
  // Host samples -> the 360's: the guest surface's own sample count
  // (RB_SURFACE_INFO bits 16-17 at +24: the race scene is 4x, the target the
  // sun is tested in 1x) at 1280x720 guest pixels.
  const float host = (g.bound_scene ? float(uint32_t(g.scene_msaa.sampleCount)) : 1.0f) * (float(g_scene_scale) * float(g_scene_scale));
  const uint32_t surface = g.guest_rt ? g.guest_rt : g.guest_depth;
  const float guest = surface ? float(1u << ((g32(surface + 24) >> 16) & 3)) : 1.0f;
  g_occ.factor[q] = guest / host;
  ++g_occ.begins;
  NTRACE("query begin {:08X} slot {} (scene {}, factor {})", object, q, g.bound_scene, g_occ.factor[q]);
}

void query_end(uint32_t object) {
  const auto it = g_occ.slot_of.find(object);
  if (g_occ.open < 0 || it == g_occ.slot_of.end() || int32_t(it->second) != g_occ.open || !g.recording) return;
  if (g_vulkan) {
    if (g_occ.vk_begun) {
      end_query_before_pass_end(static_cast<VulkanCommandList*>(real_cmd()));
    } else {
      g_occ.vk_ended[g.slot].push_back({it->second, -1});  // nothing drawn: 0 samples
      g_occ.open = -1;
    }
    NTRACE("query end {:08X} slot {}", object, it->second);
    return;
  }
#if OUTRUN_D3D12
  const UINT index = g.slot * kMaxQueries + it->second;
  ID3D12GraphicsCommandList* l = static_cast<D3D12CommandList*>(real_cmd())->d3d;
  l->EndQuery(g_occ.heap, D3D12_QUERY_TYPE_OCCLUSION, index);
  hang_op(kHangQueryResolve);
  l->ResolveQueryData(g_occ.heap, D3D12_QUERY_TYPE_OCCLUSION, index, 1, g_occ.readback, uint64_t(index) * 8);
#endif
  g_occ.ended[g.slot].push_back(it->second);
  g_occ.open = -1;
  NTRACE("query end {:08X} slot {}", object, it->second);
}

// Vulkan: the query begun last starts here, just before its first draw (the
// draw's render pass is then active).
void begin_vulkan_query() {
  if (!g_vulkan || g_occ.open < 0 || g_occ.vk_begun) return;
  auto* l = static_cast<VulkanCommandList*>(real_cmd());
  l->checkActiveRenderPass();
  // Precise: without it the count may be any non-zero number, and the game
  // scales the sun glare with it (D3D12's counts are always exact). Plume
  // enables occlusionQueryPrecise wherever the device has it.
  static const VkQueryControlFlags flags = [] {
    VkPhysicalDeviceFeatures f{};
    vkGetPhysicalDeviceFeatures(static_cast<VulkanDevice*>(g.device.get())->physicalDevice, &f);
    if (!f.occlusionQueryPrecise) REXKRNL_WARN("ORNATIVE Vulkan device has no precise occlusion queries: sun glare may be wrong");
    return f.occlusionQueryPrecise ? VkQueryControlFlags(VK_QUERY_CONTROL_PRECISE_BIT) : VkQueryControlFlags(0);
  }();
  vkCmdBeginQuery(l->vk, g_occ.vk_pool, g_occ.vk_index, flags);
  g_occ.vk_begun = true;
}

// Vulkan: at the start of a frame's list, the frame slot's query range.
void reset_vulkan_queries() {
  if (!g_vulkan || !g_occ.vk_pool) return;
  vkCmdResetQueryPool(static_cast<VulkanCommandList*>(real_cmd())->vk, g_occ.vk_pool, g.slot * kMaxQueries, kMaxQueries);
  g_occ.vk_next[g.slot] = 0;
  g_occ.vk_reset[g.slot] = true;
}

// After waiting for frame slot s's fence: its queries' results are final.
void harvest_queries(uint32_t s) {
  if (g_vulkan) {
    for (const auto& [q, index] : g_occ.vk_ended[s]) {
      uint64_t count = 0;
      if (index >= 0)
        vkGetQueryPoolResults(static_cast<VulkanDevice*>(g.device.get())->vk, g_occ.vk_pool, uint32_t(index), 1,
                              sizeof(count), &count, sizeof(count), VK_QUERY_RESULT_64_BIT);
      g_occ.samples[q] = uint32_t(std::min<double>(double(count) * g_occ.factor[q] + 0.5, double(UINT32_MAX - 1)));
    }
    g_occ.vk_ended[s].clear();
    return;
  }
  if (!g_occ.mapped) return;
  for (uint32_t q : g_occ.ended[s]) {
    g_occ.samples[q] = uint32_t(std::min<double>(double(g_occ.mapped[s * kMaxQueries + q]) * g_occ.factor[q] + 0.5,
                                                 double(UINT32_MAX - 1)));
    static uint32_t logged = 0;
    if (logged < 40 && (logged++ % 4) == 0)
      REXKRNL_DEBUG("ORNATIVE occlusion result: query slot {} = {} host samples (frame {})", q,
                   g_occ.mapped[s * kMaxQueries + q], g.frames);
  }
  g_occ.ended[s].clear();
}

}  // namespace

// gpu_native as it was at the first D3D call (fixed for the run), and off for
// good once the native device failed to start. (GoldenEye's frame-limiter and
// gamma-ramp hooks have no counterpart: Perfect Dark's game code never calls
// SetGammaRamp, and its pacing comes from the guest vblank.)
bool NativeOn() {
  static const bool on = REXCVAR_GET(gpu_native);
  return on && !g.failed;
}
#define NATIVE_ON() NativeOn()
namespace outrun {
// Old Windows (graphics_api.h, portable_app.h OnPreSetup, before the runtime starts): whether a Plume
// Vulkan device with buffer device addresses can be made. Only called there, never on newer Windows.
bool PlumeVulkanUsable(std::string* detail) {
  auto api = CreateVulkanInterface();
  if (!api) {
    if (detail) *detail = "no Vulkan instance (vulkan-1.dll missing or no Vulkan 1.x driver)";
    return false;
  }
  auto device = api->createDevice("");
  if (!device) {
    if (detail) *detail = "no Vulkan device Plume can use";
    return false;
  }
  const bool ok = device->getCapabilities().bufferDeviceAddress;
  if (detail) *detail = ok ? "Plume Vulkan device made" : "the Vulkan device has no buffer device addresses";
  return ok;
}
bool NativeRendererActive() { return NativeOn(); }  // (the title screen's build label)
double NativeFps() { return g_fps.load(); }          // (build_label's Show FPS counter)
double NativePicturesFps() { return g_fps_pictures.load(); }  // (the same: pictures presented)
// Player mark (player_log.cpp): trace the next frame into `path`. False with the classic renderer.
bool RequestMarkTrace(const std::string& path) {
  if (!NativeOn()) return false;
  std::lock_guard lock(g_mark_trace_mutex);
  g_mark_trace_request = path;
  return true;
}
}

// D3DDevice_CreateVertexShader / CreatePixelShader(pFunction) -> shader object.
// (Any thread: shader_changed hands the maps' changes to the drawing thread.)
extern "C" REX_FUNC(sub_8228C558) {
  const uint32_t blob = ctx.r3.u32;
  __imp__sub_8228C558(ctx, base);
  if (NATIVE_ON() && ctx.r3.u32) {
    const uint64_t hash = request_translation(ctx.r3.u32, blob, true);
    shader_changed({ctx.r3.u32, blob, true, true, hash});
  }
}
extern "C" REX_FUNC(sub_8228C370) {
  const uint32_t blob = ctx.r3.u32;
  __imp__sub_8228C370(ctx, base);
  if (!NATIVE_ON() && ctx.r3.u32 && REXCVAR_GET(gpu_native_query_test) == 12) g.created_blobs[ctx.r3.u32] = {blob, 0};
  if (NATIVE_ON() && ctx.r3.u32) {
    const uint64_t hash = request_translation(ctx.r3.u32, blob, false);
    shader_changed({ctx.r3.u32, blob, true, false, hash});
  }
}
// In-place shader registration: forget any host shader cached for that object,
// and watch it for translating ahead (warm_registered_shaders).
extern "C" REX_FUNC(sub_8228C460) {
  const uint32_t object = ctx.r3.u32;
  __imp__sub_8228C460(ctx, base);
  if (NATIVE_ON()) shader_changed({object, 0, false, true});
}
extern "C" REX_FUNC(sub_8228A920) {
  const uint32_t object = ctx.r3.u32;
  __imp__sub_8228A920(ctx, base);
  if (NATIVE_ON()) shader_changed({object, 0, false, false});
}

// D3DDevice_SetStreamSource(pDevice, Stream, pVB, Offset, Stride).
extern "C" REX_FUNC(sub_82284A00) {
  if (NATIVE_ON() && ctx.r4.u32 < 16) g_streams[ctx.r4.u32] = {ctx.r5.u32, ctx.r6.u32, ctx.r7.u32};
  __imp__sub_82284A00(ctx, base);
}

// D3DDevice_SetTexture(pDevice, Sampler, pTexture).
extern "C" REX_FUNC(sub_822889A0) {
  if (NATIVE_ON() && ctx.r4.u32 < 32) g_textures[ctx.r4.u32] = ctx.r5.u32;
  __imp__sub_822889A0(ctx, base);
}

// D3DDevice_DrawIndexedVertices(pDevice, PrimType, BaseVertexIndex, StartIndex, IndexCount).
bool g_xenos_test_in_query = false;  // gpu_native_query_test 10 (Xenos mode): skip the draws inside queries
// gpu_native_query_test 12 / 13 (Xenos mode): skip draws whose pixel shader is gpu_native_skip_ps (12), or
// draw them with colour writes off (13: D3D still flushes their state), to compare the two renderers
// without one effect.
// (15: as 13, but only after the bloom blur, PS A6B50A16FB18163A, has drawn in the frame.)
bool g_xenos_test_after_blur = false;
uint64_t xenos_ps_hash(uint32_t dev) {
  static std::unordered_map<uint32_t, uint64_t> hashes;
  const uint32_t ps = g32(dev + kDevPixelShader);
  if (!ps) return 0;
  auto it = hashes.find(ps);
  if (it == hashes.end()) {
    std::vector<uint8_t> blob;
    it = hashes.emplace(ps, container_bytes(ps, false, blob) ? fnv1a(blob.data(), blob.size()) : 0).first;
  }
  return it->second;
}
bool xenos_test_match(uint32_t dev) {
  const int32_t t = REXCVAR_GET(gpu_native_query_test);
  if (NATIVE_ON() || (t != 12 && t != 13 && t != 15)) return false;
  static const std::string skip = REXCVAR_GET(gpu_native_skip_ps);
  const uint64_t hash = xenos_ps_hash(dev);
  if (hash == 0xA6B50A16FB18163Aull) g_xenos_test_after_blur = true;
  if (!hash || skip.empty() || (t == 15 && !g_xenos_test_after_blur)) return false;
  return fmt::format("{:016X}", hash) == skip;
}
bool xenos_test_skip(uint32_t dev) { return REXCVAR_GET(gpu_native_query_test) == 12 && xenos_test_match(dev); }
// Colour writes off around one guest draw (test 13): D3DDevice_SetRenderState_ColorWriteEnable 0x822832B8.
struct XenosTestMask {
  PPCContext& ctx;
  uint8_t* base;
  uint32_t dev = 0, saved = 0;
  bool on = false;
  XenosTestMask(PPCContext& c, uint8_t* b) : ctx(c), base(b) {
    const int32_t t = REXCVAR_GET(gpu_native_query_test);
    if ((t != 13 && t != 15) || !xenos_test_match(c.r3.u32)) return;
    on = true;
    dev = c.r3.u32;
    saved = g32(dev + 11868);
    set(0);
  }
  ~XenosTestMask() { if (on) set(saved); }
  void set(uint32_t mask) {
    PPCContext keep = ctx;
    ctx.r3.u64 = dev;
    ctx.r4.u64 = mask;
    sub_822832B8(ctx, base);
    ctx = keep;
  }
};
extern "C" REX_FUNC(sub_82286760) {
  if (xenos_test_skip(ctx.r3.u32)) return;
  XenosTestMask test_mask(ctx, base);
  if (!NATIVE_ON() && g_xenos_test_in_query && REXCVAR_GET(gpu_native_query_test) == 10) return;
  if (!NATIVE_ON() && g_xenos_test_in_query && REXCVAR_GET(gpu_native_query_test) == 11) {  // test: cull CCW instead
    PPCContext saved = ctx;
    ctx.r4.u64 = 6;  // D3DCULL_CCW
    sub_822825F0(ctx, base);
    ctx = saved;
  }
  if (NATIVE_ON() && REXCVAR_GET(gpu_native_draw_stacks) && tracing()) {
    // Test (vehicle LOD research): the guest call stack of each indexed draw in the traced frames,
    // with its vertex buffer and texture 0, to find which game code draws which model.
    char line[400];
    int n = std::snprintf(line, sizeof(line), "draw-stack vb=%08X tex0=%08X idx=%u lr=%08X", g_streams[0].vb,
                          g_textures[0], ctx.r7.u32, uint32_t(ctx.lr));
    uint32_t sp = ctx.r1.u32;
    for (int depth = 0; depth < 14 && sp >= 0x70000000u && sp < 0x80000000u && (sp & 0xFFFF) && n < int(sizeof(line)) - 12; ++depth) {
      const uint32_t next = g32(sp);
      if (next <= sp || next >= 0x80000000u || next - sp > 0x8000 || (next & ~0xFFFFu) != (sp & ~0xFFFFu)) break;
      n += std::snprintf(line + n, sizeof(line) - n, " %08X", g32(next - 8));
      sp = next;
    }
    REXLOG_INFO("{}", line);
  }
  if (NATIVE_ON()) {
    const uint32_t dev = ctx.r3.u32, prim = ctx.r4.u32, count = ctx.r7.u32, start = ctx.r6.u32;
    const int32_t base_vertex = ctx.r5.s32;
    const uint32_t ibo = g32(dev + 12444);
    if (ibo && count) {
      const bool wide = (g32(ibo) & 0x80000000u) != 0;
      // The index data's own address, aligned to an index only: OutRun packs
      // 16-bit lists back to back (the sun's occlusion disc started at ...F86,
      // and reading from ...F84 shifted the strip by one index, flipping every
      // triangle's winding so the whole disc was culled).
      const uint32_t addr = gpu_view(g32(ibo + 24) & (wide ? ~3u : ~1u));  // 0xE0000000+ buffers: data is 4 KB on
      native_draw(dev, prim, count, nullptr, base_vertex, 0, 0, 0, !wide, addr + start * (wide ? 4 : 2), wide);
    }
  }
  __imp__sub_82286760(ctx, base);
}

// D3DDevice_DrawVertices(pDevice, PrimType, StartVertex, VertexCount): the
// auto-indexed draw, which OutRun's title and menus use (Perfect Dark's game
// code never called it).
extern "C" REX_FUNC(sub_82286370) {
  if (xenos_test_skip(ctx.r3.u32)) return;
  XenosTestMask test_mask(ctx, base);
  if (NATIVE_ON()) native_draw(ctx.r3.u32, ctx.r4.u32, ctx.r6.u32, nullptr, 0, ctx.r5.u32, 0, 0);
  __imp__sub_82286370(ctx, base);
}

// D3DDevice_DrawVerticesUP(pDevice, PrimType, VertexCount, pData, Stride). It
// draws through BeginVertices and ends inline (OutRun's game code calls
// neither BeginVertices nor EndVertices itself).
extern "C" REX_FUNC(sub_82285D70) {
  if (xenos_test_skip(ctx.r3.u32)) return;
  if (g_bloom_skip_draw) return;  // (Bloom Off: the glow's quad, sub_820F23E8 below)
  XenosTestMask test_mask(ctx, base);
  if (NATIVE_ON()) native_draw(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, nullptr, 0, 0, ctx.r6.u32, ctx.r7.u32);
  __imp__sub_82285D70(ctx, base);
}

// D3DDevice_DrawIndexedVerticesUP(pDevice, PrimType, MinVertexIndex, NumVertices,
// IndexCount, pIndexData, IndexDataFormat, pVertexStreamZeroData,
// VertexStreamZeroStride): read from its code (0x822862D0, which copies the
// vertices and indices into the space 0x82285DB8 reserves; the stride is the
// ninth argument, on the stack at r1+84). IndexDataFormat bit 2 = 32-bit
// indices. Perfect Dark's quads (6 indices each) all come this way.
extern "C" REX_FUNC(sub_822862D0) {
  if (xenos_test_skip(ctx.r3.u32)) return;
  XenosTestMask test_mask(ctx, base);
  if (NATIVE_ON() && ctx.r7.u32 && ctx.r8.u32 && ctx.r10.u32) {
    const uint32_t stride = g32(ctx.r1.u32 + 84);
    native_draw(ctx.r3.u32, ctx.r4.u32, ctx.r7.u32, nullptr, 0, 0, ctx.r10.u32, stride, true, ctx.r8.u32,
                (ctx.r9.u32 & 4) != 0);
  }
  __imp__sub_822862D0(ctx, base);
}

// D3DDevice_Clear(pDevice, Count, pRects, Flags, Color, Z, Stencil).
extern "C" REX_FUNC(sub_82298178) {
  if (NATIVE_ON() && refl_skipped_face()) {  // (a reflection face kept from before)
    __imp__sub_82298178(ctx, base);
    return;
  }
  if (NATIVE_ON() && ensure_device()) {
    begin_frame();
    bind_target();
    if (g.bound_scene) apply_pending_clears();
    g.draws_since_resolve = true;
    const uint32_t flags = ctx.r6.u32, c = ctx.r7.u32;
    if (flags & 1) {
      g_clear_color.store(c);
      hang_op(kHangClearColor), g.cmd->clearColor(0, RenderColor(((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f,
                                       (c & 0xFF) / 255.0f, ((c >> 24) & 0xFF) / 255.0f));
    }
    if ((flags & 0x30) && g.bound_scene) {
      g.restore_rt = 0;  // a depth rebuild waiting for this surface is overwritten
      if (g.guest_depth) g.edram_color.erase(g32(g.guest_depth + 28) & 0xFFF);
      depth_will_change();
      hang_op(kHangClearDepth), g.cmd->clearDepthStencil(true, true, float(ctx.f1.f64), ctx.r9.u32 & 0xFF);
      g.depth_clear = float(ctx.f1.f64);
      g.depth_written = false;
      ++g.depth_gen;
    }
    prof_mark(fmt::format("clear {:X}", flags));
    NTRACE("clear flags {:X} color {:08X} z {}", flags, c, ctx.f1.f64);
  }
  __imp__sub_82298178(ctx, base);
}

// D3DDevice_Resolve(pDevice, Flags, pSourceRect, pDestTexture, pDestPoint, DestLevel,
// DestSliceOrFace, pClearColor, ClearZ (f1), ClearStencil, pParameters): copy the scene.
extern "C" REX_FUNC(sub_822989A0) {
  // Test 17 / 18 (Xenos mode): leave out the resolves into a 640x360 texture (the bloom): all of them (17),
  // or all but the fifth of the frame (18: the one after the last blur pass).
  if (!NATIVE_ON() && ctx.r6.u32 && (g32(ctx.r6.u32 + 36) & 0x03FFFFFF) == ((359u << 13) | 639u)) {
    static uint64_t frame = 0;
    static int n = 0;
    if (frame != g_xenos_test_frame) { frame = g_xenos_test_frame; n = 0; }
    ++n;
    if (REXCVAR_GET(gpu_native_query_test) == 17 || (REXCVAR_GET(gpu_native_query_test) == 18 && n != 5)) return;
  }
  if (NATIVE_ON()) {
    NTRACE("resolve flags {:X} dest {:08X} level {} face {}", ctx.r4.u32, ctx.r6.u32, ctx.r8.u32, ctx.r9.u32);
    if (ctx.r8.u32 == 0) {
      native_resolve(ctx.r6.u32, ctx.r4.u32, ctx.r5.u32, ctx.r7.u32, ctx.r9.u32, ctx.r10.u32, ctx.f1.f64);
    } else {  // into a mip level: not kept yet (level 0 is never overwritten with it)
      static bool logged = false;
      if (!logged) {
        logged = true;
        REXKRNL_WARN("ORNATIVE resolve into level {} of {:08X} ignored", ctx.r8.u32, ctx.r6.u32);
      }
    }
  }
  __imp__sub_822989A0(ctx, base);
}

// The race's bloom added to its picture (outrun_bloom above): Bloom Off runs the function as usual (render
// target, viewport, depth surface, texture, shaders and render states set and put back as with On) but leaves
// out its one draw, the quad (DrawVerticesUP, below). Its blur passes still run (their 640x360 texture is read
// only here).
extern "C" REX_FUNC(sub_820F23E8) {
  g_bloom_skip_draw = !REXCVAR_GET(outrun_bloom);
  __imp__sub_820F23E8(ctx, base);
  g_bloom_skip_draw = false;
}

// The car reflection's pass (docs/REFLECTIONS.md): six faces drawn and resolved into the cube.
extern "C" REX_FUNC(sub_820F1688) {
  const bool on = NATIVE_ON() && ensure_device();
  if (on) refl_begin_pass();
  __imp__sub_820F1688(ctx, base);
  if (on) refl_end_pass();
}

// D3DDevice_SetRenderTarget / SetDepthStencilSurface: traced only (one scene target for now).
extern "C" REX_FUNC(sub_822852A8) {
  if (NATIVE_ON() && tracing()) {
    std::string w;
    for (uint32_t i = 0; ctx.r5.u32 && i < 16; ++i) w += fmt::format(" {:08X}", g32(ctx.r5.u32 + i * 4));
    NTRACE("set rt{} {:08X}:{}", ctx.r4.u32, ctx.r5.u32, w);
  }
  const uint32_t dev = ctx.r3.u32;
  if (NATIVE_ON() && ctx.r4.u32 == 0) g.guest_rt = ctx.r5.u32;
  __imp__sub_822852A8(ctx, base);
  if (NATIVE_ON()) NTRACE("  after set rt: dev+10936 {:08X} {:08X} {:08X}", g32(dev + 10936), g32(dev + 10940), g32(dev + 10944));
}
extern "C" REX_FUNC(sub_822855F8) {
  if (NATIVE_ON()) {
    if (tracing()) {
      std::string w;
      for (uint32_t i = 0; ctx.r4.u32 && i < 12; ++i) w += fmt::format(" {:08X}", g32(ctx.r4.u32 + i * 4));
      NTRACE("set depth {:08X}:{}", ctx.r4.u32, w);
    }
    g.guest_depth = ctx.r4.u32;
  }
  __imp__sub_822855F8(ctx, base);
}

// D3DDevice_Swap(pDevice, pFrontBuffer, pParameters).
// Test: with RenderDoc attached (renderdoccmd capture), gpu_native_rdc_capture
// (the test script's "<s>:rdc") captures the next whole frame: the native
// device's Swap to Swap in native mode (the Plume D3D12 device, or the Vulkan
// instance), the next presented frame (the Xenos path's) otherwise. From the
// GoldenEye port's native renderer.
#if OUTRUN_HAS_RENDERDOC
RENDERDOC_API_1_0_1* renderdoc_api() {
  static RENDERDOC_API_1_0_1* api = []() -> RENDERDOC_API_1_0_1* {
#if defined(_WIN32)
    HMODULE m = GetModuleHandleA("renderdoc.dll");
    if (!m) return nullptr;
    auto get = reinterpret_cast<pRENDERDOC_GetAPI>(GetProcAddress(m, "RENDERDOC_GetAPI"));
#else
    // Only when RenderDoc injected itself (never load the system's copy).
    #if defined(__APPLE__)
    void* m = dlopen("librenderdoc.dylib", RTLD_NOW | RTLD_NOLOAD);
#else
    void* m = dlopen("librenderdoc.so", RTLD_NOW | RTLD_NOLOAD);
#endif
    if (!m) return nullptr;
    auto get = reinterpret_cast<pRENDERDOC_GetAPI>(dlsym(m, "RENDERDOC_GetAPI"));
#endif
    RENDERDOC_API_1_0_1* a = nullptr;
    if (!get || get(eRENDERDOC_API_Version_1_0_1, reinterpret_cast<void**>(&a)) != 1) return nullptr;
    return a;
  }();
  return api;
}

void renderdoc_tick() {
  static bool capturing = false;
  static void* device = nullptr;
  if (!capturing && !REXCVAR_GET(gpu_native_rdc_capture)) return;
  RENDERDOC_API_1_0_1* api = renderdoc_api();
  if (!api) {
    if (REXCVAR_GET(gpu_native_rdc_capture)) {
      rex::cvar::SetFlagByName("gpu_native_rdc_capture", "false");
      REXKRNL_WARN("ORNATIVE RenderDoc capture asked for, but RenderDoc is not attached");
    }
    return;
  }
  if (capturing) {
    const uint32_t ok = api->EndFrameCapture(device, nullptr);
    capturing = false;
    REXKRNL_INFO("ORNATIVE RenderDoc capture {} (frame {})", ok ? "written" : "FAILED", g.frames);
  }
  if (!REXCVAR_GET(gpu_native_rdc_capture)) return;
  rex::cvar::SetFlagByName("gpu_native_rdc_capture", "false");
  api->MaskOverlayBits(0, 0);  // keep RenderDoc's overlay out of test screenshots
  device = nullptr;
  if (NATIVE_ON() && g.device) {
#if OUTRUN_D3D12
    if (!g_vulkan)
      device = static_cast<D3D12Device*>(g.device.get())->d3d;
    else
#endif
    if (VkInstance inst = static_cast<VulkanDevice*>(g.device.get())->renderInterface->instance)
      device = *reinterpret_cast<void**>(inst);  // RenderDoc's device pointer: the instance's dispatch table
  }
  if (device) {
    api->StartFrameCapture(device, nullptr);
    capturing = true;
  } else {
    api->TriggerCapture();  // the Xenos path draws on its own thread: next present to present
  }
  REXKRNL_INFO("ORNATIVE RenderDoc capture started at frame {} ({})", g.frames,
               device ? (g_vulkan ? "native Vulkan instance, swap to swap" : "native D3D12 device, swap to swap")
                      : "next presented frame");
}
#else
void renderdoc_tick() {}
#endif

// Frame-time log for comparing the renderers: guest Swap-to-Swap intervals and
// the time spent inside Swap (guest D3D + native present) on the game thread.
void frame_stats(double interval_ms, double swap_ms) {
  const double stream_ms = outrun::TakeStreamMs();
  // (Test) every frame's times as CSV (gpu_native_frame_csv), for graphs of a run. A writer thread puts
  // the lines in the file once a second: written here, a file write that stalled (a busy drive, a sync
  // client or virus scanner on the folder) stalled the game with it (a 257 ms frame in a test run here).
  {
    static FILE* csv = nullptr;
    static bool csv_tried = false;
    static double csv_t0 = 0;
    static std::mutex csv_mutex;
    static std::string csv_pending;
    if (!csv_tried) {
      csv_tried = true;
      const std::string name = REXCVAR_GET(gpu_native_frame_csv);
      if (!name.empty()) {
        const std::wstring path = exe_dir() + L"\\" + std::wstring(name.begin(), name.end());
        csv = _wfopen(path.c_str(), L"w");
        if (csv) {
          csv_t0 = now_ms();
          SYSTEMTIME st;
          GetLocalTime(&st);
          std::fprintf(csv, "# t=0 at %02u:%02u:%02u.%03u local\nt_ms,interval_ms,swap_ms,stream_ms,new_textures,"
                            "texture_ms,pipelines,pipeline_ms,recheck_ms,recheck_mb,draws_ms,textures_waiting,vertex_buffers\n",
                       st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
          std::thread([] {
            for (;;) {
              std::this_thread::sleep_for(std::chrono::seconds(1));
              std::string lines;
              {
                std::lock_guard<std::mutex> lock(csv_mutex);
                lines.swap(csv_pending);
              }
              if (!lines.empty()) {
                std::fwrite(lines.data(), 1, lines.size(), csv);
                std::fflush(csv);
              }
            }
          }).detach();
        }
      }
    }
    if (csv) {
      char line[192];
      const int n = std::snprintf(line, sizeof(line), "%.1f,%.2f,%.2f,%.2f,%u,%.2f,%u,%.2f,%.2f,%.1f,%.2f,%u,%u\n",
                                  now_ms() - csv_t0, interval_ms, swap_ms, stream_ms, g.last_tex_n, g.last_tex_ms,
                                  g.last_pipe_n, g.last_pipe_ms, g.last_rehash_ms, g.last_rehash_mb, g.last_sect[4],
                                  g.last_tex_waiting, g.last_vcache_hits + g.last_vcache_misses);
      std::lock_guard<std::mutex> lock(csv_mutex);
      if (n > 0 && csv_pending.size() < (8u << 20)) csv_pending.append(line, size_t(std::min(n, int(sizeof(line)) - 1)));
    }
  }
  // Show FPS (the SDK's counter counts Xenos swaps, which hung mode skips):
  // guest frames and pictures presented (more above 60 with Frame Rate) per second over
  // half-second windows.
  {
    static double window_ms = 0;
    static int window_frames = 0;
    static uint64_t window_pictures = 0;
    if (interval_ms > 0 && interval_ms < 1000) {
      window_ms += interval_ms;
      if (++window_frames >= 30 || window_ms >= 500) {
        const uint64_t pictures = g_pictures.load(std::memory_order_relaxed);
        g_fps = 1000.0 * window_frames / window_ms;
        g_fps_pictures = window_pictures ? 1000.0 * double(pictures - window_pictures) / window_ms : g_fps.load();
        window_pictures = pictures;
        window_ms = 0;
        window_frames = 0;
      }
    } else {
      window_pictures = 0;  // (a pause in the frames: the next window starts afresh)
    }
  }
  static std::vector<double> intervals;
  static double swap_total = 0, swap_max = 0;
  const int32_t every = REXCVAR_GET(gpu_native_frame_stats);
  if (every <= 0) return;
  if (interval_ms > 0) intervals.push_back(interval_ms);
  if (interval_ms > double(REXCVAR_GET(gpu_native_long_frame_ms)))
    REXKRNL_INFO("ORNATIVE long frame {:.1f} ms (swap {:.1f}; present: acquire {:.1f} submit {:.1f} present {:.1f} "
                 "fence {:.1f}): {} pipelines {:.1f} ms, {} textures {:.1f} ms; draws: "
                 "parse {:.1f} indices {:.1f} decode {:.1f} total {:.1f} ms; vertex cache {} hits {} misses; texture decode {:.1f} "
                 "mips {:.1f} ms; vertex decode {:.1f} ms; {} mid-frame flushes {:.1f} ms; pool alloc {:.1f} ms; vertex hash {:.1f} ms; "
                 "texture re-check {} ({:.1f} MB) {:.1f} ms; stage streaming {:.1f} ms",
                 interval_ms,
                 swap_ms, g.present_ms[0], g.present_ms[1], g.present_ms[2], g.present_ms[3], g.last_pipe_n, g.last_pipe_ms, g.last_tex_n, g.last_tex_ms, g.last_sect[0], g.last_sect[1],
                 g.last_sect[2], g.last_sect[4], g.last_vcache_hits, g.last_vcache_misses, g.last_tex_decode_ms,
                 g.last_tex_mip_ms, g.last_vdecode_ms, g.last_flushes, g.last_flush_ms, g.last_alloc_ms, g.last_hash_ms,
                 g.last_rehash_n, g.last_rehash_mb, g.last_rehash_ms, stream_ms);
  swap_total += swap_ms;
  swap_max = std::max(swap_max, swap_ms);
  static double rehash_sum = 0, rehash_max = 0, rehash_mb_sum = 0, stream_sum = 0, stream_max = 0;
  rehash_sum += g.last_rehash_ms;
  rehash_max = std::max(rehash_max, g.last_rehash_ms);
  rehash_mb_sum += g.last_rehash_mb;
  stream_sum += stream_ms;
  stream_max = std::max(stream_max, stream_ms);
  if (intervals.size() < size_t(every)) return;
  std::vector<double> v = intervals;
  std::sort(v.begin(), v.end());
  double sum = 0;
  for (double x : v) sum += x;
  const auto pct = [&](double q) { return v[std::min(v.size() - 1, size_t(q * double(v.size())))]; };
  REXKRNL_INFO("ORNATIVE frame_stats {} {} frames: avg {:.3f} ms p50 {:.3f} p99 {:.3f} max {:.3f} | swap avg {:.3f} "
               "max {:.3f} ms | thread {} | made on it since start: {} pipelines ({:.1f} ms), {} waits for a "
               "translation", NATIVE_ON() ? "native" : "xenos", v.size(), sum / double(v.size()),
               pct(0.5), pct(0.99), v.back(), swap_total / double(v.size()), swap_max, GetCurrentThreadId(),
               g.pipe_total, g.pipe_total_ms, outrun::native_shaders::GameThreadWaits());
  if (g_prof_draws)
    REXKRNL_INFO("ORNATIVE frame_costs: texture re-check avg {:.2f} ms ({:.1f} MB) max {:.2f} ms a frame; stage "
                 "streaming avg {:.2f} max {:.2f} ms a frame", rehash_sum / double(v.size()),
                 rehash_mb_sum / double(v.size()), rehash_max, stream_sum / double(v.size()), stream_max);
  rehash_sum = rehash_max = rehash_mb_sum = stream_sum = stream_max = 0;
  // Spread of the intervals: <15.7, 15.7-16.2, 16.2-16.7, 16.7-17.2, 17.2-17.7, 17.7-19, 19-25, >25 ms.
  int hist[8] = {};
  for (double x : v) {
    const double edges[] = {15.7, 16.2, 16.7, 17.2, 17.7, 19.0, 25.0};
    int b = 0;
    while (b < 7 && x >= edges[b]) ++b;
    ++hist[b];
  }
  REXKRNL_INFO("ORNATIVE frame_hist {} {} {} {} {} {} {} {}", hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], hist[6],
               hist[7]);
  if (!g.present_intervals.empty()) {
    int phist[8] = {};
    double pmax = 0;
    for (double x : g.present_intervals) {
      const double edges[] = {15.7, 16.2, 16.7, 17.2, 17.7, 19.0, 25.0};
      int b = 0;
      while (b < 7 && x >= edges[b]) ++b;
      ++phist[b];
      pmax = std::max(pmax, x);
    }
    double psum = 0, psq = 0;
    for (double x : g.present_intervals) { psum += x; psq += x * x; }
    const double pmean = psum / g.present_intervals.size();
    std::string phase;
    for (uint32_t n : g.step_phase) phase += (phase.empty() ? "" : " ") + std::to_string(n);
    REXKRNL_INFO("ORNATIVE present_hist {} {} {} {} {} {} {} {} | interval mean {:.3f} sd {:.3f} max {:.2f} ms | pacing "
                 "wait avg {:.2f} ms, period {:.3f} ms | {} double steps, {} no-step frames | step phase {}",
                 phist[0], phist[1], phist[2], phist[3], phist[4], phist[5], phist[6], phist[7], pmean,
                 std::sqrt(std::max(0.0, psq / g.present_intervals.size() - pmean * pmean)), pmax,
                 g.pace_wait_sum / g.present_intervals.size(), g.pace_period, g.double_steps, g.zero_steps,
                 phase);
    g.present_intervals.clear();
    g.pace_wait_sum = 0;
    g.double_steps = g.zero_steps = 0;
    std::fill(std::begin(g.step_phase), std::end(g.step_phase), 0u);
  }
  intervals.clear();
  swap_total = swap_max = 0;
}

// D3DQuery_Issue(pQuery, dwIssueFlags): D3DISSUE_BEGIN 2, D3DISSUE_END 1.
extern "C" REX_FUNC(sub_82294670) {
  if (NATIVE_ON() && g.out.presenter) {
    if (ctx.r4.u32 & 2) query_begin(ctx.r3.u32);
    if (ctx.r4.u32 & 1) query_end(ctx.r3.u32);
  }
  if (!NATIVE_ON()) g_xenos_test_in_query = (ctx.r4.u32 & 2) != 0;
  __imp__sub_82294670(ctx, base);
}

// D3DQuery_GetData(pQuery, pData, dwSize, dwGetDataFlags): answered at once,
// never waiting for the GPU: S_OK with the last finished result (samples that
// passed, as the 360 counts them; 0 for a query never issued), or S_FALSE
// while an issued query's first result is still on its way (OutRun's sun then
// keeps its last value; it reads the query it did not issue this frame and
// only moves on to the other after an S_OK). The guest's own GetData is not
// run in native mode.
extern "C" REX_FUNC(sub_82295310) {
  if (NATIVE_ON() && g.out.presenter && (g_occ.heap || g_occ.vk_pool)) {
    const auto it = g_occ.slot_of.find(ctx.r3.u32);
    uint32_t samples = it == g_occ.slot_of.end() ? 0u : g_occ.samples[it->second];
    if (REXCVAR_GET(gpu_native_query_test) == 1) samples = 1280 * 720 * 4;  // test: everything visible
    if (samples != UINT32_MAX && ctx.r4.u32 && ctx.r5.u32 >= 4) {
      const uint32_t be = __builtin_bswap32(samples);
      std::memcpy(gptr(ctx.r4.u32), &be, 4);
    }
    ++g_occ.reads;
    NTRACE("query read {:08X}: {}", ctx.r3.u32, samples == UINT32_MAX ? std::string("not ready") : std::to_string(samples));
    ctx.r3.u64 = samples == UINT32_MAX ? 1 : 0;  // S_FALSE / S_OK
    return;
  }
  const uint32_t data = ctx.r4.u32;
  __imp__sub_82295310(ctx, base);
  if (!NATIVE_ON() && REXCVAR_GET(gpu_native_query_test) >= 9 && data) {  // test: the Xenos path's results
    static uint32_t n = 0;
    if ((n++ % 15) == 0 && n < 600)
      REXKRNL_INFO("ORNATIVE xenos query read: hr {} samples {}", ctx.r3.u32, g32(data));
  }
}

// The guest's GPU interrupt callback (D3D_GraphicsInterruptCallback, the
// address every log prints in SetInterruptCallback): the SDK's vsync worker
// calls it with source 0 on every guest vblank. Counted here, so Swap can wait
// for the vblank as the guest's presentation interval did through the GPU.
std::atomic<uint64_t> g_vblanks{0};
std::mutex g_vblank_mutex;
std::condition_variable g_vblank_cv;
extern "C" REX_FUNC(sub_8229A348) {
  if (ctx.r3.u32 == 0) {
    g_vblank_at_ms.store(now_ms(), std::memory_order_relaxed);  // (a frame's moment, frame_moment)
    { std::lock_guard<std::mutex> lock(g_vblank_mutex); g_vblanks.fetch_add(1, std::memory_order_release); }
    g_vblank_cv.notify_all();
  }
  __imp__sub_8229A348(ctx, base);
}

// In hung mode the guest's Swap no longer waits for the GPU, which is what held
// the game to the display rate (the first run swapped ~800 times a second): wait
// for a guest vblank after the last Swap, as presentation interval 1 did. (The
// game's simulation runs on vblanks either way.) A missing vblank never holds
// the game for more than 50 ms.
void wait_for_vblank() {
  static uint64_t last = 0;
  std::unique_lock<std::mutex> lock(g_vblank_mutex);
  g_vblank_cv.wait_for(lock, std::chrono::milliseconds(50),
                       [] { return g_vblanks.load(std::memory_order_acquire) > last; });
  last = g_vblanks.load(std::memory_order_acquire);
}

extern "C" REX_FUNC(sub_82293A10) {
  static LARGE_INTEGER freq{}, last{};
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  LARGE_INTEGER t0, t1;
  QueryPerformanceCounter(&t0);
  // Once the native device is up, the game's own "GPU hung" mode goes on
  // (device+10941 bit 2, as D3D_GpuHangBreak 0x822A7C50 sets it: fences are
  // faked on the CPU, D3D_CBlocker_Check 0x822999B8 returns at once and the
  // ring is no longer kicked), so the Xenos command processor goes idle and the
  // native renderer takes the frame at the D3D calls. Before that (or if the
  // device never starts) Xenos draws as usual.
  // (Frame Rate's blend thread runs on until present_frame: through the vblank wait below.)
  if (NATIVE_ON() && ctx.r3.u32 && ensure_device() && !(*gptr(ctx.r3.u32 + 10941) & 0x02)) {
    *gptr(ctx.r3.u32 + 10941) |= 0x02;
    REXKRNL_INFO("ORNATIVE native renderer on: guest D3D in its GPU-hung mode, Xenos idle from frame {}", g.frames + 1);
  }
  if (const double busy = REXCVAR_GET(outrun_test_game_busy_ms); busy > 0) {  // (a test: a slower CPU's game thread)
    const double until = now_ms() + busy;
    while (now_ms() < until) {
    }
  }
  g_interp.swap_arrive_ms = now_ms();
  if (NATIVE_ON()) note_steps();
  // (0 = one step a pass, the rest carried away; the game keeps it non-zero: steps from the clock)
  // (read by the next pass's step count, sub_820F35C8; the test freeze holds the game instead)
  if (!test_freeze() && REXCVAR_GET(outrun_test_one_step)) *gptr(0x82687F96u) = 0;
  if (NATIVE_ON() && g.out.presenter) wait_for_vblank();
  g_interp.vblank_ms = now_ms();
  if (NATIVE_ON()) { g.front_buffer = ctx.r4.u32; NTRACE("swap front {:08X}", ctx.r4.u32); }
  g_xenos_test_after_blur = false;
  ++g_xenos_test_frame;
  test_timer();
  outrun::player_log::OnSwap();
  outrun::native_shaders::FlushTranslationSummary();
  __imp__sub_82293A10(ctx, base);
  if (NATIVE_ON()) present_frame();
  renderdoc_tick();
  QueryPerformanceCounter(&t1);
  const auto ms = [&](int64_t ticks) { return double(ticks) * 1000.0 / double(freq.QuadPart); };
  frame_stats(last.QuadPart ? ms(t0.QuadPart - last.QuadPart) : 0.0, ms(t1.QuadPart - t0.QuadPart));
  last = t0;
}
