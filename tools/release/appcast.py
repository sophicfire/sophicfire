#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card RELEASE (docs/commands/release.md, "Sparkle"): appcast.xml, what installed copies read to learn of a newer version.

    python3 tools/release/appcast.py <version> --url <where the .dmg is downloaded from> [--page <release page>]

Run on the finished (stapled) image: dist/<version>/Sophicfire-<version>.dmg and the app beside it. It has that one
version: its number, the oldest macOS, the image's address, length and EdDSA signature, and CHANGELOG.md's section in
both languages. The file is then signed itself, as the app asks (SURequireSignedFeed). Both signatures come from
Sparkle's sign_update with the owner's private key, read from the login keychain by that tool; nothing here sees it.
(--ed-key-file, --dmg, --plist, --out: for tests with a throwaway key.)
"""
import argparse
import os
import plistlib
import re
import subprocess
import sys
import time
from xml.sax.saxutils import escape, quoteattr

from notes import section

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOL = os.path.join(ROOT, 'third_party', 'Sparkle', 'bin', 'sign_update')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('version')
    ap.add_argument('--url', required=True)
    ap.add_argument('--page')
    ap.add_argument('--dmg')
    ap.add_argument('--plist')
    ap.add_argument('--out')
    ap.add_argument('--ed-key-file')
    ap.add_argument('--notes-from', help="another version's CHANGELOG.md section (tests)")
    a = ap.parse_args()
    dist = os.path.join(ROOT, 'dist', a.version)
    dmg = a.dmg or os.path.join(dist, 'Sophicfire-%s.dmg' % a.version)
    out = a.out or os.path.join(dist, 'appcast.xml')
    if not os.path.exists(TOOL):
        sys.exit('appcast.py: no %s (tools/release/fetch_sparkle.sh)' % TOOL)
    with open(a.plist or os.path.join(dist, 'Sophicfire.app', 'Contents', 'Info.plist'), 'rb') as f:
        plist = plistlib.load(f)
    if plist['CFBundleVersion'] != a.version:
        sys.exit('appcast.py: the app is %s, not %s' % (plist['CFBundleVersion'], a.version))
    key = ['--ed-key-file', a.ed_key_file] if a.ed_key_file else []
    made = subprocess.run([TOOL] + key + [dmg], capture_output=True, text=True)
    sign = re.search(r'sparkle:edSignature="([^"]+)"', made.stdout)
    if made.returncode or not sign:
        sys.exit('appcast.py: sign_update: ' + (made.stderr or made.stdout))
    _date, parts = section(a.notes_from or a.version)
    item = ['      <title>Sophicfire %s</title>' % escape(a.version), '      <sparkle:version>%s</sparkle:version>' % escape(a.version),
            '      <sparkle:shortVersionString>%s</sparkle:shortVersionString>' % escape(a.version),
            '      <pubDate>%s</pubDate>' % time.strftime('%a, %d %b %Y %H:%M:%S +0000', time.gmtime())]
    if plist.get('LSMinimumSystemVersion'):
        item.append('      <sparkle:minimumSystemVersion>%s</sparkle:minimumSystemVersion>' % escape(plist['LSMinimumSystemVersion']))
    for lang, key_ in (('en', 'en'), ('zh-Hans', 'zh')):
        item.append('      <description xml:lang="%s" sparkle:format="markdown">%s</description>' % (lang, escape(parts[key_])))
    if a.page:
        item.append('      <sparkle:fullReleaseNotesLink>%s</sparkle:fullReleaseNotesLink>' % escape(a.page))
    item.append('      <enclosure url=%s length="%d" type="application/octet-stream" sparkle:edSignature="%s"/>' % (quoteattr(a.url), os.path.getsize(dmg), sign.group(1)))
    with open(out, 'w', encoding='utf-8') as f:
        f.write('<?xml version="1.0" encoding="utf-8"?>\n<rss version="2.0" xmlns:sparkle="http://www.andymatuschak.org/xml-namespaces/sparkle">\n  <channel>\n'
                '    <title>Sophicfire</title>\n    <item>\n' + '\n'.join(item) + '\n    </item>\n  </channel>\n</rss>\n')
    for cmd in ([TOOL] + key + [out], [TOOL] + key + ['--verify', out], [TOOL] + key + ['--verify', dmg, sign.group(1)]):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            sys.exit('appcast.py: %s: %s' % (' '.join(cmd[-2:]), r.stderr or r.stdout))
    print(out)


if __name__ == '__main__':
    main()
