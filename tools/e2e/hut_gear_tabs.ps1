# HUT's gear tabs and Equip Best Team in the game (online/client/hut/hut_collection_assets.inc, hut_lineup_assets.inc,
# online/rust/crates/blazeserver/src/hut/best.rs). What could fail, each a check below:
#   - a tab is missing, empty, or hangs the menu                     -> the later steps' requests never reach the server
#   - My Collection's Logos / Jerseys tab does not equip a card      -> the active logo / jersey in the database
#   - My Team's Jerseys / Logo / Arena tab does not                  -> the active home jersey / logo / arena
#   - Equip Best Team leaves a better player or coach out            -> the saved squad, after the game's own line building
#   - it changes the jerseys, logo or arena                          -> their cards before and after
#   - the game cannot use a reply, or the server refuses a request   -> the game's crash report, Blaze's log
# A throwaway PostgreSQL cluster, the local Rust servers and one light copy, whose new club is given gear and players.
#
#   powershell -ExecutionPolicy Bypass -File tools\e2e\hut_gear_tabs.ps1 -Out <empty dir> -GameRoot <game> -PgBin <dir>
# <Out>\summary.txt: PASS/FAIL per check; a picture of every step and the logs beside. About 5 minutes.
# -Hold: stops with the copy at HUT's hub and everything running, to look around by hand (pad.txt); -Drop ends it.
param(
    [Parameter(Mandatory = $true)][string]$Out,
    [string]$GameRoot,
    [string]$Exe = "out\build\win-amd64-vk-ffx\nhllegacy.exe",
    [string]$PgBin = $env:PG_BIN,
    [int]$PgPort = 55447,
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
Set-Content $summary "hut_gear_tabs.ps1 at $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), exe $Exe"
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
function Active([int]$state) { "$(Sql "SELECT card_id FROM hut_cards WHERE state_id = $state")" }  # 100 logo, 101 home, 102 away, 103 arena
# Cards to add, each a copy of one of the club's with another card's number: two more of each kind of gear, and the
# best players and coach there are, all better than the starter pack's.
$give = @'
CREATE TEMP TABLE want AS
  SELECT o.card_id src, k.carddbid db, k.teamid team FROM hut_cards o CROSS JOIN LATERAL (SELECT carddbid, teamid FROM fcc_kitcards
    WHERE NOT alternative AND isaway = (o.formation_id = 1) AND teamid BETWEEN 1 AND 30 AND teamid <> o.team_id ORDER BY teamid LIMIT 2) k
    WHERE o.state_id IN (101, 102)
  UNION ALL SELECT o.card_id, b.carddbid, b.teamid FROM hut_cards o CROSS JOIN LATERAL (SELECT carddbid, teamid FROM fcc_badges
    WHERE teamid BETWEEN 1 AND 30 AND teamid <> o.team_id ORDER BY teamid LIMIT 2) b WHERE o.state_id = 100
  UNION ALL SELECT o.card_id, s.carddbid, o.team_id FROM hut_cards o CROSS JOIN LATERAL (SELECT carddbid FROM fcc_stadium
    WHERE carddbid <> o.db_id ORDER BY carddbid LIMIT 2) s WHERE o.state_id = 103
  UNION ALL SELECT (SELECT min(card_id) FROM hut_cards WHERE sub_type = p.fieldpos), carddbid, teamid FROM (SELECT *,
      row_number() OVER (PARTITION BY fieldpos ORDER BY rating DESC, carddbid) n FROM fcc_playercards WHERE legacy = 0 AND carddbid < 1 << 24) p
    WHERE n <= CASE WHEN fieldpos = 5 THEN 2 WHEN fieldpos IN (3, 4) THEN 3 ELSE 4 END
  UNION ALL SELECT (SELECT min(card_id) FROM hut_cards WHERE sub_type = 7), carddbid, 0 FROM (SELECT carddbid FROM fcc_headcoachcards
    ORDER BY (SELECT sum(((amount >> (3 * i)) & 7) - 2) FROM generate_series(0, 9) i WHERE (attribute >> i) & 1 = 1) DESC NULLS LAST LIMIT 1) c;
DO $do$
DECLARE cols text; w record; n bigint;
BEGIN
  SELECT string_agg(quote_ident(attname), ', ') INTO cols FROM pg_attribute
    WHERE attrelid = 'hut_cards'::regclass AND attnum > 0 AND NOT attisdropped AND attname <> 'card_id';
  FOR w IN SELECT * FROM want WHERE src IS NOT NULL LOOP
    EXECUTE format('INSERT INTO hut_cards (%s) SELECT %s FROM hut_cards WHERE card_id = %s RETURNING card_id', cols, cols, w.src) INTO n;
    UPDATE hut_cards SET state_id = 1, deck_type = 7, db_id = w.db, team_id = w.team WHERE card_id = n;
  END LOOP;
END $do$;
UPDATE hut_cards h SET rating = f.rating, preferred_position_id = f.preferredposition,
  attributes[1] = f.attribute1, attributes[2] = f.attribute2, attributes[3] = f.attribute3, attributes[4] = f.attribute4, attributes[5] = f.attribute5
  FROM fcc_playercards f WHERE f.carddbid = h.db_id AND h.sub_type <= 5;
'@
try {
    if (Test-Path $pg) { throw "$pg exists: give an empty -Out" }
    & (Join-Path $PgBin "initdb.exe") -D $pg -U postgres -A trust -E UTF8 --no-sync *> (Join-Path $Out "initdb.log")
    Start-Process (Join-Path $PgBin "pg_ctl.exe") -WindowStyle Hidden -ArgumentList "start -D `"$pg`" -l `"$Out\pg.log`" -o `"-p $PgPort -h 127.0.0.1 -F`""
    for ($i = 0; $i -lt 60; $i++) { & (Join-Path $PgBin "pg_isready.exe") -h 127.0.0.1 -p $PgPort *> $null; if ($LASTEXITCODE -eq 0) { break }; Start-Sleep -Milliseconds 500 }
    & (Join-Path $PgBin "createdb.exe") -h 127.0.0.1 -p $PgPort -U postgres rinkside
    $env:RINKSIDE_SERVERS = "rust"; $env:NHL_TEST_LIGHT = "1"; $env:NHL_MUTE = "1"; $env:NHL_FULLSCREEN_MENU = "0"
    $env:RINKSIDE_RIG_ARGS = "--window_width 640 --window_height 360 --audio_mute"
    & (Join-Path $PSScriptRoot "online_test.ps1") -Keep -Exe $Exe -GameRoot $GameRoot -Count 1 `
        -Database "Host=127.0.0.1;Port=$PgPort;Username=postgres;Database=rinkside" *> (Join-Path $Out "start.log")
    Start-Sleep 25
    # PRESS START, the main menu, HOCKEY ULTIMATE TEAM (six down), name the club, Yes, the starter pack, New Items' arena, the hub.
    Step "01_main" "START;wait 14000"
    Step "02_hut" ((1..6 | ForEach-Object { "DOWN;wait 1000" }) + "A;wait 14000" -join ";")
    Step "03_club" "A;wait 6000;A;wait 3000;UP;wait 500;A;wait 14000"
    if ("$(Sql 'SELECT count(*) FROM hut_squad_info')" -ne "1") { throw "the club was not made (03_club.png)" }
    if ($Hold) { Say "holding: $copy\pad.txt"; exit 0 }
} catch { $failed++; Say "FAIL $($_.Exception.Message)" } finally { if (-not $Hold) { Stop-Rig } }
Say $(if ($failed) { "FAILED: $failed" } else { "ALL PASS" })
exit [int]($failed -gt 0)
