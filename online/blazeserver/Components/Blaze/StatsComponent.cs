using System.Text;
using Blaze3SDK;
using Blaze3SDK.Blaze.Stats;
using Blaze3SDK.Components;
using BlazeCommon;
using Tdf;

namespace Zamboni3.Components.Blaze;

internal class StatsComponent : StatsComponentBase.Server
{
    // Community > Leaderboards: one board, every account by Elo rating (the match
    // server's, the same as the website's), with its record.
    private const string Folder = "main";
    private const string Board = "RinkSide_Elo";
    private const int BoardId = 1;

    public override Task<KeyScopes> GetKeyScopesMapAsync(NullStruct request, BlazeRpcContext context)
    {
        return Task.FromResult(EashlStats.KeyScopes());
    }

    public override Task<StatGroupList> GetStatGroupListAsync(NullStruct request, BlazeRpcContext context)
    {
        return Task.FromResult(EashlStats.GroupList());
    }

    // EA SPORTS Hockey League's stat groups (StatPerformanceTracker, StatClubProgress, ...).
    public override Task<StatGroupResponse> GetStatGroupAsync(GetStatGroupRequest request, BlazeRpcContext context)
    {
        return Task.FromResult(EashlStats.Group(request.mName));
    }

    public override Task<NullStruct> GetStatsByGroupAsync(GetStatsByGroupRequest request, BlazeRpcContext context)
    {
        return GetStatsByGroupAsyncAsync(request, context);
    }

    // The values come as a notification after the (empty) answer.
    public override Task<NullStruct> GetStatsByGroupAsyncAsync(GetStatsByGroupRequest request, BlazeRpcContext context)
    {
        SignedIn(context);
        var connection = context.BlazeConnection;
        _ = Task.Run(async () =>
        {
            var values = await EashlStats.Values(request, connection);
            await Task.Delay(50);
            await NotifyGetStatsAsyncNotificationAsync(connection, values);
        });
        return Task.FromResult(new NullStruct());
    }

    // The per-player stats run database queries for every id asked: only for a signed-in player.
    private static void SignedIn(BlazeRpcContext context)
    {
        if (ServerManager.GetServerPlayerByConnectionId(context.Connection.ID) == null)
            throw new BlazeRpcException(Blaze3RpcError.ERR_AUTHENTICATION_REQUIRED);
    }

    // EASHL's club boards, in the "Club" folder: every club by all-time points, and by its Online
    // Season (division, then points). The EASHL Seasons hub's Leaderboards asks for its own folder:
    // the season board. A region's board (ClubRank_region_<name>) is the season one with the clubs
    // of that region.
    private const string ClubFolder = "Club";
    private const string ClubSeasonFolder = "ClubsSeasonalPlay";
    private const string ClubSeasonBoard = "ClubRankSeasonalLB";
    private const string RegionBoard = "ClubRank_region_";
    // The regions' board names by ClubSettings region, 1 first (guest sub_8313CD30).
    private static readonly string[] Regions =
    {
        "canada_west", "canada_prairies", "canada_central", "canada_east", "usa_west", "usa_southwest", "usa_midwest",
        "usa_southeast", "usa_northeast", "europe_west", "europe_east", "europe_south", "europe_north", "europe_central", "australia"
    };

    private static readonly string[] RegionNames =
    {
        "Canada West", "Canada Prairies", "Canada Central", "Canada East", "USA West", "USA Southwest", "USA Midwest",
        "USA Southeast", "USA Northeast", "Europe West", "Europe East", "Europe South", "Europe North", "Europe Central", "Australia"
    };

    // The clubs of a season board: all, or its region's.
    private static List<(Clubs.Standing Club, SportsSeasonsComponent.Record Season)> ClubSeasons(string board)
    {
        var all = SportsSeasonsComponent.ClubStandings();
        if (!board.StartsWith(RegionBoard)) return all;
        var region = Array.IndexOf(Regions, board[RegionBoard.Length..]) + 1;
        return all.Where(c => region > 0 && c.Club.Region == region).ToList();
    }

    // A season board's row after its rank and name: the board's player card reads cells by
    // position, as on the Elo board.
    private static string[] SeasonCells(SportsSeasonsComponent.Record season, int wins, int losses, int otl) => new[]
    {
        $"{wins}-{losses}-{otl}", $"Division {season.Division}", season.Points.ToString(), season.Wins.ToString(),
        season.Losses.ToString(), (season.Wins + season.Losses + season.OvertimeLosses).ToString()
    };

