using Tdf;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam.Responses;

[TdfStruct]
public struct RemoveCardResponse
{
    // The cards as they are now; the game puts each in its card cache.
    [TdfMember("CDAT")]
    public List<CardData> mCardDataList;

    [TdfMember("UID")]
    public long mUserId;
}
