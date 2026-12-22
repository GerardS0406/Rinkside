using Tdf;

namespace ZamboniUltimateTeam.Structs;

// A tournament as the Tournaments list shows it (guest Blaze::CardHouse::TrnmtsInfo).
[TdfStruct]
public struct TrnmtsInfo
{
    [TdfMember("ASET")]
    public uint mAiGroup;

    [TdfMember("DFLT")]
    public uint mDifficulty;

    // shown as its date
    [TdfMember("DTST")]
    public int mDate;

    // too few cups won to enter
    [TdfMember("LOCK")]
    public bool mLocked;

    [TdfMember("NGMS")]
    public uint mNumGames;

    [TdfMember("PLEN")]
    public uint mPeriodLength;

    [TdfMember("PRGS")]
    public byte mProgress;

    [TdfMember("PRPK")]
    public uint mPrizePack;

    // the Coin Bonus, paid with the cup
    [TdfMember("PRZE")]
    public uint mPrize;

    [TdfMember("TBNS")]
    public List<TrnmtBonus> mBonuses;

    // nonzero: the bracket's team names are the server's
    [TdfMember("TGT")]
    public uint mTGT;

    [TdfMember("TID")]
    public uint mTournamentId;

    [TdfMember("TIMG")]
    public string mImage;

    [TdfMember("TNME")]
    public string mName;

    [TdfMember("TPRS")]
    public List<TrnmtsParam> mParams;

    // its trophy is the club's
    [TdfMember("TWON")]
    public bool mWon;

    [TdfMember("TYPE")]
    public uint mCategory;
}
