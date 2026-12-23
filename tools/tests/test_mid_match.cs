using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Zamboni3;

// Joining an EASHL match in progress (online/blazeserver/MidMatch.cs, MidMatchResults.cs): the
// open positions, the claim, entry at the faceoff, leaving, replacing, rejoining and the
// settlement. Runs the built blazeserver.dll; nothing touches Program, a database or the network.
internal static class MidMatchTests
{
    private static int _failures;

    private static void Check(bool ok, string what)
    {
        if (!ok) { _failures++; Console.WriteLine("FAIL " + what); }
        else Console.WriteLine("ok   " + what);
    }

    private static SeatId H(Seat s) => new(0, s);
    private static SeatId A(Seat s) => new(1, s);

    // A 3 v 2 match in play: 1 2 3 at home (C, LW, G), 4 5 away (C, LD), with its lineup.
    private static MidMatch Match()
    {
        var m = new MidMatch();
        m.Begin(new long[] { 1, 2, 3, 4, 5 });
        m.Lineup(new[] { (1L, H(Seat.C)), (2L, H(Seat.LW)), (3L, H(Seat.G)), (4L, A(Seat.C)), (5L, A(Seat.LD)) });
        return m;
    }

    public static int Main()
    {
        Seats();
        Listing();
        Claims();
        SeatRequests();
        Race();
        Faceoff();
        Cancels();
        Outcomes();
        Settlement();
        ThreeOnThree();
        Console.WriteLine(_failures == 0 ? "all passed" : $"{_failures} failed");
        return _failures == 0 ? 0 : 1;
    }

    private static void Seats()
    {
        Check(H(Seat.LW).ToString() == "H:LW" && A(Seat.G).ToString() == "A:G", "seat names");
        Check(SeatId.TryParse("A:RD", out var s) && s == A(Seat.RD), "seat parse");
        Check(!SeatId.TryParse("X:C", out _) && !SeatId.TryParse("H:Q", out _) && !SeatId.TryParse("H:3", out _) &&
              !SeatId.TryParse("", out _) && !SeatId.TryParse(null, out _), "bad seats refused");
        Check(H(Seat.G).Post == 0 && H(Seat.LD).Post == 1 && H(Seat.RD).Post == 1 && H(Seat.LW).Post == 3 &&
              H(Seat.C).Post == 4 && H(Seat.RW).Post == 5, "report positions");
        Check(SeatId.All().Count() == 12, "12 seats");
        Check(SeatId.FromEntry(0, 1, out var e1) && e1 == H(Seat.RW) && SeatId.FromEntry(1, 5, out var e5) && e5 == A(Seat.G) &&
              SeatId.All().All(x => SeatId.FromEntry(x.Team, x.Entry, out var back) && back == x) && !SeatId.FromEntry(2, 0, out _) && !SeatId.FromEntry(0, 6, out _),
              "lineup entries (the game's C, RW, LW, RD, LD, G) map to seats and back");
    }

    private static void Listing()
    {
        var m = new MidMatch();
        Check(m.Vacant().Count == 0 && m.VacantText() == "", "nothing open before the match");
        m.Begin(new long[] { 1, 2, 3, 4, 5 });
        Check(m.Vacant().Count == 0, "nothing open before the game's lineup");
        m = Match();
        Check(m.VacantText() == "H:LD,H:RD,H:RW,A:G,A:RD,A:LW,A:RW", "open positions listed, home first");
        m.Leave(2);
        Check(m.Vacant().Contains(H(Seat.LW)), "a leaver's position opens");
        Check(m.Claim(9, H(Seat.LW)) == ClaimResult.Queued && !m.Vacant().Contains(H(Seat.LW)), "a claimed position is no longer listed");
        m.End();
        Check(m.Vacant().Count == 0, "nothing open after the match");
    }

