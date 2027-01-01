# NHL Moments Live

Play → NHL Moments Live uses two local lists. The 52 disc Moments stay in 2014–15. The second tile replaces 2015–16 with eight 2026–27 Moments, newest first. All eight work without a scenario service. The download prompt and its Y action are gone.

## Player locks

Both seasons offer **Sim To Next Shift** for skaters. To request a line change, press **B** for a forward or **X** for a defenseman during play. Give the skater time to reach the bench. Use **Y** to show or hide the bench panel. Press **B** on the panel to simulate until the next shift, **A** for Text Sim, or close the panel to watch. Goalies and team challenges keep their usual controls.

Set `lock` to the player's surname in a new Moment. The builder sets `isbeapro` for every locked player and enables line changes with `beaprobehaviour = 0` for skaters. Starting goalies keep `beaprobehaviour = 1`. Controller slots are local to a team, including slot zero. The game attributes use a home-first index across two 20-player rosters.

[The bench hooks](../../offline/moments/shifts.cpp) use the active Moment’s roster slot for the bench panel and simulation. They enable the native sim controls and use the live game snapshot without a career schedule. Only mode 66 with a skater slot qualifies. This includes the 11 classic skater locks, McDavid and future skater locks. Rebuild the client with [guest code generation](../build-and-sdk.md) after changing `nhllegacy_functions.toml`. Install both the client and the content changes.

## Play and redeem

Use the profile you play HUT on. On Mac, choose **Play Online** before starting Moments if you want to redeem them on your RinkSide account. Play Offline has a separate save. The challenge itself is single-player.

In both seasons a first win pays 100 on Rookie, 200 on Pro, 350 on All-Star or 500 on Superstar. Improving Rookie to Pro adds 100. Each Moment pays at most 500 across all difficulties. Repeating a win at the same or lower difficulty adds zero. Let the game autosave after exiting the match.

Press **X → Redeem Coins** on the main menu, or use **HUT → Extras → Redeem Coin Reward**. The new earnings appear under **Game Modes** on the breakdown. The original **NHL Moments Live** line is for separate scenario claims. Redeem before the Game Modes balance fills. Like other offline earnings, only the portion that fits enters the balance and the excess is lost.

[`offline/moments/rewards.cpp`](../../offline/moments/rewards.cpp) compares the best completed difficulty before and after the native completion routine (`sub_831D92A0`). It keeps medals and reward amounts, marks completed tiers accounted for and adds only the increase to the profile's capped balance. This applies to both seasons and does not pay past wins again. The [existing HUT redemption](../servers/zamboni-hut.md) sends that balance as `PLAY_OUTSIDE_HUT` (512). The servers still return zero for scenario rewards (4096). [PR #502](https://github.com/rinkside15/Rinkside/pull/502) added payout for the ordinary balance only.

## Build and verify

Use an extracted NHL Legacy game with the 2026–27 roster installed under `_mods`, a Puck Peak checkout and Python with Pillow 11.3 or newer. Run after the roster and localization steps and before building the roster pack.

```sh
python tools/content/moments.py --game "$GAME" --puckpeak "$PUCKPEAK"
python tools/e2e/check_moments.py "$GAME" > moments-inventory.json
```

The builder reads the original EB archives in `_compiled/scenario` and the installed exhibition database. It writes the second season's eight archives, merged manifest, hub and season labels into `_mods`. It updates the rewards in all 52 classic archives and the manifest. Only the 11 classic skater locks also get a new line change rule. Keep the original disc files untouched. The season labels retain each language's formatting. The new titles and stories are English in every language.

The 2026–27 tile uses [Connor McDavid artwork](../../shared/assets/branding/moments-2026-27.png) adapted with image generation from the RinkSide menu player at 12.2 seconds. The builder inserts a 356 × 428 PNG into the second tile and keeps the original NHL shield and frame. The 2014–15 tile uses a separate, unchanged texture.

To add a Moment, append a unique permanent ID in [`MOMENTS`](../../tools/content/moments.py). Keep IDs stable across releases because they key saved progress. Pick disc archives with matching **home** and **away** teams in those slots. Set the controlled side, seconds left in the third, and scoring plays up to that point in period / elapsed time / surname order. The historical scores and goal events are seeded. Other box score statistics and lines are approximations using the installed roster. Check the named skaters and starting goalie when updating rosters.

The inventory reads the installed archives and checks both seasons. For a gameplay check, start with a fresh profile, win *Fifty-One Seconds* as Toronto, exit to the menu, and capture a Game Modes balance of 100. Restart with that profile and win it again on Rookie, then on Pro. Expect 100, 100, 200 in the balance and matching `[moments]` entries in the game log. On a local HUT test server, redeem once and verify the club balance change and an empty balance on restart. See [the existing redemption rig](../../tools/e2e/hut_redeem_coins.ps1).

The inventory compares all classic overrides with the disc data and checks the lock and line change settings in each new archive. To test shifts, enable `NHL_APT_TRACE=1` and capture separate game logs for *Follow the Rebound* (McDavid, home forward) and *Avs Barrie the Hawks* (Barrie, away defense). Take a line change and choose **Sim To Next Shift** early in each period. Verify the correct club on the bench panel, a clock advance and control of the same skater on return. Capture the logs after returning to play. Check *One Is Enough* for Oettinger in goal and *Fifty-One Seconds* for normal team controls.

```sh
python tools/e2e/check_moments.py "$GAME" --shift-log mcdavid.log --shift-log barrie.log > moments-inventory.json
```

## Games behind the challenges

| ID | Moment | Game | Objective |
|---|---|---|---|
| 204 | Double Hintz | [Oct 22, WPG at DAL](https://www.nhl.com/news/winnipeg-jets-dallas-stars-game-recap-october-22-2026) | Come back from 2–1 down with Dallas |
| 205 | One Is Enough | [Nov 22, PIT at DAL](https://www.nhl.com/news/pittsburgh-penguins-dallas-stars-game-recap-november-22-2026) | Finish the shutout as Jake Oettinger |
| 206 | Fifty-One Seconds | [Nov 28, TOR at PIT](https://www.nhl.com/news/toronto-maple-leafs-pittsburgh-penguins-game-recap-november-28-2026) | Win with Toronto ahead 2–1 |
| 207 | Follow the Rebound | [Dec 1, BUF at EDM](https://www.nhl.com/news/live-updates-oilers-vs-sabres-12-01-26) | Score as Connor McDavid and win |
| 208 | Seventh Heaven | [Dec 5, COL at NYR](https://www.nhl.com/avalanche/news/game-recap-12-05-26) | Extend Colorado’s streak |
| 209 | Break the Streak | [Dec 15, NYR at NJ](https://www.nhl.com/news/new-york-rangers-new-jersey-devils-game-recap-december-15-2026) | Erase a two-goal deficit with New York |
| 210 | Four in Overtime | [Dec 18, MTL at BUF](https://www.nhl.com/news/buffalo-sabres-montreal-canadiens-recap-highlights-x7813) | Tie it late and win as Buffalo |
| 211 | Beat the Clock | [Dec 31, CAR at DET](https://www.nhl.com/scores/htmlreports/20262027/GS020643.HTM) | Break a 3–3 tie as Detroit |
