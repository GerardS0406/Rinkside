#!/bin/bash
# Build and exercise native Metal 4 offscreen using local game shaders.
set -euo pipefail
cd "$(dirname "$0")/../.."
build="${RINKSIDE_METAL4_BUILD:-$PWD/out/metal4}"
shaders="${1:-$PWD/out/game/_compiled/shaders}"
if [[ ! -d "$shaders" ]]; then
    echo "Missing game shader directory: $shaders" >&2
    exit 1
fi

prefix="${RINKSIDE_METAL4_PREFIX:-}"
if [[ -z "$prefix" && -d "$PWD/../tools/shaders/include/glslang" ]]; then
    prefix="$PWD/../tools/shaders"
fi
if [[ -n "$prefix" ]]; then
    search="$prefix"
    export DYLD_LIBRARY_PATH="$prefix/lib${DYLD_LIBRARY_PATH:+:$DYLD_LIBRARY_PATH}"
else
    search="$(brew --prefix glslang);$(brew --prefix spirv-cross)"
fi

cmake -S shared/renderer/direct/metal4 -B "$build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$search"
cmake --build "$build"
otool -L "$build/metal4_check" > "$build/linked.txt"
if grep -Ei 'libvulkan|kosmickrisp|moltenvk' "$build/linked.txt"; then
    echo "Unexpected Vulkan dependency in Metal 4 build" >&2
    exit 1
fi
MTL_DEBUG_LAYER=1 "$build/metal4_check" "$shaders" 2>&1 | tee "$build/validation.log"
