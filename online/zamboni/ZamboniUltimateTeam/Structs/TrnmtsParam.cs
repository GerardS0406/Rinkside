using Tdf;

namespace ZamboniUltimateTeam.Structs;

[TdfStruct]
public struct TrnmtsParam
{
    [TdfMember("PDSC")]
    public string mDescription;

    [TdfMember("PID")]
    public uint mId;

    [TdfMember("PMAX")]
    public int mMax;

    [TdfMember("PMIN")]
    public int mMin;

    [TdfMember("PNME")]
    public string mName;

    [TdfMember("POPR")]
    public ushort mOperator;
}
