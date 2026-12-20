#!/bin/bash
# Local builds only. Keep game executables and disc data out of releases.
set -euo pipefail
cd "$(dirname "$0")"
game=${1:-"$PWD/../out/macos/RinkSide.app"}
[[ $(uname -m) == arm64 && $(uname -s) == Darwin ]]
codesign --verify --deep --strict "$game"
version=$(plutil -extract CFBundleShortVersionString raw "$game/Contents/Info.plist")
grep -Fxq "version = \"$version\"" macos/payload/manifest.toml || { echo "Game version mismatch" >&2; exit 1; }
grep -Fxq "let rinkSideRelease = \"$version\"" macos/Online.swift || { echo "Game ticket version mismatch" >&2; exit 1; }
lipo -verify_arch arm64 "$game/Contents/MacOS/nhllegacy"
export CARGO_TARGET_DIR="${CARGO_TARGET_DIR:-$PWD/target}"
cargo build --locked --release -p rinkside -p nhl-legacy-builder
mkdir -p "$CARGO_TARGET_DIR/mac"
stage=$(mktemp -d "$CARGO_TARGET_DIR/mac/stage.XXXXXXXX")
app="$stage/RinkSide Launcher.app"
bin="$app/Contents/MacOS"
mkdir -p "$bin" "$app/Contents/Resources" "$app/Contents/Helpers"
cp macos/Launcher-Info.plist "$app/Contents/Info.plist"
cp "$game/Contents/Resources/RinkSide.icns" "$app/Contents/Resources/"
ditto "$game" "$app/Contents/Helpers/RinkSide.app"
ditto macos/payload "$app/Contents/Resources/payload"
for name in nhl-legacy-builder rinkside; do
    cp "$CARGO_TARGET_DIR/release/$name" "$bin/"
    lipo -verify_arch arm64 "$bin/$name"
    codesign --force --sign - "$bin/$name"
done
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"
echo "$app"
