using Blaze3SDK;
using BlazeCommon;
using Tdf;
using ZamboniCommonComponents;
using Command = ZamboniCommonComponents.Bases.OSDKSeasonalPlayComponentBase.OSDKSeasonalPlayComponentCommand;

namespace Zamboni3.Components.Blaze;

// OSDK seasonal play with the commands EASHL's Club Info and hub also ask for (6 and 9, not
// in the shared component): answered empty, which the game reads as nothing recorded yet,
// where an error stops the screen ("unable to retrieve content").
internal class SeasonalPlayComponent : OSDKSeasonalPlayComponent
{
    private const Command GetMySeasonDetails = (Command)4;

    public override Type GetCommandRequestType(Command command) =>
        command == GetMySeasonDetails ? typeof(MySeasonDetailsRequest) : base.GetCommandRequestType(command);

    public override Type GetCommandResponseType(Command command) =>
        command == GetMySeasonDetails ? typeof(MySeasonDetails) : base.GetCommandResponseType(command);

    // getMySeasonDetails: the club summary card's Monthly Rank (Club Standings, View Club). Without an
    // answer the card reads "undefined".
    [BlazeCommand((ushort)GetMySeasonDetails)]
    public Task<MySeasonDetails> MySeasonDetailsAsync(MySeasonDetailsRequest request, BlazeRpcContext context)
    {
        // A club's id: a player's (HUT) is no club's, so the type is not asked.
        if (SportsSeasonsComponent.ClubRanks(request.mMemberId) is not { } ranks)
            throw new BlazeRpcException(Blaze3RpcError.ERR_COMMAND_NOT_FOUND);
        return Task.FromResult(new MySeasonDetails
        {
            mDivision = (sbyte)ranks.Division, mDivisionRank = ranks.Season, mOverallRank = ranks.Overall, mSeasonId = request.mSeasonId
        });
    }

    [BlazeCommand(6)]
    public Task<NullStruct> Command6Async(NullStruct request, BlazeRpcContext context) => Task.FromResult(new NullStruct());

    [BlazeCommand(9)]
    public Task<NullStruct> Command9Async(NullStruct request, BlazeRpcContext context) => Task.FromResult(new NullStruct());
}

[TdfStruct]
public struct MySeasonDetailsRequest
{
    [TdfMember("MID")] public long mMemberId;
    [TdfMember("MTYP")] public int mMemberType;
    [TdfMember("SID")] public uint mSeasonId;
}

// DRNK the rank the card shows, DSR the starting rank and TELG / TSTA the tournament (none here).
[TdfStruct]
public struct MySeasonDetails
{
    [TdfMember("DIV")] public sbyte mDivision;
    [TdfMember("DRNK")] public int mDivisionRank;
    [TdfMember("DSR")] public int mDivisionStartingRank;
    [TdfMember("ORNK")] public int mOverallRank;
    [TdfMember("SID")] public uint mSeasonId;
    [TdfMember("TELG")] public bool mTournamentEligible;
    [TdfMember("TSTA")] public int mTournamentStatus;
}
