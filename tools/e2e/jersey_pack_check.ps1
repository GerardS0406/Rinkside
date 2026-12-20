# The jersey pack (tools/content/jersey_pack.py) in the game: a light copy of -GameRoot whose _mods gets the merge's
# files (folders without one are junctions, files hard links, never written through), then Play Now's Select Jerseys
# surveyed for a home team (tools/e2e/hometown_remix_check.ps1: jersey_NN.png, -Pick N also plays the match in it).
# The installed game's _mods is listed before and after: the run fails if anything in it changed.
#
#   powershell -ExecutionPolicy Bypass -File tools\e2e\jersey_pack_check.ps1 -Exe <nhllegacy.exe> -GameRoot <game> `
#       -Merged out\jersey360\mods [-TeamSteps N] [-TeamKey RIGHT] [-Side RIGHT] [-Presses 20] [-Pick N] [-Tag t]
#
# Shots, the game log and report.txt land in out\jerseys\<tag>.
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$GameRoot,
    [Parameter(Mandatory = $true)][string]$Merged,
    [int]$TeamSteps = 0,
    [string]$TeamKey = "RIGHT",
    [string]$Side = "",
    [int]$Presses = 20,
    [int]$Pick = -1,
    [string]$Tag = ""
)
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
if (-not $Tag) { $Tag = Get-Date -Format "yyyyMMdd-HHmmss" }
$out = Join-Path $repo "out\jerseys\$Tag"
function Remove-LightCopy([string]$dir) {
    if (-not (Test-Path $dir)) { return }
    Get-ChildItem -Recurse -Force $dir -Attributes ReparsePoint -ErrorAction SilentlyContinue |
        Sort-Object { $_.FullName.Length } -Descending | ForEach-Object { [IO.Directory]::Delete($_.FullName, $false) }
    if (@(Get-ChildItem -Recurse -Force $dir -Attributes ReparsePoint -ErrorAction SilentlyContinue).Count) { throw "links left in $dir" }
    Remove-Item -Recurse -Force $dir
}
Remove-LightCopy (Join-Path $out "game")
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force $out | Out-Null
$report = Join-Path $out "report.txt"
function Say([string]$s) { Write-Host "[jerseys] $s"; Add-Content -Path $report -Value $s }

$GameRoot = (Resolve-Path $GameRoot).Path; $Merged = (Resolve-Path $Merged).Path
function Snap { Get-ChildItem -Recurse -File -Force (Join-Path $GameRoot "_mods") | ForEach-Object { "$($_.FullName)|$($_.Length)|$($_.LastWriteTimeUtc.Ticks)" } }
$before = Snap
$files = @(Get-ChildItem -Recurse -File $Merged | ForEach-Object { $_.FullName.Substring($Merged.Length + 1) })
$hit = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
foreach ($f in $files) { $r = "_mods\$f"; while ($r) { [void]$hit.Add($r); $r = Split-Path $r } }
$game = Join-Path $out "game"
function Copy-Light([string]$from, [string]$to, [string]$rel) {
    New-Item -ItemType Directory -Force $to | Out-Null
    foreach ($e in Get-ChildItem -Force $from) {
        $r = if ($rel) { "$rel\$($e.Name)" } else { $e.Name }
        $dst = Join-Path $to $e.Name
        if ($e.PSIsContainer) {
            if ($hit.Contains($r)) { Copy-Light $e.FullName $dst $r } else { New-Item -ItemType Junction -Path $dst -Target $e.FullName | Out-Null }
        } elseif (-not $hit.Contains($r)) {
            New-Item -ItemType HardLink -Path $dst -Target $e.FullName | Out-Null
        }
    }
}
Copy-Light $GameRoot $game ""
foreach ($f in $files) {
    $dst = Join-Path $game "_mods\$f"
    for ($d = Split-Path $dst; $d.Length -gt $game.Length; $d = Split-Path $d) {
        if ((Test-Path $d) -and ((Get-Item -Force $d).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "refusing to write $f through the link $d (it points into $GameRoot)"
        }
    }
    New-Item -ItemType Directory -Force (Split-Path $dst) | Out-Null
    Copy-Item (Join-Path $Merged $f) $dst
}
Say "game root: light copy with $($files.Count) merged files in _mods"

$inner = @("-ExecutionPolicy", "Bypass", "-File", (Join-Path $PSScriptRoot "hometown_remix_check.ps1"), "-Exe", $Exe,
           "-GameRoot", $game, "-Presses", $Presses, "-Pick", $Pick, "-TeamSteps", $TeamSteps, "-TeamKey", $TeamKey,
           "-Tag", "jerseys-$Tag")
if ($Side) { $inner += @("-Side", "`"$Side`"") }   # an empty argument would be dropped and shift the rest
& powershell @inner | Out-Host
$code = $LASTEXITCODE
$shots = Join-Path $repo "out\hometown\jerseys-$Tag"
if (Test-Path $shots) { Get-ChildItem $shots -File | Copy-Item -Destination $out }
Remove-LightCopy $game
$changed = @(Compare-Object $before (Snap)).Count
Say ("{0}: installed _mods unchanged ({1} files, {2} changed)" -f $(if ($changed) { "FAIL" } else { "PASS" }), $before.Count, $changed)
Say ("{0}: Select Jerseys survey (exit {1})" -f $(if ($code -eq 0) { "PASS" } else { "FAIL" }), $code)
Say "artifacts: $out"
if ($changed -or $code) { exit 1 }
