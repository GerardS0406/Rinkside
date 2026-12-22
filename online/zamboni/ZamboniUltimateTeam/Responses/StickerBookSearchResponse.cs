using Tdf;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam.Responses;

[TdfStruct]
public struct StickerBookSearchResponse
{
    [TdfMember("SRES")] 
    public List<CardData> mSearchResults;

    // The Auction Assistant's prices of the cards found, when AHSD asks.
    [TdfMember("AHST")]
    public List<AHCardData> mAuctionHistory;

}