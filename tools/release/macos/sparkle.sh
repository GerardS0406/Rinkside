#!/bin/bash
# Fetch an exact, verified release. Use a fresh per-job directory.
set -euo pipefail
: "${RINKSIDE_SPARKLE_DIR:?Choose an empty directory for Sparkle}"
mkdir "$RINKSIDE_SPARKLE_DIR"
cd "$RINKSIDE_SPARKLE_DIR"
curl --proto '=https' --proto-redir '=https' --fail --silent --show-error --location --retry 3 \
  https://github.com/sparkle-project/Sparkle/releases/download/2.11.0/Sparkle-2.11.0.tar.xz -o sparkle.tar.xz
echo '34940e60a4f8a0b1c3bcbb8a6ecc15a0708b55d0b667e9a3bfc732df354bb89e  sparkle.tar.xz' | shasum -a 256 -c -
tar xf sparkle.tar.xz ./Sparkle.framework ./bin ./LICENSE
codesign --verify --deep --strict Sparkle.framework
