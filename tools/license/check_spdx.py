#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Every source file of DNURBS's own says its licence on one of its first lines (CONTRIBUTING.md):

    // SPDX-License-Identifier: MPL-2.0      C++, Objective-C++, Swift
    # SPDX-License-Identifier: MPL-2.0       Python, shell, CMake

and right above it the copyright line (tools/license/add_copyright.py, the ctest "copyright").

Usage: python3 tools/license/check_spdx.py [--fix]

Looks at the files git tracks in src/, tests/, tools/, examples/, include/, nodepacks/ and the CMakeLists.txt files (third_party/ is other people's code
under its own licences and is left alone). Lists the ones without the line and exits 1; --fix adds it (after a #! line).
"""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TAG = 'SPDX-License-Identifier: MPL-2.0'
SLASH = {'.cpp', '.h', '.hpp', '.mm', '.m', '.swift'}
HASH = {'.py', '.sh', '.cmake'}


def comment_for(path):
    name = os.path.basename(path)
    ext = os.path.splitext(name)[1]
    if ext in SLASH:
        return '// '
    if ext in HASH or name == 'CMakeLists.txt':
        return '# '
    return None


def files():
    out = subprocess.run(['git', 'ls-files', '-z', '--', 'src', 'tests', 'tools', 'examples', 'include', 'nodepacks', 'CMakeLists.txt', '*CMakeLists.txt'],
                         cwd=ROOT, capture_output=True, check=True).stdout.decode('utf-8')
    seen = set()
    for p in out.split('\0'):
        if p and p not in seen and not p.startswith('third_party/') and comment_for(p):
            seen.add(p)
            yield p


def has_tag(text):
    return any(TAG in line for line in text.splitlines()[:5])


def add_tag(text, prefix):
    line = prefix + TAG + '\n'
    if text.startswith('#!'):
        first, _, rest = text.partition('\n')
        return first + '\n' + line + rest
    return line + text


def main():
    fix = '--fix' in sys.argv[1:]
    missing = []
    for p in files():
        full = os.path.join(ROOT, p)
        if not os.path.exists(full):
            continue
        with open(full, encoding='utf-8') as f:
            text = f.read()
        if has_tag(text):
            continue
        missing.append(p)
        if fix:
            with open(full, 'w', encoding='utf-8') as f:
                f.write(add_tag(text, comment_for(p)))
    if fix:
        print(f'SPDX line added to {len(missing)} files')
        return 0
    if missing:
        print(f'{len(missing)} files without "{TAG}" (python3 tools/license/check_spdx.py --fix adds it):')
        for p in missing[:50]:
            print('  ' + p)
        return 1
    print('SPDX: every file has it')
    return 0


if __name__ == '__main__':
    sys.exit(main())
