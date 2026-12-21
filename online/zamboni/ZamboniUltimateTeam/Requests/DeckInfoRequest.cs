using Tdf;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam.Requests;

[TdfStruct]
public struct DeckInfoRequest
{
    // Asks for the Auction Assistant's prices (AHST) of the cards.
    [TdfMember("AHSD")]
    public bool mAuctionHistory;

    [TdfMember("PERS")] 
    public string mPersona;

    [TdfMember("UID")] 
    public ulong mUserId;
    
    [TdfMember("VER")] 
    public VersionInfo mVersionInfo;
    
}