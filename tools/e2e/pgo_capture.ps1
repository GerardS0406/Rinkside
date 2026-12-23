# Captures the PGO profile for the optimized build, unattended: plays the seeded CPU-vs-CPU Play
# Now match (tools\e2e\bench_playnow.ps1: title, menus, team select, intro, live play, pause menu)
# on the instrumented build and merges what it counted into one .profdata.
#
#   powershell -ExecutionPolicy Bypass -File tools\e2e\pgo_capture.ps1 -GameRoot <game> -Profile <dir>
#     -Exe <path>       instrumented build (default out\build\win-amd64-vk-pgogen\nhllegacy.exe,
#                       tools\build\_build_vk_pgogen.bat), rexruntime.dll beside it
#     -Seeds <n,...>    matches to play, one run each (default 1,2)
#     -Seconds <n>      live play per run (default 120; the instrumented build runs slower)
#     -Out <file>       merged profile (default tools\build\pgo\nhllegacy.profdata, which
#                       _build_vk_opt.bat uses when it exists)
#
# The profile only holds execution counts per function (sub_XXXXXXXX names), no game data.
# Guest functions keep their counts until the codegen changes; host functions edited since the
# capture are compiled as without a profile. Recapture after a codegen change (build-and-sdk.md).
param(
    [Parameter(Mandatory = $true)][string]$GameRoot,
    [Parameter(Mandatory = $true)][string]$Profile,
    [string]$Exe = "out\build\win-amd64-vk-pgogen\nhllegacy.exe",
    [int[]]$Seeds = @(1, 2),
    [int]$Seconds = 120,
    [string]$Out = "tools\build\pgo\nhllegacy.profdata"
)
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
function Full([string]$p) { if ([IO.Path]::IsPathRooted($p)) { $p } else { Join-Path $repo $p } }
$exePath = Full $Exe; $outPath = Full $Out
$raws = @()
foreach ($seed in $Seeds) {
    $tag = "pgo-capture-$seed"
    $run = Join-Path $repo "out\bench\$tag"
    $flag = Join-Path $repo "out\pgo-dump-$seed.flag"; $raw = Join-Path $repo "out\pgo-$seed.profraw"
    Remove-Item $flag, $raw -Force -ErrorAction SilentlyContinue
    $env:LLVM_PROFILE_FILE = $raw
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "bench_playnow.ps1") -GameRoot $GameRoot `
        -Profile $Profile -Exe $exePath -Seed $seed -Seconds $Seconds -Tag $tag -PauseMenu -LeaveRunning `
        -Env "NHL_PGO_DUMP_FILE=$flag" | Write-Host
    if ($LASTEXITCODE) { throw "the scripted match failed (see $run)" }
    $p = Get-Process nhllegacy -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exePath }
    if (-not $p) { throw "the game ended before the profile was written (see $run)" }
    Set-Content $flag "dump"
    if (-not $p.WaitForExit(180000)) { $p.Kill(); throw "no profile after 180 s" }
    Remove-Item $flag -Force
    if (-not (Test-Path $raw)) { throw "the game wrote no $raw (not an instrumented build?)" }
    $raws += $raw
}
Remove-Item Env:LLVM_PROFILE_FILE
New-Item -ItemType Directory -Force (Split-Path $outPath) | Out-Null
$tool = "C:\Program Files\LLVM\bin\llvm-profdata.exe"
if (-not (Test-Path $tool)) { $tool = "llvm-profdata" }
& $tool merge -sparse "-output=$outPath" @raws
if ($LASTEXITCODE) { throw "llvm-profdata failed" }
$raws | Remove-Item
# Names the build the profile fits (CMakeLists.txt warns when it no longer does).
Copy-Item (Join-Path (Split-Path $exePath) "nhl_profile_id.txt") "$outPath.id"
Write-Host ("[pgo] {0}: {1:N1} MB" -f $outPath, ((Get-Item $outPath).Length / 1MB))
