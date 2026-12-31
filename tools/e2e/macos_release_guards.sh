#!/bin/bash
# A disposable build-input ZIP and a fake CLI. Refuse mismatched commits,
# forks, existing assets, stale tags, failed uploads and an unexpected order.
set -euo pipefail
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export PYTHONDONTWRITEBYTECODE=1
python3 - "$work" <<'PY'
import hashlib, io, sys, zipfile
from pathlib import Path
from tools.release.macos.inputs import required, unpack

root = Path(sys.argv[1])
for kind in ('valid', 'checksum', 'traversal', 'extra', 'missing'):
    f = io.BytesIO()
    with zipfile.ZipFile(f, 'w') as z:
        for name in required:
            if kind != 'missing' or name != 'default.xex':
                z.writestr(name, 'placeholder')
        if kind == 'traversal':
            z.writestr('metal/dxc/../../unsafe.h', 'placeholder')
        if kind == 'extra':
            z.writestr('unexpected.bin', 'placeholder')
    f.seek(0)
    digest = hashlib.sha256(f.getvalue()).hexdigest() if kind != 'checksum' else '0'*64
    try:
        unpack(f, digest, root/kind/'game', root/kind/'metal')
    except ValueError:
        if kind == 'valid':
            raise
    else:
        assert kind == 'valid'
        assert (root/kind/'game/default.xex').read_text() == 'placeholder'
assert not (root/'traversal/unsafe.h').exists()
PY
cp tools/release/macos/attach.sh "$work/"
cd "$work"
ln -s /usr/bin/grep grep
cat >gh <<'SCRIPT'
#!/bin/bash
set -eu
case "$1 $2" in
    'api repos/rinkside15/Rinkside/commits/v1.2.3') echo "${COMMIT:-abc}" ;;
    'api repos/rinkside15/Rinkside/compare/v1.2.3...abc') echo "${COMPARE:-ahead}" ;;
    'api repos/rinkside15/Rinkside/releases/latest')
        if [[ "$4" == '.assets[].name' ]]; then echo "${ASSET:-Windows.zip}"
        else echo "${LATEST:-v1.2.3}"; fi ;;
    'release upload')
        [[ $# == 6 && "$3" == v1.2.3 && "$5" == --repo && "$6" == rinkside15/Rinkside ]] || exit 1
        echo "$4" >> calls
        [[ "${FAIL_UPLOAD:-0}" == 0 ]] ;;
    *) exit 1 ;;
esac
SCRIPT
chmod +x gh
echo dummy >RinkSide-1.2.3-macos-arm64.zip
echo dummy >rinkside-macos.xml
export GITHUB_REPOSITORY=rinkside15/Rinkside GITHUB_SHA=abc GITHUB_REF=refs/tags/v1.2.3
export GITHUB_WORKFLOW='Release Mac' VERSION=1.2.3 MAC_PUBLISH_ENABLED=true
unset MAC_UPDATE_FIXTURE GH_TOKEN GITHUB_TOKEN
export COMMIT=abc LATEST=v1.2.3 ASSET=Windows.zip FAIL_UPLOAD=0 MAC_UPDATE_FIXTURE=
# PATH contains only grep and our stub. No real gh, network or credentials.
simulate() { PATH="$work" /bin/bash attach.sh .; }
if GITHUB_REPOSITORY=owner/fork simulate || GITHUB_WORKFLOW=Release simulate ||
    GITHUB_REF=refs/heads/master simulate || GITHUB_REF=refs/heads/other MAC_ATTACH=true simulate ||
    GITHUB_REF=refs/heads/master MAC_ATTACH=true COMPARE=diverged simulate ||
    GITHUB_REF=refs/heads/master MAC_ATTACH=true LATEST=v1.2.4 simulate || MAC_PUBLISH_ENABLED=false simulate ||
    MAC_UPDATE_FIXTURE=1 simulate || COMMIT=wrong simulate || LATEST=v1.2.4 simulate ||
    ASSET=rinkside-macos.xml simulate || ASSET=RinkSide-1.2.3-macos-arm64.zip simulate; then exit 1; fi
[[ ! -f calls ]] || exit 1
if FAIL_UPLOAD=1 simulate; then exit 1; fi
[[ $(cat calls) == ./RinkSide-1.2.3-macos-arm64.zip ]] || exit 1
: >calls
simulate
printf '%s\n' ./RinkSide-1.2.3-macos-arm64.zip ./rinkside-macos.xml | cmp - calls
: >calls
GITHUB_REF=refs/heads/master MAC_ATTACH=true simulate
printf '%s\n' ./RinkSide-1.2.3-macos-arm64.zip ./rinkside-macos.xml | cmp - calls
echo 'Offline build input and publication guard checks passed.'
