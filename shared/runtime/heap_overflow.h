#pragma once

#include <cstdint>

struct PPCContext;

// The game's allocation walk (sub_827136F8) with the corrupt-allocator guard (guard_patches.cpp).
void AllocationWalkBody(PPCContext& ctx, uint8_t* base);
// Whose a block about to be freed is (heap_overflow.cpp): a pool's as always; one borrowed from another category's pool,
// which only the free that asks every allocator finds; or one from outside the pools, freed by this call.
enum class HeapBlock { kPool, kBorrowed, kFreed };
HeapBlock HeapOverflowForget(uint32_t address);
