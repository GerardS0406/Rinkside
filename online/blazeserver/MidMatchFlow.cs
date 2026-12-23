#nullable enable
using Blaze3SDK.Blaze.GameManager;
using Blaze3SDK.Components;
using NLog;
using ZamboniDedicated;

namespace Zamboni3;

// Joining the match in progress, the moving parts (documentation/online/mid-match-join.md); MidMatch keeps the
// positions and the results. One join at a time goes out: every copy hears who takes which
// position (the game attribute RSJOIN, "<team>:<lineup entry>:<gamertag>"), and the relay is
// asked to make the joiner's game a player at the first faceoff after that game says it plays
// live. The relay answers with the slot it took (Joined), or that the join was given up. The
// copies report their lineup at each faceoff (Lineup), which opens and closes positions.
// One per match (ServerGame.MidMatchFlow).
public sealed class MidMatchFlow
{
    private static readonly Logger Logger = LogManager.GetCurrentClassLogger();
    private readonly object _lock = new();
    private long? _joining;                                // whose RSJOIN is out
    // Placed by the relay, but no faceoff lineup has shown them in their seat yet: until one does,
    // RSJOIN stays (a copy that saw it cleared before the slot's first input would give the join
    // up: run 33) and their seat counts as theirs.
    private (long Player, SeatId Seat)? _entered;
    private readonly Dictionary<byte, long> _slots = new(); // relay slot -> a joiner in play

    // The next waiting player's join goes out, unless one is out already; with nobody waiting,
    // RSJOIN is cleared.
    public void Next(ServerGame game)
    {
        (long Player, SeatId Seat)? next = null;
        lock (_lock)
        {
            if (_joining != null || _entered != null) return;
            foreach (var q in game.MidMatch.Queued())
            {
                next = q;
                break;
            }
            if (next is { } n) _joining = n.Player;
        }
        if (next is not { } join)
        {
            PushJoin(game, "");
            return;
        }
        var player = ServerManager.GetServerPlayerByUserId(join.Player);
        if (player == null)
        {
            Logger.Warn($"game {game.ReplicatedGameData.mGameId}: player {join.Player} waits for {join.Seat} but is gone; cancelled");
            game.MidMatch.Leave(join.Player);
            lock (_lock) _joining = null;
            Next(game);
            return;
        }
        // Out before the joiner's spectate answer is built (GameManager.JoinSeat), so their own copy
        // has it in the game it joins: a change pushed to a game still joining is lost (run 32).
        PushJoin(game, $"{join.Seat.Team}:{join.Seat.Entry}:{player.UserIdentification.mName}");
        bool asked = Relay(game, ObserverName(player), request: true);
        Logger.Info($"midmatch-join game={game.ReplicatedGameData.mGameId} player={player.UserIdentification.mName} seat={join.Seat}: " +
                    (asked ? "announced; the relay places them at the first faceoff once their game is live" : "announced; no relay took the request"));
    }

    // The relay made `name`'s game the player in `slot` (null: the join was given up).
    public void Joined(ServerGame game, string name, byte? slot)
    {
        var player = ServerManager.GetServerPlayerByName(name.TrimStart('@'));
        if (player == null) return;
        long id = player.UserIdentification.mAccountId;
        lock (_lock)
        {
            if (_joining == id) _joining = null;
            if (slot is { } s) _slots[s] = id;
        }
        if (slot is { } taken && game.MidMatch.Enter(id, out var seat))
        {
            lock (_lock) _entered = (id, seat);
            Logger.Info($"midmatch-join game={game.ReplicatedGameData.mGameId} player={name} seat={seat} slot={taken}: in play");
        }
        else
        {
            game.MidMatch.Leave(id);
            Logger.Info($"midmatch-join game={game.ReplicatedGameData.mGameId} player={name}: " +
                        (slot is null ? "the relay gave the join up" : "nothing waited for them") + "; cancelled");
            Next(game);   // RSJOIN cleared (a real cancel), or the next join
        }
        Components.Blaze.GameManager.UpdateGameLobbies();
    }

    // A player's game sent its lineup at a faceoff: "<team>:<entry>:<gamertag>,..." for the humans.
    public void Lineup(ServerGame game, string text)
    {
        var humans = new List<(long, SeatId)>();
        foreach (var part in text.Split(',', StringSplitOptions.RemoveEmptyEntries))
        {
            var f = part.Split(':', 3);
            if (f.Length != 3 || !int.TryParse(f[0], out var team) || !int.TryParse(f[1], out var entry) ||
                !SeatId.FromEntry(team, entry, out var seat))
                continue;
            var who = game.Watchers().FirstOrDefault(p => p.UserIdentification.mName == f[2]);
            if (who != null) humans.Add((who.UserIdentification.mAccountId, seat));
        }
        // A joiner the copies have not shown in their seat yet still holds it; once a lineup shows
        // them there, every copy made the hand-over and the next join may go out.
        bool confirmed = false;
        lock (_lock)
            if (_entered is { } e)
            {
                if (humans.Any(h => h.Item1 == e.Player)) { _entered = null; confirmed = true; }
                else humans.Add(e);
            }
        if (confirmed) Logger.Info($"midmatch-join game={game.ReplicatedGameData.mGameId}: the lineup shows the joiner in their seat");
        var cancelled = game.MidMatch.Lineup(humans);
        foreach (var id in cancelled)
        {
            Logger.Info($"midmatch-join game={game.ReplicatedGameData.mGameId} player={id}: a human holds the seat now; cancelled");
            Cancelled(game, id);
        }
        Next(game);
        Components.Blaze.GameManager.UpdateGameLobbies();
    }

