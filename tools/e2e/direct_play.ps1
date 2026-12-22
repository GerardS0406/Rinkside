# Start one Windows player against another build from this branch.
# .\tools\e2e\direct_play.ps1 -GameRoot D:\RinkSide\game -Join 192.168.1.5
# Use -Listen to host. The child gets its own profile and environment.
[CmdletBinding(DefaultParameterSetName='Host')]
param(
    [Parameter(Mandatory=$true)][string]$GameRoot,
    [Parameter(Mandatory=$true,ParameterSetName='Host')][switch]$Listen,
    [Parameter(Mandatory=$true,ParameterSetName='Guest')][ipaddress]$Join,
    [ValidateRange(1,65535)][int]$Port = 47700,
    [string]$Exe = "$PSScriptRoot\..\..\out\build\win-amd64-vk-ffx\nhllegacy.exe"
)
$ErrorActionPreference = 'Stop'
if ($Join -and $Join.AddressFamily -ne [Net.Sockets.AddressFamily]::InterNetwork) {
    throw 'Use the host IPv4 address.'
}
$game = (Resolve-Path -LiteralPath $GameRoot).Path
if (-not (Test-Path -LiteralPath (Join-Path $game 'default.xex'))) {
    throw 'Choose the game directory containing default.xex.'
}
$root = Join-Path $env:LOCALAPPDATA 'RinkSide\Direct Play'
$user = Join-Path $root 'user'
$cache = Join-Path $root 'cache'
$log = Join-Path $root 'direct-play.log'
New-Item -ItemType Directory -Path $user,$cache -Force | Out-Null
$launch = New-Object System.Diagnostics.ProcessStartInfo
$launch.FileName = (Resolve-Path -LiteralPath $Exe).Path
$launch.UseShellExecute = $false
$launch.WorkingDirectory = $root
$launch.Arguments = "--game_data_root `"$game`" --user_data_root `"$user`" --cache_root `"$cache`" --log_file `"$log`""
$vars = $launch.EnvironmentVariables
foreach ($key in @($vars.Keys)) {
    if ($key -match '^NHL_(NETPLAY|ONLINE|DEV_BENCHSEED|PROBE)') { $vars.Remove($key) }
}
$vars['NHL_VK_BACKEND'] = '1'
$vars['NHL_NETPLAY'] = if ($Listen) { 'host' } else { "join:$Join" }
$vars['NHL_NETPLAY_PORT'] = "$Port"
$vars['NHL_NETPLAY_HASH_EVERY'] = '0'
$vars['NHL_NETPLAY_CLOCK'] = 'quantized'
$vars['NHL_NETPLAY_FPS'] = '30'
$vars['NHL_NETPLAY_DELAY'] = '3'
[void][System.Diagnostics.Process]::Start($launch)
Write-Host "RinkSide Direct Play. Log at $log"
