// Scripted controller for unattended test runs (NHL_DEV_PAD=<command file>).
// See shared/diagnostics/dev_pad.cpp for the command format.

#pragma once

#include <cstdint>

#include <rex/input/input.h>

namespace nhl::dev_pad {

// Pad 0 (and 1, NHL_DEV_PAD2) replacement for XamInputGetState. Returns false when that variable is
// unset (caller falls back to the SDK path); otherwise *result holds the
// X_ERROR code to return to the guest.
bool GetState(uint32_t user_index, rex::input::X_INPUT_STATE* out, uint32_t* result);

// Pad 1 is scripted (NHL_DEV_PAD2), so it counts as plugged in.
bool Connected(uint32_t user_index);

}  // namespace nhl::dev_pad
