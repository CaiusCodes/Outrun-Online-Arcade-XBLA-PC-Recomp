#pragma once
#include <cstdint>

// Issue #19 follow-up: a player's pedal opened Exit Game on the main menu, and the Escape (or click) came from
// software, not from the keyboard. Windows marks keys and clicks made by a program (SendInput: Steam's
// controller layouts, x360ce/XOutput helpers, JoyToKey, macro tools) as injected. While the game's window is
// in front, a low-level hook notes an injected Escape, Enter, Space, Backspace or mouse click and the log
// names it, so the next report shows where the key came from. Nothing is changed or dropped here.
namespace outrun::injected_input {
// Starts the hook thread (Windows; elsewhere nothing). Off with outrun_log_injected_input = false.
void Start();
void Stop();
// From the game thread, once a frame: logs what the hook saw.
void LogPending();
// The record the hook makes (also used by the test hook outrun_test_injected_input).
void Note(uint32_t vk, bool mouse, uint32_t flags, uintptr_t extra);
}  // namespace outrun::injected_input
