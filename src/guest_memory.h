// OutRun - where guest physical memory at 0xE0000000+ sits in the host mapping.
//
// The SDK maps the 0xE0000000 physical view 4 KB further on than the guest
// address only when the host's allocation granularity is bigger than a page
// (PhysicalHeap::Initialize, host_address_offset): on Windows (64 KB) a guest
// pointer into that view is read at +0x1000 from the membase; on Linux (4 KB)
// at +0. Code that reads 0xE0000000+ memory directly adds this instead of a
// fixed 0x1000 (GoldenEye found its shaders and textures 4 KB off on Linux).
//
// The other side of the same thing: where the offset is 0, the SDK maps the
// 0xE0000000 view itself 4 KB into physical memory, so physical address p is
// at 0xE0000000 + p - 0x1000 in that view (the A and C views: at view + p).
#pragma once

#include <cstdint>

#include <rex/memory/utils.h>

namespace outrun {

inline uint32_t E0HostOffset() {
  static const uint32_t offset = rex::memory::allocation_granularity() > 0x1000 ? 0x1000u : 0u;
  return offset;
}

// Physical address -> its guest address in the 0xE0000000 view.
inline uint32_t E0ViewOfPhysical(uint32_t phys) { return 0xE0000000u + phys + E0HostOffset() - 0x1000u; }

}  // namespace outrun
