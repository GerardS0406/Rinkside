#!/bin/bash
# Use the same inside-out signing order for the offline rehearsal and Developer ID.
set -euo pipefail
app=${1:?Launcher bundle}
identity=${2:?Signing identity}
timestamp=--timestamp
if [[ "$identity" == - ]]; then
    [[ ${MAC_UPDATE_FIXTURE:-} == 1 ]] || exit 1
    timestamp=--timestamp=none
fi
sign() { codesign --force --options runtime "$timestamp" --sign "$identity" "$1"; }
shopt -s nullglob
game="$app/Contents/Helpers/RinkSide.app"
for binary in "$game/Contents/MacOS/"{*.dylib,nhllegacy}; do sign "$binary"; done
sign "$game"
sign "$app/Contents/MacOS/nhl-legacy-builder"
framework="$app/Contents/Frameworks/Sparkle.framework"
for helper in "$framework/Versions/Current/"{XPCServices/*.xpc,Autoupdate,Updater.app}; do sign "$helper"; done
sign "$framework"
sign "$app"
codesign --verify --deep --strict "$app"
