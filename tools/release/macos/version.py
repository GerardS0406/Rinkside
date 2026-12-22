"""Stamp a disposable release checkout before compiling Swift or Rust."""
import os
import plistlib
import re
from pathlib import Path

def version(event, ref, manual):
    if event in ('push', 'release') and ref.startswith('refs/tags/v'):
        value = ref[len('refs/tags/v'):]
    elif event == 'workflow_dispatch':
        value = manual
        if ref.startswith('refs/tags/') and ref != 'refs/tags/v' + value:
            raise ValueError('manual version must agree with the selected tag')
    else:
        raise ValueError('expected a version tag, published release or manual run')
    if not re.fullmatch(r'(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2}', value):
        raise ValueError('expected a version like 0.33.14')
    return value

def stamp(root, value, build):
    if not re.fullmatch('[1-9][0-9]*', build):
        raise ValueError('expected a positive build number')
    mac = root / 'launcher/macos'
    changes = {}
    for path, pattern in (
        (mac / 'Online.swift', r'(?m)^(let rinkSideRelease = )"[0-9.]+"$'),
        (mac / 'payload/manifest.toml', r'(?m)^(version = )"[0-9.]+"$'),
    ):
        previous = path.read_text()
        new, count = re.subn(pattern, lambda m: m[1] + '"' + value + '"', previous)
        if count != 1:
            raise ValueError(f'expected one version in {path}')
        changes[path] = new.encode()
    for path in [mac / 'Info.plist', mac / 'Launcher-Info.plist']:
        info = plistlib.loads(path.read_bytes())
        info['CFBundleShortVersionString'] = value
        info['CFBundleVersion'] = build
        changes[path] = plistlib.dumps(info, sort_keys=False)
    for path, data in changes.items():
        path.write_bytes(data)

if __name__ == '__main__':
    v = version(os.environ['GITHUB_EVENT_NAME'], os.environ['GITHUB_REF'], os.getenv('INPUT_VERSION', ''))
    # The release number orders versions, the attempt distinguishes re-runs.
    build = str(int(os.environ['GITHUB_RUN_NUMBER']) * 1000 + int(os.environ['GITHUB_RUN_ATTEMPT']))
    stamp(Path.cwd(), v, build)
    with open(os.environ['GITHUB_OUTPUT'], 'a') as output:
        print(f'version={v}', file=output)
        print(f'build={build}', file=output)
