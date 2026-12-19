# Classic Broadcast overlays in a match (documentation/game/broadcast-overlays.md): one offline Play Now match on a light
# copy of the game root whose _mods has the merged overlays (tools/content/broadcast_merge.py --out), with forced
# events so every overlay gets its turn: goals (goal card, recap), a called minor (call banner, penalty bug), the
# period ends (intermission card), the match end (final). -Control runs the same match on the game root's own
# overlays, for side-by-side shots.
#
#   powershell -ExecutionPolicy Bypass -File tools\e2e\broadcast_check.ps1 -Exe <nhllegacy.exe> -GameRoot <game> `
#       -Merged out\broadcast\merged [-Seconds 240] [-Shots 40] [-Control]
#
# Checks (report.txt, PASS/FAIL each):
#   - the match reached live play, the game did not exit, no crash dump;
#   - the guest opened each served overlay at the merged file's size (or the startup patches' copy of it), so the
#     broadcast files are what the match used (NHL_LOG_ASSET_OPENS);
#   - the startup patches still went on top: the generated overlay_0 / overlay_27 exist, hold the broadcast code
#     (its strings) and the spectating tag (marker rsSpecPatched);
#   - the forced goals counted.
# Artifacts: out\broadcast\<tag>\ (report.txt, the game log, the shots play_NN.png, generated overlay sizes).
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$GameRoot,
    [string]$Merged = "",
    [int]$Seconds = 240,
    [int]$Shots = 40,
    [switch]$Control,
    [string]$Tag = ""
)
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
if (-not $Tag) { $Tag = $(if ($Control) { "control-" } else { "broadcast-" }) + (Get-Date -Format "yyyyMMdd-HHmmss") }
$out = Join-Path $repo "out\broadcast\$Tag"
# A run's game copy is junctions into the real game: take the links away first, never what they point at
# (Remove-Item -Recurse in Windows PowerShell 5.1 can follow a junction).
function Remove-LightCopy([string]$dir) {
    if (-not (Test-Path $dir)) { return }
    Get-ChildItem -Recurse -Force $dir -Attributes ReparsePoint -ErrorAction SilentlyContinue |
        Sort-Object { $_.FullName.Length } -Descending | ForEach-Object { [IO.Directory]::Delete($_.FullName, $false) }
    Remove-Item -Recurse -Force $dir
}
Remove-LightCopy (Join-Path $out "game")
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force $out | Out-Null
$report = Join-Path $out "report.txt"
function Say([string]$s) { Write-Host "[broadcast] $s"; Add-Content -Path $report -Value $s }
$fail = @()
function Check([string]$what, [bool]$ok, [string]$detail = "") {
    Say ("{0}: {1}{2}" -f $(if ($ok) { "PASS" } else { "FAIL" }), $what, $(if ($detail) { " ($detail)" } else { "" }))
    if (-not $ok) { $script:fail += $what }
}

