#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card RELEASE (docs/commands/release.md): set the version, in its one place.

    python3 tools/release/bump_version.py <x.y.z>      or  patch | minor | major

Writes it into CMakeLists.txt's project(DNURBS VERSION x.y.z ...) (everything else takes it from there: the app's
version, the MCP server's, Info.plist, the native packs' version checks) and adds an empty "## x.y.z - unreleased"
section with its 中文 and English headings to the top of CHANGELOG.md when there is none, for the notes to be written
into. Semantic versioning: patch for fixes, minor for new features, major for changes that break files or plug-ins.
A version not higher than the current one is refused. Changes nothing else (no commit, no tag).
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PATTERN = re.compile(r'(project\(DNURBS VERSION )(\d+)\.(\d+)\.(\d+)')


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    path = os.path.join(ROOT, 'CMakeLists.txt')
    text = open(path, encoding='utf-8').read()
    m = PATTERN.search(text)
    if not m:
        sys.exit('bump_version.py: no project(DNURBS VERSION x.y.z in CMakeLists.txt')
    cur = tuple(int(x) for x in m.groups()[1:])
    want = sys.argv[1]
    if want == 'patch':
        new = (cur[0], cur[1], cur[2] + 1)
    elif want == 'minor':
        new = (cur[0], cur[1] + 1, 0)
    elif want == 'major':
        new = (cur[0] + 1, 0, 0)
    elif re.fullmatch(r'\d+\.\d+\.\d+', want):
        new = tuple(int(x) for x in want.split('.'))
    else:
        sys.exit('bump_version.py: give x.y.z, patch, minor or major')
    if new <= cur:
        sys.exit('bump_version.py: %s is not higher than the current %s' % ('.'.join(map(str, new)), '.'.join(map(str, cur))))
    v = '.'.join(map(str, new))
    text = PATTERN.sub(lambda mm: mm.group(1) + v, text, count=1)
    open(path, 'w', encoding='utf-8').write(text)

    log = os.path.join(ROOT, 'CHANGELOG.md')
    body = open(log, encoding='utf-8').read() if os.path.exists(log) else '# Changelog\n'
    if not re.search(r'^## ' + re.escape(v) + r'\b', body, re.M):
        entry = '## %s - unreleased\n\n### 中文\n\n### English\n\n' % v
        first = re.search(r'^## ', body, re.M)
        body = body[:first.start()] + entry + body[first.start():] if first else body.rstrip('\n') + '\n\n' + entry
        open(log, 'w', encoding='utf-8').write(body)
    print('%s -> %s (CMakeLists.txt, CHANGELOG.md)' % ('.'.join(map(str, cur)), v))


if __name__ == '__main__':
    main()
