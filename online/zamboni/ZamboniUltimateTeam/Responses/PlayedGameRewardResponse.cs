using Tdf;

namespace ZamboniUltimateTeam.Responses;

// playedGameReward (306). Its members are not decoded (scalars: the guest has no member name for
// them): an empty answer is no extra reward, the game's coins being paid at playGame ENDING.
[TdfStruct]
public struct PlayedGameRewardResponse
{
}
