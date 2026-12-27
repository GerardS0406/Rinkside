// File the shipping renderer writes when NHL_DRAW_REFERENCE=<file> is set: one record per draw, compared by
// direct_tool with what our own command reader saw. Shared by both sides, so it holds no other code.
#pragma once

#include <cstdint>

namespace nhl::direct {

inline constexpr uint32_t kReferenceMagic = 0x31574152;  // "RAW1"
// Register ranges that decide how a draw looks: context registers, then all shader constants.
inline constexpr uint32_t kReferenceContextFirst = 0x2000, kReferenceContextCount = 0x400;
inline constexpr uint32_t kReferenceConstantFirst = 0x4000, kReferenceConstantCount = 0x928;

struct ReferenceDraw {
  uint32_t magic;
  uint32_t primitive;
  uint32_t index_count;
  uint32_t indexed;
  uint32_t shader_words[2];  // Vertex, pixel. 0 when none is bound.
  uint32_t shader_check[2];  // Sum of all words times their position, plus one.
  uint32_t context[kReferenceContextCount];
  uint32_t constants[kReferenceConstantCount];
};

inline uint32_t ReferenceCheck(const uint32_t* words, uint32_t count) {
  uint32_t sum = 0;
  for (uint32_t i = 0; i < count; ++i) sum += words[i] * (2 * i + 1);
  return sum;
}

}  // namespace nhl::direct
