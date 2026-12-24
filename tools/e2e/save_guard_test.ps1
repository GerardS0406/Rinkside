# A PC that dies must not cost the player's profile (issue #529, shared/profile/save_guard.cpp), and the
# favourite team picker must list all 32 clubs once (shared/frontend/favorite_team_probe.cpp).
#
#   powershell -File tools\e2e\save_guard_test.ps1 -GameRoot "<game>" -Dir <run dir>
#     -Exe <path>     build to test (default: the optimized build)
#     -OldExe <path>  a build without the fix: must start over on the damaged profile (shows the test
#                     catches the bug). Left out: that case is skipped.
#
# 1. "new": an empty user folder. Walks the first-run screens; LEFT three times in the picker must
#    give Winnipeg (1), Washington (29) and Vegas (31). Ends when the profile is backed up.
# 2. Side by side on copies of that folder, each must reach the main menu without first-run questions:
#      zeroed   the profile and its header are zeros at their full size, as after a power cut
#      half     the profile's second half is zeros
#      missing  the profile is gone
#      header   only the profile's header is zeros
#      renamed  zeros too, under a name that has no backup (the PC died as the game replaced the profile)
#      intact   nothing touched: the profile must stay as it is, byte for byte
#    and "old" (-OldExe on the zeroed folder), which must show the picker.
# Writes <Dir>\<case>\game.log and shots, prints PASS/FAIL per check, exits 1 when one fails.
param(
    [Parameter(Mandatory = $true)][string]$GameRoot,
    [Parameter(Mandatory = $true)][string]$Dir,
    [string]$Exe = "out\build\win-amd64-vk-opt\nhllegacy.exe",
    [string]$OldExe = "",
    [string]$Lock = "default",   # the shared game-run lock; "" = none
    [int]$TimeoutSec = 150
)
if (-not $env:NHL_MUTE) { $env:NHL_MUTE = "1" }
$ErrorActionPreference = "Stop"
# Here, not as the parameter's default: $PSScriptRoot is empty there under powershell -File.
if ($Lock -eq "default") { $Lock = & "$PSScriptRoot\rig\default_lock.ps1" }
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$exePath = if ([IO.Path]::IsPathRooted($Exe)) { $Exe } else { Join-Path $repo $Exe }
foreach ($e in @($exePath, $OldExe) | Where-Object { $_ }) { if (-not (Test-Path $e)) { throw "build not found: $e" } }
$Dir = [IO.Path]::GetFullPath($Dir)
New-Item -ItemType Directory -Force $Dir | Out-Null
$PickerLine = "favorite picker"
$script:failed = 0
function Check([string]$what, [bool]$ok) {
    Write-Host ("[save-guard] {0} {1}" -f $(if ($ok) { "PASS" } else { "FAIL" }), $what)
    if (-not $ok) { $script:failed++ }
}
function Send($run, [string[]]$lines) {
    $bytes = [Text.Encoding]::ASCII.GetBytes(($lines -join "`r`n") + "`r`n")
    for ($try = 1; ; $try++) {
        try {
            $f = [IO.File]::Open($run.pad, 'Append', 'Write', 'ReadWrite, Delete')
            try { $f.Write($bytes, 0, $bytes.Length) } finally { $f.Dispose() }
            return
        } catch [System.IO.IOException] { if ($try -ge 20) { throw }; Start-Sleep -Milliseconds 50 }
    }
}
function Text($run) {
    if (-not (Test-Path $run.log)) { return "" }
    $f = [IO.File]::Open($run.log, 'Open', 'Read', 'ReadWrite')
    try { return (New-Object IO.StreamReader($f)).ReadToEnd() } finally { $f.Close() }
}
function Boot([string]$name, [string]$build) {
    $folder = Join-Path $Dir $name
    New-Item -ItemType Directory -Force (Join-Path $folder "user") | Out-Null
    $run = @{ name = $name; folder = $folder; user = (Join-Path $folder "user"); log = (Join-Path $folder "game.log")
              pad = (Join-Path $folder "pad.txt"); done = $false }
    Set-Content -Path $run.pad -Value ""
    Set-Content -Path (Join-Path $run.user "language.txt") -Value "0"
    $ini = "display_mode=0`nfullscreen=0`nwindow_width=640`nwindow_height=360`nrender_1080p=0`nsupersampling=1`n" +
           "anisotropic=0`nfxaa=0`nshadow_filter_linear=0`nffx_effect=bilinear`nfps_cap=60"
    Set-Content -Path (Join-Path (Split-Path $build) "nhl_enhancements.ini") -Value $ini
    $env:NHL_VK_BACKEND = "1"; $env:NHL_DEV_PAD = $run.pad; $env:NHL_LOG_ASSET_OPENS = "1"; $env:NHL_FPS_CAP = "60"
    $env:NHL_VK_FULLSCREEN = "0"; $env:NHL_VK_WINDOW = "640x360"; $env:NHL_VK_SS = "1"
    $run.process = Start-Process -FilePath $build -WorkingDirectory $folder -PassThru -ArgumentList @(
        "--game_data_root", "`"$GameRoot`"", "--user_data_root", "`"$($run.user)`"",
        "--cache_root", "`"$(Join-Path $folder 'cache')`"", "--log_file", "`"$($run.log)`"")
    try { $run.process.PriorityClass = "BelowNormal" } catch {}
    return $run
}
function Stop-Run($run) {
    if (-not $run.process.HasExited) { $run.process.Kill(); $run.process.WaitForExit(10000) | Out-Null }
}
function ProfileFile([string]$user) {
    Get-ChildItem -Path $user -Recurse -File -Filter "PROFILE *" |
        Where-Object { $_.FullName -match "\\454109EC\\00000001\\" } | Select-Object -First 1
}
function HeaderFile([string]$user) {
    Get-ChildItem -Path $user -Recurse -File -Filter "PROFILE *.header" |
        Where-Object { $_.FullName -match "\\Headers\\" } | Select-Object -First 1
}
function Zero([string]$path, [int]$from) {
    $b = [IO.File]::ReadAllBytes($path)
    [Array]::Clear($b, $from, $b.Length - $from)
    [IO.File]::WriteAllBytes($path, $b)
}

if ($Lock) {
    $end = (Get-Date).AddMinutes(30)
    while ($true) {
        try { New-Item -ItemType File $Lock -ErrorAction Stop | Out-Null; break }
        catch { if ((Get-Date) -gt $end) { throw "lock $Lock held for 30 min" }; Start-Sleep -Seconds 5 }
    }
}
$runs = @()
try {
    foreach ($name in "new", "zeroed", "half", "missing", "renamed", "header", "intact", "old") {
        $old = Join-Path $Dir $name
        if (Test-Path $old) { Remove-Item -Recurse -Force $old }
    }
    # 1. A new player.
    $new = Boot "new" $exePath; $runs += $new
    $deadline = (Get-Date).AddSeconds($TimeoutSec); $picked = $false; $button = "A"
    while (-not $new.process.HasExited -and (Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 700
        $t = Text $new
        # The game saves a blank profile at sign-in too: the one after the picker holds the answers.
        $at = $t.IndexOf($PickerLine)
        if ($picked -and $t.Substring($at) -match "\[save-guard\] PROFILE .* backed up" -and $t.Contains("nhlmainmenubackground.big")) {
            $new.done = $true; break
        }
        if ($t.Contains("[db-open] db\nhlng.db") -and -not $t.Contains("PRESS START left")) { $button = "START" } else { $button = "A" }
        if (-not $picked -and $t.Contains($PickerLine)) {
            $picked = $true
            Send $new @("wait 2500", "shot picker_0", "LEFT", "wait 1200", "shot picker_1", "LEFT", "wait 1200",
                "shot picker_2", "LEFT", "wait 1200", "shot picker_3")
            Start-Sleep -Seconds 8
            continue
        }
        Send $new @("$button 100")
    }
    if (-not $new.done) { Send $new @("shot stuck"); Start-Sleep -Seconds 2 }
    $t = Text $new
    Start-Sleep -Seconds 2
    Stop-Run $new
    $order = @([regex]::Matches($t, "favorite selected=(\d+) ") | ForEach-Object { $_.Groups[1].Value } | Select-Object -First 3)
    Check "new: LEFT in the picker gives Winnipeg, Washington, Vegas (1 29 31; got $order)" ("$order" -eq "1 29 31")
    Check "new: the profile is flushed and backed up" $new.done
    if (-not $new.done) { exit 1 }

    # 2. The same player after the PC died.
    $cases = @("zeroed", "half", "missing", "renamed", "header", "intact")
    if ($OldExe) { $cases += "old" }
    $before = (Get-FileHash (ProfileFile $new.user).FullName).Hash
    foreach ($case in $cases) {
        $folder = Join-Path $Dir $case
        New-Item -ItemType Directory -Force $folder | Out-Null
        Copy-Item -Recurse $new.user (Join-Path $folder "user")
        $user = Join-Path $folder "user"
        $save = (ProfileFile $user).FullName; $header = (HeaderFile $user).FullName
        switch ($case) {
            { $_ -in "zeroed", "old" } { Zero $save 0; Zero $header 0 }
            "half" { Zero $save ([int]((Get-Item $save).Length / 2)) }
            "renamed" {
                Zero $save 0; Zero $header 0
                $name = "PROFILE 20300101000000"; $folderNow = Split-Path $save
                Rename-Item $save $name; Rename-Item $folderNow $name; Rename-Item $header "$name.header"
            }
            "header" { Zero $header 0 }
            "missing" { Remove-Item -Recurse (Split-Path $save); Remove-Item $header }
        }
    }
    $second = @(foreach ($case in $cases) { Boot $case $(if ($case -eq "old") { $OldExe } else { $exePath }); Start-Sleep -Seconds 1 })
    $runs += $second
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline -and @($second | Where-Object { -not $_.done }).Count) {
        Start-Sleep -Milliseconds 700
        foreach ($run in $second | Where-Object { -not $_.done }) {
            $t = Text $run
            $run.picker = $t.Contains($PickerLine)
            $run.menu = $t.Contains("nhlmainmenubackground.big")
            if ($run.picker -or $run.menu -or $run.process.HasExited) {
                Send $run @("wait 4000", "shot end"); $run.done = $true; continue
            }
            if ($t.Contains("PRESS START left")) {
                # No menu 12 s on: the first-run questions, answered with A up to the picker.
                if (-not $run.started) { $run.started = Get-Date }
                elseif (((Get-Date) - $run.started).TotalSeconds -gt 12) { Send $run @("A 100") }
            } elseif ($t.Contains("[db-open] db\nhlng.db")) { Send $run @("START 100") }
        }
    }
    Start-Sleep -Seconds 7
    foreach ($run in $second) {
        $t = Text $run
        $run.picker = $t.Contains($PickerLine)
        Stop-Run $run
        if ($run.name -eq "old") {
            Check "old: the build without the fix starts over (the picker shows)" $run.picker
            continue
        }
        Check "$($run.name): main menu, no first-run questions" ($run.menu -and -not $run.picker)
        $put = $t -match "\[save-guard\] PROFILE .* its $(if ($run.name -eq 'header') { 'lost header' } else { 'last good copy' }) is back"
        Check "$($run.name): put back $(if ($run.name -eq 'intact') { 'nothing' } else { 'the profile' })" ($put -eq ($run.name -ne "intact"))
        $save = ProfileFile $run.user
        Check "$($run.name): the profile is the one from before" ($save -and (Get-FileHash $save.FullName).Hash -eq $before)
    }
} finally {
    foreach ($run in $runs) { Stop-Run $run }
    if ($Lock) { Remove-Item $Lock -ErrorAction SilentlyContinue }
}
Write-Host "[save-guard] $(if ($script:failed) { "FAIL: $($script:failed) checks" } else { "PASS" }) (logs and shots in $Dir)"
exit [int]($script:failed -gt 0)
