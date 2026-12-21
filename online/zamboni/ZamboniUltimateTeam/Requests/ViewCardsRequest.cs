using Tdf;

namespace ZamboniUltimateTeam.Requests;

[TdfStruct]
public struct ViewCardsRequest
{
    // Asks for the Auction Assistant's prices (AHST) of the cards.
    [TdfMember("AHSD")]
    public bool mAuctionHistory;

    [TdfMember("CARD")] 
    public List<long> mCardIdList;

    [TdfMember("UID")] 
    public ulong mUserId;
}