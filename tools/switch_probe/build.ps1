# Prerequisites: devkitA64 + libnx + devkitPro tools, Ninja on PATH, and
# mesa-switch's static Vulkan::Vulkan CONFIG package in portlibs/switch.
# No Mesa build is performed. Checked-in SPIR-V headers need no Vulkan SDK.
param([string]$DevkitPro = 'C:/devkitPro', [switch]$RebuildShaders)
$ErrorActionPreference = 'Stop'
$cmake = 'C:/Program Files/CMake/bin/cmake.exe'
$build = Join-Path $PSScriptRoot 'build'
$regen = if ($RebuildShaders) { 'ON' } else { 'OFF' }
& $cmake -S $PSScriptRoot -B $build -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$PSScriptRoot/switch-devkitA64.cmake" "-DDEVKITPRO=$DevkitPro" '-DCMAKE_BUILD_TYPE=Release' "-DPROBE_REBUILD_SHADERS=$regen" "-DVulkan_DIR=$DevkitPro/portlibs/switch/lib/cmake/Vulkan"
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed' }
& $cmake --build $build
if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
Write-Host "NRO: $build/nhl_probe.nro"
