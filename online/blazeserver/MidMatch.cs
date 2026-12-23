#nullable enable
namespace Zamboni3;

// Joining an EASHL match in progress (documentation/online/mid-match-join.md). One MidMatch per game: which
// positions humans hold, who waits to enter at the next faceoff, and who played when, for the
// result. Free of Program, the database and Blaze, so tools/tests/test_mid_match.cs can check it.

// A position, named as the game's lineup screens name them.
public enum Seat : byte { G, LD, RD, LW, C, RW }

// Team 0 home, 1 away.
public readonly record struct SeatId(byte Team, Seat Seat)
{
    // The report's `post` (EashlStats): 0 goalie, 1 defence, 3 left wing, 4 centre, 5 right wing.
    public int Post => Seat switch { Seat.G => 0, Seat.LD or Seat.RD => 1, Seat.LW => 3, Seat.C => 4, _ => 5 };

    public override string ToString() => (Team == 0 ? "H" : "A") + ":" + Seat;

    // The game's lineup entries (6 a team; online/client/spectating/midjoin.h LineupText) in the side select's
    // order: C, RW, LW, RD, LD, G. Its lineup 0 is the home team.
    private static readonly Seat[] EntrySeats = { Seat.C, Seat.RW, Seat.LW, Seat.RD, Seat.LD, Seat.G };
    public int Entry => Array.IndexOf(EntrySeats, Seat);
    public static bool FromEntry(int team, int entry, out SeatId seat)
    {
        seat = default;
        if (team is < 0 or > 1 || entry < 0 || entry >= EntrySeats.Length) return false;
        seat = new SeatId((byte)team, EntrySeats[entry]);
        return true;
    }

    public static bool TryParse(string? text, out SeatId seat)
    {
        seat = default;
        if (text is not { Length: >= 3 } || text[1] != ':' || (text[0] != 'H' && text[0] != 'A')) return false;
        if (!Enum.TryParse<Seat>(text[2..], out var s) || !Enum.IsDefined(s) || char.IsDigit(text[2])) return false;
        seat = new SeatId((byte)(text[0] == 'H' ? 0 : 1), s);
        return true;
    }

    public static IEnumerable<SeatId> All()
    {
        for (byte team = 0; team < 2; ++team)
            foreach (var s in Enum.GetValues<Seat>()) yield return new SeatId(team, s);
    }
}

public enum ClaimResult
{
    Queued,      // the seat is the player's at the next faceoff
    MatchOver,   // the match ended (or is not in play)
    Taken,       // a player holds the seat or waits for it
    Unknown,     // no lineup from the game yet: nothing can be claimed
    AlreadyIn,   // the player is in the match or already waits for a seat
    WrongClub    // a club game's side the player is not a member of
}

// What a player's part in the match counts as, once it ended.
public enum Outcome
{
    Normal,      // there at the start and at the end (whatever happened between): the game's own result
    Left,        // played, and was not there at the end: a loss
    Substitute   // came in during the match and was there at the end: a win counts, a loss does not
}

public enum LeaveKind { None, CancelledQueue, LeftPlay }

public sealed class MidMatch
{
    private sealed class Part
    {
        public bool Started;   // in play when the match began
        public bool Entered;   // was in play at some time
        public bool In;        // in play now
        public SeatId? Seat;   // the last seat played (the `post` of a leaver's line)
    }

    private readonly object _lock = new();
    private readonly Dictionary<long, Part> _parts = new();
    private readonly Dictionary<SeatId, long> _holders = new();
    private readonly Dictionary<SeatId, long> _queued = new();
    private bool _inPlay, _over, _lineupKnown, _settled;

    // EASHL 3 on 3 (GameManager.IsThreeOnThree; documentation/online/eashl-3v3.md): a side is G, C, the D (LD) and
    // one wing, LW or RW; never RD. A wing is open while neither wing of that side is a human's
    // or claimed; once one is, the other is not.
    public bool ThreeOnThree { get; }

    public MidMatch(bool threeOnThree = false) => ThreeOnThree = threeOnThree;

    private static bool IsWing(Seat s) => s is Seat.LW or Seat.RW;

    // RINKSIDE_TEST_FULL=1 (rigs): every match counts as full, as if every position were a human's.
    private static readonly bool TestFull = Environment.GetEnvironmentVariable("RINKSIDE_TEST_FULL") == "1";

