using Npgsql;
using ZamboniUltimateTeam.Structs;

namespace ZamboniUltimateTeam;

// The captain's C and the assistants' A: a captain card (sub type 79) or an assistant card (80) gives a player
// card its letter for good (hut_cards.captaincy, sent as CTCY: 0 none, 1 captain, 2 assistant). A club has one
// captain and at most two assistants, as the game counts them; a new captain takes the C from the old one.
//
// The game draws the letter but adds nothing for it (a category is ATTR + TRNG, sub_82FB2150), so the boost is
// added to TRNG as the card is sent, like the coach's (HutCoach): never stored with the training, which a game
// clears. A card with another club, or shown to one (a listing), has no letter.
public static class HutCaptain
{
    public const byte None = 0, Captain = 1, Assistant = 2;
    public const int MaxAssistants = 2;

    // What the letter adds to each category (fcc_trainingcards.amount of the two cards).
    public static int Boost(byte letter) => letter switch { Captain => 2, Assistant => 1, _ => 0 };

    public static void AddTo(ref CardData card)
    {
        var boost = Boost(card.mCaptaincy);
        if (boost == 0 || card.mCardSubTypeId > CardSubType.CARDHOUSE_CARD_TYPE_PLAYER_GK) return;
        var own = card.mListTrainingCards ?? new List<int>();
        card.mListTrainingCards = Enumerable.Range(0, HutHelper.TrainingSlots)
            .Select(i => (i < own.Count ? own[i] : 0) + boost).ToList();
    }

    // The consumable used on a player card, both the user's and neither up for trade: the ids of the cards whose
    // letter changed (the player's, and the old captain's), or none and nothing happens: he has that letter
    // already, there are two assistants, or it is no player card.
    public static async Task<List<long>> Give(long userId, long cardId, long consumableId, byte letter)
    {
        await using var conn = new NpgsqlConnection(UltimateDatabase.ConnectionString);
        await conn.OpenAsync();
        await using var tx = await conn.BeginTransactionAsync();
        // One at a time for a club: two at once could make a third assistant.
        await using (var turn = new NpgsqlCommand("SELECT 1 FROM hut_general_info WHERE user_id = @u FOR UPDATE", conn, tx))
        {
            turn.Parameters.AddWithValue("u", userId);
            await turn.ExecuteNonQueryAsync();
        }

        await using var cmd = new NpgsqlCommand(
            "WITH target AS (SELECT card_id FROM hut_cards WHERE card_id = @card AND user_id = @u " +
            "AND state_id <> 4 AND sub_type <= 5 AND captaincy <> @letter AND (@letter <> 2 OR " +
            "(SELECT count(*) FROM hut_cards a WHERE a.user_id = @u AND a.captaincy = 2) < @most) FOR UPDATE), " +
            "used AS (DELETE FROM hut_cards WHERE card_id = @consumable AND user_id = @u AND state_id <> 4 " +
            "AND EXISTS (SELECT 1 FROM target) RETURNING 1) " +
            "UPDATE hut_cards h SET captaincy = CASE WHEN h.card_id = @card THEN @letter ELSE 0 END " +
            "WHERE h.user_id = @u AND (h.card_id = @card OR (@letter = 1 AND h.captaincy = 1)) " +
            "AND EXISTS (SELECT 1 FROM used) RETURNING h.card_id", conn, tx);
        cmd.Parameters.AddWithValue("u", userId);
        cmd.Parameters.AddWithValue("card", cardId);
        cmd.Parameters.AddWithValue("consumable", consumableId);
        cmd.Parameters.AddWithValue("letter", (int)letter);
        cmd.Parameters.AddWithValue("most", MaxAssistants);
        var changed = new List<long>();
        await using (var reader = await cmd.ExecuteReaderAsync())
            while (await reader.ReadAsync())
                changed.Add(reader.GetInt64(0));
        await tx.CommitAsync();
        return changed;
    }

    // removeCard: the user's card without that letter (one that no longer has it is left as it is).
    public static async Task Take(long userId, long cardId, byte letter)
    {
        await using var conn = new NpgsqlConnection(UltimateDatabase.ConnectionString);
        await conn.OpenAsync();
        await using var cmd = new NpgsqlCommand(
            "UPDATE hut_cards SET captaincy = 0 WHERE card_id = @card AND user_id = @u AND captaincy = @letter", conn);
        cmd.Parameters.AddWithValue("u", userId);
        cmd.Parameters.AddWithValue("card", cardId);
        cmd.Parameters.AddWithValue("letter", (int)letter);
        await cmd.ExecuteNonQueryAsync();
    }
}