    private static void Claims()
    {
        var m = new MidMatch();
        Check(m.Claim(9, H(Seat.RW)) == ClaimResult.MatchOver, "no claim outside a match");
        m.Begin(new long[] { 1 });
        Check(m.Claim(9, H(Seat.RW)) == ClaimResult.Unknown, "no claim before the lineup");
        m = Match();
        Check(m.Claim(9, H(Seat.C)) == ClaimResult.Taken, "a held position is refused");
        Check(m.Claim(1, H(Seat.RW)) == ClaimResult.AlreadyIn, "a player in the match cannot claim");
        Check(m.Claim(9, H(Seat.RW), _ => false) == ClaimResult.WrongClub && m.Vacant().Contains(H(Seat.RW)), "the wrong club is refused and takes nothing");
        Check(m.Claim(9, H(Seat.RW), team => team == 0) == ClaimResult.Queued, "an open position is claimed");
        Check(m.QueuedSeat(9) == H(Seat.RW), "the claim is held");
        Check(m.Claim(8, H(Seat.RW)) == ClaimResult.Taken, "a second player is told it was taken");
        Check(m.Claim(9, A(Seat.G)) == ClaimResult.AlreadyIn, "one claim per player");
        m.End();
        Check(m.Claim(7, A(Seat.G)) == ClaimResult.MatchOver, "the match ended before the confirm");
    }

    private static void Race()
    {
        for (int round = 0; round < 20; ++round)
        {
            var m = Match();
            var results = new ClaimResult[64];
            using var go = new ManualResetEventSlim();
            var tasks = Enumerable.Range(0, results.Length).Select(i => Task.Run(() =>
            {
                go.Wait();
                results[i] = m.Claim(100 + i, A(Seat.G));
            })).ToArray();
            go.Set();
            Task.WaitAll(tasks);
            if (results.Count(r => r == ClaimResult.Queued) != 1 || results.Count(r => r == ClaimResult.Taken) != results.Length - 1)
            {
                Check(false, "one of many players at once gets the position");
                return;
            }
        }
        Check(true, "one of many players at once gets the position (20 rounds of 64)");
    }

    private static void SeatRequests()
    {
        var m = Match();
        Check(m.Claim(9, H(Seat.RW)) == ClaimResult.Queued, "a seat request claims an open position");
        Check(m.Claim(10, H(Seat.RW)) == ClaimResult.Taken, "a request for a taken position is refused");
        Check(m.Leave(9) == LeaveKind.CancelledQueue && m.QueuedSeat(9) == null, "an empty seat request cancels a pending claim");

        m.Claim(9, H(Seat.RW));
        Check(m.MoveClaim(9, A(Seat.G)) == ClaimResult.Queued && m.QueuedSeat(9) == A(Seat.G) && m.Vacant().Contains(H(Seat.RW)),
              "a pending seat request moves its claim");
        Check(m.MoveClaim(9, H(Seat.C)) == ClaimResult.Taken && m.QueuedSeat(9) == A(Seat.G),
              "a refused move keeps the old claim");
        Check(m.MoveClaim(1, H(Seat.RW)) == ClaimResult.AlreadyIn, "a non-spectator already in the match cannot claim");
    }

    private static void Faceoff()
    {
        var m = Match();
        m.Claim(9, H(Seat.RW));
        Check(m.Outcomes().ContainsKey(9) == false, "a waiting player has no part yet");
        Check(m.Enter(9, out var seat) && seat == H(Seat.RW), "in at the faceoff");
        Check(m.QueuedSeat(9) == null && !m.Vacant().Contains(H(Seat.RW)), "the position is held, not waiting");
        Check(m.Enter(9, out seat) && seat == H(Seat.RW), "a repeated faceoff event changes nothing");
        Check(!m.Enter(8, out _), "nobody enters without a claim");
        Check(m.Claim(8, H(Seat.RW)) == ClaimResult.Taken, "an entered position is taken");
        var before = m.Outcomes();
        Check(before[1].Outcome == Outcome.Normal && before[4].Outcome == Outcome.Normal, "the players there keep their part");
        // The next lineup from the game names the new player too.
        m.Lineup(new[] { (1L, H(Seat.C)), (2L, H(Seat.LW)), (3L, H(Seat.G)), (9L, H(Seat.RW)), (4L, A(Seat.C)), (5L, A(Seat.LD)) });
        Check(m.Enter(9, out seat) && seat == H(Seat.RW), "still in after the game's next lineup");
    }

