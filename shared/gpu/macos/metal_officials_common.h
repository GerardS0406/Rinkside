#pragma once
#include <atomic>
#include <bit>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <rex/kernel/heap.h>
#include "officials_host.h"
#include "../../media/menu_players.h"
#include <rex/xenos/fetch.h>
#include <cstring>
#include "../../renderer/core/puck_shadow.h"
#include "../../gameplay/skater_state.h"
#include "../../renderer/core/officials.h"

// Both renderers live in the same driver module. The title installs this once.
inline std::atomic<const OfficialsHost*> officials_host{nullptr};

inline int ShadowPuckValue() {
  const auto* host = officials_host.load(std::memory_order_acquire);
  return host && host->shadow_puck ? host->shadow_puck() : 1;
}

// Both Metal paths draw the native Apt bitmap. Only publish a write when
// the marked quad has a new frame, leaving other guest textures untouched.
inline uint32_t AnimateMenuPlayer(const rex::xenos::TextureFetch& fetch) {
  using namespace nhl::menu_players;
  if (fetch.type != rex::xenos::FetchConstantType::kTexture || !fetch.tiled ||
      fetch.format != rex::xenos::TextureFormat::k_8_8_8_8 ||
      fetch.size_2d.width != kWidth - 1 || fetch.size_2d.height != kHeight - 1 ||
      fetch.pitch != kWidth / 32)
    return 0;
  const auto* host = officials_host.load(std::memory_order_acquire);
  const uint32_t address = uint32_t(fetch.base_address) << 12;
  if (!host || !host->menu_player || !address || address > 0x20000000u - kBytes) return 0;
  auto* texels = host->memory->TranslatePhysical(address);
  if (std::memcmp(texels, kMark, sizeof(kMark) - 1)) return 0;
  return host->menu_player(texels) ? address : 0;
}
