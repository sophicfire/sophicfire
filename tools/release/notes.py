#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card RELEASE (docs/commands/release.md): the release notes, Chinese and English, from the template and CHANGELOG.md.

    python3 tools/release/notes.py <version> [--dmg <dmg>] [--out <file>]
    python3 tools/release/notes.py <version> --check      only check CHANGELOG.md has both languages for <version>

CHANGELOG.md has one section per version:

    ## 0.1.0 - 2026-12-20
    ### 中文
    - ...
    ### English
    - ...

notes.py fills tools/release/notes_template.md with that section's two lists, the date, the image's name, its SHA-256
(from <dmg>.sha256) and the oldest macOS it runs on (the app's LSMinimumSystemVersion inside dist/<version>). A version
without a section, or with an empty language, or still dated "unreleased", is refused.
"""
import argparse
import os
import plistlib
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HERE = os.path.dirname(os.path.abspath(__file__))


def section(version):
    text = open(os.path.join(ROOT, 'CHANGELOG.md'), encoding='utf-8').read()
    m = re.search(r'^## ' + re.escape(version) + r'\s*-\s*(\S+)\s*$(.*?)(?=^## |\Z)', text, re.M | re.S)
    if not m:
        sys.exit('notes.py: CHANGELOG.md has no "## %s - <date>" section' % version)
    date, body = m.group(1), m.group(2)
    parts = {}
    for lang, key in (('中文', 'zh'), ('English', 'en')):
        mm = re.search(r'^### ' + lang + r'\s*$(.*?)(?=^### |\Z)', body, re.M | re.S)
        parts[key] = mm.group(1).strip() if mm else ''
        if not parts[key]:
            sys.exit('notes.py: CHANGELOG.md %s has no "### %s" list' % (version, lang))
    return date, parts


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('version')
    ap.add_argument('--dmg')
    ap.add_argument('--out')
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--allow-unreleased', action='store_true', help='for trying the steps before the date is set')
    a = ap.parse_args()
    date, parts = section(a.version)
    if a.check:
        print('CHANGELOG.md %s (%s): both languages present' % (a.version, date))
        return
    if date.lower() == 'unreleased' and not a.allow_unreleased:
        sys.exit('notes.py: CHANGELOG.md %s is still dated "unreleased": put the release date there' % a.version)
    dist = os.path.join(ROOT, 'dist', a.version)
    dmg = a.dmg or os.path.join(dist, 'Sophicfire-%s.dmg' % a.version)
    sha = '(not made yet)'
    if os.path.exists(dmg + '.sha256'):
        sha = open(dmg + '.sha256').read().split()[0]
    min_macos = '?'
    plist = os.path.join(dist, 'Sophicfire.app', 'Contents', 'Info.plist')
    if os.path.exists(plist):
        with open(plist, 'rb') as f:
            min_macos = plistlib.load(f).get('LSMinimumSystemVersion', '?')
    template = open(os.path.join(HERE, 'notes_template.md'), encoding='utf-8').read()
    text = template.format(version=a.version, date=date, zh=parts['zh'], en=parts['en'], dmg=os.path.basename(dmg),
                           sha256=sha, min_macos=min_macos)
    out = a.out or os.path.join(dist, 'notes-%s.md' % a.version)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    open(out, 'w', encoding='utf-8').write(text)
    print(out)


if __name__ == '__main__':
    main()
