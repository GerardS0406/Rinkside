using System.Text.Json;
using System.Text.Json.Nodes;
using Npgsql;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam;

// Tournaments (Play Game > Tournaments, trnmnt* 906/908/913/914): a 16-team bracket of four rounds,
// each an online game (matchmade like Online Seasons: the client sends no tournament rule), the club
// against whoever it meets, its bracket filled with NHL teams. The server keeps each club's run in
// hut_tournaments as tournament_type RunRow (the client's own save data uses 0 and 1): JSON {tid,
// fx: the 15 fixtures [{a, b, sa, sb, done, ot}]}. A team is an NHL team (Teams index), User the club,
// -1 not known yet. Fixtures 0-7 are the first round, 8-11 the second, 12-13 the semi-finals, 14 the
// final (the winners of 2k and 2k+1 meet in 8 + k, and so on); the club plays in fixture 0's side A.
// The Rust server's components/card_house_trnmnt.rs is the same.
public static class HutTournamentRuns
{
    public const int RunRow = 10;
    public const long User = -2;
    public const int Fixtures = 15;

    // A fixture side's USRA/USRB: the game marks the side whose id is its own HUT user id, which is
    // 0 (every request's UID is 0: login never gives it one); a CPU team gets one no club has.
    private const long ClientUser = 0, CpuUser = -1;

    // Each round's multiplier, %, of a game's awards (TBNS, the bracket's "Round Multiplier": the
    // client adds it to its Game Awards as "Tournament Bonus"; playGame's cap allows it).
    public static readonly int[] RoundBonus = [100, 110, 125, 150];

    // The tournaments' names (tournaments.yml has none), by TournamentId 1-12.
    public static readonly string[] Names =
    [
        "Rookie Cup", "Prospects Cup", "Minor League Cup", "Junior Cup", "College Cup", "Regional Cup",
        "Conference Cup", "Division Cup", "Showcase Cup", "Champions Cup", "Legends Cup", "Ultimate Cup",
    ];

    public static string Name(int tournamentId) =>
        tournamentId >= 1 && tournamentId <= Names.Length ? Names[tournamentId - 1] : $"Cup {tournamentId}";

    public const string CategoryName = "HUT Cups";
    public const string CategoryDescription = "Win four online games in a row to take the cup.";

    // gmc_template32's slot order (the bracket's team ids).
    private static readonly (string Name, string Abbr)[] Teams =
    [
        ("Anaheim", "ANA"), ("Winnipeg", "WPG"), ("Boston", "BOS"), ("Buffalo", "BUF"), ("Calgary", "CGY"),
        ("Carolina", "CAR"), ("Chicago", "CHI"), ("Colorado", "COL"), ("Columbus", "CBJ"), ("Dallas", "DAL"),
        ("Detroit", "DET"), ("Edmonton", "EDM"), ("Florida", "FLA"), ("Los Angeles", "LAK"), ("Minnesota", "MIN"),
        ("Montreal", "MTL"), ("Nashville", "NSH"), ("New Jersey", "NJD"), ("NY Islanders", "NYI"), ("NY Rangers", "NYR"),
        ("Ottawa", "OTT"), ("Philadelphia", "PHI"), ("Utah", "UTA"), ("Pittsburgh", "PIT"), ("St. Louis", "STL"),
        ("San Jose", "SJS"), ("Tampa Bay", "TBL"), ("Toronto", "TOR"), ("Vancouver", "VAN"), ("Washington", "WSH"),
        ("Seattle", "SEA"), ("Vegas", "VGK"),
    ];

    public static List<TrnmtBonus> Bonuses(uint tournamentId) =>
        RoundBonus.Select((b, i) => new TrnmtBonus { mId = (uint)(i + 1), mTournamentId = tournamentId, mBonus = (ushort)(b * 10), mRound = (ushort)(i + 1) }).ToList();

