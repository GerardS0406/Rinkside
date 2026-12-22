#pragma once

#include "online/client/network/transport_internal.h"
#include "shared/runtime/guest_memory.h"
#include <rex/hook.h>
#include <rex/logging.h>
#include "generated/default/nhllegacy_init.h"

namespace nhl::online::detail {
using PPCFn = void (*)(PPCContext&, uint8_t*);
PPCFn SdkImport(const char* name);
void TraceCaller(const char* name, uint32_t lr);
void TraceCall(const char* name, const uint32_t (&args)[6], uint32_t ret);
void CompleteRequest(uint32_t address, uint32_t result, uint32_t error, uint32_t length);
void SignalEvent(uint32_t handle);
void NoteLeagueRead(uint32_t socket);
void ForwardWsaError(PPCContext& ctx, uint8_t* base, int host_error);
}  // namespace nhl::online::detail

#define NHL_SDK(name)                                       \
  static const auto sdk_fn = nhl::online::detail::SdkImport("__imp__" #name);   \
  auto CallSdk = [&] { if (sdk_fn) sdk_fn(ctx, base); }

#ifdef __APPLE__
#include "shared/app/macos/kernel_import.h"
// The Metal SDK has its own XAM behavior offline. Leave that path intact.
#define NHL_SERVICE_HOOK(name)                                      \
  static void Service##name(PPCContext& ctx, uint8_t* base);          \
  REX_HOOK_RAW(name) {                                              \
    if (!nhl::online::Enabled()) {                                  \
      static auto original = KernelImport(#name);                    \
      return original(ctx, base);                                    \
    }                                                               \
    Service##name(ctx, base);                                       \
  }                                                                 \
  static void Service##name(PPCContext& ctx, uint8_t* base)
#else
#define NHL_SERVICE_HOOK(name) REX_HOOK_RAW(name)
#endif
