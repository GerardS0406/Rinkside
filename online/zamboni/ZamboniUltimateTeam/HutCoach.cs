using System.Collections.Concurrent;
using NLog;
using Npgsql;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam;

// A club's head coach (its active squad's manager card) boosts every one of its players: NHL
// Legacy shows a coach card but never applies it. fcc_headcoachcards.attribute is a mask of ten
// categories, the skater's (skating, shooting, hands, checking, defence) then the goalie's (high,
// low, quickness, positioning, rebound control), and amount packs ten 3-bit values: a category in
// the mask gets its value less 2 (-2 to +5), any other none, as the game reads its coach cards
// (sub_82F72A38). The coach adds them to each
// player card's training (TRNG) as the server sends it, so the card shows them and the game
// plays with them (online/client/hut/hut_boosts.cpp). The training stored with a card stays its own:
// HutCardFactory.CreateOrUpdateCard never writes list_training_cards back.
//
// A coach card itself is sent with what the game draws it from (sub_82F991C8): its picture's number
// as TMID (heads_staff_<n>), its name as STRD, the mask and the amount as STAT 0 and 1, and RARE.
// They are the card set's, filled in as a card is read (Fill), so cards made without them need no change.
public static class HutCoach
{
    private static readonly Logger Logger = LogManager.GetCurrentClassLogger();
    private const int Values = 10;
    private static readonly ConcurrentDictionary<long, int[]> Boosts = new();

    public record Coach(int Mask, int Amount, uint Picture, string FirstName, string LastName, byte Rare);

    // fcc_headcoachcards by card db id.
    public static IReadOnlyDictionary<uint, Coach> Cards { get; set; } = new Dictionary<uint, Coach>();

    // A head coach's card as the game draws it; any other card is left alone.
    public static void Fill(ref CardData card)
    {
        if (card.mCardSubTypeId != CardSubType.CARDHOUSE_CARD_TYPE_STAFF_HEADCOACH || !Cards.TryGetValue(card.mCardDbId, out var c)) return;
        card.mTeamId = c.Picture;
        card.mListStrings = new List<string> { c.FirstName, c.LastName };
        card.mListStats = new List<int> { c.Mask, c.Amount, 0, 0, 0, 0 };
        card.mRareFlag = c.Rare;
        card.mGrade = HutHelper.Grade(card.mRating, c.Rare);
    }

    // Reads the club's coach again: after a sign-in load or a squad change, and as its squad is loaded
    // (another player's club may not have signed in since this server started). squadId: the one of its
    // squads about to be made active, 0 for the active one.
    public static async Task Refresh(long userId, int squadId = 0)
    {
        await using var conn = new NpgsqlConnection(UltimateDatabase.ConnectionString);
        await conn.OpenAsync();
        await using var cmd = new NpgsqlCommand(
            "SELECT c.attribute, c.amount FROM hut_squad_info s LEFT JOIN hut_cards h ON h.card_id = s.manager AND h.user_id = s.user_id " +
            "LEFT JOIN fcc_headcoachcards c ON c.carddbid = h.db_id WHERE s.user_id = @u AND (s.active OR s.squad_id = @s) " +
            "ORDER BY s.squad_id = @s DESC, s.active DESC LIMIT 1", conn);
        cmd.Parameters.AddWithValue("u", userId);
        cmd.Parameters.AddWithValue("s", squadId);
        await using var reader = await cmd.ExecuteReaderAsync();
        var (mask, amount) = await reader.ReadAsync() && !reader.IsDBNull(0) ? (reader.GetInt32(0), reader.GetInt32(1)) : (0, 0);
        Boosts[userId] = Decode(mask, amount);
        Logger.Debug($"HUT coach of {userId}: {mask} {amount} -> {string.Join(',', Boosts[userId])}");
    }

    public static int[] Decode(int mask, int amount) =>
        Enumerable.Range(0, Values).Select(i => (mask >> i & 1) == 1 ? ((amount >> (3 * i)) & 7) - 2 : 0).ToArray();

    // A player card as sent: its own training plus its club's coach.
    public static void AddTo(ref CardData card, long userId)
    {
        if (card.mCardSubTypeId > CardSubType.CARDHOUSE_CARD_TYPE_PLAYER_GK) return;
        if (!Boosts.TryGetValue(userId, out var coach) || coach.All(v => v == 0)) return;
        var offset = card.mCardSubTypeId == CardSubType.CARDHOUSE_CARD_TYPE_PLAYER_GK ? HutHelper.TrainingSlots : 0;
        var own = card.mListTrainingCards ?? new List<int>();
        card.mListTrainingCards = Enumerable.Range(0, HutHelper.TrainingSlots)
            .Select(i => (i < own.Count ? own[i] : 0) + coach[offset + i]).ToList();
    }
}
