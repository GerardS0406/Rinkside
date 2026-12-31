using Tdf;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam.Requests;

// Takes a player's letter off (Blaze::CardHouse::RemoveCardRequest): the game sends it for the old captain
// before a new one's applyCard, and for an assistant to be replaced.
[TdfStruct]
public struct RemoveCardRequest
{
    [TdfMember("ATYP")]
    public RemoveCardType mRemoveCardType;

    [TdfMember("CID")]
    public long mCardId;

    [TdfMember("UID")]
    public long mUserId;
}
