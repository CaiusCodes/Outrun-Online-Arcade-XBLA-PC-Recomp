// Boot helper thread without the busy wait (overnight audit, December 2026).
//
// The boot state machine (sub_8215F7D0, at 8215F8E8) starts a thread at 0x82102A68 that sets the
// byte at 828BDBFD, clears 828BDBFE and then calls Sleep(0) until 828BDBFE is set; it then sets
// 8255CC27 and ends. 828BDBFE is set when the save is loaded, after Start on the title screen, so
// the thread waits from about 3 s after launch for as long as the title screen stays up. On the
// Xbox 360 Sleep(0) polls on the thread's own hardware thread. On a PC the runtime turns Sleep(0)
// into SwitchToThread, which keeps a whole CPU core busy for all that time (measured: 20 s of
// CPU in a 22 s boot-to-Start), competing with loading, the renderer and the pipeline warm-up
// on 4-core machines such as the Steam Deck.
//
// This runs the same function with Sleep(1) in place of Sleep(0): the same stores in the same
// order and the same guest Sleep call (so the runtime's title-termination check still runs);
// the only change is that the thread notices the flag a millisecond or so later, once.
// outrun_boot_wait_sleep = false restores the original.
#include "generated/default/outrun_init.h"
#include <rex/cvar.h>
#include <rex/hook.h>

REXCVAR_DEFINE_BOOL(outrun_boot_wait_sleep, true, "OutRun/Performance",
                    "Boot helper thread sleeps 1 ms between checks instead of spinning a CPU core "
                    "until Start on the title screen")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REX_HOOK_RAW(sub_82102A68) {
  if (!REXCVAR_GET(outrun_boot_wait_sleep)) {
    __imp__sub_82102A68(ctx, base);
    return;
  }
  REX_STORE_U8(0x828BDBFDu, 1);  // stb r11,-1(r31)
  REX_STORE_U8(0x828BDBFEu, 0);  // stb r10,0(r31)
  do {
    ctx.r3.s64 = 1;  // Sleep(1); the game passes 0
    ctx.lr = 0x82102A98;
    sub_8227D730(ctx, base);
  } while (REX_LOAD_U8(0x828BDBFEu) == 0);
  REX_STORE_U8(0x8255CC27u, 1);  // stb r11,-13273(r10)
  ctx.r3.s64 = 0;
}
