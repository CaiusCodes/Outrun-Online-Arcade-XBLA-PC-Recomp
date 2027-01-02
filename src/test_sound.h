#pragma once
// Test recording: the game's sound as it leaves its mixer, before the output's volume and mute, so a muted background run
// can show which music played and how loud. Off unless outrun_test_sound is set; never set in a release.
#include <cstdint>

namespace outrun::test_sound {
// One buffer of the game's output: 6 channels one after the other, 256 big-endian floats each, 48 kHz.
void Record(uint32_t driver, uint32_t address, const uint8_t* base);
}  // namespace outrun::test_sound
