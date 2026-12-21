using Tdf;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam.Responses;

[TdfStruct]
public struct SquadLoadActiveResponse
{
    // The Auction Assistant's prices of the cards (HutTradeManager.AuctionHistory).
    [TdfMember("AHST")]
    public List<AHCardData> mAuctionHistory;

    [TdfMember("ACTV")] 
    public List<CardData> mActiveCards;
    
    [TdfMember("SQAD")] 
    public SquadInfo mSquadInfo;
    
    [TdfMember("TUID")] 
    public long mTargetUserId;

}