    // Whether the seat may be taken now, besides being nobody's (under _lock).
    private bool Allowed(SeatId seat)
    {
        if (TestFull) return false;
        if (!ThreeOnThree) return true;
        if (seat.Seat == Seat.RD) return false;
        if (!IsWing(seat.Seat)) return true;
        bool WingUsed(SeatId s) => s.Team == seat.Team && IsWing(s.Seat) && s != seat;
        return !_holders.Keys.Any(WingUsed) && !_queued.Keys.Any(WingUsed);
    }

    public bool InPlay { get { lock (_lock) return _inPlay; } }
    public bool Over { get { lock (_lock) return _over; } }
    // The game's lineup reached the server: Vacant() means something.
    public bool LineupKnown { get { lock (_lock) return _inPlay && _lineupKnown; } }

    // The match began with these players. Their seats come with the first lineup.
    public void Begin(IEnumerable<long> players)
    {
        lock (_lock)
        {
            if (_inPlay || _over) return;
            _inPlay = true;
            foreach (var p in players) _parts[p] = new Part { Started = true, Entered = true, In = true };
        }
    }

    // The game's own lineup at a faceoff: the seats humans hold (every other seat is the CPU's).
    // Only players in play count. Returns the waiting players whose seat a human now holds:
    // their join is cancelled.
    public List<long> Lineup(IEnumerable<(long Player, SeatId Seat)> humans)
    {
        var cancelled = new List<long>();
        lock (_lock)
        {
            if (!_inPlay) return cancelled;
            _holders.Clear();
            foreach (var (player, seat) in humans)
            {
                if (!_parts.TryGetValue(player, out var part) || !part.In) continue;
                _holders[seat] = player;
                part.Seat = seat;
            }
            _lineupKnown = true;
            foreach (var (seat, player) in _queued.ToList())
                if (_holders.ContainsKey(seat) ||
                    (ThreeOnThree && IsWing(seat.Seat) && _holders.Keys.Any(h => h.Team == seat.Team && IsWing(h.Seat))))
                {
                    _queued.Remove(seat);
                    cancelled.Add(player);
                }
        }
        return cancelled;
    }

    // The seats a player may ask for now, in SeatId.All's order.
    public List<SeatId> Vacant()
    {
        lock (_lock)
        {
            if (!_inPlay || !_lineupKnown) return new();
            return SeatId.All().Where(s => !_holders.ContainsKey(s) && !_queued.ContainsKey(s) && Allowed(s)).ToList();
        }
    }

    // How many players may still come in (RSNOPEN): the vacant seats, an open wing pair of a
    // 3 on 3 side counting once.
    public int OpenCount()
    {
        var vacant = Vacant();
        if (!ThreeOnThree) return vacant.Count;
        return vacant.Count(s => !IsWing(s.Seat)) + vacant.Where(s => IsWing(s.Seat)).Select(s => s.Team).Distinct().Count();
    }

    // The player asks for a seat. Checked and taken in one step, so of two players asking for
    // one seat at once, one gets Queued and the other Taken. mayPlayFor: whether the player may
    // play for that team (a club game's members); null: anyone.
    public ClaimResult Claim(long player, SeatId seat, Func<byte, bool>? mayPlayFor = null)
    {
        lock (_lock)
        {
            if (!_inPlay) return ClaimResult.MatchOver;
            if (_parts.TryGetValue(player, out var part) && part.In) return ClaimResult.AlreadyIn;
            if (_queued.ContainsValue(player)) return ClaimResult.AlreadyIn;
            if (!_lineupKnown) return ClaimResult.Unknown;
            if (_holders.ContainsKey(seat) || _queued.ContainsKey(seat) || !Allowed(seat)) return ClaimResult.Taken;
            if (mayPlayFor != null && !mayPlayFor(seat.Team)) return ClaimResult.WrongClub;
            _queued[seat] = player;
            return ClaimResult.Queued;
        }
    }

    // Move a waiting player's claim. Refusals leave the old position held.
    public ClaimResult MoveClaim(long player, SeatId seat, Func<byte, bool>? mayPlayFor = null)
    {
        lock (_lock)
        {
            if (!_inPlay) return ClaimResult.MatchOver;
            if (_parts.TryGetValue(player, out var part) && part.In) return ClaimResult.AlreadyIn;
            var old = _queued.Where(q => q.Value == player).Select(q => (SeatId?)q.Key).FirstOrDefault();
            if (old is not { } previous) return ClaimResult.AlreadyIn;
            if (!_lineupKnown) return ClaimResult.Unknown;
            if ((_holders.ContainsKey(seat) || _queued.ContainsKey(seat)) && previous != seat) return ClaimResult.Taken;
            if (mayPlayFor != null && !mayPlayFor(seat.Team)) return ClaimResult.WrongClub;
            _queued.Remove(previous);
            if (!Allowed(seat))   // judged without the old claim: moving from one wing to the other is fine
            {
                _queued[previous] = player;
                return ClaimResult.Taken;
            }
            _queued[seat] = player;
            return ClaimResult.Queued;
        }
    }

