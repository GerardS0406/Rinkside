using Tdf;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam.Responses;

[TdfStruct]
public struct TrnmntCategoriesResponse
{
    [TdfMember("TCTS")]
    public List<TrnmtCategory> mCategories;
}