    // The stage (0-3) of fixture i.
    public static int Stage(int i) => i switch { <= 7 => 0, <= 11 => 1, <= 13 => 2, _ => 3 };

    // Fixture i's winners' next fixture and side.
    private static (int Next, string Side)? NextOf(int i)
    {
        var (b, first) = Stage(i) switch { 0 => (8, 0), 1 => (12, 8), 2 => (14, 12), _ => (-1, 0) };
        if (b < 0) return null;
        var k = i - first;
        return (b + k / 2, k % 2 == 0 ? "a" : "b");
    }

    private static JsonObject Fixture(long a, long b) => new() { ["a"] = a, ["b"] = b, ["sa"] = 0, ["sb"] = 0, ["done"] = false, ["ot"] = false };

    public static async Task<JsonObject?> Load(long userId)
    {
        await using var conn = new NpgsqlConnection(UltimateDatabase.ConnectionString);
        await conn.OpenAsync();
        await using var cmd = new NpgsqlCommand("SELECT tournament_data FROM hut_tournaments WHERE user_id = @u AND tournament_type = @t", conn);
        cmd.Parameters.AddWithValue("u", userId);
        cmd.Parameters.AddWithValue("t", RunRow);
        if (await cmd.ExecuteScalarAsync() is not byte[] data) return null;
        try
        {
            var run = JsonNode.Parse(data)?.AsObject();
            return run?["tid"] != null && run["fx"] is JsonArray { Count: Fixtures } ? run : null;
        }
        catch (JsonException)
        {
            return null;
        }
    }

    private static async Task Save(long userId, JsonObject run)
    {
        await using var conn = new NpgsqlConnection(UltimateDatabase.ConnectionString);
        await conn.OpenAsync();
        await using var cmd = new NpgsqlCommand(
            "INSERT INTO hut_tournaments (user_id, tournament_type, tournament_data) VALUES (@u, @t, @d) " +
            "ON CONFLICT (user_id, tournament_type) DO UPDATE SET tournament_data = EXCLUDED.tournament_data", conn);
        cmd.Parameters.AddWithValue("u", userId);
        cmd.Parameters.AddWithValue("t", RunRow);
        cmd.Parameters.AddWithValue("d", System.Text.Encoding.UTF8.GetBytes(run.ToJsonString()));
        await cmd.ExecuteNonQueryAsync();
    }

    private static bool IsUser(JsonNode? side) => side?.GetValue<long>() == User;

    // The club's fixture still to play, or -1 once it is out or has won the final.
    public static int UserFixture(JsonObject run)
    {
        var fx = run["fx"]!.AsArray();
        for (var i = 0; i < fx.Count; i++)
            if ((IsUser(fx[i]!["a"]) || IsUser(fx[i]!["b"])) && !fx[i]!["done"]!.GetValue<bool>()) return i;
        return -1;
    }

    // The club's run in tournament tid: the one under way, or a new one (15 NHL teams drawn from the
    // time, so a new run meets other teams).
    public static async Task<JsonObject> Enter(long userId, int tid)
    {
        var old = await Load(userId);
        if (old != null && old["tid"]!.GetValue<int>() == tid && UserFixture(old) >= 0) return old;
        var rng = new Random(unchecked((int)(UltimateTeam.TimeNowSeconds() ^ userId ^ tid)));
        var teams = Enumerable.Range(0, Teams.Length).Select(t => (long)t).OrderBy(_ => rng.Next()).Take(Fixtures).ToList();
        var entrants = new List<long> { User };
        entrants.AddRange(teams);
        var fx = new JsonArray();
        for (var i = 0; i < Fixtures; i++) fx.Add(i < 8 ? Fixture(entrants[2 * i], entrants[2 * i + 1]) : Fixture(-1, -1));
        var run = new JsonObject { ["tid"] = tid, ["fx"] = fx };
        await Save(userId, run);
        return run;
    }

