# Independent libnx-only project: no Mesa, Vulkan, shaders or SDK checkout.
param([string]$DevkitPro = 'C:/devkitPro')
$ErrorActionPreference = 'Stop'
$cmake = 'C:/Program Files/CMake/bin/cmake.exe'
$build = Join-Path $PSScriptRoot 'memprobe/build'
& $cmake -S "$PSScriptRoot/memprobe" -B $build -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$PSScriptRoot/switch-devkitA64.cmake" "-DCMAKE_ASM_COMPILER=$DevkitPro/devkitA64/bin/aarch64-none-elf-gcc.exe" "-DDEVKITPRO=$DevkitPro" '-DCMAKE_BUILD_TYPE=Release'
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed' }
& $cmake --build $build
if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
Write-Host "NRO: $build/nhl_memprobe.nro"
