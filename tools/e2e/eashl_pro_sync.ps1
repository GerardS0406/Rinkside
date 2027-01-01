# EASHL: My Pro is the same in the game, on the website and in the F1 menu (online/client/eashl/pro_sync.cpp,
# documentation/servers/eashl-pro.md). What could fail, each a check:
#   - a new player's pro never reaches the site                          -> the site's My Pro after the first launch
#   - a build changed on the site never reaches the running game, or isn't saved -> its log, the PROFILE save, 02 (the shop shows the boosts)
#   - the game writes a build while its own editor is open               -> its log while the shop is open
#   - both changed one build and one of the two is lost                  -> both builds on the site
#   - a change in the game never reaches the site                        -> the site after Apply
#   - a boost pack put on the site isn't on in the game, or the reverse   -> the site, 05_packs (the shop's Boost Packs tab, looked at by hand)
#   - the sync takes a pack off                                          -> the site after the game has saved it
#   - a build made active in the F1 menu isn't the one played            -> the game's log and what it sends next
#   - a lost save empties the player's builds                            -> the site after a start without the save
#   - a page of the F1 menu fails or crashes the game                    -> a picture of each, the log and the process
# A throwaway PostgreSQL cluster, the local Rust servers and one light copy with a new profile (the copy's old one is deleted).
#
#   powershell -ExecutionPolicy Bypass -File tools\e2e\eashl_pro_sync.ps1 -Out <empty dir> -GameRoot <game> -PgBin <dir>
# <Out>\summary.txt: PASS/FAIL per check; a picture of every step and the logs beside. About 8 minutes. The game's window may be
# behind others.
param(
    [Parameter(Mandatory = $true)][string]$Out,
    [string]$GameRoot,
    [string]$Exe = "out\build\win-amd64-vk-opt\nhllegacy.exe",
    [string]$PgBin = $env:PG_BIN,
    [int]$PgPort = 55449,
    [string]$Lock  # one rig with game windows at a time; "" = none
)
$ErrorActionPreference = "Stop"
if (-not $PSBoundParameters.ContainsKey("Lock")) { $Lock = & "$PSScriptRoot\rig\default_lock.ps1" }
$PgBin = & "$PSScriptRoot\..\tests\postgres_bin.ps1" -PgBin $PgBin
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$copy = Join-Path $repo "out\online-local\p1"
$log = Join-Path $copy "nhllegacy_p1.log"
$api = "http://127.0.0.1:8470"
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$pg = Join-Path $Out "pg"
$summary = Join-Path $Out "summary.txt"
Set-Content $summary "eashl_pro_sync.ps1 at $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), exe $Exe"
$failed = 0
function Say([string]$s) { Write-Host $s; Add-Content $summary $s }
function Check([string]$what, $pass) { if (-not $pass) { $script:failed++ }; Say ("{0} {1}" -f $(if ($pass) { "PASS" } else { "FAIL" }), $what) }
function Keep-Logs([string]$to) {
    New-Item -ItemType Directory -Force (Join-Path $Out $to) | Out-Null
    Copy-Item $log, (Join-Path $repo "out\online-test\blaze\blaze.log"), (Join-Path $repo "out\online-test\matchserver.log") (Join-Path $Out $to) -ErrorAction SilentlyContinue
}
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
function Logged([string]$text) { @(Select-String -Path $log -Pattern $text -SimpleMatch).Count }
$taken = "build(s) from the server"
# Places in a build's boosts, as eashl-pro.json has them: three for each equipment.
$skates = 0; $stick = 3; $helmet = 9
# True once the log has more of `text` than `than`.
function More([string]$text, [int]$than, [int]$seconds) {
    for ($i = 0; $i -lt 2 * $seconds; $i++) { if ((Logged $text) -gt $than) { return $true }; Start-Sleep -Milliseconds 500 }
    $false
}
# From the EASHL menu into My Pro > Hockey Shop > Center.
$down = "DOWN;wait 800"
function Open-Shop([string]$name) {
    $had = Logged "background\nhlcreationzone.big"
    Step $name "$down;$down;A;wait 1800;A;wait 1800;A;wait 7000"
    if ((Logged "background\nhlcreationzone.big") -le $had) { throw "the shop didn't open at $name" }
}
# The website's own requests, signed in as the player.
function Site([string]$what, $body = @{}) {
    Invoke-RestMethod "$api/api/eashl/$what" -Method Post -Headers @{ Authorization = "Bearer $script:token" } -ContentType "application/json" -Body ($body | ConvertTo-Json -Depth 5)
}
function Centers { @((Site "pro").positions | Where-Object { $_.slot -eq 0 } | ForEach-Object { $_.builds }) }
function Active { Centers | Where-Object { $_.active } }
function Start-Game([string]$name) {
    & (Join-Path $PSScriptRoot "online_test.ps1") -Keep -Exe $Exe -GameRoot $GameRoot -Count 1 -BlazeApi `
        -Database "Host=127.0.0.1;Port=$PgPort;Username=postgres;Database=rinkside" *> (Join-Path $Out "$name.log")
    $script:token = (Invoke-RestMethod "$api/api/login" -Method Post -ContentType "application/json" -Body (@{ username = "Player1"; password = "online-test" } | ConvertTo-Json)).token
    Start-Sleep 25
    Step $name "START;wait 24000"
}
# The Guide button until the overlay says the F1 menu is `state` ("open" / "shut").
function MenuTo([string]$state) {
    for ($i = 0; $i -lt 5; $i++) {
        $last = @(Select-String -Path $log -Pattern "\[overlay\] menu (open|shut)" | ForEach-Object { $_.Matches[0].Groups[1].Value }) | Select-Object -Last 1
        if ($last -eq $state -or (-not $last -and $state -eq "shut")) { return }
        Add-Content (Join-Path $copy "pad.txt") "GUIDE 200`nwait 300"
        Start-Sleep -Milliseconds 2500
    }
    throw "the F1 menu isn't $state"
}
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class EpWin {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int w, int t, uint flags);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint message, IntPtr w, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
}
"@
[EpWin]::SetProcessDPIAware() | Out-Null
function Window { (Get-Process nhllegacy -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$repo\*" } | Select-Object -First 1).MainWindowHandle }
# The window 1280x720 inside, whatever the PC's scaling made of it: the points pressed below are of that size.
function Resize {
    $h = Window; $w = 1296; $t = 759
    1..3 | ForEach-Object {
        $r = New-Object EpWin+RECT; [EpWin]::GetClientRect($h, [ref]$r) | Out-Null
        if ($r.R -eq 1280 -and $r.B -eq 720) { return }
        [EpWin]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, $w, $t, 0x16) | Out-Null; Start-Sleep 1
        [EpWin]::GetClientRect($h, [ref]$r) | Out-Null
        $w += 1280 - $r.R; $t += 720 - $r.B
    }
}
# The copy's window with the F1 menu (Step's pictures are the game's image alone).
function Picture([string]$name) {
    $h = Window; $r = New-Object EpWin+RECT
    [EpWin]::GetClientRect($h, [ref]$r) | Out-Null
    $bmp = New-Object Drawing.Bitmap $r.R, $r.B
    $g = [Drawing.Graphics]::FromImage($bmp); $dc = $g.GetHdc()
    [EpWin]::PrintWindow($h, $dc, 3) | Out-Null
    $g.ReleaseHdc($dc); $g.Dispose(); $bmp.Save((Join-Path $Out "$name.png")); $bmp.Dispose()
}
function Mouse([uint32]$message, [int]$x, [int]$y, [int]$down = 0) {
    [EpWin]::PostMessage((Window), $message, [IntPtr]$down, [IntPtr](($y -shl 16) -bor $x)) | Out-Null
    Start-Sleep -Milliseconds 120
}
function Click([int]$x, [int]$y) { Mouse 0x200 $x $y; Mouse 0x201 $x $y 1; Mouse 0x202 $x $y; Start-Sleep -Milliseconds 700 }

if ($Lock) {
    $end = (Get-Date).AddHours(2)
    while ($true) {
        try { New-Item -ItemType File $Lock -ErrorAction Stop | Out-Null; break }
        catch { if ((Get-Date) -gt $end) { throw "lock $Lock held for 2 h" }; Start-Sleep -Seconds 15 }
    }
}
try {
    for ($i = 0; ; $i++) {  # the last rig's may still be closing
        $other = @(Get-Process nhllegacy -ErrorAction SilentlyContinue | Where-Object { $_.Path -notlike "$repo\*" })
        $port = @(Get-NetTCPConnection -State Listen -LocalPort 8470 -ErrorAction SilentlyContinue)
        if (-not $other -and -not $port) { break }
        if ($i -ge 30) { throw $(if ($other) { "a game is open ($($other[0].Path)): close it first" } else { "another match server has port 8470: stop it first" }) }
        Start-Sleep 2
    }
    if (Test-Path $pg) { throw "$pg exists: give an empty -Out" }
    & (Join-Path $PgBin "initdb.exe") -D $pg -U postgres -A trust -E UTF8 --no-sync *> (Join-Path $Out "initdb.log")
    Start-Process (Join-Path $PgBin "pg_ctl.exe") -WindowStyle Hidden -ArgumentList "start -D `"$pg`" -l `"$Out\pg.log`" -o `"-p $PgPort -h 127.0.0.1 -F`""
    for ($i = 0; $i -lt 60; $i++) { & (Join-Path $PgBin "pg_isready.exe") -h 127.0.0.1 -p $PgPort *> $null; if ($LASTEXITCODE -eq 0) { break }; Start-Sleep -Milliseconds 500 }
    & (Join-Path $PgBin "createdb.exe") -h 127.0.0.1 -p $PgPort -U postgres rinkside
    Remove-Item (Join-Path $copy "user") -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item $log -ErrorAction SilentlyContinue
    $env:RINKSIDE_SERVERS = "rust"; $env:NHL_TEST_LIGHT = "1"; $env:NHL_MUTE = "1"; $env:NHL_FULLSCREEN_MENU = "0"; $env:NHL_RIG_FOCUS = "1"; $env:NHL_LOG_ASSET_OPENS = "1"
    $env:RINKSIDE_RIG_ARGS = "--window_width 1280 --window_height 720 --audio_mute"

    # 1. A new player: the game brings the pro its profile starts with.
    Start-Game "00_start"
    Step "01_main" (((1..5 | ForEach-Object { "A;wait 8000" }) -join ";") + ";wait 4000")
    Check "a new player's pro is on the site, five positions with one build" ((Site "pro").ready -and @((Site "pro").positions | Where-Object { @($_.builds).Count -eq 1 }).Count -eq 5)

    # 2. A build changed on the site: the game has it and saves it.
    $had = Logged $taken; $saves = Logged "[save-guard] PROFILE"
    $b = Active; $boosts = @($b.boosts); $boosts[$skates] = 0; $boosts[$stick] = 12
    Site "build" @{ do = "save"; id = $b.id; rev = $b.rev; boosts = $boosts; set = @{ height = 75; number = 91 } } | Out-Null
    Check "the game takes it" (More $taken $had 40)
    Check "and saves the profile" (More "[save-guard] PROFILE" $saves 10)

    # 3. EASHL > My Pro > Hockey Shop > Center, and the same build changes on the site meanwhile.
    Step "02_eashl" "$down;$down;$down;$down;$down;A;wait 16000"
    Open-Shop "02_shop"
    $had = Logged $taken
    $b = Active; $boosts = @($b.boosts); $boosts[$helmet] = 6
    Site "build" @{ do = "save"; id = $b.id; rev = $b.rev; boosts = $boosts } | Out-Null
    Check "nothing is written while the shop is open" (-not (More $taken $had 35))
    $leave = "X;wait 2500;UP;wait 500;A;wait 2500;B;wait 2500;UP;wait 500;UP;wait 500;A;wait 9000"  # takes the stick's boost off (the first tile), applies
    Step "03_applied" $leave
    Check "once it is left, the game takes the site's" (More $taken $had 40)
    $all = Centers; $kept = @($all | Where-Object { -not $_.active })
    Check "both changed it: the site's is active, the game's is kept beside it" ((Active).boosts[$helmet] -eq 6 -and (Active).boosts[$stick] -eq 12 -and $kept.Count -eq 1 -and $kept[0].boosts[$stick] -eq -1 -and $kept[0].boosts[$skates] -eq 0)

    # 4. A change in the game alone. What it sends is all it has: the site's earlier changes are in it.
    Open-Shop "04_shop"
    Step "05_applied" $leave
    for ($i = 0; $i -lt 40 -and (Active).boosts[$stick] -ne -1; $i++) { Start-Sleep 1 }
    $b = Active
    Check "a boost taken off in the game is off on the site, the rest is as it was" ($b.boosts[$stick] -eq -1 -and $b.boosts[$skates] -eq 0 -and $b.boosts[$helmet] -eq 6 -and $b.settings.height -eq 75 -and $b.settings.number -eq 91)
    Check "no other build came of it" ((Centers).Count -eq 2)

    # 5. Boost packs: one from the site is on in the game, one picked there is on the site, the build's own boosts stay.
    $had = Logged $taken; $saves = Logged "[save-guard] PROFILE"; $b = Active
    Site "build" @{ do = "save"; id = $b.id; rev = $b.rev; pack = 156 } | Out-Null
    Check "the game takes the site's boost pack and saves it" ((More $taken $had 40) -and (More "[save-guard] PROFILE" $saves 10))
    Start-Sleep 35  # one more question to the server
    Check "the pack stays on" ((Active).pack -eq 156)
    Open-Shop "05_shop"
    Step "05_packs" "RT;wait 2500"
    Step "05_pack_picked" "UP;wait 500;LEFT;wait 500;LEFT;wait 500;A;wait 2500;UP;wait 500;A;wait 2500"
    Step "05_pack_applied" "B;wait 2500;UP;wait 500;UP;wait 500;A;wait 9000"
    for ($i = 0; $i -lt 40 -and (Active).pack -eq 156; $i++) { Start-Sleep 1 }
    $b = Active
    Check "a pack picked in the game is on the site, the boosts as they were ($($b.pack))" ($b.pack -eq 154 -and $b.boosts[$skates] -eq 0 -and $b.boosts[$helmet] -eq 6 -and (Centers).Count -eq 2)

    # 6. The F1 menu: the kept build set active is the one the game has.
    Resize
    MenuTo "open"
    for ($i = 0; $i -lt 12; $i++) {
        $page = @(Select-String -Path $log -Pattern "\[overlay\] page (\d+)" | ForEach-Object { $_.Matches[0].Groups[1].Value }) | Select-Object -Last 1
        if ($page -eq "9") { break }
        Add-Content (Join-Path $copy "pad.txt") "RB`nwait 300"; Start-Sleep -Milliseconds 1500
    }
    Check "the F1 menu has an EASHL page" ($page -eq "9")
    Start-Sleep 3; Picture "06_f1_leaderboard"
    Click 222 181; Start-Sleep 4; Picture "06_f1_my_pro"
    $had = Logged $taken
    Click 405 325; Click 118 392; Start-Sleep 3; Picture "06_f1_set_active"
    Check "Set active in the F1 menu changes the build" ((Active).id -eq $kept[0].id)
    Check "the game takes it at once" (More $taken $had 10)
    Click 302 181; Start-Sleep 3; Picture "06_f1_my_club"
    Click 384 181; Start-Sleep 3; Picture "06_f1_tracker"
    Click 458 181; Start-Sleep 3; Picture "06_f1_clubs"
    MenuTo "shut"  # a menu whose drawing failed no longer shuts
    Check "the game is running, no fatal error" (@(Get-Process nhllegacy -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$repo\*" }).Count -eq 1 -and (Logged "[FATAL]") -eq 0)

    # 7. The save is lost, and what the game knew of the server isn't.
    $was = (Site "pro").positions | ConvertTo-Json -Depth 8 -Compress
    Keep-Logs "first"
    & (Join-Path $PSScriptRoot "online_test.ps1") -Stop *> $null
    for ($i = 0; $i -lt 40 -and (Window); $i++) { Start-Sleep -Milliseconds 500 }
    Start-Sleep 2
    Get-ChildItem (Join-Path $copy "user") -Directory | Remove-Item -Recurse -Force
    Remove-Item $log
    if (-not (Test-Path (Join-Path $copy "user\eashl-pro.json"))) { throw "the game kept no eashl-pro.json" }
    Start-Game "07_lost_save"
    Check "after a lost save the game takes the site's builds" (More $taken 0 40)
    Check "and the site's are untouched" (((Site "pro").positions | ConvertTo-Json -Depth 8 -Compress) -eq $was)
    Check "no server panic" (@(Select-String -Path (Join-Path $repo "out\online-test\blaze\blaze.log"), (Join-Path $repo "out\online-test\matchserver.log"), (Join-Path $Out "first\*.log") -Pattern "panicked").Count -eq 0)
} catch { $failed++; Say "FAIL $($_.Exception.Message)" } finally {
    Keep-Logs "last"
    & (Join-Path $PSScriptRoot "online_test.ps1") -Stop *> $null
    if (Test-Path $pg) { & (Join-Path $PgBin "pg_ctl.exe") stop -D $pg -m immediate *> $null }
    if ($Lock) { Remove-Item $Lock -ErrorAction SilentlyContinue }
}
Say $(if ($failed) { "FAILED: $failed" } else { "ALL PASS" })
exit [int]($failed -gt 0)
