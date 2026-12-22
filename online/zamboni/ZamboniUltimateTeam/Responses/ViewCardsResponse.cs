using Tdf;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam.Responses;

[TdfStruct]
public struct ViewCardsResponse
{
    // The Auction Assistant's prices of the cards (HutTradeManager.AuctionHistory).
    [TdfMember("AHST")]
    public List<AHCardData> mAuctionHistory;

    [TdfMember("CDAT")] 
    public List<CardData> mCardDataList;
    
}