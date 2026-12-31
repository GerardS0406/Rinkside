using Tdf;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam.Requests;

// Takes a player's letter off (Blaze::CardHouse::RemoveCardRequest): the game sends it for the old captain
// before a new one's applyCard, and for an assistant to be replaced.
[TdfStruct]
public struct RemoveCardRequest
{
    [TdfMember("CID")]
    public long mCardId;

    // Not sent for a captain: 1 is the game's default, and it leaves defaults out.
    [TdfMember("RCT")]
    public RemoveCardType mRemoveCardType;

    [TdfMember("UID")]
    public long mUserId;
}
