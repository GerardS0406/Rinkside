#pragma once

// The pinned Metal SDK moved hook declarations and dropped the old CallFrame.
// These hooks use a private register copy to make a nested guest call.
#include <rex/ppc/hook.h>

namespace rex {
struct CallFrame {
  explicit CallFrame(const PPCContext& caller) : ctx(caller) {}
  PPCContext ctx;
};
}  // namespace rex
