#include <atomic>
#include "generated/default/outrun_init.h"
#include <rex/hook.h>
#include <rex/logging.h>
#include "keyboard_context.h"
#include "test_script.h"
#include "steam_key_guard.h"
#include "injected_input.h"
#include "menu_pointer.h"
#include "controller_prompts.h"
#include "player_log.h"
#include <rex/cvar.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "win32_compat.h"

REXCVAR_DEFINE_BOOL(outrun_test_script_steps, false, "OutRun/Diagnostics",
                    "Background tests: outrun_test_script's times are game time (the game's 60 Hz steps / 60), not "
                    "the wall clock, so inputs land on the same game steps in every run (same-state tests)");
REXCVAR_DEFINE_STRING(outrun_test_script, "", "OutRun/Diagnostics",
                      "Background renderer tests: scripted pad on the keyboard slot (test_script.h); "
                      "never set in a release")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(outrun_test_input_file, "", "OutRun/Diagnostics",
                      "Remote tests: a file the game reads as it grows, one outrun_test_script item per line "
                      "with times from when the line is read (0:start, 0-3:rt, 0:shot=title); never set in a release")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(outrun_test_route, "", "OutRun/Diagnostics",
                      "Background renderer tests: the forks to take with outrun_test_script, L or R per fork "
                      "(e.g. RLRL); needs gpu_native_test_timer")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REXCVAR_DEFINE_BOOL(outrun_steam_key_guard, true, "OutRun/Input",
                    "With a controller connected, ignore Escape/Enter/Space/Backspace and menu clicks that arrive "
                    "with a controller press: Steam's Desktop Configuration sends them for B/A/Y/RT/LT when the game "
                    "was not started by Steam (steam_key_guard.h)");

REXCVAR_DEFINE_BOOL(outrun_thread_sample_log, false, "OutRun/Diagnostics",
                   "Log the scheduler thread's LR address for the read-only CPU sampler")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REXCVAR_DEFINE_BOOL(outrun_test_freeze, false, "OutRun/Diagnostics",
                    "Test (set mid-run by a script's cvar= item): the main loop runs no game steps while on, so the "
                    "same picture is drawn again and again (settings compared on one picture); never set in a release");

// The main loop's step count (sub_820F35C8, FPS-NOTES.md 1): 0 while outrun_test_freeze is on.
REX_HOOK_RAW(sub_820F35C8) {
  __imp__sub_820F35C8(ctx,base);
  if(REXCVAR_GET(outrun_test_freeze)) {
    ctx.r3.u64=0;
    // No step, so nothing polls the pad: the script is read here instead (its shots, cvars and the unfreeze).
    rex::input::X_INPUT_STATE unused{};
    outrun::test_script::Read(&unused);
  }
}

// The game's 60 Hz steps since boot (native_gpu.cpp): the main loop runs this scheduler once per step.
extern std::atomic<uint64_t> g_game_steps;

REX_HOOK_RAW(sub_82145EE0) {
  g_game_steps.fetch_add(1, std::memory_order_relaxed);
  // One announcement per scheduler thread, only in an opted-in diagnostic
  // copy. The external observer reads this address; no sampling or waits are
  // inserted into guest execution. LR is a return address, not a sampled PC.
  static thread_local const bool announced = [&] {
    if (REXCVAR_GET(outrun_thread_sample_log))
      REXLOG_INFO("[thread_sample] pid={} tid={} lr_address={:X}", GetCurrentProcessId(), GetCurrentThreadId(),
                  reinterpret_cast<uintptr_t>(&ctx.lr));
    return true;
  }();
  (void)announced;
  // The scheduler polls guest controller state, then runs the scripts once.
  // Keep the preceding frame's context while it polls; observe which scripts
  // actually ask native 47 for menu input during this frame. Dormant menu
  // instances must not affect racing. No guest state or bytecode is modified.
  outrun::keyboard::menuPolled=false;
  __imp__sub_82145EE0(ctx,base);
  outrun::prompts::Refresh(ctx,base);
  const bool menu=outrun::keyboard::menuPolled;
  outrun::keyboard::menuActive=menu;
  {
    // Menus read input on some frames only, so the context flapped in the log
    // every few frames: it is logged once it has held for a second.
    static bool logged=false, pending=false, first=true;
    static uint64_t since=0;
    const uint64_t now=GetTickCount64();
    if(menu!=pending){pending=menu;since=now;}
    if((first || pending!=logged) && now-since>=1000) {
      first=false; logged=pending;
      REXLOG_INFO("Keyboard context: {}",logged ? "menu (Esc=Back, Enter=Accept)" : "race/title (Esc=Start)");
    }
  }
  outrun::steam_keys::enabled.store(REXCVAR_GET(outrun_steam_key_guard));
  {
    // Log the first dropped keys/clicks one by one, then every 50th.
    static uint32_t seen=0;
    const uint32_t count=outrun::steam_keys::dropped.load();
    if(count!=seen) {
      seen=count;
      if(count<=10 || count%50==0)
        REXLOG_INFO("Steam keys: ignored {} sent with a controller press ({} so far)",
                    outrun::steam_keys::lastDropped.load(),count);
    }
  }
  outrun::injected_input::LogPending();
  {
    static uint32_t seenLoss=0;
    const uint32_t count=outrun::steam_keys::droppedAfterLoss.load();
    if(count!=seenLoss) {
      seenLoss=count;
      if(count<=10 || count%50==0)
        REXLOG_INFO("Input: ignored {} that came within {} s after the last controller went away ({} so far)",
                    outrun::steam_keys::lastDroppedAfterLoss.load(),outrun::steam_keys::kLostGraceMs/1000,count);
    }
  }
  outrun::player_log::OnSchedulerFrame(menu,outrun::pointer::polledScript.exchange(0));
  outrun::pointer::EndFrame();
}
