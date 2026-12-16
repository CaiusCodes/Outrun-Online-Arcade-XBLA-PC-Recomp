// The audio engine's per-frame processor barrier (0x82476D00), Linux only.
//
// After waking its workers (KeReleaseSemaphore in 0x82477820) every audio
// thread marks its processor's byte in an 8-byte flag word and spins until
// all the enabled processors (object + 308.., one dword each) have marked
// theirs; the thread that sees them all clears the word, and the others leave
// when it reads 0. The original is a bare load loop: on the Steam Deck it kept
// one thread at 100% of a core for the whole session (menus and races alike),
// on four cores shared with the game and render threads. Here the same barrier
// spins briefly, then yields, then sleeps in 50 us steps. Its result and its
// memory effects are the original's (the same flag word, the same reset);
// only how the wait passes the time differs. Windows keeps the original.
#include "generated/default/outrun_init.h"
#include "posix_platform.h"
#include <rex/hook.h>

#if !defined(_WIN32)
#if defined(__x86_64__)
#include <immintrin.h>
#endif
#include <time.h>

#include <cerrno>
#include <cstdint>
#include <thread>

REX_HOOK_RAW(sub_82476D00) {
  const uint32_t object = ctx.r3.u32, flags = ctx.r4.u32;
  if (static_cast<int32_t>(REX_LOAD_U32(object + 304)) == 0) return;
  REX_STORE_U8(flags + REX_LOAD_U8(ctx.r13.u32 + 268), 1);  // this processor has arrived
  // Expected word: processor k's byte (k = 0 in the most significant byte, as
  // the big-endian 64-bit load sees the flag bytes) set when object + 308 + 4k
  // is non-zero, for processors 0-5; bytes 6 and 7 stay 0.
  uint64_t expected = 0;
  for (uint32_t k = 0; k < 6; ++k)
    if (REX_LOAD_U32(object + 308 + 4 * k)) expected |= uint64_t(1) << (56 - 8 * k);
  for (uint32_t spins = 0;; ++spins) {
    const uint64_t word = REX_LOAD_U64(flags);
    if (word == 0) return;  // another thread completed the barrier
    if (word == expected) {
      REX_STORE_U64(flags, 0);
      return;
    }
    if (spins < 256) {
      outrun::posix::CpuRelax();
    } else if (spins < 512) {
      std::this_thread::yield();
    } else {
      outrun::posix::SleepMonotonic(timespec{0, 50000});
    }
  }
}
#endif
