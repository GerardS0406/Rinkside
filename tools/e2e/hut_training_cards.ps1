# Training, captain and assistant captain cards in the game (online/rust/crates/blazeserver/src/hut/captain.rs, mod.rs
# fill_training). What could fail, each a check or a picture below:
#   - a card is sent a picture number the game has no picture or background for -> New Items hangs: the later steps' requests never come
#   - a card's picture or words are wrong                                       -> look at the pictures 05_* (every kind of card)
#   - the captain card is refused, gives nobody the C, or the server and the game disagree on the boost -> the database, the pictures
#   - a captain replaced or a third assistant is refused: the game's removeCard is not read as it sends it (its RCT was once
#     taken for ATYP, which a check written with the same wrong tag could not see) -> who has the letters in the database
#   - a player with more games than his career refuses every card (hut_career.cpp) -> every player of the club has: no letter is given
#   - training is applied but the player's card does not count it or say one game   -> the database, the picture 18_training_view
#   - the game cannot use a reply, or the server refuses a request              -> the game's log and process, Blaze's error log
# A throwaway PostgreSQL cluster, the local Rust servers and one light copy, whose new club is given one card of each kind.
#
#   powershell -ExecutionPolicy Bypass -File tools\e2e\hut_training_cards.ps1 -Out <empty dir> -GameRoot <game> -PgBin <dir>
# <Out>\summary.txt: PASS/FAIL per check; a picture of every step and the logs beside. About 7 minutes.
# -Hold: stops with the copy at HUT's hub and everything running, to look around by hand (pad.txt); -Drop ends it.
param(
    [Parameter(Mandatory = $true)][string]$Out,
    [string]$GameRoot,
    [string]$Exe = "out\build\win-amd64-vk-ffx\nhllegacy.exe",
    [string]$PgBin = $env:PG_BIN,
    [int]$PgPort = 55448,
    [switch]$Hold,
    [switch]$Drop
)
$ErrorActionPreference = "Stop"
$PgBin = & "$PSScriptRoot\..\tests\postgres_bin.ps1" -PgBin $PgBin
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$copy = Join-Path $repo "out\online-local\p1"
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$pg = Join-Path $Out "pg"
function Stop-Rig {
    Copy-Item (Join-Path $copy "nhllegacy_p1.log"), (Join-Path $repo "out\online-test\blaze\blaze.log") $Out -ErrorAction SilentlyContinue
    & (Join-Path $PSScriptRoot "online_test.ps1") -Stop *> $null
    if (Test-Path $pg) { & (Join-Path $PgBin "pg_ctl.exe") stop -D $pg -m immediate *> $null }
}
if ($Drop) { Stop-Rig; exit 0 }
$other = @(Get-Process nhllegacy -ErrorAction SilentlyContinue | Where-Object { $_.Path -notlike "$repo\*" })
if ($other) { throw "a game is open ($($other[0].Path)): close it first" }
$summary = Join-Path $Out "summary.txt"
Set-Content $summary "hut_training_cards.ps1 at $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), exe $Exe"
$failed = 0
function Say([string]$s) { Write-Host $s; Add-Content $summary $s }
function Check([string]$what, $pass) { if (-not $pass) { $script:failed++ }; Say ("{0} {1}" -f $(if ($pass) { "PASS" } else { "FAIL" }), $what) }
function Step([string]$name, [string]$keys) {
    $png = Join-Path $copy "$name.png"
    Remove-Item $png -ErrorAction SilentlyContinue
    Set-Content -Encoding ascii (Join-Path $copy "pad.tmp") (@($keys -split ";" | ForEach-Object { $_.Trim() }) + "shot $name")
    Move-Item -Force (Join-Path $copy "pad.tmp") (Join-Path $copy "pad.txt")
    for ($i = 0; $i -lt 200 -and -not (Test-Path $png); $i++) { Start-Sleep -Milliseconds 500 }
    if (-not (Test-Path $png)) { throw "no screenshot at $name" }
    Start-Sleep -Milliseconds 300
    Copy-Item $png (Join-Path $Out "$name.png")
}
function Sql([string]$sql) {
    $o = $sql | & (Join-Path $PgBin "psql.exe") -h 127.0.0.1 -p $PgPort -U postgres -d rinkside -v ON_ERROR_STOP=1 -tA -q
    if ($LASTEXITCODE) { throw "psql failed" }
    @($o)
}
function Letters { "$(Sql "SELECT COALESCE(string_agg(captaincy::text, '' ORDER BY captaincy), '') FROM hut_cards WHERE captaincy > 0")" }
# The players with this letter (1 the C, 2 an A), by card.
function Holder([int]$letter) { "$(Sql "SELECT COALESCE(string_agg(card_id::text, ' ' ORDER BY card_id), '') FROM hut_cards WHERE captaincy = $letter")" }
# One card of each kind into New Items: a goalie's and a skater's training of one attribute and of all, a position card,
# a Change Team card, a captain and an assistant, the first of its kind in the card set.
$give = @'
INSERT INTO hut_cards (user_id, attributes, state_id, db_id, formation_id, free, career_remaining, injury_games, injury_type, morale, owners,
    preferred_position_id, discard_price, rare_flag, rating, salary_cap, list_stats, sub_type, date_issued, team_id, list_training_cards,
    uses_remaining, deck_type)
  SELECT u.user_id, array_fill(t.amount, ARRAY[8]), 1, t.carddbid, 0, 0, 0, 0, 0, 0, 1, t.cardsubtype, 0, (t.cardsubtype >= 79)::int, 0, 0,
    ARRAY[0, 0, 0, t.amount, 0, 0], t.cardsubtype, 0, 0, '{}', 0, 6
  FROM (SELECT DISTINCT ON (cardsubtype) * FROM fcc_trainingcards ORDER BY cardsubtype, carddbid) t CROSS JOIN hut_squad_info u
  WHERE t.cardsubtype IN (55, 56, 57, 62, 71, 79, 80, 81);
