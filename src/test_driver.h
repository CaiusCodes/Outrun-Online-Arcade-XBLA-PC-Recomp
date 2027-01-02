#pragma once
// Test driver: steers the player's car along any course by itself, for background checks that a race can be finished
// with the game's normal countdown. Off unless outrun_test_driver is set, and then only together with the scripted pad
// (test_script.h); never set in a release, and no menu reaches it. It reads the game's data and presses the pad: the
// game's clock, the car and the course stay as they are.
#include <rex/input/input.h>

namespace outrun::test_driver {
// For test_script.h: the pad's state for this step, after the script's own presses. Only in a race.
void Drive(rex::input::X_INPUT_STATE& state);
}  // namespace outrun::test_driver
