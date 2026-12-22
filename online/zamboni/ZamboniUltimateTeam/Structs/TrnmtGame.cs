using Tdf;

namespace ZamboniUltimateTeam.Structs;

// A bracket fixture. TEMA/TEMB a team (0 the club's side, -1 not known yet); the game marks the side whose USRA/USRB
// is its own HUT user id, 0; TMPL played (its score shows).
[TdfStruct]
public struct TrnmtGame
{
    [TdfMember("DISC")]
    public bool mDisconnected;

    [TdfMember("ID")]
    public uint mId;

    [TdfMember("OT")]
    public bool mOvertime;

    [TdfMember("QUIT")]
    public bool mQuit;

    [TdfMember("SCRA")]
    public ushort mScoreA;

    [TdfMember("SCRB")]
    public ushort mScoreB;

    [TdfMember("TEMA")]
    public int mTeamA;

    [TdfMember("TEMB")]
    public int mTeamB;

    [TdfMember("TGTM")]
    public int mTGTM;

    [TdfMember("TID")]
    public uint mTournamentId;

    [TdfMember("TMAA")]
    public string mAbbrA;

    [TdfMember("TMAB")]
    public string mAbbrB;

    [TdfMember("TMNA")]
    public string mNameA;

    [TdfMember("TMNB")]
    public string mNameB;

    [TdfMember("TMPL")]
    public bool mPlayed;

    [TdfMember("USRA")]
    public long mUserA;

    [TdfMember("USRB")]
    public long mUserB;
}
