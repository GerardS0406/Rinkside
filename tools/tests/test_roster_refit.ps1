# End to end: a roster saved on earlier content loads again after a roster pack grew a table's room
# (offline/rosters/roster_upgrade.h IsOtherRoom / RefitRoster; 0.33.12's jerseys made every older roster save "damaged").
#   1. boots on -OldGameRoot (the content before, e.g. the 0.33.11 roster pack), signs a profile in, installs a roster
#      save (default tools/content/data/player_gear.SYS-DATA) and boots again: the game's own passes put it on that
#      content's layout, so the save is one that content's game wrote (checked: it loads there)
#   2. boots on -GameRoot (the new content) with NHL_ROSTER_UPGRADE_DUMP and checks the log ("saved with other
#      content, upgraded", then the sign-in loads it at the new size, no "left as it is"), the original in
#      roster-backups, and tools/content/verify_roster_refit.py on the dumps
#   3. boots once more: loaded as it is, nothing rewritten
# Writes out\test-roster-refit\results.log and shots\ (look at refit-*.png: no "damaged" popup).
# Each content folder needs a 32-team roster (_mods\db\teams32.txt). Runs its own light copy beside any open game.
param([Parameter(Mandatory)][string]$Exe,
      [Parameter(Mandatory)][string]$GameRoot,
      [Parameter(Mandatory)][string]$OldGameRoot,
      [Parameter(Mandatory)][string]$PuckPeak,
      [string]$Save = '',
      [int]$BootSeconds = 40)
$ErrorActionPreference = 'Stop'
if (!$Save) { $Save = Join-Path $PSScriptRoot '..\content\data\player_gear.SYS-DATA' }
foreach ($g in $GameRoot, $OldGameRoot) { if (!(Test-Path (Join-Path $g '_mods\db\teams32.txt'))) { throw "$g has no 32-team roster" } }
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$out = Join-Path $repo 'out\test-roster-refit'
$work = Join-Path ([System.IO.Path]::GetTempPath()) ('rinkside-roster-refit-' + [guid]::NewGuid().ToString('N'))
$run = Join-Path $work 'run'; $user = Join-Path $work 'user'; $dump = Join-Path $work 'dump'; $shots = Join-Path $out 'shots'
New-Item -ItemType Directory -Force $run, $user, $dump, $shots | Out-Null
Get-ChildItem $shots -File | Remove-Item -Force
$results = Join-Path $out 'results.log'
"test_roster_refit $(Get-Date -Format s) save $(Split-Path $Save -Leaf)" | Set-Content $results
$failures = 0
function Check([bool]$ok, [string]$what) {
    $line = if ($ok) { "ok   $what" } else { $script:failures++; "FAIL $what" }
    Write-Host $line; Add-Content $results $line
}
Get-ChildItem (Split-Path $Exe) -Filter '*.dll' | Copy-Item -Destination $run
Copy-Item $Exe $run
'0' | Set-Content (Join-Path $user 'language.txt') -NoNewline
@('display_mode=0', 'fullscreen=0', 'window_width=640', 'window_height=360', 'render_1080p=0', 'supersampling=1',
  'anisotropic=0', 'fxaa=0', 'shadow_filter_linear=0', 'ffx_effect=bilinear', 'fps_cap=0') |
    Set-Content (Join-Path $run 'nhl_enhancements.ini') -Encoding ascii