    private static void Cancels()
    {
        var m = Match();
        m.Claim(9, A(Seat.G));
        Check(m.Leave(9) == LeaveKind.CancelledQueue && m.Vacant().Contains(A(Seat.G)), "leaving before the faceoff frees the position");
        Check(!m.Enter(9, out _), "a cancelled join does not enter");
        Check(m.Leave(9) == LeaveKind.None, "leaving twice is nothing");
        Check(!m.Outcomes().ContainsKey(9), "a cancelled join leaves no part");

        m.Claim(8, A(Seat.G));
        var cancelled = m.Lineup(new[] { (1L, H(Seat.C)), (4L, A(Seat.C)), (5L, A(Seat.G)) });
        Check(cancelled.SequenceEqual(new long[] { 8 }) && m.QueuedSeat(8) == null, "a position a player now holds cancels the join waiting for it");

        m.Claim(7, A(Seat.RW));
        var waiting = m.End();
        Check(waiting.SequenceEqual(new long[] { 7 }), "the match ending cancels waiting joins");
        Check(!m.Enter(7, out _) && !m.Outcomes().ContainsKey(7), "no entry after the match");
        Check(m.End().Count == 0, "ending twice is nothing");
    }

    private static void Outcomes()
    {
        // 2 leaves; 9 takes their position; 2 does not return.
        var m = Match();
        Check(m.Leave(2) == LeaveKind.LeftPlay, "a player leaves");
        m.Claim(9, H(Seat.LW));
        m.Enter(9, out _);
        m.End();
        var o = m.Outcomes();
        Check(o[2] == (Outcome.Left, 3), "a leaver lost, though replaced (at their position)");
        Check(o[9] == (Outcome.Substitute, 3), "the replacement: a win counts, a loss does not");
        Check(new long[] { 1, 3, 4, 5 }.All(p => o[p].Outcome == Outcome.Normal), "full-match players: the game's result");
        Check(o[1].Post == 4 && o[3].Post == 0 && o[5].Post == 1, "positions kept");

        // 2 leaves and comes back (another position): one normal result.
        m = Match();
        m.Leave(2);
        Check(m.Outcomes()[2].Outcome == Outcome.Left, "gone, for now");
        Check(m.Claim(2, H(Seat.RW)) == ClaimResult.Queued && m.Enter(2, out _), "the same player rejoins");
        m.End();
        Check(m.Outcomes()[2] == (Outcome.Normal, 5), "left and rejoined: the normal result, once");

        // ... and leaves again, for good.
        m = Match();
        m.Leave(2);
        m.Claim(2, H(Seat.LW));
        m.Enter(2, out _);
        m.Leave(2);
        m.End();
        Check(m.Outcomes()[2].Outcome == Outcome.Left, "rejoined and left again: a loss");

        // A replacement who leaves is a leaver; one who rejoins is a replacement again.
        m = Match();
        m.Claim(9, A(Seat.G));
        m.Enter(9, out _);
        m.Leave(9);
        Check(m.Outcomes()[9].Outcome == Outcome.Left, "a replacement who leaves lost");
        m.Claim(9, A(Seat.RW));
        m.Enter(9, out _);
        m.End();
        Check(m.Outcomes()[9] == (Outcome.Substitute, 5), "a replacement who came back is a replacement");

        // Leaving after the final horn is not leaving the match.
        m = Match();
        m.End();
        Check(m.Leave(1) == LeaveKind.None && m.Outcomes()[1].Outcome == Outcome.Normal, "leaving after the end changes nothing");
    }

