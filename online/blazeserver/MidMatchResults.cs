#nullable enable
using NLog;
using Npgsql;

namespace Zamboni3;

// What each player's part in an EASHL match counts as (MidMatch.Outcomes), kept per game and
// player: EashlStats reads it beside the game reports. A row is written once: a repeat of the
// settlement (a state change and the game's removal, a restart replaying it) changes nothing.
// Players who were there from start to end (Outcome.Normal) get no row: their stats are counted
// as they always were.
public static class MidMatchResults
{
    private static readonly Logger Logger = LogManager.GetCurrentClassLogger();

    public const int Left = 1;
    public const int Substitute = 2;

    public const string CreateTable = @"
        CREATE TABLE IF NOT EXISTS eashl_outcomes (
            game_id NUMERIC(20,0) NOT NULL,
            user_id NUMERIC(20,0) NOT NULL,
            outcome SMALLINT NOT NULL,
            PRIMARY KEY (game_id, user_id)
        );";

    // SQL conditions on a reports_otp row, for EashlStats: the player left the match (a loss,
    // whatever their line says), or came in during it (a win counts, a loss does not).
    public static string Is(int outcome) =>
        $"EXISTS (SELECT 1 FROM eashl_outcomes o WHERE o.game_id = reports_otp.game_id AND o.user_id = reports_otp.user_id AND o.outcome = {outcome})";

    // A stat's SQL, by what the outcomes change (wins: the report column that says the pro won):
    // a leaver's win does not count, and a loss is a counted game at the position (scope) that is
    // not a win (winless), or that the pro left, unless the pro came in during the match.
    public static string Wins(string winColumn) =>
        $"COALESCE(SUM({winColumn}) FILTER (WHERE NOT {Is(Left)}), 0)";

    public static string Losses(string scope, string winless) =>
        $"COUNT(*) FILTER (WHERE {scope} AND (({winless}) OR {Is(Left)}) AND NOT {Is(Substitute)})";

    // The rows a settlement writes: none for Normal. Post: the leaver's last position, for the
    // line the reports may never bring (a player gone before the end sends none).
    public static List<(long Player, int Outcome, int Post)> Rows(Dictionary<long, (Outcome Outcome, int Post)> outcomes) =>
        outcomes.Where(o => o.Value.Outcome != Outcome.Normal)
            .Select(o => (o.Key, o.Value.Outcome == Outcome.Left ? Left : Substitute, o.Value.Post))
            .OrderBy(r => r.Key).ToList();

    public static void Save(ulong gameId, Dictionary<long, (Outcome Outcome, int Post)> outcomes)
    {
        var rows = Rows(outcomes);
        if (rows.Count == 0) return;
        Logger.Info($"game {gameId}: " + string.Join(", ", rows.Select(r => $"{r.Player} {(r.Outcome == Left ? "left" : "came in")}")));
        if (!Program.Database.isEnabled) return;
        try
        {
            using var conn = new NpgsqlConnection(Database.ConnectionString);
            conn.Open();
            Exec(conn, "ALTER TABLE reports_otp ADD COLUMN IF NOT EXISTS post INTEGER");
            foreach (var (player, outcome, post) in rows)
            {
                Exec(conn, "INSERT INTO eashl_outcomes (game_id, user_id, outcome) VALUES (@g, @u, @o) ON CONFLICT DO NOTHING",
                    ("g", (decimal)gameId), ("u", (decimal)player), ("o", (short)outcome));
                // A leaver's line: the game counts for them (a loss) once it has a result, with
                // or without a report naming them. A report's own line for them is kept.
                if (outcome == Left && post >= 0)
                    Exec(conn, "INSERT INTO reports_otp (game_id, user_id, post) VALUES (@g, @u, @p) ON CONFLICT (game_id, user_id) DO NOTHING",
                        ("g", (decimal)gameId), ("u", (decimal)player), ("p", post));
            }
            Clubs.NoteEashlGame(gameId);
        }
        catch (Exception e)
        {
            Logger.Warn($"game {gameId}: outcomes not stored: {e.Message}");
        }
    }

    private static void Exec(NpgsqlConnection conn, string sql, params (string, object)[] args)
    {
        using var cmd = new NpgsqlCommand(sql, conn);
        foreach (var (name, value) in args) cmd.Parameters.AddWithValue(name, value);
        cmd.ExecuteNonQuery();
    }
}