    private static List<StatDescSummary> SeasonColumns(string who) => new()
    {
        Column("rank", "#", "~rnk", 44), Column("name", who, "~nam", 160, "left"),
        Column("overall", "Overall", "~nam", 90), Column("division", "Division", "~nam", 110, "left"),
        Column("points", "PTS", width: 52), Column("wins", "W", width: 48), Column("losses", "L", width: 48),
        Column("games", "GP", width: 48)
    };

    // EASHL's season boards: HUT's columns, and what the season summary card shows of a club
    // (LeaderboardSeasonsCard's ID_ numbers; no playoffs here, so no cups: 7 and 8).
    private static List<StatDescSummary> ClubSeasonColumns() => SeasonColumns("Club").Select(c => c.mName switch
    {
        "name" => Card(c, 1), "wins" => Card(c, 2), "losses" => Card(c, 3), _ => c
    }).Concat(new[]
    {
        ("ties", 4), ("season", 5), ("leagues", 6), ("cupswon", 7), ("cupsentered", 8), ("titles", 9), ("promotions", 10),
        ("relegations", 11), ("best", 12), ("currentdivision", 13)
    }.Select(c => Hidden(c.Item1, "~num", c.Item2))).ToList();

    // Their cells: the HUT board's, then the summary card's own.
    private static string[] ClubSeasonCells(Clubs.Standing club, SportsSeasonsComponent.Record s) =>
        SeasonCells(s, club.Wins, club.Losses, club.Otl).Concat(new[]
        {
            // Before a first finished season the best division is the one they play in.
            s.OvertimeLosses, s.Season, s.LeaguesWon, 0, 0, s.Titles, s.Promotions, s.Relegations,
            s.BestDivision < 0 ? s.Division : s.BestDivision, 11 - s.Division
        }.Select(v => v.ToString())).ToArray();

    private static readonly string[] ClubBoards = { "ClubRankLB", "ClubRankSeasonalLB" };

    private static bool IsClubBoard(string? name) => name != null && (ClubBoards.Contains(name) || name.StartsWith(RegionBoard));

    // Hockey Ultimate Team's Online Seasons > Leaderboards asks for the "HUTSeasonalPlay"
    // folder: every HUT club by division, then season points (SportsSeasonsComponent.Standings).
    private const string HutFolder = "HUTSeasonalPlay";
    private const string HutBoard = "HUTSeasonRankLB";
    // The hub's Stats > Leaderboards asks for the "HUT" folder: the same board. Answered with
    // another folder's tree, the screen waited on its spinner for good.
    private const string HutStatsFolder = "HUT";

    private static bool IsHutFolder(string? name) => name == HutFolder || name == HutStatsFolder;

    // A leaderboard screen asks for its folder's tree, then for the default group (no board
    // name, id -1) and shows the board that answer names: the default is the board of the
    // folder this connection asked for last.
    private static readonly System.Collections.Concurrent.ConcurrentDictionary<long, string> LastFolder = new();

    // The club screens' player boards (ClubInviteLB: who asked to join): asked for by the
    // players' ids, each a row with their EASHL career, zeros for a new player.
    private static bool IsPlayerBoard(string? name) =>
        name != null && name.StartsWith("Club") && !IsClubBoard(name);

    private static async Task<Entry> PlayerEntry(long id)
    {
        var name = ServerManager.GetServerPlayerByUserId(id)?.UserIdentification.mName
                   ?? Clubs.MembersOf(new[] { id }).FirstOrDefault()?.Name
                   ?? Clubs.Messages("m.sender_id = @u", ("u", id)).FirstOrDefault()?.SenderName ?? id.ToString();
        long[] career = { 0, 0, 0, 0, 0 };
        try { career = await EashlStats.Career(id); }
        catch (Exception) { /* no reports yet */ }
        return new Entry(id, name, career[3].ToString(), career.Select(v => v.ToString()).ToArray());
    }