    private static void Settlement()
    {
        var m = Match();
        m.Leave(2);
        m.Leave(2);  // a repeated leave event
        m.Claim(9, H(Seat.LW));
        m.Enter(9, out _);
        m.Enter(9, out _);  // a repeated faceoff event
        Check(!m.TrySettle(out _), "nothing settles while the match is on");
        m.End();
        Check(m.TrySettle(out var first), "settled at the end");
        Check(!m.TrySettle(out var again) && again.Count == 0, "a second settlement gives nothing");
        m.Leave(1);
        m.End();
        Check(!m.TrySettle(out _) && m.Outcomes()[1].Outcome == Outcome.Normal, "later events do not reopen it");

        var rows = MidMatchResults.Rows(first);
        Check(rows.SequenceEqual(new[] { (2L, MidMatchResults.Left, 3), (9L, MidMatchResults.Substitute, 3) }),
              "stored: the leaver and the replacement only; full-match players as before");
        Check(MidMatchResults.Rows(Match().Outcomes()).Count == 0, "a match nobody left or joined stores nothing");

        // The stats' SQL: a leaver's win is not counted and their game is a loss; a replacement's
        // game is never a loss.
        var wins = MidMatchResults.Wins("swin");
        var losses = MidMatchResults.Losses("post <> 0", "COALESCE(swin, 0) = 0");
        Check(wins.Contains("SUM(swin) FILTER (WHERE NOT EXISTS") && wins.Contains("o.outcome = 1"), "wins leave a leaver's out");
        Check(losses.Contains("post <> 0 AND ((COALESCE(swin, 0) = 0) OR EXISTS") && losses.Contains("o.outcome = 1") &&
              losses.Contains("AND NOT EXISTS") && losses.EndsWith("o.outcome = 2))"), "losses: winless or left, never a replacement");
        Check(MidMatchResults.CreateTable.Contains("PRIMARY KEY (game_id, user_id)"), "one stored outcome per game and player");
    }

    // EASHL 3 on 3: G, C, LD and one wing a side, never RD.
    private static void ThreeOnThree()
    {
        var m = new MidMatch(threeOnThree: true);
        m.Begin(new long[] { 1, 2 });
        m.Lineup(new[] { (1L, H(Seat.C)), (2L, A(Seat.LW)) });
        Check(m.VacantText() == "H:G,H:LD,H:LW,H:RW,A:G,A:LD,A:C", "3 on 3: no RD; both wings while neither is held; a held wing closes the other");
        Check(m.OpenCount() == 6, "3 on 3: an open wing pair counts once (G, LD, a wing at home; G, LD, C away)");
        Check(m.Claim(9, H(Seat.RD)) == ClaimResult.Taken, "3 on 3: RD is refused");
        Check(m.Claim(9, A(Seat.RW)) == ClaimResult.Taken, "3 on 3: the other wing of a side with a wing is refused");
        Check(m.Claim(9, H(Seat.RW)) == ClaimResult.Queued && !m.Vacant().Contains(H(Seat.LW)), "3 on 3: a claimed wing closes the other");
        Check(m.Claim(8, H(Seat.LW)) == ClaimResult.Taken, "3 on 3: a second wing claim is refused");
        Check(m.MoveClaim(9, H(Seat.LW)) == ClaimResult.Queued && m.QueuedSeat(9) == H(Seat.LW) && !m.Vacant().Contains(H(Seat.RW)),
              "3 on 3: a waiting wing may move to the other wing");
        Check(m.MoveClaim(9, H(Seat.RD)) == ClaimResult.Taken && m.QueuedSeat(9) == H(Seat.LW), "3 on 3: a move to RD keeps the old claim");
        // A human takes the other wing in the lobby's lineup (a player moved): the waiting wing is cancelled.
        var cancelled = m.Lineup(new[] { (1L, H(Seat.C)), (2L, A(Seat.LW)) });
        Check(cancelled.Count == 0, "3 on 3: an unrelated lineup cancels nothing");
        m.Begin(new long[] { 3 });   // no effect once in play
        var five = new MidMatch();
        five.Begin(new long[] { 1 });
        five.Lineup(new[] { (1L, H(Seat.C)) });
        Check(five.OpenCount() == 11 && five.Vacant().Contains(H(Seat.RD)), "5 on 5 keeps every position");
        Check(m.Enter(9, out var seat) && seat == H(Seat.LW) && m.OpenCount() == 5, "3 on 3: in at the faceoff; G, LD at home and G, LD, C away still open");
    }
}
