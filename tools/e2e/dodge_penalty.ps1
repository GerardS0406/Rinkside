# Leaving a searched online game before its puck drop costs something (online/client/match/dodge.cpp,
# online/rust/crates/blazeserver/src/components/dodge.rs), with two real game copies, the local servers and a throwaway
# PostgreSQL cluster. Player1 searches first and is shown what a dodge will cost; they are matched, both are shown what leaving costs, and Player1 backs out of the lobby.
#   -Mode hut     Player1 loses 1,000 coins, Player2 none.
#   -Mode ranked  Player1's next ranked search is refused and it is shown the time left.
#
#   powershell -ExecutionPolicy Bypass -File tools\e2e\dodge_penalty.ps1 -Mode hut -Out <dir> -GameRoot <game> -PgBin <dir>
# <Out>\summary.txt: PASS/FAIL per check; screenshots of both windows and logs beside. About 3 minutes.
param(
    [Parameter(Mandatory = $true)][ValidateSet("hut", "ranked")][string]$Mode,
    [Parameter(Mandatory = $true)][string]$Out,
    [Parameter(Mandatory = $true)][string]$GameRoot,
    [string]$Exe = "out\build\win-amd64-vk-opt\nhllegacy.exe",
    [string]$PgBin = $env:PG_BIN,
    [int]$PgPort = 55449,
    [string]$Lock = "default"
)
$ErrorActionPreference = "Stop"
if ($Lock -eq "default") { $Lock = & "$PSScriptRoot\rig\default_lock.ps1" }   # not in param(): empty $PSScriptRoot there under -File
$PgBin = & "$PSScriptRoot\..\tests\postgres_bin.ps1" -PgBin $PgBin
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$ol = Join-Path $repo "out\online-local"
$blazeLog = Join-Path $repo "out\online-test\blaze\blaze.log"
# One rig has game windows up at a time (testing-and-rigs.md, "The game-run lock").
if ($Lock) {
    New-Item -ItemType Directory -Force (Split-Path $Lock) | Out-Null
    $lockEnd = (Get-Date).AddHours(2)
    while ($true) {
        try { New-Item -ItemType File $Lock -ErrorAction Stop | Out-Null; break }
        catch {
            if ((Get-Date) -gt $lockEnd) { throw "lock $Lock held for 2 h (delete it if no rig runs)" }
            Write-Host "waiting for $Lock"; Start-Sleep -Seconds 15
        }
    }
}
try {
$other = @(Get-Process nhllegacy -ErrorAction SilentlyContinue | Where-Object { $_.Path -notlike "$repo\*" })
if ($other) { throw "a game is open ($($other[0].Path)): close it first" }
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$summary = Join-Path $Out "summary.txt"
Set-Content $summary "dodge_penalty.ps1 -Mode $Mode at $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), exe $Exe"
$failed = 0
function Say([string]$s) { Write-Host $s; Add-Content $summary $s }
function Check([string]$what, $pass) { if (-not $pass) { $script:failed++ }; Say ("{0} {1}" -f $(if ($pass) { "PASS" } else { "FAIL" }), $what) }
function ReadShared([string]$path) {
    if (-not (Test-Path $path)) { return "" }
    $fs = [IO.File]::Open($path, "Open", "Read", "ReadWrite, Delete")
    try { (New-Object IO.StreamReader $fs).ReadToEnd() } finally { $fs.Dispose() }
}
function LogText([int]$n) { ReadShared (Join-Path $ol "p$n\nhllegacy_p$n.log") }
function Send([int]$n, [string[]]$cmds) {
    Set-Content -Encoding ascii (Join-Path $ol "p$n\pad.tmp") $cmds
    # The game may take pad.txt away at the very same moment: try again.
    for ($try = 1; ; $try++) {
        try { Move-Item -Force (Join-Path $ol "p$n\pad.tmp") (Join-Path $ol "p$n\pad.txt"); return }
        catch { if ($try -ge 20) { throw }; Start-Sleep -Milliseconds 100 }
    }
}
# The same pad commands to both copies (or one each), then a screenshot of both.
function Step([string]$name, [string]$one, [string]$two = $one) {
    foreach ($n in 1, 2) {
        Remove-Item (Join-Path $ol "p$n\$name.png") -ErrorAction SilentlyContinue
        Send $n (@($(if ($n -eq 1) { $one } else { $two }) -split ";" | ForEach-Object { $_.Trim() }) + "shot $name")
    }
    foreach ($n in 1, 2) {
        $png = Join-Path $ol "p$n\$name.png"
        for ($i = 0; $i -lt 200 -and -not (Test-Path $png); $i++) { Start-Sleep -Milliseconds 500 }
        if (-not (Test-Path $png)) { throw "copy $n took no screenshot at $name" }
        Start-Sleep -Milliseconds 300
        Copy-Item $png (Join-Path $Out "${name}_p$n.png")
    }
}
function WaitLog([scriptblock]$text, [string]$pattern, [int]$seconds) {
    for ($i = 0; $i -lt $seconds; $i++) { if ((& $text) -match $pattern) { return $true }; Start-Sleep 1 }
    return $false
}
# The window as the player sees it: the pad's "shot" leaves out what RinkSide draws over the game.
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class RsWin {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
}
"@
[RsWin]::SetProcessDPIAware() | Out-Null
function WindowShot([int]$n, [string]$name) {
    $p = Get-CimInstance Win32_Process -Filter "Name='nhllegacy.exe'" | Where-Object { $_.CommandLine -like "*online-local\p$n\user*" } | Select-Object -First 1
    if (-not $p) { return }
    $h = (Get-Process -Id $p.ProcessId).MainWindowHandle
    $r = New-Object RsWin+RECT
    if (-not [RsWin]::GetClientRect($h, [ref]$r) -or $r.R -le 0) { return }
    $bmp = New-Object Drawing.Bitmap $r.R, $r.B
    $g = [Drawing.Graphics]::FromImage($bmp)
    $dc = $g.GetHdc()
    [RsWin]::PrintWindow($h, $dc, 3) | Out-Null
    $g.ReleaseHdc($dc); $g.Dispose()
    $bmp.Save((Join-Path $Out "${name}_p$n.png")); $bmp.Dispose()
}
function Sql([string]$sql) {
    $o = $sql | & (Join-Path $PgBin "psql.exe") -h 127.0.0.1 -p $PgPort -U postgres -d rinkside -v ON_ERROR_STOP=1 -tA -q
    if ($LASTEXITCODE) { throw "psql failed" }
    @($o)
}
function Coins([int]$n) { [int]"$(Sql "SELECT g.pucks FROM hut_general_info g JOIN known_users u ON u.blaze_id = g.user_id WHERE u.name = 'Player$n'")" }
$pg = Join-Path $Out "pg"
$pgStarted = $false
try {
    if (Test-Path $pg) { throw "$pg exists: give an empty -Out" }
    & (Join-Path $PgBin "initdb.exe") -D $pg -U postgres -A trust -E UTF8 --no-sync *> (Join-Path $Out "initdb.log")
    Start-Process (Join-Path $PgBin "pg_ctl.exe") -WindowStyle Hidden -ArgumentList "start -D `"$pg`" -l `"$Out\pg.log`" -o `"-p $PgPort -h 127.0.0.1 -F`""
    $pgStarted = $true
    for ($i = 0; $i -lt 60; $i++) { & (Join-Path $PgBin "pg_isready.exe") -h 127.0.0.1 -p $PgPort *> $null; if ($LASTEXITCODE -eq 0) { break }; Start-Sleep -Milliseconds 500 }
    & (Join-Path $PgBin "createdb.exe") -h 127.0.0.1 -p $PgPort -U postgres rinkside
    $env:RINKSIDE_SERVERS = "rust"; $env:NHL_TEST_LIGHT = "1"; $env:NHL_MUTE = "1"
    $env:RINKSIDE_RIG_ARGS = "--window_width 960 --window_height 540 --audio_mute"
    Remove-Item (Join-Path $ol "p[12]\nhllegacy_p*.log") -ErrorAction SilentlyContinue
    & (Join-Path $PSScriptRoot "online_test.ps1") -Exe $Exe -GameRoot $GameRoot -Count 2 -Otp -VersusRelay `
        -Database "Host=127.0.0.1;Port=$PgPort;Username=postgres;Database=rinkside" *> (Join-Path $Out "start.log")
    Start-Sleep 25
    Step "1_main" "START;wait 14000"
    if ($Mode -eq "hut") {
        # The route of hut_afk_disconnect.ps1: HUT, a new club, the starter pack, Online Seasons, the search.
        Step "2_hut" ((1..6 | ForEach-Object { "DOWN;wait 1000" }) + "A;wait 14000" -join ";")
        Step "3_club" "A;wait 6000;A;wait 3000;UP;wait 500;A;wait 15000"
        if ("$(Sql 'SELECT count(*) FROM hut_squad_info')" -ne "2") { throw "the two clubs were not made (3_club_p1.png)" }
        Step "4_hub" "A;wait 6000;Y;wait 4000;A;wait 13000"
        Step "5_lines" "A;wait 3500;A;wait 9000;A;wait 7000;Y;wait 2500;START;wait 3000"
        # More than the fine, so that the whole of it shows.
        Sql "UPDATE hut_general_info SET pucks = 3000" | Out-Null
    } else {
        # Play > Online > Online Versus Play: Ranked Quick Match is the selected tile (versus_afk_queue.ps1).
        Step "2_versus" "A 150;wait 2500;DOWN 150;wait 1500;DOWN 150;wait 1500;DOWN 150;wait 1500;A 150;wait 2500;DOWN 150;wait 1500;A 150;wait 6000"
    }
    Send 1 "A"
    Check "Player1 is told what a dodge costs while it searches" (WaitLog { LogText 1 } "\[dodge\] search card shown: $(if ($Mode -eq 'hut') { '1000 coins' } else { '120 s ban' })" 20)
    Start-Sleep 1
    WindowShot 1 "5b_searching"
    Send 2 "A"
    foreach ($n in 1, 2) { Check "Player$n is shown the warning" (WaitLog { LogText $n } "\[dodge\] warning shown: $(if ($Mode -eq 'hut') { '1000 coins' } else { '120 s ban' })" 40) }
    Start-Sleep 4
    foreach ($n in 1, 2) { WindowShot $n "6_warned" }
    $before = if ($Mode -eq "hut") { Coins 1; Coins 2 }
    # Back out: B, then Yes.
    $told = if ($Mode -eq "hut") { "\[dodge\] server: fined\t1000\t2000" } else { "\[dodge\] server: banned\t120" }
    for ($try = 1; $try -le 3 -and (LogText 1) -notmatch $told; $try++) {
        Send 1 "B", "wait 2500", "shot 7_leave_prompt", "UP", "wait 600", "A"
        $null = WaitLog { LogText 1 } $told 10
    }
    Check "Player1 is told what it cost" ((LogText 1) -match $told)
    Start-Sleep 1
    foreach ($n in 1, 2) { WindowShot $n "8_left" }
    Check "Player2 is told leaving is free now, and nothing else" ((LogText 2) -match "\[dodge\] server: over" -and (LogText 2) -notmatch "\[dodge\] server: (fined|banned)")
    if ($Mode -eq "hut") {
        $after = (Coins 1), (Coins 2)
        Check "Player1 loses 1,000 coins, Player2 none ($($before -join ', ') -> $($after -join ', '))" ($after[0] -eq $before[0] - 1000 -and $after[1] -eq $before[1])
    } else {
        # Back to Online Versus Play and the search.
        Start-Sleep 12
        $from = (LogText 1).Length
        for ($try = 1; $try -le 8 -and (LogText 1).Substring($from) -notmatch "\[dodge\] server: banned"; $try++) { Send 1 "A 150"; Start-Sleep 4 }
        Check "Player1's next ranked search is refused" ((ReadShared $blazeLog) -match "Player1: ranked search refused, \d+ s of the ban left")
        WindowShot 1 "9_refused"
    }
    foreach ($n in 1, 2) { Check "copy $n still runs" (@(Get-CimInstance Win32_Process -Filter "Name='nhllegacy.exe'" | Where-Object { $_.CommandLine -like "*online-local\p$n\user*" }).Count -eq 1) }
} catch { $failed++; Say "FAIL $($_.Exception.Message)" } finally {
    foreach ($n in 1, 2) { Copy-Item (Join-Path $ol "p$n\nhllegacy_p$n.log") $Out -ErrorAction SilentlyContinue }
    Copy-Item (Join-Path $ol "p1\7_leave_prompt.png") $Out -ErrorAction SilentlyContinue
    Copy-Item $blazeLog $Out -ErrorAction SilentlyContinue
    & (Join-Path $PSScriptRoot "online_test.ps1") -Stop *> $null
    if ($pgStarted) { & (Join-Path $PgBin "pg_ctl.exe") stop -D $pg -m immediate *> $null }
}
} finally { if ($Lock) { Remove-Item $Lock -ErrorAction SilentlyContinue } }
Say $(if ($failed) { "FAILED: $failed" } else { "ALL PASS" })
exit [int]($failed -gt 0)