    // The tree comes as notifications after the (empty) answer: the folder, then its boards.
    public override Task<NullStruct> GetLeaderboardTreeAsyncAsync(GetLeaderboardTreeRequest request, BlazeRpcContext context)
    {
        var connection = context.BlazeConnection;
        LastFolder[context.Connection.ID] = request.mFolderName ?? "";
        if (request.mFolderName == ClubFolder)
        {
            _ = Task.Run(async () =>
            {
                await Task.Delay(50);
                foreach (var node in ClubTree()) await NotifyGetLeaderboardTreeNotificationAsync(connection, node);
            });
            return Task.FromResult(new NullStruct());
        }
        var (folder, boards, desc) = request.mFolderName switch
        {
            ClubSeasonFolder => (ClubSeasonFolder, new[] { ClubSeasonBoard }, new[] { "Online Seasons" }),
            HutFolder or HutStatsFolder => (request.mFolderName!, new[] { HutBoard }, new[] { "Online Seasons" }),
            _ => (Folder, new[] { Board }, new[] { "Elo rating" })
        };
        _ = Task.Run(async () =>
        {
            await Task.Delay(50);
            await NotifyGetLeaderboardTreeNotificationAsync(connection, new LeaderboardTreeNode
            {
                mNodeId = 1, mNodeName = folder, mRootName = folder, mShortDesc = "RinkSide",
                mFirstChild = 2, mNext2Last = (uint)(1 + boards.Length), mLastNode = false
            });
            for (var i = 0; i < boards.Length; ++i)
                await NotifyGetLeaderboardTreeNotificationAsync(connection, new LeaderboardTreeNode
                {
                    mNodeId = (uint)(2 + i), mNodeName = boards[i], mRootName = folder, mShortDesc = desc[i],
                    mFirstChild = 0, mNext2Last = 0, mLastNode = i == boards.Length - 1
                });
        });
        return Task.FromResult(new NullStruct());
    }

    // The "Club" folder: the club screens load a board by its place in the tree (guest
    // OSDK_LeaderboardAdaptor: LoadLeaderboard(board, index, variation)), the indices and variations
    // being the screen's two dropdowns. Board 0 is Club Standings', 1 Player Stats'; the scripts know
    // index 0 of the first as the season and 2 as the countries.
    private static List<LeaderboardTreeNode> ClubTree()
    {
        (string, string)[] Players(bool goalies) => PlayerBoards.Where(b => b.Goalies == goalies).Select(b => (b.Board, b.Name)).ToArray();
        var boards = new (string Name, (string Name, (string Board, string Name)[] Variations)[] Indices)[]
        {
            ("ClubStandings", new[]
            {
                ("Season", new[] { (ClubSeasonBoard, "This Season") }), ("All-Time", new[] { (ClubBoards[0], "All-Time") }),
                ("Region", Regions.Select((r, i) => (RegionBoard + r, RegionNames[i])).ToArray())
            }),
            ("PlayerStats", new[] { ("Skaters", Players(false)), ("Goalies", Players(true)) })
        };
        // Breadth first: a node's children are the ids from mFirstChild up to mNext2Last, not included
        // (the other folders' trees count it in: the game finds no board of theirs by its place and
        // asks for the default group, which their screens are answered by).
        var nodes = new List<LeaderboardTreeNode>();
        var next = 2u;
        void Add(string name, string desc, int children)
        {
            nodes.Add(new LeaderboardTreeNode
            {
                mNodeId = (uint)nodes.Count + 1, mNodeName = name, mRootName = ClubFolder, mShortDesc = desc,
                mFirstChild = children > 0 ? next : 0, mNext2Last = children > 0 ? next + (uint)children : 0, mLastNode = false
            });
            next += (uint)children;
        }
        Add(ClubFolder, "RinkSide", boards.Length);
        foreach (var b in boards) Add(b.Name, b.Name, b.Indices.Length);
        foreach (var i in boards.SelectMany(b => b.Indices)) Add(i.Name, i.Name, i.Variations.Length);
        foreach (var v in boards.SelectMany(b => b.Indices).SelectMany(i => i.Variations)) Add(v.Board, v.Name, 0);
        nodes[^1] = nodes[^1] with { mLastNode = true };
        return nodes;
    }

    // A Player Stats board: every pro with an EASHL game, by one of their totals.
    private record PlayerBoard(string Board, string Name, bool Goalies, Func<EashlStats.BoardPlayer, long> By);

