#!/bin/bash
# A release uses the same local assembly, followed by separate signing.
set -euo pipefail
cd "$(dirname "$0")"
game=${1:-"$PWD/../out/macos/RinkSide.app"}
export CARGO_TARGET_DIR="${CARGO_TARGET_DIR:-$PWD/target}"
cargo build --locked --release -p rinkside -p nhl-legacy-builder
bash package-macos.sh "$game" "$CARGO_TARGET_DIR/release"
