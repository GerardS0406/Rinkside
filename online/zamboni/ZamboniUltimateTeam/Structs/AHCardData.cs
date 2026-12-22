using Tdf;

namespace ZamboniUltimateTeam.Structs;

// The Auction Assistant's prices of a card (by DBID), from the market (HutTradeManager.AuctionHistory). My Collection's
// panel shows AHAS (AVG. PRICE, as a low and a high around it), AHLS (LAST PRICE SOLD), AHAT (AVAILABILITY, the number
// up for auction) and AHRR (RARITY RATING, half stars; 0: the game's own by rating). It does not show the others:
// listings up now (CAP/CLP/CHP current price average/low/high, BAP/BLP/BHP buy-outs), sales (SAP/SLP/SHP).
[TdfStruct]
public struct AHCardData
{
    [TdfMember("AHAS")]
    public uint mAveragePrice;

    [TdfMember("AHAT")]
    public uint mAvailable;

    [TdfMember("AHLS")]
    public uint mLastPrice;

    [TdfMember("AHRR")]
    public byte mRarity;

    [TdfMember("BAP")]
    public uint mBuyAvg;

    [TdfMember("BHP")]
    public uint mBuyHigh;

    [TdfMember("BLP")]
    public uint mBuyLow;

    [TdfMember("CAP")]
    public uint mCurAvg;

    [TdfMember("CHP")]
    public uint mCurHigh;

    [TdfMember("CLP")]
    public uint mCurLow;

    [TdfMember("DBID")]
    public int mDbId;

    [TdfMember("SAP")]
    public uint mSoldAvg;

    [TdfMember("SHP")]
    public uint mSoldHigh;

    [TdfMember("SLP")]
    public uint mSoldLow;
}