    private static readonly PlayerBoard[] PlayerBoards =
    {
        new("ClubPlayerPointsLB", "Points", false, p => p.Goals + p.Assists), new("ClubPlayerGoalsLB", "Goals", false, p => p.Goals),
        new("ClubPlayerAssistsLB", "Assists", false, p => p.Assists), new("ClubPlayerWinsLB", "Wins", false, p => p.Wins),
        new("ClubGoalieWinsLB", "Wins", true, p => p.Wins), new("ClubGoalieSavesLB", "Save %", true, p => PerMille(p.Saves, p.ShotsAgainst)),
        new("ClubGoalieShutoutsLB", "Shutouts", true, p => p.Shutouts)
    };

    private static PlayerBoard? PlayerBoardOf(string? name) => PlayerBoards.FirstOrDefault(b => b.Board == name);

    // A save percentage in thousandths, rounded; 0 without a shot.
    private static long PerMille(long saves, long shots) => shots > 0 ? (2000 * saves + shots) / (2 * shots) : 0;

    // Everyone on the skaters' or the goalies' boards. Counting them all reads every report, so one
    // count is kept a minute; one at a time, and a failed one keeps the last list.
    private class Kept
    {
        public readonly SemaphoreSlim Gate = new(1, 1);
        public DateTime At;
        public List<EashlStats.BoardPlayer> List = new();
    }

    private static readonly Kept[] KeptPlayers = { new(), new() };

    private static async Task<List<EashlStats.BoardPlayer>> BoardPlayers(bool goalies)
    {
        var kept = KeptPlayers[goalies ? 1 : 0];
        await kept.Gate.WaitAsync();
        try
        {
            if (DateTime.UtcNow - kept.At < TimeSpan.FromSeconds(60)) return kept.List;
            try { kept.List = await EashlStats.BoardPlayers(goalies); }
            catch (Exception e) { NLog.LogManager.GetCurrentClassLogger().Warn($"player boards: {e.Message}"); }
            kept.At = DateTime.UtcNow;
            return kept.List;
        }
        finally { kept.Gate.Release(); }
    }

    // A Player Stats board's rows: by its total, then points (a goalie's wins), fewer games, the name.
    private static async Task<List<Entry>> PlayerEntries(PlayerBoard b) =>
        (await BoardPlayers(b.Goalies)).OrderByDescending(b.By).ThenByDescending(p => b.Goalies ? p.Wins : p.Goals + p.Assists)
        .ThenBy(p => p.Games).ThenBy(p => p.Name, StringComparer.Ordinal).Select(p => PlayerRow(b, p)).ToList();

    // Its cells, in PlayerColumns' order.
    private static Entry PlayerRow(PlayerBoard b, EashlStats.BoardPlayer p)
    {
        var sv = PerMille(p.Saves, p.ShotsAgainst);
        // Goals against a 60 minutes game, in hundredths, rounded.
        var gaa = p.Minutes > 0 ? (12000 * (p.ShotsAgainst - p.Saves) + p.Minutes) / (2 * p.Minutes) : 0;
        var cells = b.Goalies
            ? new[] { $"{p.Games}", $"{p.Wins}", $"{p.Losses}", $"{p.Otl}", sv >= 1000 ? "1.000" : $".{sv:D3}", $"{gaa / 100}.{gaa % 100:D2}", $"{p.Shutouts}" }
            : new[] { $"{p.Games}", $"{p.Goals}", $"{p.Assists}", $"{p.Goals + p.Assists}", $"{p.PlusMinus}", $"{p.Wins}" };
        // The lobby's player card in one line, where the pro's last name was (online/client/lobby/lobby_pictures.cpp).
        var line = $"{p.Wins}-{p.Losses}-{p.Otl}   LVL {EashlStats.Level(p.Xp).Number}";
        return new Entry(p.Id, p.Name, b.By(p).ToString(), cells.Concat(new[] { p.Club, p.Name, line })
            .Concat((p.Ratings ?? new long[4]).Select(v => v.ToString())).ToArray());
    }