    public SeatId? QueuedSeat(long player)
    {
        lock (_lock)
            foreach (var (seat, p) in _queued)
                if (p == player) return seat;
        return null;
    }

    public List<(long Player, SeatId Seat)> Queued()
    {
        lock (_lock) return _queued.Select(q => (q.Value, q.Key)).ToList();
    }

    // The faceoff the waiting player enters at: the seat is theirs. False when nothing waits for
    // them (cancelled, or the match ended); a repeat for a player already in is true and changes
    // nothing.
    public bool Enter(long player, out SeatId seat)
    {
        lock (_lock)
        {
            seat = default;
            if (!_inPlay) return false;
            if (_parts.TryGetValue(player, out var part) && part.In && part.Seat is { } held && !_queued.ContainsValue(player))
            {
                seat = held;
                return true;
            }
            var found = _queued.Where(q => q.Value == player).Select(q => (SeatId?)q.Key).FirstOrDefault();
            if (found is not { } queued) return false;
            _queued.Remove(queued);
            _holders[queued] = player;
            if (part == null) _parts[player] = part = new Part();
            part.Entered = part.In = true;
            part.Seat = seat = queued;
            return true;
        }
    }

    // The player left the game (or dropped). A waiting player's join is cancelled and leaves no
    // trace; a player in play frees their seat. Nothing after the match ended: leaving after the
    // final horn is not leaving the match.
    public LeaveKind Leave(long player)
    {
        lock (_lock)
        {
            if (!_inPlay) return LeaveKind.None;
            foreach (var (seat, p) in _queued.ToList())
                if (p == player)
                {
                    _queued.Remove(seat);
                    return LeaveKind.CancelledQueue;
                }
            if (!_parts.TryGetValue(player, out var part) || !part.In) return LeaveKind.None;
            part.In = false;
            foreach (var (seat, p) in _holders.ToList())
                if (p == player) _holders.Remove(seat);
            return LeaveKind.LeftPlay;
        }
    }

    // The match ended. Returns the players whose join was still waiting (cancelled).
    public List<long> End()
    {
        lock (_lock)
        {
            if (!_inPlay) return new();
            _inPlay = false;
            _over = true;
            var waiting = _queued.Values.ToList();
            _queued.Clear();
            return waiting;
        }
    }

    // Each player's part, by who was in play at the end. A player who only waited has none.
    public Dictionary<long, (Outcome Outcome, int Post)> Outcomes()
    {
        lock (_lock)
            return _parts.Where(p => p.Value.Entered).ToDictionary(p => p.Key, p =>
                (!p.Value.In ? Outcome.Left : p.Value.Started ? Outcome.Normal : Outcome.Substitute,
                 p.Value.Seat?.Post ?? -1));
    }

    // The outcomes, once: true for the first call after the match ended, false before it ended
    // and for every repeat.
    public bool TrySettle(out Dictionary<long, (Outcome Outcome, int Post)> outcomes)
    {
        lock (_lock)
        {
            outcomes = new();
            if (!_over || _settled) return false;
            _settled = true;
            outcomes = Outcomes();
            return true;
        }
    }

    // Everyone who has played for the team (a club game: its club's members), gone or not.
    public List<long> PlayersOf(byte team)
    {
        lock (_lock) return _parts.Where(p => p.Value.Seat?.Team == team).Select(p => p.Key).ToList();
    }

    // The open seats for the lobby's list, e.g. "H:LW,H:C,A:G" ("" when none).
    public string VacantText() => string.Join(",", Vacant());

    // The claims held for the next faceoffs, "<seat>=<gamertag>,..." (RSWAIT: a spectator's copy
    // tells its pause menu its request was taken), in SeatId.All's order.
    public string WaitingText(Func<long, string?> nameOf)
    {
        lock (_lock)
            return string.Join(",", SeatId.All().Where(_queued.ContainsKey)
                .Select(s => (s, nameOf(_queued[s]))).Where(x => x.Item2 != null).Select(x => $"{x.s}={x.Item2}"));
    }
}
