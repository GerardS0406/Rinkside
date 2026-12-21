"""Run before signing. Only the upstream channel and inert fixtures are valid."""
import base64
import os
import plistlib
import sys
from pathlib import Path

app = Path(sys.argv[1])
info = app / 'Contents/Info.plist'
game = app / 'Contents/Helpers/RinkSide.app/Contents/Info.plist'
launcher = plistlib.loads(info.read_bytes())
helper = plistlib.loads(game.read_bytes())
for field in ('CFBundleShortVersionString', 'CFBundleVersion'):
    if launcher[field] != helper[field]:
        raise ValueError('Game and launcher must share a stamped release and build number')
pub = os.environ['MAC_UPDATE_PUBLIC_KEY']
if len(base64.b64decode(pub, validate=True)) != 32:
    raise ValueError('Expected a Sparkle Ed25519 public key')
test = os.environ.get('MAC_UPDATE_FIXTURE') == '1'
url = ('https://updates.invalid' if test else
       'https://github.com/rinkside15/Rinkside/releases/latest/download')
if test:
    launcher['CFBundleIdentifier'] += '.fixture'
launcher.update(SUFeedURL=url + '/rinkside-macos.xml', SUPublicEDKey=pub,
                SURequireSignedFeed=True, SURequireFeedBundleIdentifier=True,
                SUVerifyUpdateBeforeExtraction=True, SUSignedFeedFailureExpirationInterval=0,
                SUAllowsPackageUpdates=False, SUEnableAutomaticChecks=False,
                SUAutomaticallyUpdate=False)
info.write_bytes(plistlib.dumps(launcher, sort_keys=False))
