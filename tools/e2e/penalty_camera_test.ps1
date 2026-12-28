# E2E: the penalty shot camera follows the shooter the same way at every frame rate (shared/gameplay/camera_spring.cpp).
#
# Plays CPU against CPU once per frame rate, side by side, with a penalty shot early on (NHL_TEST_EVENTS), hidden and
# muted, and compares where the camera stands along the rink every half second of the shot with the 60 fps run.
#
#   powershell -ExecutionPolicy Bypass -File tools\e2e\penalty_camera_test.ps1 -GameRoot <game> -Exe <build>\nhllegacy.exe [-Fps 60,240,-1]
#   -Fps <list>   frame rates, 60 first (-1: no limit). Three at a time run side by side.
#   -Profile <d>  a saved profile (bench_playnow.ps1 -Profile)
#   -Off          NHL_CAM_SPRING=0: how it was (240 stands still, more runs away); the test then FAILs
#   -Direct       the New engine
#
# Output: <Out>\summary.txt, shooter and camera at each half second, PASS/FAIL per frame rate. Exit code 0: all passed.
param(
    [Parameter(Mandatory = $true)][string]$GameRoot,
    [string]$Exe = "out\build\win-amd64-vk-opt\nhllegacy.exe",
    [int[]]$Fps = @(60, 240, -1),
    [string]$Profile = "",
    [string]$Out = "out\e2e\penalty-camera",
    [double]$Tolerance = 1.0,
    [switch]$Off,
    [switch]$Direct
)
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
if (-not [IO.Path]::IsPathRooted($Out)) { $Out = Join-Path $repo $Out }
New-Item -ItemType Directory -Force $Out | Out-Null
$summary = Join-Path $Out "summary.txt"; Set-Content $summary ""
function Say([string]$s) { Write-Host $s; Add-Content $summary $s }

if (-not [IO.Path]::IsPathRooted($Exe)) { $Exe = Join-Path $repo $Exe }
$exeDir = Split-Path $Exe
$vars = "NHL_MUTE=1,NHL_HEADLESS=1,NHL_CAM_PROBE=1,NHL_TEST_EVENTS=60:penalty-shot:home"
if ($Off) { $vars += ",NHL_CAM_SPRING=0" }
$vars += ",NHL_DIRECT_RENDERER=$(if ($Direct) { 1 } else { 0 })"
for ($i = 0; $i -lt $Fps.Count; $i += 3) {
    $runs = foreach ($f in $Fps[$i..([Math]::Min($i + 2, $Fps.Count - 1))]) {
        # A folder each: bench_playnow.ps1 closes other copies of its own exe.
        $dir = "$Out\game$f"; New-Item -ItemType Directory -Force $dir | Out-Null
        Get-ChildItem $exeDir -File | Where-Object { $_.Extension -in ".exe", ".dll", ".ini", ".tsv" } | Copy-Item -Destination $dir
        $a = @("-ExecutionPolicy", "Bypass", "-File", "`"$PSScriptRoot\bench_playnow.ps1`"", "-GameRoot", "`"$GameRoot`"", "-Exe", "`"$dir\nhllegacy.exe`"", "-Tag", "penalty-camera$f",
               "-CpuVsCpu", "-Seconds", 24, "-FpsCap", $f, "-Cache", "`"$Out\cache$f`"", "-Env", "`"$vars`"")
        if ($Profile) { $a += "-Profile", "`"$Profile`"" }
        $p = Start-Process powershell -PassThru -WindowStyle Hidden -WorkingDirectory $repo -RedirectStandardOutput "$Out\run$f.txt" -ArgumentList $a
        $null = $p.Handle; $p
        Start-Sleep -Seconds 1
    }
    $runs | Wait-Process
}

$track = @{}
foreach ($f in $Fps) {
    $rows = foreach ($m in Select-String -Path (Join-Path $repo "out\bench\penalty-camera$f\bench.log") -Pattern '^\[\S+ ([\d:.]+)\].*shootout-camera\] SO\d.* followed (-?\d+) \(z (\S+)\).*camera at \(\S+?,\S+?,(\S+?)\)' -ErrorAction SilentlyContinue) {
        $g = $m.Matches[0].Groups
        [pscustomobject]@{ T = [timespan]::Parse($g[1].Value).TotalSeconds; Who = [int]$g[2].Value; Shooter = [double]$g[3].Value; Camera = [double]$g[4].Value }
    }
    $first = $rows | Where-Object { $_.Who -ge 0 } | Select-Object -First 1
    # From a second in, when the cut to this camera is over, to where the shot ends.
    $track[$f] = if ($first) { foreach ($k in 2..9) { $at = $first.T + $k / 2; $rows | Sort-Object { [Math]::Abs($_.T - $at) } | Select-Object -First 1 } }
}
Say ("seconds  " + (($Fps | ForEach-Object { "{0,6} fps: shooter camera" -f $_ }) -join "  "))
foreach ($k in 0..7) { Say (("{0,7:N1}  " -f ($k / 2 + 1)) + (($Fps | ForEach-Object { if ($track[$_]) { "{0,19:N1} {1,6:N1}" -f $track[$_][$k].Shooter, $track[$_][$k].Camera } else { " " * 26 } }) -join "  ")) }
$failed = 0
foreach ($f in $Fps) {
    if (-not $track[$f] -or -not $track[$Fps[0]]) { Say "FAIL: $f fps: no penalty shot (see $Out\run$f.txt)"; $failed++; continue }
    $worst = (0..7 | ForEach-Object { [Math]::Abs($track[$f][$_].Camera - $track[$Fps[0]][$_].Camera) } | Measure-Object -Maximum).Maximum
    $moved = [Math]::Abs($track[$f][7].Camera - $track[$f][0].Camera)
    $ok = $worst -le $Tolerance -and $moved -gt 8
    if (-not $ok) { $failed++ }
    Say ("{0}: {1} fps: the camera moved {2:N1} m, at most {3:N1} m from the {4} fps run" -f $(if ($ok) { "PASS" } else { "FAIL" }), $f, $moved, $worst, $Fps[0])
}
exit [int]($failed -gt 0)
