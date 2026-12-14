#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Every file of Sophicfire's own carries its copyright line right above its licence line (CONTRIBUTING.md, NOTICE):

    // Copyright (c) 2026 Wendong Wang            C++, Objective-C++, Swift
    // SPDX-License-Identifier: MPL-2.0

    # Copyright (c) 2026 Wendong Wang             Python, shell, CMake
    # SPDX-License-Identifier: MPL-2.0

    /* Copyright (c) 2026 Wendong Wang */        a header whose licence line is a /* */ comment
    /* SPDX-License-Identifier: MPL-2.0 */

    <!-- Copyright (c) 2026 Wendong Wang -->     the icons (SVG), above the <svg> element
    <!-- SPDX-License-Identifier: MPL-2.0 -->

Usage: python3 tools/license/add_copyright.py [--check] [--list] [--no-svg]

The files: what git tracks in src/, tests/, tools/, examples/, include/, nodepacks/ and the CMakeLists.txt files (the
source files tools/license/check_spdx.py looks at), and the SVG icons in assets/ and examples/. third_party/ is other
people's code under their own licences and is never touched; nor is anything generated into build/.

Without options it adds what is missing (a file without its licence line gets both lines; one with it gets the copyright
line above it) and says how many files it changed. Running it again changes nothing. --check changes nothing: it lists
the files without both lines and exits 1 (the ctest "copyright"). --list prints the files it would change.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HOLDER = 'Copyright (c) 2026 Wendong Wang'
TAG = 'SPDX-License-Identifier: MPL-2.0'
SLASH = {'.cpp', '.h', '.hpp', '.mm', '.m', '.swift'}
HASH = {'.py', '.sh', '.cmake'}
SOURCE_DIRS = ['src', 'tests', 'tools', 'examples', 'include', 'nodepacks']
SVG_DIRS = ['assets', 'examples']
HEAD_LINES = 6  # both lines are looked for among a file's first lines


def kind_of(path):
    name = os.path.basename(path)
    ext = os.path.splitext(name)[1].lower()
    if ext in SLASH:
        return 'slash'
    if ext in HASH or name == 'CMakeLists.txt':
        return 'hash'
    if ext == '.svg':
        return 'svg'
    return None


def tracked(paths):
    out = subprocess.run(['git', 'ls-files', '-z', '--'] + paths, cwd=ROOT, capture_output=True, check=True).stdout
    return [p for p in out.decode('utf-8').split('\0') if p]


def files(with_svg=True):
    seen = set()
    for p in tracked(SOURCE_DIRS + ['CMakeLists.txt', '*CMakeLists.txt']):
        if p not in seen and not p.startswith(('third_party/', 'build/')) and kind_of(p) in ('slash', 'hash'):
            seen.add(p)
            yield p
    if with_svg:
        for p in tracked(SVG_DIRS):
            if p not in seen and not p.startswith(('third_party/', 'build/')) and kind_of(p) == 'svg':
                seen.add(p)
                yield p


def head(text, n=HEAD_LINES):
    return text.splitlines()[:n]


def has_both(text):
    lines = head(text)
    for i, line in enumerate(lines):
        if TAG in line:
            return i > 0 and HOLDER in lines[i - 1]
    return False


def with_copyright(text, kind):
    """The text with both lines (unchanged when it has them)."""
    if has_both(text):
        return text
    lines = text.split('\n')
    if kind == 'svg':
        # Above the root element, after an <?xml ...?> line if there is one. A licence line already there keeps its place.
        for i, line in enumerate(lines[:HEAD_LINES]):
            if TAG in line:
                lines.insert(i, '<!-- %s -->' % HOLDER)
                return '\n'.join(lines)
        at = 0
        # An <?xml ...?> prolog written on the same line as <svg ...>: split it off.
        m = re.match(r'^(<\?xml[^>]*\?>)\s*(<.*)$', lines[0]) if lines else None
        if m:
            lines[0:1] = [m.group(1), m.group(2)]
            at = 1
        elif lines and lines[0].startswith('<?xml'):
            at = 1
        lines[at:at] = ['<!-- %s -->' % HOLDER, '<!-- %s -->' % TAG]
        return '\n'.join(lines)
    # Source: the copyright line in the licence line's own comment style, right above it.
    for i, line in enumerate(lines[:HEAD_LINES]):
        if TAG in line:
            before, _, after = line.partition(TAG)
            lines.insert(i, before + HOLDER + after)
            return '\n'.join(lines)
    # No licence line either: both, after a #! line.
    prefix = '// ' if kind == 'slash' else '# '
    at = 1 if lines and lines[0].startswith('#!') else 0
    lines[at:at] = [prefix + HOLDER, prefix + TAG]
    return '\n'.join(lines)


def main(argv):
    check = '--check' in argv
    listing = '--list' in argv
    with_svg = '--no-svg' not in argv
    changed, total = [], 0
    for p in files(with_svg):
        full = os.path.join(ROOT, p)
        if not os.path.exists(full):
            continue
        total += 1
        with open(full, encoding='utf-8', newline='') as f:
            text = f.read()
        new = with_copyright(text, kind_of(p))
        if new == text:
            continue
        changed.append(p)
        if not check and not listing:
            with open(full, 'w', encoding='utf-8', newline='') as f:
                f.write(new)
    if listing:
        for p in changed:
            print(p)
        return 0
    if check:
        if changed:
            print('%d of %d files without both "%s" and "%s" above it '
                  '(python3 tools/license/add_copyright.py adds them):' % (len(changed), total, HOLDER, TAG))
            for p in changed[:50]:
                print('  ' + p)
            if len(changed) > 50:
                print('  ...')
            return 1
        print('Copyright: all %d files have it' % total)
        return 0
    print('Copyright line added to %d of %d files' % (len(changed), total))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
