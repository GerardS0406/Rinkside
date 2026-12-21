using Tdf;

namespace ZamboniUltimateTeam.Structs;

// A round's multiplier of a game's awards, BNUS per mille (the Game Awards screen shows 1250 as
// "Tournament Bonus x1.25"), for round NMGM (1-4).
[TdfStruct]
public struct TrnmtBonus
{
    [TdfMember("BNUS")]
    public ushort mBonus;

    [TdfMember("ID")]
    public uint mId;

    [TdfMember("NMGM")]
    public ushort mRound;

    [TdfMember("TID")]
    public uint mTournamentId;
}
