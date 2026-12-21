using Tdf;

namespace ZamboniUltimateTeam.Requests;

// playedGameReward (306): sent after a single player game's playGame ENDING. The guest type
// (Blaze::CardHouse::PlayedGameRewardRequest) is not decoded member by member; the server needs
// nothing from it.
[TdfStruct]
public struct PlayedGameRewardRequest
{
    [TdfMember("UID")]
    public long mUserId;
}
