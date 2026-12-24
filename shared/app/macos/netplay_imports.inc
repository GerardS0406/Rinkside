// Included by netplay_hooks.cpp. Resolve the original import from this app's
// kernel module, never through the executable's own interposed symbol.
#include "shared/app/macos/netplay.h"
#include "shared/app/macos/social.h"
#include "offline/franchise/live_start.h"
#include "shared/input/pad_tuning.h"
#include "online/client/diagnostics/probe.h"
#include "online/client/netplay/sim_pass.h"
#include "shared/app/macos/kernel_import.h"
namespace {
std::atomic<uint32_t> g_input_manager{0};
}

// Same Module::Update boundary as the PC probe. Presentation can consume a
// different number of random draws between two simulation updates on each GPU.
REX_HOOK_RAW(sub_83438728) {
  constexpr uint32_t kAiModule0 = 0x8221E198;
  if (REX_LOAD_U32(ctx.r3.u32) != kAiModule0) return __imp__sub_83438728(ctx, base);
  if (!nhl::netplay::Active()) {
    nhl::det::SimRngBeforeATick();
    return __imp__sub_83438728(ctx, base);
  }
  nhl::dev::BenchSeedBeforeATick(base);
  __imp__sub_83438728(ctx, base);
  static const bool digest = std::getenv("NHL_NETPLAY_DIGEST") != nullptr;
  const bool live = ReadPlayState(base).live();
  nhl::netplay::BeginSimulationTick(base, live);
  if (digest) {
    nhl::probe::Digest(base, nhl::dev::BenchATicks(), nhl::netplay::swaps.load(), 0, live);
  }
}

REX_HOOK_RAW(sub_8360E5B0) {
  if (nhl::netplay::Active() && ctx.lr == 0x8360E928)
    nhl::netplay::ApplySimulationPad(ctx.r31.u32, base + ctx.r4.u32);
  __imp__sub_8360E5B0(ctx, base);
}

REX_HOOK_RAW(__imp__XamInputGetState) {
  static auto original = KernelImport("__imp__XamInputGetState");
  uint32_t flags = ctx.r4.u32, user = ctx.r3.u32;
  if ((user & 255) == 255 || (flags & (1u << 30))) user = 0;
  if (!nhl::netplay::Active()) {
    if (user && nhl::pad_tuning::IgnoreExtraPads()) {
      ctx.r3.u64 = 0x48F;
      return;
    }
    const auto ptr = ctx.r5.u32;
    original(ctx, base);
    if (!ctx.r3.u32 && ptr) {
      auto* state = reinterpret_cast<rex::input::X_INPUT_STATE*>(REX_RAW_ADDR(ptr));
      nhl::pad_tuning::Apply(user, state);
      if (nhl::live::FilterPad(user, state->gamepad.buttons)) state->gamepad = {};
      if (nhl::social::Capturing()) state->gamepad = {};
    }
    return;
  }
  uint32_t result = 0x48F;
  rex::input::X_INPUT_STATE state{};
  if (!(flags & 255) || (flags & 1)) nhl::netplay::GetState(user, &state, &result);
  if (!result && ctx.r5.u32) std::memcpy(REX_RAW_ADDR(ctx.r5.u32), &state, sizeof(state));
  ctx.r3.u64 = result;
}

// Only the local player's motor requests belong on this device.
REX_HOOK_RAW(__imp__XamInputSetState) {
  static auto original = KernelImport("__imp__XamInputSetState");
  const bool direct = nhl::netplay::Active();
  if (!ctx.r5.u32 || (!direct && !nhl::pad_tuning::RumbleChanged())) return original(ctx, base);
  uint32_t user = ctx.r3.u32;
  if ((user & 255) == 255) user = 0;
  if (direct && user != nhl::netplay::LocalSlot()) {
    ctx.r3.u64 = user > 1 ? 0x48F : 0;
    return;
  }
  const auto motors = nhl::pad_tuning::Rumble(
      *reinterpret_cast<const rex::input::X_INPUT_VIBRATION*>(REX_RAW_ADDR(ctx.r5.u32)));
  rex::hid::PadVibration output{};
  output.left_motor = motors.left_motor_speed;
  output.right_motor = motors.right_motor_speed;
  ctx.r3.u64 = nhl::netplay::input && nhl::netplay::input->SetVibration(direct ? 0 : user, output)
                   ? 0 : 0x48F;
}

REX_HOOK_RAW(__imp__XamInputGetCapabilities) {
  static auto original = KernelImport("__imp__XamInputGetCapabilities");
  uint32_t flags = ctx.r4.u32, user = ctx.r3.u32;
  if ((user & 255) == 255 || (flags & (1u << 30))) user = 0;
  if (!nhl::netplay::Active()) {
    if (!user || !nhl::pad_tuning::IgnoreExtraPads()) return original(ctx, base);
    ctx.r3.u64 = 0x48F;
    return;
  }
  ctx.r3.u64 = 0x48F;
  if (user > 1 || ((flags & 255) && !(flags & 1)) || !ctx.r5.u32) return;
  rex::input::X_INPUT_CAPABILITIES caps{};
  caps.type = caps.sub_type = 1;
  caps.gamepad.buttons = 0xFFFF;
  caps.gamepad.left_trigger = caps.gamepad.right_trigger = 0xFF;
  caps.gamepad.thumb_lx = caps.gamepad.thumb_ly = int16_t(0xFFC0);
  caps.gamepad.thumb_rx = caps.gamepad.thumb_ry = int16_t(0xFFC0);
  caps.vibration.left_motor_speed = caps.vibration.right_motor_speed = 0xFFFF;
  std::memcpy(REX_RAW_ADDR(ctx.r5.u32), &caps, sizeof(caps));
  ctx.r3.u64 = 0;
}

REX_HOOK_RAW(__imp__XamInputGetKeystrokeEx) {
  static auto original = KernelImport("__imp__XamInputGetKeystrokeEx");
  if (!nhl::netplay::Active() && !nhl::social::Capturing()) return original(ctx, base);
  ctx.r3.u64 = 0x10D2;  // ERROR_EMPTY
}
namespace {
