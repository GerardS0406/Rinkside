using Tdf;

namespace ZamboniUltimateTeam.Structs;

[TdfStruct]
public struct TrnmtCategory
{
    [TdfMember("DESC")]
    public string mDescription;

    [TdfMember("ID")]
    public uint mId;

    [TdfMember("NAME")]
    public string mName;

    [TdfMember("TID")]
    public uint mTournamentId;
}