    // A spectator's stream request: empty cancels; another seat replaces a pending claim only
    // after the new seat passes the same checks as a join-time claim.
    public void SeatRequest(ServerGame game, string name, string text)
    {
        var observer = game.Observers.Values.Select(o => o.Player)
            .FirstOrDefault(p => p.UserIdentification.mName == name.TrimStart('@'));
        if (observer == null)
        {
            Logger.Info($"midmatch-join game={game.ReplicatedGameData.mGameId} player={name} request ignored: not a spectator");
            return;
        }
        long id = observer.UserIdentification.mAccountId;
        if (text.Length == 0)
        {
            if (game.MidMatch.QueuedSeat(id) == null) return;
            var left = game.MidMatch.Leave(id);
            if (left == LeaveKind.CancelledQueue)
            {
                Logger.Info($"midmatch-join game={game.ReplicatedGameData.mGameId} player={name}: request cancelled");
                Cancelled(game, id);
            }
            return;
        }
        if (!SeatId.TryParse(text, out var seat))
        {
            Logger.Info($"midmatch-join game={game.ReplicatedGameData.mGameId} player={name} seat={text}: request refused (invalid seat)");
            return;
        }
        bool move = game.MidMatch.QueuedSeat(id) is not null;
        // A claim whose join is out (RSJOIN names it) stays: the copies may be handing the
        // position over already.
        bool current;
        lock (_lock) current = _joining == id;
        if (move && current)
        {
            Logger.Info($"midmatch-join game={game.ReplicatedGameData.mGameId} player={name} seat={seat}: request refused (its join is under way)");
            return;
        }
        var result = Components.Blaze.GameManager.ClaimSeat(game, observer, seat, move);
        if (result != ClaimResult.Queued)
            Logger.Info($"midmatch-join game={game.ReplicatedGameData.mGameId} player={name} seat={seat}: request refused ({result})");
        PushSeats(game);
    }

    // RSOPEN (the positions open now) and RSWAIT (the claims held) to every member and spectator,
    // as RSJOIN goes: a spectator's pause menu lists the first and tells its own request by the
    // second (online/client/spectating/seat_request.cpp). From each game-list pass (GameManager.UpdateGameLobbies).
    public static void PushSeats(ServerGame game)
    {
        bool live = game.ReplicatedGameData.mGameState == GameState.IN_GAME && game.TakesMidMatchJoins();
        // "-": the match takes joins and every position is a human's (a spectator's copy says
        // so, and opens its chooser once one frees up). "": no joins.
        PushAttribute(game, "RSOPEN", !live || !game.MidMatch.LineupKnown ? ""
            : game.MidMatch.VacantText() is { Length: > 0 } open ? open : "-");
        PushAttribute(game, "RSWAIT", live
            ? game.MidMatch.WaitingText(id => ServerManager.GetServerPlayerByUserId(id)?.UserIdentification.mName)
            : "");
    }

    // A waiting player's join ended before the faceoff (they left, or the seat was taken): the
    // relay forgets them and the next one goes out.
    public void Cancelled(ServerGame game, long id)
    {
        bool was;
        lock (_lock)
        {
            was = _joining == id;
            if (was) _joining = null;
        }
        if (!was) return;
        if (ServerManager.GetServerPlayerByUserId(id) is { } player) Relay(game, ObserverName(player), request: false);
        Next(game);
    }

    // The name the relay knows a spectator by (the observer ticket's, GameManager.Spectate).
    private static string ObserverName(ServerPlayer player) => "@" + player.UserIdentification.mName;

    // The relay saw the player in this slot leave: a joiner in play left the match (MidMatch:
    // a loss). False when no joiner played in it.
    public bool SlotLeft(ServerGame game, byte slot)
    {
        long id;
        bool wasEntered;
        lock (_lock)
        {
            if (!_slots.Remove(slot, out id)) return false;
            wasEntered = _entered?.Player == id;
            if (wasEntered) _entered = null;
        }
        if (wasEntered) Next(game);
        if (game.MidMatch.Leave(id) == LeaveKind.LeftPlay)
            Logger.Info($"game {game.ReplicatedGameData.mGameId}: joiner {id} (slot {slot}) left the match in progress");
        Components.Blaze.GameManager.UpdateGameLobbies();
        return true;
    }

    // RSJOIN to every member and spectator, as RSWCH goes.
    private static void PushJoin(ServerGame game, string value) => PushAttribute(game, "RSJOIN", value);

    private static void PushAttribute(ServerGame game, string key, string value)
    {
        var data = game.ReplicatedGameData;
        if ((data.mGameAttribs?.GetValueOrDefault(key) ?? "") == value) return;
        data.mGameAttribs = new SortedDictionary<string, string>(data.mGameAttribs ?? new()) { [key] = value };
        game.ReplicatedGameData = data;
        foreach (var member in game.Watchers().ToList())
            GameManagerBase.Server.NotifyGameAttribChangeAsync(member.BlazeServerConnection, new NotifyGameAttribChange
            {
                mGameId = (uint)data.mGameId,
                mGameAttribs = new SortedDictionary<string, string> { [key] = value }
            });
    }

    // The game's relay: in this process, or on a node (as Observers.Leave revokes). A relay behind
    // the ZProtocol provider hears neither. True when a relay here took the request.
    private static bool Relay(ServerGame game, string observerName, bool request)
    {
        var gameId = game.ReplicatedGameData.mGameId;
        bool here = false;
        if (request) here = Dedicated.RequestJoin(gameId, observerName);
        else Dedicated.CancelJoin(gameId, observerName);
        if (GameServerCommunicator.Link is NodeLinkProvider nodes && Guid.TryParse(game.ReplicatedGameData.mUUID, out var uuid))
        {
            _ = nodes.Server.Promote(uuid, observerName, request);
            here = true;
        }
        return here;
    }
}