# Boots on content folder $game, presses START until a profile signs in, a shot every 5 s; returns that run's log text.
function Boot([string]$tag, [string]$game, [int]$seconds) {
    $link = Join-Path $run 'game'
    if (Test-Path $link) { (Get-Item $link).Delete() }
    New-Item -ItemType Junction -Path $link -Target $game | Out-Null
    $pad = Join-Path $work "$tag.pad"
    $lines = @("wait $($BootSeconds * 1000)") + (1..4 | ForEach-Object { 'START 200'; 'wait 3000' })
    for ($i = 1; $i -le [int]($seconds / 5); $i++) { $lines += 'wait 5000'; $lines += "shot $tag-$('{0:D2}' -f $i)" }
    $lines | Set-Content $pad
    $env:NHL_DEV_PAD = $pad
    $env:NHL_ROSTER_UPGRADE_DUMP = $dump
    Get-ChildItem $dump -File -ErrorAction SilentlyContinue | Remove-Item -Force
    $p = Start-Process (Join-Path $run 'nhllegacy.exe') -ArgumentList '--user_data_root', "`"$user`"" -WorkingDirectory $run -PassThru
    Start-Sleep -Seconds ($BootSeconds + 15 + $seconds)
    if (!$p.HasExited) { taskkill /T /F /PID $p.Id | Out-Null }
    Start-Sleep 2
    Get-ChildItem $work -Filter "$tag-*.png" | Move-Item -Destination $shots -Force
    $log = (Get-ChildItem (Join-Path $run 'logs') | Sort-Object LastWriteTime | Select-Object -Last 1).FullName
    Copy-Item $log (Join-Path $out "$tag.log") -Force
    return (Get-Content $log -Raw)
}
function SaveFile {
    Get-ChildItem $user -Recurse -File -Filter 'ROSTER *' | Where-Object { $_.FullName -match '\\454109EC\\00000001\\' } | Select-Object -First 1
}

try {
    $null = Boot 'profile' $OldGameRoot 10
    $profile = Get-ChildItem $user -Directory | Where-Object { $_.Name -match '^[0-9A-F]{16}$' } | Select-Object -First 1
    Check ($null -ne $profile) "a profile signed in ($($profile.Name))"
    & py -3 -I (Join-Path $PSScriptRoot '../content/roster_xbox.py') install $Save $user --name RefitRoster | Out-Null
    Check ($null -ne (SaveFile)) "the roster save installed ($((SaveFile).Length) bytes)"

    $text = Boot 'old' $OldGameRoot 10
    $oldSize = (SaveFile).Length
    Check ($text -match "\[roster\] a roster save loaded \($($oldSize - 44) bytes") "old content: the save is that content's ($oldSize bytes) and loads"

    $text = Boot 'refit' $GameRoot 30
    $m = [regex]::Match($text, '\[roster\] (ROSTER \d+): saved with other content, upgraded \((\d+) -> (\d+) bytes; ([^;]+);')
    Check $m.Success "new content: refitted at boot ($($m.Groups[2].Value) -> $($m.Groups[3].Value) bytes; $($m.Groups[4].Value))"
    $newSize = (SaveFile).Length
    Check ($newSize -ne $oldSize -and $text -match "\[roster\] a roster save loaded \($($newSize - 44) bytes") "new content: the sign-in loaded it ($newSize bytes)"
    Check ($text -notmatch 'left as it is|could not be upgraded|could not be compressed|could not be written') "log: no refit failure"
    Check (Test-Path (Join-Path $user "roster-backups\$($profile.Name)\$($m.Groups[1].Value)")) "the original is kept"
    $name = $m.Groups[1].Value
    & py -3 -I (Join-Path $PSScriptRoot '../content/verify_roster_refit.py') $PuckPeak (Join-Path $dump "$name.old.db") `
        (Join-Path $dump "$name.upgraded.db") (Join-Path $dump 'loaded.db') (Join-Path $dump 'current.db') 2>&1 |
        ForEach-Object { Add-Content $results "  $_"; Write-Host "  $_"; if ("$_" -match '^FAIL') { $script:failures++ } }
    Check ($LASTEXITCODE -eq 0) "verify_roster_refit.py"

    $text = Boot 'again' $GameRoot 10
    Check ($text -notmatch '\[roster\] ROSTER|\[pwhl\] ROSTER' -and $text -match 'a roster save loaded' -and (SaveFile).Length -eq $newSize) "next boot: loaded as it is, nothing rewritten"
}
finally {
    Remove-Item Env:NHL_DEV_PAD, Env:NHL_ROSTER_UPGRADE_DUMP -ErrorAction SilentlyContinue
    Get-Process nhllegacy -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$run*" } | Stop-Process -Force
    if ($env:RINKSIDE_KEEP_TEST) { Write-Host "kept $work" } else {
        $link = Join-Path $run 'game'
        if (Test-Path $link) { (Get-Item $link).Delete() }   # the junction only, not the game folder
        Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
    }
}
Add-Content $results $(if ($failures) { "$failures checks failed" } else { 'all passed' })
if ($failures) { throw "$failures checks failed (see $results)" }
Write-Host "all passed ($results; look at shots\refit-*.png: no 'damaged' popup)"
