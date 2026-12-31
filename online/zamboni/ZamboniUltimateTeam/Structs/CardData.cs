using Tdf;

namespace ZamboniUltimateTeam.Structs;

[TdfStruct]
public struct CardData
{
    [TdfMember("ATTR")] 
    public List<byte> mAttributes;

    [TdfMember("CDST")] 
    public CardState mCardStateId;
    
    [TdfMember("CID")] 
    public long mCardId;

    // A player card's letter (HutCaptain): 0 none, 1 captain, 2 assistant captain.
    [TdfMember("CTCY")]
    public byte mCaptaincy;
    
    [TdfMember("DBID")] 
    public uint mCardDbId; //The players databaseId, (Refer nhlng.db file and nhlviewng/tdbview program)
    
    [TdfMember("FORM")] 
    public byte mFormationId;

    [TdfMember("FREE")] 
    public byte mFREE;
    
    [TdfMember("FTNS")] 
    public byte mCareerRemaining;

    // NHL Legacy: the card's grade (1 bronze, 2 silver, 3 gold), which picks its background
    // art (player_backgrounds/common_N, rare_N; there is no 0).
    [TdfMember("GRAD")]
    public byte mGrade;

    [TdfMember("INJG")] 
    public byte mInjuryGames;

    // The number on his jersey (UltimateTeam.JerseyNumbers, from the roster); 0 shows 0 in the game.
    [TdfMember("JERS")]
    public byte mJerseyNumber;

    [TdfMember("INJT")] 
    public byte mInjuryType;
    
    [TdfMember("MORL")] 
    public byte mMaxTrainingCardsCanApply;
    
    [TdfMember("OWNR")] 
    public byte mNumberOfOwners;

    [TdfMember("POSI")] 
    public byte mPreferredPositionId;
    
    [TdfMember("PRIC")] 
    public short mDiscardPrice;
    
    [TdfMember("RARE")] 
    public byte mRareFlag;

    [TdfMember("RTNG")] 
    public byte mRating;
    
    [TdfMember("SCAP")] 
    public short mSalaryCap;
    
    [TdfMember("STAT")] 
    public List<int> mListStats;
    
    // Head coaches: his first and last name (HutCoach.Fill); the game takes a player's from its roster.
    [TdfMember("STRD")]
    public List<string> mListStrings;

    [TdfMember("SUB")] 
    public CardSubType mCardSubTypeId;
    
    [TdfMember("TIME")] 
    public uint mDateIssued;
    
    [TdfMember("TMID")] 
    public uint mTeamId;
    
    // How many games his training lasts, and how many training cards he has on him: the card's Training view
    // ("Training 1/2, Duration 1") and its training mark. The game allows MORL of them.
    [TdfMember("TRDR")]
    public byte mTrainingDuration;

    [TdfMember("TRNG")] 
    public List<int> mListTrainingCards;

    [TdfMember("TRUD")]
    public byte mTrainingUsed;
    
    [TdfMember("USRE")] 
    public byte mUsesRemaining; //Contract

}