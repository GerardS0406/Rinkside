"""Make and verify an offline Sparkle feed and a single whole-app update."""
import base64
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import xml.etree.ElementTree as ET

app, dest = map(Path, sys.argv[1:])
info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
version = info['CFBundleShortVersionString']
build = info['CFBundleVersion']
if not re.fullmatch(r'[0-9]+\.[0-9]+\.[0-9]+', version) or not build.isdecimal():
    raise ValueError('Invalid release metadata')
fixture = os.getenv('MAC_UPDATE_FIXTURE') == '1'
expected = 'org.rinkside.launcher' + ('.fixture' if fixture else '')
if info['CFBundleIdentifier'] != expected:
    raise ValueError('Wrong app for this channel')
base = ('https://updates.invalid' if fixture else 'https://github.com/rinkside15/Rinkside/releases')
if info['SUFeedURL'] != base + ('' if fixture else '/latest/download') + '/rinkside-macos.xml':
    raise ValueError('Unexpected feed')
if not all(info[k] for k in ('SURequireSignedFeed', 'SUVerifyUpdateBeforeExtraction',
                              'SURequireFeedBundleIdentifier')):
    raise ValueError('Missing Sparkle signature policy')
sign = Path(os.environ['RINKSIDE_SPARKLE_DIR']) / 'bin/sign_update'
key = os.environ.pop('MAC_UPDATE_PRIVATE_KEY').strip()
# Sparkle's current key format is an Ed25519 seed. Refuse to ship an
# update the public key embedded in the launcher would reject.
if len(base64.b64decode(key, validate=True)) != 32:
    raise ValueError('Use a current 32-byte Sparkle signing seed')
pub = subprocess.check_output(['xcrun', 'swift', str(Path(__file__).with_name('key.swift'))],
                              input=key, text=True).strip()
if pub != info['SUPublicEDKey']:
    raise ValueError('The update signing key does not match the launcher')
subprocess.run(['codesign', '--verify', '--deep', '--strict', app], check=True)
if not fixture and os.getenv('MAC_NOTARIZE') == 'true':
    subprocess.run(['xcrun', 'stapler', 'validate', app], check=True)
    subprocess.run(['spctl', '-a', '-t', 'exec', app], check=True)
dest.mkdir(parents=True, exist_ok=False)
archive = dest / f'RinkSide-{version}-macos-arm64.zip'
feed = dest / 'rinkside-macos.xml'
subprocess.run(['ditto', '-c', '-k', '--keepParent', app, archive], check=True)

def signing(*args):
    return subprocess.check_output([sign, '--ed-key-file', '-', *args],
                                   input=key+'\n', text=True).strip()

signature = signing('-p', archive)
signing('--verify', archive, signature)
namespace = 'http://www.andymatuschak.org/xml-namespaces/sparkle'
ET.register_namespace('sparkle', namespace)
rss = ET.Element('rss', version='2.0')
channel = ET.SubElement(rss, 'channel')
ET.SubElement(channel, 'title').text = 'RinkSide for Apple Silicon'
ET.SubElement(channel, f'{{{namespace}}}bundleIdentifier').text = expected
item = ET.SubElement(channel, 'item')
ET.SubElement(item, 'title').text = f'RinkSide {version}'
for name, value in [('version', build), ('shortVersionString', version),
                    ('minimumSystemVersion', info['LSMinimumSystemVersion'])]:
    ET.SubElement(item, f'{{{namespace}}}{name}').text = value
enclosure = ET.SubElement(item, 'enclosure', url=f'{base}/download/v{version}/{archive.name}',
                          length=str(archive.stat().st_size), type='application/octet-stream')
enclosure.set(f'{{{namespace}}}edSignature', signature)
ET.ElementTree(rss).write(feed, encoding='utf-8', xml_declaration=True)
signing(feed)
signing('--verify', feed)
print(f'Verified release {version}, build {build}, signed feed and {archive.name}')
