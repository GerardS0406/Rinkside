#!/bin/bash
# Never create a release, move a tag or replace an existing asset.
set -euo pipefail
[[ ${GITHUB_REPOSITORY:-} == rinkside15/Rinkside && ${MAC_PUBLISH_ENABLED:-} == true &&
   ${GITHUB_WORKFLOW:-} == 'Release Mac' && -z ${MAC_UPDATE_FIXTURE:-} ]] || exit 1
[[ "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || exit 1
tag="v$VERSION"
# From master only when asked to, for a release whose own tag cannot build.
[[ "$GITHUB_REF" == "refs/tags/$tag" || ( "$GITHUB_REF" == refs/heads/master && ${MAC_ATTACH:-} == true ) ]] || exit 1
repo="repos/$GITHUB_REPOSITORY"
zip="$1/RinkSide-$VERSION-macos-arm64.zip"
feed="$1/rinkside-macos.xml"
[[ -s "$zip" && -s "$feed" ]] || exit 1
check_target() {
    if [[ "$GITHUB_REF" == refs/heads/master ]]; then
        [[ $(gh api "$repo/compare/$tag...$GITHUB_SHA" --jq .status) == ahead ]] || exit 1
    else
        [[ $(gh api "$repo/commits/$tag" --jq .sha) == "$GITHUB_SHA" ]] || exit 1
    fi
    [[ $(gh api "$repo/releases/latest" --jq 'select(.draft == false and .prerelease == false) | .tag_name') == "$tag" ]] || exit 1
}
check_target
assets=$(gh api "$repo/releases/latest" --jq '.assets[].name')
if grep -Fxq -e "${zip##*/}" -e "${feed##*/}" <<< "$assets"; then
    echo "Mac assets already exist. Stop and review." >&2
    exit 1
fi
gh release upload "$tag" "$zip" --repo "$GITHUB_REPOSITORY"
check_target
gh release upload "$tag" "$feed" --repo "$GITHUB_REPOSITORY"