    // A Player Stats board's columns, then the ones only its summary card shows (the Create-A-Pro
    // card, leaderboardCreatedCard's ENUM_ numbers).
    private static List<StatDescSummary> PlayerColumns(PlayerBoard b)
    {
        var columns = new List<StatDescSummary> { Column("rank", "#", "~rnk", 44), Card(Column("name", "Player", "~nam", 170, "left"), 2) };
        columns.AddRange(b.Goalies
            ? new[]
            {
                Column("games", "GP", width: 50), Card(Column("wins", "W", width: 50), 16), Card(Column("losses", "L", width: 50), 17),
                Card(Column("otl", "OTL", width: 50), 18), Card(Column("savepct", "SV%", "~nam"), 20), Card(Column("gaa", "GAA", "~nam"), 19),
                Card(Column("shutouts", "SO", width: 50), 21)
            }
            : new[]
            {
                Column("games", "GP", width: 54), Card(Column("goals", "G", width: 54), 13), Card(Column("assists", "A", width: 54), 14),
                Card(Column("points", "PTS", width: 58), 15), Column("plusminus", "+/-", width: 54), Card(Column("wins", "W", width: 54), 27)
            });
        columns.AddRange(new[]
        {
            Hidden("club", "~nam", 9), Hidden("firstname", "~nam", 22), Hidden("lastname", "~nam", 23), Hidden("overall", "~num", 12),
            Hidden("position", "~num", 24), Hidden("teamplay", "~num", 25), Hidden("stats", "~num", 26)
        });
        return columns;
    }

    // The same column, its value also the summary card's property.
    private static StatDescSummary Card(StatDescSummary column, int property) =>
        column with { mMetadata = $"{column.mMetadata}|0|0|0|{property}" };

    // A column only the summary card shows.
    private static StatDescSummary Hidden(string name, string kind, int property) =>
        Column(name, "", kind, 1) with { mMetadata = $"center|1|0|0|1|{property}" };

    // mKind is the column kind the game's leaderboard adaptor knows ("~num", "~nam", ...); mMetadata
    // is "alignment|width|link|entity link|hidden|property" (guest sub_82F49640: fields 0 to 5). A
    // summary card finds its values by the property number (Card), a hidden column being one only the
    // card shows (Hidden).
    private static StatDescSummary Column(string name, string desc, string kind = "~num", int width = 62,
                                          string align = "center") => new()
    {
        mName = name, mShortDesc = desc, mLongDesc = desc, mCategory = "RinkSide", mDefaultValue = "0",
        mFormat = "%d", mKind = kind, mMetadata = $"{align}|{width}", mType = 0
    };