# --- The game root: the real one, or a light copy whose _mods gets the merged files.
$GameRoot = (Resolve-Path $GameRoot).Path
$served = @{}   # rel -> size the game must open
if ($Control) {
    $game = $GameRoot
} else {
    if (-not $Merged) { throw "-Merged <folder> (tools/content/broadcast_merge.py --out) is needed without -Control" }
    $Merged = (Resolve-Path $Merged).Path
    $files = @(Get-ChildItem -Recurse -File $Merged | ForEach-Object { $_.FullName.Substring($Merged.Length + 1) })
    if ($files.Count -ne 17) { throw "expected the 17 merged files in $Merged, found $($files.Count)" }
    foreach ($f in $files) { $served[$f] = (Get-Item (Join-Path $Merged $f)).Length }
    $rooted = @($files | ForEach-Object { "_mods\$_" })   # their paths in the game root
    $game = Join-Path $out "game"
    # Folders without a merged file are junctions, files hard links; folders on a merged file's path are real.
    function Copy-Light([string]$from, [string]$to, [string]$rel) {
        New-Item -ItemType Directory -Force $to | Out-Null
        foreach ($e in Get-ChildItem -Force $from) {
            $r = if ($rel) { "$rel\$($e.Name)" } else { $e.Name }
            $dst = Join-Path $to $e.Name
            $hit = $rooted | Where-Object { $_ -eq $r -or $_.StartsWith("$r\") }
            if ($e.PSIsContainer) {
                if ($hit) { Copy-Light $e.FullName $dst $r } else { New-Item -ItemType Junction -Path $dst -Target $e.FullName | Out-Null }
            } elseif (-not $hit) {
                New-Item -ItemType HardLink -Path $dst -Target $e.FullName | Out-Null
            }
        }
    }
    Copy-Light $GameRoot $game ""
    foreach ($f in $files) {
        $dst = Join-Path $game "_mods\$f"
        # Never write through a link into the real game.
        for ($d = Split-Path $dst; $d.Length -gt $game.Length; $d = Split-Path $d) {
            if ((Test-Path $d) -and ((Get-Item -Force $d).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
                throw "refusing to write $f through the link $d (it points into $GameRoot)"
            }
        }
        New-Item -ItemType Directory -Force (Split-Path $dst) | Out-Null
        Copy-Item (Join-Path $Merged $f) $dst
    }
    Say "game root: light copy with $($files.Count) merged files in _mods"
}

# --- The match: Play Now CPU vs CPU, light settings (bench_playnow), events forced.
# Goals at 10 s and 30 s of live play, a minor at the stoppage after (then a power-play goal), the clock run out at
# 60 s (period ends, intermissions, final).
$envs = "NHL_LOG_ASSET_OPENS=1,NHL_TEST_EVENTS=600:goal:home;1800:goal:away;3600:end," +
        "NHL_3V3_TEST_PENALTIES=0g1,NHL_3V3_TEST_LIVE=1,NHL_3V3_TEST_GAP=600"
$benchTag = "broadcast-$Tag"
Say "bench: $Seconds s of play, $Shots shots, env $envs"
$env:NHL_MUTE = "1"
& powershell -ExecutionPolicy Bypass -File (Join-Path $repo "tools\e2e\bench_playnow.ps1") -GameRoot $game `
    -Exe $Exe -Classic -Seconds $Seconds -FpsCap 60 -Tag $benchTag -Env $envs -Shots $Shots
$benchExit = $LASTEXITCODE
$bench = Join-Path $repo "out\bench\$benchTag"
Get-ChildItem $bench -File | Where-Object { $_.Extension -in ".png", ".log", ".txt" } | Copy-Item -Destination $out
$log = Join-Path $bench "bench.log"
if (-not (Test-Path $log)) { Check "game log written" $false; Say "artifacts: $out"; exit 1 }

Check "bench reached gameplay and finished" ($benchExit -eq 0) "exit $benchExit"
Check "live play" ([bool](Select-String -Path $log -Pattern "draws/frame=\d{4}" -Quiet))
$crash = @(Get-ChildItem -Recurse -File $bench -Include *.dmp -ErrorAction SilentlyContinue)
Check "no crash dump" ($crash.Count -eq 0) ($crash | ForEach-Object Name) -join ", "
$goals = @(Select-String -Path $log -Pattern "\[test-events\].*goal by \w+ counted" | ForEach-Object { $_.Line -replace '^.*\[test-events\] ', '' })
$goals | ForEach-Object { Say "  $_" }
Check "forced goals counted" ($goals.Count -ge 2) "$($goals.Count)"
$penalties = @(Select-String -Path $log -Pattern "\[3v3\] test:" | ForEach-Object { $_.Line -replace '^.*\[3v3\] ', '' })
$penalties | ForEach-Object { Say "  $_" }

# --- What the match opened.
$opens = @{}
foreach ($m in Select-String -Path $log -Pattern "\[asset-open\] (fe\\ion\\game\\overlays\\overlay_\d+\.big|fe\\movies\\ntsc\\[^ ]+|rendering\\transition\\[^ ]+) \((\d+) bytes\)") {
    $opens[$m.Matches[0].Groups[1].Value] = [long]$m.Matches[0].Groups[2].Value
}
$opens.Keys | Sort-Object | ForEach-Object { Say ("  opened {0} ({1:N0} bytes)" -f $_, $opens[$_]) }
$generated = Join-Path $bench "cache\generated"
if (-not $Control) {
    foreach ($rel in $served.Keys | Sort-Object) {
        if (-not $opens.ContainsKey($rel)) { Say "  not opened in this match: $rel"; continue }
        $gen = Join-Path $generated $rel
        $want = @($served[$rel]); if (Test-Path $gen) { $want += (Get-Item $gen).Length }
        Check "$rel served from the broadcast files" ($want -contains $opens[$rel]) "opened $($opens[$rel]), merged $($served[$rel])"
    }
    $seen = @($served.Keys | Where-Object { $opens.ContainsKey($_) })
    Check "the match opened broadcast overlays" ($seen.Count -ge 4) "$($seen.Count) of $($served.Count)"
}

# --- Startup patches on top of the broadcast copies.
$py = Join-Path $out "generated_check.py"
@'
import pathlib, sys
sys.path.insert(0, sys.argv[2])
from broadcast_merge import entries
gen, control = pathlib.Path(sys.argv[1]), sys.argv[3] == "1"
marks = {"overlay_0.big": b"THIS GAME", "overlay_27.big": b"rsSO"}
for name, mark in marks.items():
    p = gen / "fe/ion/game/overlays" / name
    if not p.is_file():
        print(f"FAIL {name}: no generated copy"); continue
    e = entries(p.read_bytes())
    spec = any(b"rsSpecPatched" in v for v in e.values())
    has = mark in e["0"]
    ok = spec and (has != control)
    print(f"{'PASS' if ok else 'FAIL'} {name}: {p.stat().st_size} bytes, spectating tag {'yes' if spec else 'NO'}, broadcast code {'yes' if has else 'no'}")
'@ | Set-Content -Path $py -Encoding ascii
$lines = @(& py -I $py $generated (Join-Path $repo "tools\content") $(if ($Control) { "1" } else { "0" }))
foreach ($l in $lines) { Check ($l -replace '^(PASS|FAIL) ', 'generated ') ($l -like "PASS*") }
$warn = @(Select-String -Path $log -Pattern "\[(branding|spectate-ui)\].*(unavailable|unchanged|kept:|left stock)" | ForEach-Object Line)
$warn | Select-Object -First 10 | ForEach-Object { Say "  log: $_" }
Check "no branding / spectate patch left stock" ($warn.Count -eq 0) "$($warn.Count) lines"

if ($fail) { Say "FAILED: $($fail -join '; ')"; Say "artifacts: $out"; exit 1 }
Say "PASS: $out"
exit 0
