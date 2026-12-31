// The menu scripts set a focused row's textColor to 0, black for the game's own
// light focus bar. The dark theme's bar is blue, so a black set through the
// Apt TextField property setter (sub_82474C58) becomes white. A script that
// needs black text on a light plate sets 1 instead of 0.
//
// r4 is the value holding the field and r5 points at its property name (a
// shared string: length at +2, text at +8). The field keeps its color at +56,
// and its layout (+96) a copy at +8.
#include <rex/hook.h>

#include "generated/default/nhllegacy_init.h"
#include "shared/frontend/branding.h"

extern "C" REX_FUNC(sub_82474C58) {
  static const bool themed = nhl::branding::NativeMenuThemeEnabled();
  const uint32_t holder = ctx.r4.u32, name = ctx.r5.u32;
  const uint32_t text = themed && name ? REX_LOAD_U32(name) : 0;
  bool color = text && REX_LOAD_U16(text + 2) == 9;
  static constexpr char kName[] = "textcolor";  // Apt names ignore case
  for (uint32_t i = 0; color && i < 9; ++i)
    color = (REX_LOAD_U8(text + 8 + i) | 0x20) == kName[i];
  const uint32_t object = color && holder ? REX_LOAD_U32(holder + 32) : 0;
  __imp__sub_82474C58(ctx, base);
  // The setter's own type check: text fields only.
  if (!object || (REX_LOAD_U32(object + 8) & 0xFC000000) != 0x08000000) return;
  const uint32_t field = REX_LOAD_U32(object + 4);
  if (!field || REX_LOAD_U32(field + 56) != 0xFF000000) return;
  REX_STORE_U32(field + 56, 0xFFFFFFFF);
  if (const uint32_t layout = REX_LOAD_U32(field + 96)) REX_STORE_U32(layout + 8, 0xFFFFFF);
}