    public static List<TrnmtGame> Games(JsonObject run)
    {
        var tid = run["tid"]!.GetValue<uint>();
        var list = new List<TrnmtGame>();
        var fx = run["fx"]!.AsArray();
        for (var i = 0; i < fx.Count; i++)
        {
            var f = fx[i]!;
            (int Team, string Name, string Abbr, long User) Side(string k)
            {
                var t = f[k]!.GetValue<long>();
                var (name, abbr) = t >= 0 ? Teams[t % Teams.Length] : ("", "");
                return (t >= 0 ? (int)t : t == User ? 0 : -1, name, abbr, t == User ? ClientUser : CpuUser);
            }
            var a = Side("a");
            var b = Side("b");
            list.Add(new TrnmtGame
            {
                mId = (uint)i, mTournamentId = tid,
                mTeamA = a.Team, mNameA = a.Name, mAbbrA = a.Abbr, mUserA = a.User, mScoreA = f["sa"]!.GetValue<ushort>(),
                mTeamB = b.Team, mNameB = b.Name, mAbbrB = b.Abbr, mUserB = b.User, mScoreB = f["sb"]!.GetValue<ushort>(),
                mPlayed = f["done"]!.GetValue<bool>(), mOvertime = f["ot"]!.GetValue<bool>(),
            });
        }
        return list;
    }

    // The club's round (0-3), 4 once out or champion.
    public static uint Progress(JsonObject run) => UserFixture(run) is var at and >= 0 ? (uint)Stage(at) : 4;

    // The club's game in tournament tid ended (won or not): its fixture is played (the game report's
    // goals when they agree with the result, else a made-up score), the round's other fixtures are
    // played out (random scores) and the winners move on. Null when the club has no run of tid under
    // way; else the round the game was in and whether it won the final.
    public static async Task<(int Stage, bool Cup)?> Record(long userId, int tid, bool won, (int For, int Against)? goals)
    {
        var run = await Load(userId);
        if (run == null || run["tid"]!.GetValue<int>() != tid) return null;
        var at = UserFixture(run);
        if (at < 0) return null;
        var stage = Stage(at);
        var rng = new Random(unchecked((int)(UltimateTeam.TimeNowSeconds() ^ (userId >> 7) ^ at)));
        var fx = run["fx"]!.AsArray();
        var f = fx[at]!;
        var (gf, ga) = goals is { } g && g.For != g.Against && (g.For > g.Against) == won
            ? (g.For, g.Against)
            : won ? (1 + rng.Next(4), 0) : (0, 1 + rng.Next(4));
        var userA = IsUser(f["a"]);
        f["sa"] = userA ? gf : ga;
        f["sb"] = userA ? ga : gf;
        f["done"] = true;
        int[] firsts = [0, 8, 12, 14], counts = [8, 4, 2, 1];
        for (var i = firsts[stage]; i < firsts[stage] + counts[stage]; i++)
        {
            var o = fx[i]!;
            if (i == at || o["done"]!.GetValue<bool>() || o["a"]!.GetValue<long>() < 0 || o["b"]!.GetValue<long>() < 0) continue;
            var w = 1 + rng.Next(5);
            var l = rng.Next(w);
            var aWins = rng.Next(2) == 0;
            o["sa"] = aWins ? w : l;
            o["sb"] = aWins ? l : w;
            o["ot"] = w - l == 1 && rng.Next(4) == 0;
            o["done"] = true;
        }
        for (var i = firsts[stage]; i < firsts[stage] + counts[stage]; i++)
        {
            if (NextOf(i) is not { } next) continue;
            var o = fx[i]!;
            var winner = o["sa"]!.GetValue<long>() > o["sb"]!.GetValue<long>() ? o["a"]!.GetValue<long>() : o["b"]!.GetValue<long>();
            fx[next.Next]![next.Side] = winner;
        }
        await Save(userId, run);
        return (stage, won && stage == 3);
    }
}