    public override async Task<LeaderboardGroupResponse> GetLeaderboardGroupAsync(LeaderboardGroupRequest request, BlazeRpcContext context)
    {
        if (string.IsNullOrEmpty(request.mBoardName) && LastFolder.TryGetValue(context.Connection.ID, out var last))
            request.mBoardName = IsHutFolder(last) ? HutBoard : last == ClubSeasonFolder ? ClubSeasonBoard :
                last == ClubFolder ? ClubBoards[0] : request.mBoardName;
        if (IsClubBoard(request.mBoardName) && request.mBoardName != ClubBoards[0])
            return new LeaderboardGroupResponse
            {
                mBoardName = request.mBoardName, mName = "Online Seasons", mDesc = "EASHL Online Seasons", mMetadata = "",
                mStatName = "points", mAscending = false, mLeaderboardSize = ClubSeasons(request.mBoardName).Count,
                mEntityType = ClubsComponent.ClubType,
                mKeyScopeNameValueListMap = new SortedDictionary<string, ScopeValues>(),
                mStatKeyColumns = ClubSeasonColumns()
            };
        // A club's ranking reads its record from the columns named wins, losses and ties (guest
        // sub_82F48EF0), here and on the season boards.
        if (IsClubBoard(request.mBoardName))
            return new LeaderboardGroupResponse
            {
                mBoardName = request.mBoardName, mName = "Club rankings", mDesc = "Club rankings", mMetadata = "",
                mStatName = "points", mAscending = false, mLeaderboardSize = Clubs.Enabled ? (int)Clubs.Counts().Clubs : 0,
                mEntityType = ClubsComponent.ClubType,
                mKeyScopeNameValueListMap = new SortedDictionary<string, ScopeValues>(),
                mStatKeyColumns = new List<StatDescSummary>
                {
                    Column("rank", "#", "~rnk", 50), Column("name", "Club", "~nam", 200, "left"),
                    Column("points", "PTS"), Column("wins", "W"), Column("losses", "L"),
                    Column("ties", "OTL"), Column("games", "GP")
                }
            };
        if (request.mBoardName == HutBoard)
            return new LeaderboardGroupResponse
            {
                mBoardName = HutBoard, mName = "Online Seasons", mDesc = "HUT Online Seasons", mMetadata = "",
                mStatName = "points", mAscending = false, mLeaderboardSize = (await SportsSeasonsComponent.Standings()).Count,
                mEntityType = new BlazeObjectType(0x7802, 1),
                mKeyScopeNameValueListMap = new SortedDictionary<string, ScopeValues>(),
                mStatKeyColumns = SeasonColumns("Team")
            };
        if (PlayerBoardOf(request.mBoardName) is { } board)
            return new LeaderboardGroupResponse
            {
                mBoardName = board.Board, mName = board.Name, mDesc = "EASHL player stats", mMetadata = "",
                mStatName = "points", mAscending = false, mLeaderboardSize = (await BoardPlayers(board.Goalies)).Count,
                mEntityType = new BlazeObjectType(0x7802, 1),
                mKeyScopeNameValueListMap = new SortedDictionary<string, ScopeValues>(),
                mStatKeyColumns = PlayerColumns(board)
            };
        if (IsPlayerBoard(request.mBoardName))
            return new LeaderboardGroupResponse
            {
                mBoardName = request.mBoardName, mName = "Players", mDesc = "EASHL players", mMetadata = "",
                mStatName = "points", mAscending = false, mLeaderboardSize = 0,
                mEntityType = new BlazeObjectType(0x7802, 1),
                mKeyScopeNameValueListMap = new SortedDictionary<string, ScopeValues>(),
                mStatKeyColumns = new List<StatDescSummary>
                {
                    Column("rank", "#", "~rnk", 50), Column("name", "Player", "~nam", 200, "left"),
                    Column("games", "GP"), Column("goals", "G"), Column("assists", "A"),
                    Column("points", "PTS"), Column("plusminus", "+/-")
                }
            };
        var players = await MatchServerClient.Players();
        return new LeaderboardGroupResponse
        {
            mBoardName = Board, mName = "RinkSide Elo", mDesc = "Elo rating", mMetadata = "",
            mStatName = "rating", mAscending = false, mLeaderboardSize = players.Count,
            mEntityType = new BlazeObjectType(0x7802, 1),
            mKeyScopeNameValueListMap = new SortedDictionary<string, ScopeValues>(),
            mStatKeyColumns = new List<StatDescSummary>
            {
                // The board shows at most 8 columns: no draws (rare; on the website).
                Column("rank", "#", "~rnk", 44), Column("name", "Player", "~nam", 140, "left"),
                Column("status", "Status", "~nam", 130, "left"),
                Column("tier", "Rank", "~nam", 110, "left"),
                Column("rating", "Elo", width: 56), Column("wins", "W", width: 52), Column("losses", "L", width: 52),
                Column("games", "GP", width: 56)
            }
        };
    }

    // An online player's own id; otherwise a stable one made from the name.
    private static long EntityId(string name)
    {
        var online = ServerManager.GetServerPlayerByName(name);
        if (online != null) return online.UserIdentification.mBlazeId;
        uint hash = 2166136261;
        foreach (var b in Encoding.UTF8.GetBytes(name.ToLowerInvariant())) hash = (hash ^ b) * 16777619;
        return 0x0001_0000_0000_0000L | hash;
    }

    // A board's entries, best first: an entity, its name, its ranked stat and the other columns.
    private record Entry(long Id, string Name, string Ranked, string[] Stats);

