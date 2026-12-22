#!/bin/bash
# Only run on an ephemeral hosted runner in the protected upstream environment.
set -euo pipefail
[[ ${GITHUB_REPOSITORY:-} == rinkside15/Rinkside && ${MAC_RUNNER:-} == github-hosted &&
   ${MAC_PUBLISH_ENABLED:-} == true && -z ${MAC_UPDATE_FIXTURE:-} ]] || exit 1
app=${1:?Expected assembled launcher path}
[[ $(plutil -extract CFBundleIdentifier raw "$app/Contents/Info.plist") == org.rinkside.launcher ]] || exit 1
umask 077
dir=$(mktemp -d "$RUNNER_TEMP/sign.XXXXXXXX")
chain="$dir/signing.keychain-db"
password=$(openssl rand -hex 32)
previous=()
while IFS= read -r line; do previous+=("$line"); done < <(security list-keychains -d user | sed -E 's/^ *"//;s/"$//')
cleanup() {
    security list-keychains -d user -s "${previous[@]}" || true
    security delete-keychain "$chain" || true
    rm -rf "$dir"
}
trap cleanup EXIT
printf '%s' "$MAC_CERT_P12" | base64 -D > "$dir/developer.p12"
printf '%s' "$MAC_NOTARY_P8" | base64 -D > "$dir/AuthKey.p8"
unset MAC_CERT_P12 MAC_NOTARY_P8
security create-keychain -p "$password" "$chain"
security set-keychain-settings -lut 21600 "$chain"
security unlock-keychain -p "$password" "$chain"
security import "$dir/developer.p12" -k "$chain" -P "$MAC_CERT_PASSWORD" -T /usr/bin/codesign
unset MAC_CERT_PASSWORD
security list-keychains -d user -s "$chain" "${previous[@]}"
security set-key-partition-list -S apple-tool:,apple:,codesign: -s -k "$password" "$chain" >/dev/null
identity=$(security find-identity -v -p codesigning "$chain" | awk '/"Developer ID Application:/{print $2}')
[[ "$identity" =~ ^[A-Fa-f0-9]{40}$ ]] || { echo "Expected one Developer ID Application identity"; exit 1; }
bash tools/release/macos/sign-bundle.sh "$app" "$identity"
ditto -c -k --keepParent "$app" "$dir/submission.zip"
xcrun notarytool submit "$dir/submission.zip" --wait --key "$dir/AuthKey.p8" \
    --key-id "$MAC_NOTARY_KEY_ID" --issuer "$MAC_NOTARY_ISSUER"
xcrun stapler staple "$app"
xcrun stapler validate "$app"
spctl --assess --type execute "$app"
