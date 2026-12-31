// HUT: careers never end, as contracts never do (hut::PLAYER_CONTRACTS on the servers).
//
// sub_82FA4CF0(card) is the CAREER_REMAINING of the card screens (sub_82F83690, sub_82F79350) and of the checks
// before a consumable is applied: the career games the card came with (+764) less the games it has played. At
// 0 the game refused every training, position and health card ("This Player's Career has expired"). The games
// come off no more, so a card shows the career it came with.
#include <rex/hook.h>
#include <rex/types.h>

extern "C" REX_FUNC(sub_82FA4CF0) { ctx.r3.s64 = int32_t(REX_LOAD_U32(ctx.r3.u32 + 764)); }