    private static async Task<List<Entry>> Entries(string? board)
    {
        if (board == HutBoard)
            return (await SportsSeasonsComponent.Standings()).Select(c => new Entry(c.UserId, c.Name,
                c.Season.Points.ToString(), SeasonCells(c.Season, c.Wins, c.Losses, c.OvertimeLosses))).ToList();
        if (PlayerBoardOf(board) is { } players) return await PlayerEntries(players);
        if (IsClubBoard(board) && board != ClubBoards[0])
            return ClubSeasons(board!).Select(c => new Entry(c.Club.ClubId, c.Club.Name, c.Season.Points.ToString(),
                ClubSeasonCells(c.Club, c.Season))).ToList();
        if (IsClubBoard(board))
            return Clubs.Standings().Select(c => new Entry(c.ClubId, c.Name, c.Points.ToString(),
                new[] { c.Points, c.Wins, c.Losses, c.Otl, c.Games }.Select(v => v.ToString()).ToArray())).ToList();
        // The leaderboard's player card (shared/frontend/branding_assets.cpp, WithRankCard) reads the Elo
        // board's cells by position: rank, player, then these. Keep this order.
        // Status: what a signed-in player is doing now (Presence), else the match server's
        // (RinkSide open), else Offline.
        return (await MatchServerClient.Players()).Select(p => new Entry(EntityId(p.Name), p.Name, p.Rating.ToString(),
            new[] { Presence.StatusOf(p.Name) ?? p.Status ?? "Offline", p.Rank }
                .Concat(new[] { p.Rating, p.Wins, p.Losses, p.Games }.Select(v => v.ToString())).ToArray())).ToList();
    }

    private static LeaderboardStatValuesRow Row(Entry e, int rank) => new()
    {
        mEntityId = e.Id, mEntityName = e.Name, mRank = rank, mRankedStat = e.Ranked,
        mOtherStats = new[] { rank.ToString(), e.Name }.Concat(e.Stats).ToList(),
        mOtherRawStats = new List<StatRawValue>()
    };

    private static LeaderboardStatValues Rows(List<Entry> entries, int first, int count)
    {
        first = Math.Clamp(first, 0, entries.Count);
        count = Math.Clamp(count <= 0 ? 50 : count, 0, entries.Count - first);
        return new LeaderboardStatValues
        {
            mRows = entries.Skip(first).Take(count).Select((e, i) => Row(e, first + i + 1)).ToList()
        };
    }

    public override async Task<LeaderboardStatValues> GetLeaderboardAsync(LeaderboardStatsRequest request, BlazeRpcContext context)
    {
        // Ranks start at 1 (0 also means the top).
        return Rows(await Entries(request.mBoardName), Math.Max(0, request.mRankStart - 1), request.mCount);
    }

    public override async Task<LeaderboardStatValues> GetCenteredLeaderboardAsync(CenteredLeaderboardStatsRequest request, BlazeRpcContext context)
    {
        var entries = await Entries(request.mBoardName);
        var at = entries.FindIndex(e => e.Id == request.mCenter);
        // A player with no game on a Player Stats board has the row under everyone's, not the leader's.
        if (at < 0 && request.mCenter != 0 && PlayerBoardOf(request.mBoardName) is { } board)
        {
            var name = ServerManager.GetServerPlayerByUserId(request.mCenter)?.UserIdentification.mName ?? "";
            var me = PlayerRow(board, new EashlStats.BoardPlayer(request.mCenter, name, ""));
            return new LeaderboardStatValues { mRows = new List<LeaderboardStatValuesRow> { Row(me, entries.Count + 1) } };
        }
        // Nor has a club another region's leader's as its own.
        if (at < 0 && request.mBoardName?.StartsWith(RegionBoard) == true)
            return new LeaderboardStatValues { mRows = new List<LeaderboardStatValuesRow>() };
        if (at < 0) at = 0;
        var count = request.mCount <= 0 ? 10 : request.mCount;
        return Rows(entries, Math.Max(0, at - count / 2), count);
    }

    public override async Task<LeaderboardStatValues> GetFilteredLeaderboardAsync(FilteredLeaderboardStatsRequest request, BlazeRpcContext context)
    {
        if (IsPlayerBoard(request.mBoardName) && PlayerBoardOf(request.mBoardName) == null)
        {
            SignedIn(context);
            var rows = new List<LeaderboardStatValuesRow>();
            foreach (var id in (request.mListOfIds ?? new List<long>()).Take(EashlStats.MaxIds)) rows.Add(Row(await PlayerEntry(id), rows.Count + 1));
            return new LeaderboardStatValues { mRows = rows };
        }
        var entries = await Entries(request.mBoardName);
        var ids = request.mListOfIds?.ToHashSet() ?? new HashSet<long>();
        return new LeaderboardStatValues
        {
            mRows = entries.Select((e, i) => (e, i)).Where(x => ids.Contains(x.e.Id)).Select(x => Row(x.e, x.i + 1)).ToList()
        };
    }
}
