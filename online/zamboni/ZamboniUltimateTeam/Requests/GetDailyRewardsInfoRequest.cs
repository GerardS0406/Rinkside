using Tdf;

namespace ZamboniUltimateTeam.Requests;

// getDailyRewardsInfo (817): Extras > View Daily Reward Status. The guest type
// (Blaze::CardHouse::GetDailyRewardsInfoRequest) is not decoded member by member; the
// server needs nothing from it.
[TdfStruct]
public struct GetDailyRewardsInfoRequest
{
    [TdfMember("UID")]
    public long mUserId;
}
