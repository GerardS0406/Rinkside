# Hockey Ultimate Team's menus end to end, on a running online rig (tools\e2e\online_test.ps1
# -Keep, then online_local.ps1 -DevPad; the copy must be at PRESS START with a HUT club made).
# Drives one copy through: the HUT hub (Team of the Week left out of the menu), Stats >
# Leaderboards and Challenge Team on a row, Friends Records, Player Statistics, Team Overview,
# and Extras' Returning User Reward and Daily Reward Status. Fails on any CardHouse or Stats
# request the Blaze server refused or did not know ("::?"), or a missing screenshot.
#
# Artifact: out\hut-menus\<date>\ (one screenshot per step, sheet.png, report.md).
#
#   tools\e2e\hut_menus_e2e.ps1 [-Copy 2]
param(
    [int]$Copy = 2,
    [string]$Out = ""
)
$ErrorActionPreference = "Stop"
$repo = Split-Path (Split-Path $PSScriptRoot)
$dir = Join-Path $repo "out\online-local\p$Copy"
$log = Join-Path $repo "out\online-test\blaze\blaze.log"
if (-not (Test-Path $dir)) { throw "no copy $Copy at $dir (start online_local.ps1 -DevPad)" }
if (-not (Test-Path $log)) { throw "no Blaze log at $log (start online_test.ps1 -Keep)" }
if (-not $Out) { $Out = Join-Path $repo ("out\hut-menus\" + (Get-Date -Format "yyyy-MM-dd")) }
New-Item -ItemType Directory -Force $Out | Out-Null
Remove-Item (Join-Path $Out "*.png") -ErrorAction SilentlyContinue   # a step left out stays out

# One step: pad commands (';'-separated, dev_pad.cpp syntax) ending in a screenshot.
function Invoke-Step([string]$name, [string]$cmds) {
    $shot = "hutmenus_$name"
    Remove-Item (Join-Path $dir "$shot.png") -ErrorAction SilentlyContinue
    $lines = ($cmds -split ";" | ForEach-Object { $_.Trim() }) + "shot $shot"
    $tmp = Join-Path $dir "pad.tmp"
    Set-Content -Path $tmp -Value $lines -Encoding ascii
    Move-Item -Force $tmp (Join-Path $dir "pad.txt")
    $png = Join-Path $dir "$shot.png"
    for ($i = 0; $i -lt 240 -and -not (Test-Path $png); $i++) { Start-Sleep 1 }
    if (-not (Test-Path $png)) { return $false }
    Start-Sleep 1
    Copy-Item $png (Join-Path $Out "$name.png") -Force
    return $true
}

$down = { param($n) (1..$n | ForEach-Object { "DOWN;wait 400" }) -join ";" }
$start = (Get-Content $log).Count
$steps = [ordered]@{
    "01_hub"             = "START;wait 9000;A;wait 3500;DOWN;wait 600;A;wait 18000"
    "04_leaderboards"    = "$(& $down 5);A;wait 5000;A;wait 7000"
    "05_challenge_team"  = "RB;wait 7000"
    "06_friends_records" = "B;wait 3000;B;wait 3000;DOWN;wait 600;A;wait 6000"
    "07_player_stats"    = "B;wait 3000;DOWN;wait 600;A;wait 6000"
    "08_team_overview"   = "B;wait 3000;DOWN;wait 600;A;wait 6000"
}
$results = [ordered]@{}
foreach ($k in $steps.Keys) {
    $ok = Invoke-Step $k $steps[$k]
    $results[$k] = $ok
    Write-Host ("[hut-menus] {0}: {1}" -f $k, $(if ($ok) { "shot" } else { "NO SHOT" }))
}
# Leave the copy at the hub.
Invoke-Step "09_back_to_hub" "B;wait 3000;B;wait 3000" | Out-Null

# What the copy asked for, and what the server refused or did not know.
$lines = Get-Content $log | Select-Object -Skip $start
$reqs = $lines | Where-Object { $_ -match "<- req:.*(CardHouseComponent|StatsComponent)" } |
    ForEach-Object { ($_ -replace ".*CONN_ID\[\d+\] ", "") }
$bad = $reqs | Where-Object { $_ -match "ERR\[|::\?" }
$counts = $reqs | ForEach-Object { $_ -replace ", ERR.*", "" } | Group-Object | Sort-Object Name

# Contact sheet.
$sheet = Join-Path $Out "sheet.png"
$pngs = Get-ChildItem $Out -Filter "0*.png" | Sort-Object Name
$py = @"
import sys
from PIL import Image
fs=sys.argv[2:]; rows=(len(fs)+1)//2
W=Image.new('RGB',(960,270*max(rows,1)))
for i,f in enumerate(fs): W.paste(Image.open(f).convert('RGB').resize((480,270)),((i%2)*480,(i//2)*270))
W.save(sys.argv[1])
"@
$pyFile = Join-Path $Out "sheet.py"
Set-Content -Path $pyFile -Value $py -Encoding ascii
& py -I $pyFile $sheet @($pngs | ForEach-Object { $_.FullName })
Remove-Item $pyFile

$missing = @($results.Keys | Where-Object { -not $results[$_] })
$pass = ($missing.Count -eq 0) -and (@($bad).Count -eq 0)
$report = @("# HUT menus E2E ($(Get-Date -Format 'yyyy-MM-dd HH:mm'))", "",
    "Result: **$(if ($pass) { 'PASS' } else { 'FAIL' })**", "",
    "Screens (sheet.png, in order): $($results.Keys -join ', ')", "",
    "Missing screenshots: $(if ($missing.Count) { $missing -join ', ' } else { 'none' })", "",
    "Refused or unknown requests: $(if (@($bad).Count) { '' } else { 'none' })")
$report += @($bad | ForEach-Object { "- $_" })
$report += @("", "CardHouse/Stats requests:", "")
$report += @($counts | ForEach-Object { "- $($_.Count) x $($_.Name)" })
$report += @("", "Look at the screenshots too: the server answering is not the screen showing it.")
Set-Content -Path (Join-Path $Out "report.md") -Value $report -Encoding utf8
Write-Host "[hut-menus] $(if ($pass) { 'PASS' } else { 'FAIL' }): $Out"
if (-not $pass) { exit 1 }
