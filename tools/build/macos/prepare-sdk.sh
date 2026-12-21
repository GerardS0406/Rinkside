#!/bin/bash
# Prepare a dedicated checkout. Never reset or clean an existing SDK tree.
set -euo pipefail
cd "$(dirname "$0")/../../.."
sdk=${REXSDK_DIR:?Choose a directory for a dedicated ReXGlue SDK checkout}
revision=f5a34069d3f0daeb2c7fa5a075a1e0a361ede149
if [[ ! -e "$sdk" ]]; then
    git init "$sdk"
    git -C "$sdk" remote add origin https://github.com/rexglue/rexglue-sdk.git
    git -C "$sdk" fetch --depth 1 origin "$revision"
    git -C "$sdk" checkout --detach "$revision"
fi
if [[ $(git -C "$sdk" rev-parse HEAD) != "$revision" ]]; then
    echo "Expected the Metal SDK at $revision. Choose a new REXSDK_DIR." >&2
    exit 1
fi
git -C "$sdk" submodule update --init --recursive --depth 1 --jobs 6
for patch in rexglue-metal rexglue-readonly-overlays rexglue-metal-netplay rexglue-metal-xma rexglue-metal-profile rexglue-metal-display rexglue-metal-shader-reuse rexglue-metal-warmup rexglue-metal-frames; do
    file="$PWD/tools/sdk/$patch.patch"
    if git -C "$sdk" apply --check "$file" 2>/dev/null; then
        git -C "$sdk" apply "$file"
    elif [[ $patch == rexglue-metal ]] &&
         cat "$file" "$PWD/tools/sdk/rexglue-metal-frames.patch" |
             git -C "$sdk" apply --reverse --check - 2>/dev/null; then
        # The frames patch extends WriteRegistersFromMem in the base patch.
        # Check both in reverse order without touching a prepared checkout.
        continue
    else
        git -C "$sdk" apply --reverse --check "$file"
    fi
done
