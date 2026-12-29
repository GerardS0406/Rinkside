#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
game=${1:?Game bundle}
programs=${2:?Directory containing the native programs}
export CARGO_TARGET_DIR="${CARGO_TARGET_DIR:-$PWD/target}"
[[ $(uname -sm) == 'Darwin arm64' ]] || exit 1
codesign --verify --deep --strict "$game"
version=$(plutil -extract CFBundleShortVersionString raw "$game/Contents/Info.plist")
grep -Fxq "version = \"$version\"" macos/payload/manifest.toml || { echo "Game version mismatch" >&2; exit 1; }
grep -Fxq "let rinkSideRelease = \"$version\"" macos/Online.swift || { echo "Game ticket version mismatch" >&2; exit 1; }
lipo "$game/Contents/MacOS/nhllegacy" -verify_arch arm64
mkdir -p "$CARGO_TARGET_DIR/mac"
stage=$(mktemp -d "$CARGO_TARGET_DIR/mac/stage.XXXXXXXX")
app="$stage/RinkSide Launcher.app"
bin="$app/Contents/MacOS"
mkdir -p "$bin" "$app/Contents/Resources" "$app/Contents/Helpers"
cp macos/Launcher-Info.plist "$app/Contents/Info.plist"
cp "$game/Contents/Resources/RinkSide.icns" "$app/Contents/Resources/"
ditto "$game" "$app/Contents/Helpers/RinkSide.app"
if [[ -n ${RINKSIDE_METAL4_APP:-} ]]; then
    helper="$RINKSIDE_METAL4_APP"
    codesign --verify --deep --strict "$helper"
    [[ $(plutil -extract CFBundleShortVersionString raw "$helper/Contents/Info.plist") == "$version" ]]
    cmp "$game/Contents/MacOS/nhllegacy" "$helper/Contents/MacOS/nhllegacy"
    ditto "$helper" "$app/Contents/Helpers/RinkSide Metal 4.app"
fi
ditto macos/payload "$app/Contents/Resources/payload"
if [[ -n ${RINKSIDE_SPARKLE_DIR:-} ]]; then
    mkdir -p "$app/Contents/Frameworks"
    ditto "$RINKSIDE_SPARKLE_DIR/Sparkle.framework" "$app/Contents/Frameworks/Sparkle.framework"
    cp "$RINKSIDE_SPARKLE_DIR/LICENSE" "$app/Contents/Resources/Sparkle-LICENSE"
    otool -L "$programs/rinkside" | grep -F '@rpath/Sparkle.framework/' >/dev/null
    python3 ../tools/release/macos/configure_updates.py "$app"
elif otool -L "$programs/rinkside" | grep -F '@rpath/Sparkle.framework/' >/dev/null; then
    echo 'Missing Sparkle configuration for update-enabled launcher' >&2
    exit 1
fi
for name in nhl-legacy-builder rinkside; do
    cp "$programs/$name" "$bin/"
    lipo "$bin/$name" -verify_arch arm64
    codesign --force --sign - "$bin/$name"
done
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"
echo "$app"
