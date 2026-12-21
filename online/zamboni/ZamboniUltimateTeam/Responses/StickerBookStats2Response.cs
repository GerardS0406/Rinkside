using Blaze3SDK.Blaze.Example;
using Tdf;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam.Responses;

[TdfStruct]
public struct StickerBookStats2Response
{
    [TdfMember("STAT")] 
    public List<StickerBookStatResult> mStats;

    [TdfMember("TTLS")] 
    public List<StickerBookStatTotals> mTotals;

    // The Auction Assistant's prices when AHSD asks (HutTradeManager.AuctionHistory), else empty.
    [TdfMember("AHST")]
    public List<AHCardData> mAuctionHistory;
}