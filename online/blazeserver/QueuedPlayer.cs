using Blaze3SDK.Blaze.GameManager;

namespace Zamboni3;

public class QueuedPlayer
{
    private static uint _nextId = 1;

    public QueuedPlayer(ServerPlayer serverPlayer, StartMatchmakingRequest startMatchmakingRequest)
    {
        ServerPlayer = serverPlayer;
        MatchmakingSessionId = _nextId++;
        StartMatchmakingRequest = startMatchmakingRequest;
        Companions = CompanionsOf(serverPlayer, startMatchmakingRequest);
        ServerManager.AddQueuedPlayer(serverPlayer.UserIdentification.mAccountId, this);
    }

    // A search made for a group (an EASHL club's lobby, BTPL) brings the group along.
    // Only a search by one of the group's members (they hold JoinGame): any search naming a group
    // used to pull its members out of their games.
    public static List<ServerPlayer> CompanionsOf(ServerPlayer serverPlayer, StartMatchmakingRequest request)
    {
        var group = request.mGroupId.Id;
        var self = serverPlayer.UserIdentification.mAccountId;
        var members = group <= 0 ? new List<ServerPlayer>() : Components.Blaze.PlaygroupsComponent.PlayersOf((ulong)group);
        return members.Any(p => p.UserIdentification.mAccountId == self)
            ? members.Where(p => p.UserIdentification.mAccountId != self).ToList()
            : new List<ServerPlayer>();
    }

    public ServerPlayer ServerPlayer { get; }
    public uint MatchmakingSessionId { get; }
    public StartMatchmakingRequest StartMatchmakingRequest { get; }
    public List<ServerPlayer> Companions { get; }
    public int Size => 1 + Companions.Count;
}