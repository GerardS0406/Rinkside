using Tdf;

namespace ZamboniUltimateTeam.Requests;

// trnmntEligibility (908): Play Next Match checks it before it matchmakes.
[TdfStruct]
public struct TrnmntEligibilityRequest
{
    [TdfMember("TID")]
    public uint mTournamentId;

    [TdfMember("UID")]
    public long mUserId;
}
