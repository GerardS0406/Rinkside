using Tdf;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam.Responses;

[TdfStruct]
public struct TrnmntsListResponse
{
    [TdfMember("TNLT")]
    public List<TrnmtsInfo> mTournaments;

    [TdfMember("TTAL")]
    public uint mTotal;
}
