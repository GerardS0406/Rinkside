#pragma once
#include <atomic>
#include <bit>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <rex/kernel/heap.h>
#include "officials_host.h"
#include "../../gameplay/skater_state.h"
#include "../../renderer/core/officials.h"

// Both renderers live in the same driver module. The title installs this once.
inline std::atomic<const OfficialsHost*> officials_host{nullptr};
