using Tdf;

namespace ZamboniUltimateTeam.Responses;

[TdfStruct]
public struct TrnmntEligibilityResponse
{
    [TdfMember("ELBL")]
    public bool mEligible;

    [TdfMember("TID")]
    public uint mTournamentId;
}
