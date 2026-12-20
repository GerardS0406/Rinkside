# Goalie interference only on a goal (shared/gameplay/goalie_interference.cpp). Two CPU-vs-CPU Play Now games
# played 3 on 3 (NHL_3V3=1: every penalty that goes in the box is logged), each CPU goalie interference decided as
# a human's (NHL_TEST_GI_HUMAN=1: the offender's controller byte reads as a human's for that call, the only
# human/CPU difference in the decision):
#   control  NHL_TEST_GI_STOCK=1, the game's own decision: a "penalty now" call puts the offender in the box
#   fix      every call is held: no penalty without a goal
# Logs read: "[goalie interference] team <t> human offender (player <r>): <held until a goal|penalty now> (game: ...)",
# "[goalie interference] goal: held penalty type 13 called on team <t> ..." and "[3v3] penalty on team <t> ...".
#
# PASS: the control put a "penalty now" call in the box within 3 s, and the fix held at least one call the
# game would have penalized now, with no penalty on that team within 3 s of any held call (unless a goal called it).
# Artifacts: out\bench\<Tag>-control\, out\bench\<Tag>-fix\ (bench.log, shots) and out\bench\<Tag>-fix\goalie_interference.txt.
#
#   powershell -ExecutionPolicy Bypass -File tools\e2e\goalie_interference_test.ps1 -GameRoot <game> [-Exe <build>] [-Minutes 8]
param(
    [Parameter(Mandatory = $true)][string]$GameRoot,
    [string]$Exe = "out\build\win-amd64-vk-opt\nhllegacy.exe",
    [string]$Tag = "goalie-interference",
    [int]$Minutes = 8
)
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$stamp = '^\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+)\]'

# The pad is on neither team: A every 15 s only moves past intermission screens (they wait for it).
$moves = Join-Path $env:TEMP "goalie_interference_moves.txt"
Set-Content -Path $moves -Value @(1..($Minutes * 4) | ForEach-Object { "wait 15000"; "A" }) -Encoding ascii

function Play([string]$name, [string]$env) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "bench_playnow.ps1") `
        -GameRoot $GameRoot -Exe $Exe -Tag "$Tag-$name" -Classic -Seconds ($Minutes * 60) -PadMoves $moves -Env $env | Out-Null
    $log = Join-Path $repo "out\bench\$Tag-$name\bench.log"
    $r = [pscustomobject]@{ Calls = @(); Box = @(); Goals = @() }
    if (-not (Test-Path $log)) { return $r }
    foreach ($line in Get-Content $log) {
        if ($line -notmatch $stamp) { continue }
        $t = [datetime]::ParseExact($Matches[1], "yyyy-MM-dd HH:mm:ss.fff", $null)
        if ($line -match '\[goalie interference\] team (-?\d+) (human|CPU) offender \(player -?\d+\): (held until a goal|penalty now) \(game: ([^)]+)\)') {
            $r.Calls += [pscustomobject]@{ T = $t; Team = [int]$Matches[1]; Who = $Matches[2]; Now = $Matches[3]; Game = $Matches[4] }
        } elseif ($line -match '\[goalie interference\] goal: held penalty type (\d+) called on team (-?\d+)') {
            $r.Goals += [pscustomobject]@{ T = $t; Team = [int]$Matches[2] }
        } elseif ($line -match '\[3v3\] penalty on team (\d+) roster slot') {
            $r.Box += [pscustomobject]@{ T = $t; Team = [int]$Matches[1] }
        }
    }
    return $r
}
# A penalty in the call's team's box within 3 s of the call.
function Boxed($r, $call) {
    foreach ($b in $r.Box) { if ($b.Team -eq $call.Team -and $b.T -ge $call.T -and ($b.T - $call.T).TotalSeconds -le 3) { return $true } }
    return $false
}
# A goal called a held penalty on the call's team after the call.
function GoalCalled($r, $call) {
    foreach ($g in $r.Goals) { if ($g.Team -eq $call.Team -and $g.T -ge $call.T) { return $true } }
    return $false
}
function Describe($r, [string]$name) {
    $lines = @("$name : $($r.Calls.Count) goalie interference calls, $($r.Box.Count) penalties in the box, $($r.Goals.Count) held calls a goal called")
    foreach ($c in $r.Calls) {
        $lines += "  $($c.T.ToString('HH:mm:ss.fff')) team $($c.Team) $($c.Who): $($c.Now) (game: $($c.Game))$(if (Boxed $r $c) { ' -> in the box' })"
    }
    foreach ($g in $r.Goals) { $lines += "  $($g.T.ToString('HH:mm:ss.fff')) a goal called the held penalty on team $($g.Team)" }
    return $lines
}

$control = Play "control" "NHL_3V3=1,NHL_TEST_GI_HUMAN=1,NHL_TEST_GI_STOCK=1"
$fix = Play "fix" "NHL_3V3=1,NHL_TEST_GI_HUMAN=1"

$controlPenalized = @($control.Calls | Where-Object { $_.Who -eq 'human' -and $_.Now -eq 'penalty now' } | Where-Object { Boxed $control $_ })
$fixHeld = @($fix.Calls | Where-Object { $_.Who -eq 'human' -and $_.Game -eq 'penalty now' -and $_.Now -eq 'held until a goal' })
$fixBad = @($fix.Calls | Where-Object { (Boxed $fix $_) -and -not (GoalCalled $fix $_) })
$report = (Describe $control "control") + (Describe $fix "fix") + @(
    "control: human calls penalized at once and boxed: $($controlPenalized.Count)",
    "fix: human calls the game would have penalized, held: $($fixHeld.Count); held calls followed by a penalty with no goal: $($fixBad.Count)")
$ok = $controlPenalized.Count -gt 0 -and $fixHeld.Count -gt 0 -and $fixBad.Count -eq 0
$report += "result: $(if ($ok) { 'PASS' } else { 'FAIL' })"
$out = Join-Path $repo "out\bench\$Tag-fix\goalie_interference.txt"
New-Item -ItemType Directory -Force (Split-Path $out) | Out-Null
Set-Content -Path $out -Value $report
$report | ForEach-Object { Write-Host "[gi-test] $_" }
if (-not $ok) { exit 1 }
