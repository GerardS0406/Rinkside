using Tdf;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam.Responses;

[TdfStruct]
public struct DeckInfoResponse
{
    // The Auction Assistant's prices of the cards (HutTradeManager.AuctionHistory).
    [TdfMember("AHST")]
    public List<AHCardData> mAuctionHistory;

    [TdfMember("DUPE")] 
    public List<CardIdPair> mDuplicateEscrowCardIdPairList;

    [TdfMember("DUPU")] 
    public List<CardIdPair> mDuplicateUnassignedCardIdPairList;
    
    [TdfMember("ECDL")] 
    public List<CardData> mEscrowCardDataList;
    
    [TdfMember("ECNT")] 
    public byte mEscrowCount;
    
    [TdfMember("GEN")] 
    public GeneralInfo mGeneralInfo;
    
    [TdfMember("RATE")] 
    public uint mTeamRating;
    
    [TdfMember("UCDL")] 
    public List<CardData> mUnassignedCardDataList;
    
    [TdfMember("UID")] 
    public ulong mUserId;
    
    [TdfMember("VER")] 
    public VersionInfo mVersionInfo;
}