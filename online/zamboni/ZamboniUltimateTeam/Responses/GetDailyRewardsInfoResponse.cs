using Tdf;

namespace ZamboniUltimateTeam.Responses;

// getDailyRewardsInfo (817): the HUT REWARDS popup's days (HutDailyReward). A list of plain
// u16 values (the game copies the first 7 into its gamer data, sub_82FAC758), not structs.
[TdfStruct]
public struct GetDailyRewardsInfoResponse
{
    [TdfMember("RWDS")]
    public List<ushort> mRewards;
}
