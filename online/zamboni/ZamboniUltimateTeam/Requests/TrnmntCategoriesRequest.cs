using Tdf;

namespace ZamboniUltimateTeam.Requests;

// trnmntCategories (913): the Tournaments screen asks first (guest Blaze::CardHouse::TrnmntCategoriesRequest).
[TdfStruct]
public struct TrnmntCategoriesRequest
{
    [TdfMember("UID")]
    public long mUserId;
}