'@
$more = @'
INSERT INTO hut_cards (user_id, attributes, state_id, db_id, formation_id, free, career_remaining, injury_games, injury_type, morale, owners,
    preferred_position_id, discard_price, rare_flag, rating, salary_cap, list_stats, sub_type, date_issued, team_id, list_training_cards,
    uses_remaining, deck_type)
  SELECT user_id, attributes, state_id, db_id, formation_id, free, career_remaining, injury_games, injury_type, morale, owners,
    preferred_position_id, discard_price, rare_flag, rating, salary_cap, list_stats, sub_type, date_issued, team_id, list_training_cards,
    uses_remaining, 7
  FROM hut_cards CROSS JOIN generate_series(1, 2) g WHERE sub_type = 80 OR (sub_type IN (57, 79) AND g = 1);
'@
try {
    if (Test-Path $pg) { throw "$pg exists: give an empty -Out" }
    & (Join-Path $PgBin "initdb.exe") -D $pg -U postgres -A trust -E UTF8 --no-sync *> (Join-Path $Out "initdb.log")
    Start-Process (Join-Path $PgBin "pg_ctl.exe") -WindowStyle Hidden -ArgumentList "start -D `"$pg`" -l `"$Out\pg.log`" -o `"-p $PgPort -h 127.0.0.1 -F`""
    for ($i = 0; $i -lt 60; $i++) { & (Join-Path $PgBin "pg_isready.exe") -h 127.0.0.1 -p $PgPort *> $null; if ($LASTEXITCODE -eq 0) { break }; Start-Sleep -Milliseconds 500 }
    & (Join-Path $PgBin "createdb.exe") -h 127.0.0.1 -p $PgPort -U postgres rinkside
    # A new profile: the presses below answer its first-launch questions.
    Remove-Item (Join-Path $copy "user") -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item (Join-Path $copy "nhllegacy_p1.log") -ErrorAction SilentlyContinue
    $env:RINKSIDE_SERVERS = "rust"; $env:NHL_TEST_LIGHT = "1"; $env:NHL_MUTE = "1"; $env:NHL_FULLSCREEN_MENU = "0"
    $env:RINKSIDE_RIG_ARGS = "--window_width 640 --window_height 360 --audio_mute"
    & (Join-Path $PSScriptRoot "online_test.ps1") -Keep -Exe $Exe -GameRoot $GameRoot -Count 1 `
        -Database "Host=127.0.0.1;Port=$PgPort;Username=postgres;Database=rinkside" *> (Join-Path $Out "start.log")
    Start-Sleep 25
    # PRESS START, the first launch's questions (level, gameplay, controls, favorite team, no tutorial), the main menu, HOCKEY ULTIMATE TEAM (six down), name the club, Yes, the starter pack, New Items' arena, the hub.
    Step "00_start" "START;wait 24000"
    Step "01_main" (((1..5 | ForEach-Object { "A;wait 6500" }) -join ";") + ";wait 4000")
    Step "02_hut" ((1..6 | ForEach-Object { "DOWN;wait 1000" }) + "A;wait 14000" -join ";")
    Step "03_club" "A;wait 6000;A;wait 3000;UP;wait 500;A;wait 14000"
    if ("$(Sql 'SELECT count(*) FROM hut_squad_info')" -ne "1") { throw "the club was not made (03_club.png)" }
    Step "04_hub" "A;wait 7000;Y;wait 4000;A;wait 6000"
    Sql $give | Out-Null
    Sql "UPDATE hut_cards SET career_remaining = 45, list_stats = '{200,0,0,0,0,0}' WHERE sub_type <= 5" | Out-Null
    # Out of HUT and in again (Play, Hockey Ultimate Team): New Items opens by itself, the arena first, then the cards by kind.
    Step "05_new_items" "B;wait 4000;UP;wait 500;A;wait 9000;A;wait 3000;DOWN;wait 800;A;wait 16000"
    # The first card pressed opens a tutorial: shut for good, then back to the row.
    Step "05_tutorial" "A;wait 8000;Y;wait 1500;B;wait 1500"
    $faces = "goalie_one", "goalie_all", "skater_one", "skater_all", "position", "captain", "assistant", "change_team"
    for ($i = 0; $i -lt $faces.Count; $i++) { Step "05_$($i + 1)_$($faces[$i])" "RIGHT;wait 1800" }
    if ($Hold) { Say "holding: $copy\pad.txt"; exit 0 }
    # The starter pack's training card, of any kind, makes room for a skater's; two more assistants and one more captain: all
    # straight into the Consumables pile (deck 7).
    Sql "DELETE FROM hut_cards WHERE deck_type = 7 AND sub_type BETWEEN 51 AND 62" | Out-Null
    Sql $more | Out-Null
    # From Change Team, the last: the assistant and the captain into the Consumables pile, where the assistants are first.
    Step "06_filed" "LEFT;wait 1500;A;wait 3000;A;wait 5000;LEFT;wait 1500;A;wait 2500;A;wait 5000"
    # Apply Consumable, on the first player of the roster. The pictures show the preview's +1 and +2.
    Step "07_assistant_preview" "RB;wait 3000;RB;wait 3000;RB;wait 3000;A;wait 4000;A;wait 5000"
    Step "08_assistant" "A;wait 5000"
    $first = Holder 2
    Check "the assistant card gives one player the A" ((Letters) -eq "2")
    Step "09_second_assistant" "A;wait 3000;A;wait 5000;RIGHT;wait 1500;A;wait 5000"
    Check "a second player gets an A too" ((Letters) -eq "22")
    # On the third player: the game asks whose A goes, and the first of the two is chosen.
    Step "10_third_assistant_asks" "A;wait 3000;A;wait 5000;RIGHT;wait 1000;RIGHT;wait 1500;A;wait 5000"
    Step "11_third_assistant" "A;wait 6000"
    Check "a third assistant takes the A of the one chosen" ((Letters) -eq "22" -and (Holder 2) -notmatch "\b$first\b")
    Step "12_captain_preview" "A;wait 3000;A;wait 5000;RIGHT;wait 1500"
    Step "13_captain" "A;wait 5000"
    $captain = Holder 1
    Check "a captain card on an assistant makes the A a C" ((Letters) -eq "12")
    # On the fourth player: the game asks to take the old captain's C.
    Step "14_captain_asks" "A;wait 3000;A;wait 5000;RIGHT;wait 1000;RIGHT;wait 1000;RIGHT;wait 1500;A;wait 4000"
    Step "15_new_captain" "A;wait 6000"
    Check "a new captain takes the old one's C" ((Letters) -eq "12" -and (Holder 1) -ne $captain)
    Check "every captain and assistant card is used up" ("$(Sql 'SELECT count(*) FROM hut_cards WHERE sub_type IN (79, 80)')" -eq "0")
    Step "16_roster" "LB;wait 2500;LB;wait 3500;RIGHT;wait 1000;RIGHT;wait 1000;RIGHT;wait 1500"
    # The skater's training card, the last one there, on the first player, then his card's Training view: 1 used, 1 game.
    Step "17_training" "RB;wait 2500;RB;wait 3500;A;wait 3000;A;wait 5000;A;wait 5000"
    Check "a training card counts as one on the player" ("$(Sql 'SELECT training_used FROM hut_cards WHERE cardinality(list_training_cards) > 0')" -eq "1")
    Step "18_training_view" "LB;wait 2500;LB;wait 4500;RX 32767 300;wait 2000;RX 32767 300;wait 2500"
    Check "the game runs on, without a fatal error" ((Get-Process nhllegacy -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$repo\*" }) -and
        -not (Select-String (Join-Path $copy "nhllegacy_p1.log") -Pattern "[FATAL]" -SimpleMatch))
    Check "the server did not fail on a request" (-not (Select-String (Join-Path $repo "out\online-test\blaze\blaze.err.log") -Pattern "panicked"))
} catch { $failed++; Say "FAIL $($_.Exception.Message)" } finally { if ($failed -or -not $Hold) { Stop-Rig } }
Say $(if ($failed) { "FAILED: $failed" } else { "ALL PASS" })
exit [int]($failed -gt 0)
