using Tdf;

namespace ZamboniUltimateTeam.Requests;

// trnmntsList (906): a page of a category's tournaments.
[TdfStruct]
public struct TrnmntsListRequest
{
    // per page
    [TdfMember("NUMT")]
    public uint mNumTournaments;

    [TdfMember("PAGE")]
    public uint mPage;

    [TdfMember("TRDT")]
    public bool mTRDT;

    // the category's ID
    [TdfMember("TYPE")]
    public uint mCategory;

    [TdfMember("UID")]
    public long mUserId;
}
