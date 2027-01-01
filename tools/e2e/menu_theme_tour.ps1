# Menu theme tour: walks the reskinned screens with the scripted pad, takes a shot of each,
# and fails when an archive kept its original look, a shot is missing or the game crashed.
#
#   powershell -File tools\e2e\menu_theme_tour.ps1 -GameRoot <game> -Dir <runs dir>
#     -Exe <path>        build to test (default: the optimized build)
#     -Tours <names>     any of menus, settings, match, lobby, hut (default: all but hut)
#     -PgBin <dir>       PostgreSQL bin folder, needed by the hut tour: it runs on a new, empty
#                        database in <Dir>\pg (a new club every time), stopped at the end
#     -Original          NHL_NATIVE_MENU_THEME=0: the same walk with the theme off
#
# The routes are tools\e2e\rig\menu_theme_<tour>.txt; lobby and hut sign in to fresh local
# servers, the others are offline. Output: <Dir>\offline|online\<tour>-1\*.png with the game
# log, <Dir>\<tour>.png (all shots of a tour on one sheet) and <Dir>\result.json.
param(
    [Parameter(Mandatory = $true)][string]$GameRoot,
    [Parameter(Mandatory = $true)][string]$Dir,
    [string]$Exe = "out\build\win-amd64-vk-opt\nhllegacy.exe",
    [string]$Tours = "menus,settings,match,lobby",
    [string]$PgBin = "",
    [switch]$Original
)
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$Dir = [IO.Path]::GetFullPath($Dir)
New-Item -ItemType Directory -Force $Dir | Out-Null
$theme = if ($Original) { ",NHL_NATIVE_MENU_THEME=0" } else { "" }
$results = @()
$pg = Join-Path $Dir "pg"
$port = 55441
# (Windows PowerShell turns a native program's stderr into an error under "Stop".)
function Stop-Pg { $ErrorActionPreference = "Continue"; if (Test-Path "$pg\postmaster.pid") { & "$PgBin\pg_ctl.exe" stop -D $pg -m fast *> $null } }
function Start-Pg {
    if (-not $PgBin) { throw "the hut tour needs -PgBin" }
    $ErrorActionPreference = "Continue"
    Stop-Pg
    if (Test-Path $pg) { Remove-Item -Recurse -Force $pg }
    & "$PgBin\initdb.exe" -D $pg -U postgres -A trust -E UTF8 *> "$pg-init.log"
    Start-Process "$PgBin\pg_ctl.exe" -WindowStyle Hidden -ArgumentList @("-D", "`"$pg`"", "-l", "`"$pg.log`"",
        "-o", "`"-p $port -h 127.0.0.1 -c shared_buffers=16MB`"", "start")
    for ($i = 0; $i -lt 60; $i++) {
        & "$PgBin\pg_isready.exe" -h 127.0.0.1 -p $port *> $null
        if (-not $LASTEXITCODE) { break }
        Start-Sleep -Milliseconds 250
    }
    & "$PgBin\createdb.exe" -h 127.0.0.1 -p $port -U postgres rinkside
    if ($LASTEXITCODE) { throw "no test database, see $pg.log" }
}
foreach ($tour in $Tours -split ",") {
    $route = Join-Path $PSScriptRoot "rig\menu_theme_$tour.txt"
    if (-not (Test-Path $route)) { throw "no route: $route" }
    # Offline and online runs keep separate profiles, so each kind has its own folder.
    $online = $tour -in "lobby", "hut"
    $runs = Join-Path $Dir $(if ($online) { "online" } else { "offline" })
    $run = Join-Path $runs "$tour-1"
    $call = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File")
    if ($online) {
        $call += (Join-Path $PSScriptRoot "menu_online_bench.ps1"), "-Env", "NHL_VK_WINDOW=640x360$theme"
        if ($tour -eq "hut") {
            Start-Pg
            $call += "-Database", "Host=127.0.0.1;Port=$port;Username=postgres;Database=rinkside"
        }
    } else {
        # A new profile's welcome screens come once, before the first tour.
        if (-not (Test-Path (Join-Path $runs "profile-template"))) {
            & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "menu_bench.ps1") -GameRoot $GameRoot `
                -Dir $runs -Exe $Exe -Runs 1 -Tag "new-profile" | Out-Host
        }
        $call += (Join-Path $PSScriptRoot "menu_bench.ps1"), "-Env", "NHL_APT_TRACE=1$theme"
    }
    $call += "-GameRoot", $GameRoot, "-Dir", $runs, "-Exe", $Exe, "-Runs", "1", "-Tag", $tour, "-Commands", $route, "-TimeoutSec", "700"
    try { & powershell @call | Out-Host } finally { if ($tour -eq "hut") { Stop-Pg } }
    $log = Join-Path $run "game.log"
    $problems = @()
    if (Test-Path $log) {
        $problems += Select-String -Path $log -Pattern "\[native-menu\].*(kept|unavailable)|\[branding\].*exception|unhandled exception|access violation" |
            ForEach-Object { $_.Line.Trim() } | Select-Object -Unique
        if (-not (Select-String -Path $log -Pattern "mark done" -Quiet)) { $problems += "the route did not finish" }
    } else { $problems += "no game log" }
    $shots = Get-Content $route | Where-Object { $_ -match "^shot (\S+)" } | ForEach-Object { ($_ -split " ")[1] }
    $missing = @($shots | Where-Object { -not (Test-Path (Join-Path $run "$_.png")) })
    if ($missing) { $problems += "missing shots: $($missing -join ', ')" }
    $sheet = Join-Path $Dir "$tour.png"
    $have = @($shots | Where-Object { $_ -notin $missing })
    if ($have) { & python (Join-Path $repo "tools\analysis\shot_sheet.py") $run $sheet @have }
    $results += [ordered]@{ tour = $tour; pass = $problems.Count -eq 0; shots = $have.Count; sheet = $sheet; problems = @($problems) }
    "{0,-9} {1}  {2} shots  {3}" -f $tour, $(if ($problems) { "FAIL" } else { "PASS" }), $have.Count, $sheet
    $problems | ForEach-Object { "          $_" }
}
$pass = -not ($results | Where-Object { -not $_.pass })
[ordered]@{ pass = $pass; original = [bool]$Original; tours = $results } | ConvertTo-Json -Depth 5 |
    Set-Content -Encoding utf8 (Join-Path $Dir "result.json")
if (-not $pass) { exit 1 }
