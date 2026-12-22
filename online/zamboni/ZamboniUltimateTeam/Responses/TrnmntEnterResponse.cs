using Tdf;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam.Responses;

[TdfStruct]
public struct TrnmntEnterResponse
{
    // the bracket's 15 fixtures, the list index their fixture id
    [TdfMember("TNGL")]
    public List<TrnmtGame> mGames;

    // the club's round (0-3; 4 once out or champion)
    [TdfMember("TPGS")]
    public uint mStage;
}
