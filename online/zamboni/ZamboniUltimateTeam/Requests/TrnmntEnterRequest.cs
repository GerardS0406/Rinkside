using Tdf;

namespace ZamboniUltimateTeam.Requests;

// trnmntEnter (914): the club's bracket in a tournament (entered if it has none under way).
[TdfStruct]
public struct TrnmntEnterRequest
{
    [TdfMember("TID")]
    public uint mTournamentId;

    [TdfMember("TMID")]
    public uint mTeamId;

    [TdfMember("UID")]
    public long mUserId;
}
