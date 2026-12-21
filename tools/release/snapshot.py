#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""The public source: a clean copy of the last commit, without this repository's history.

    python3 tools/release/snapshot.py [--out dist/public/sophicfire] [--list] [--no-commit]

Copies the files committed here (never the working tree's other files) into a repository of their own, leaving out
EXCLUDE below, with the command cards cut down to how a command is used (help_cards.py), then looks through every text
file for what must not go out (FORBIDDEN) and stops if it finds any. The copy is one commit; a later version adds one
commit for that release, so the public history is one commit a release. It has no remote, and nothing is uploaded: publishing is
publish_github.sh, after the owner's yes. A release is built from this copy, so what people download is what is public.

Beside it, <out>-files.txt lists what is in and <out>-left-out.txt what is not.
"""
import argparse
import fnmatch
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.dont_write_bytecode = True
sys.path.insert(0, HERE)
from help_cards import public_card  # noqa: E402

# (pattern, why). fnmatch's * also matches "/".
EXCLUDE = [
    ('data/*rhino8mac*', 'interface research'), ('data/toolbar_tooltips*', 'interface research'),
    ('tools/menu_ocr/*', 'interface research'), ('tools/toolbar_ocr/*', 'interface research'),
    ('tools/toolbar_docs/*', 'interface research'),
    ('tools/registry/build_registry.py', 'reads the interface research'),
    ('tools/registry/sidebar_homes.py', 'reads the interface research'),
    ('界面清单.md', 'interface research'), ('菜单清单.md', 'interface research'), ('按钮清单.md', 'interface research'),
    ('工具栏清单.md', 'interface research'), ('命令注册表设计.md', 'working notes'), ('技术选型.md', 'working notes'),
    ('examples/rhino_made*', 'made with Rhino'), ('examples/*.3dm', 'models'), ('examples/fillet_chamfer*', 'models'),
    ('data/mcp/eval/results/*', 'scoring runs'), ('tools/strategy_board_proto/*', 'a trial'),
    ('docs/案例笔记/*', 'working notes'), ('docs/建模逻辑示例/*', 'working notes'), ('docs/路线图.md', 'working notes'),
    ('docs/交互反馈.md', 'working notes'), ('docs/内核分层题.md', 'working notes'), ('docs/图标规范.md', 'working notes'),
    ('docs/tutorials/book/覆盖核对.md', 'working notes'), ('docs/tutorials/book/目录.md', 'working notes'),
    ('examples/README.md', 'about models left out'),
    ('docs/AI原生路线.md', 'working notes'), ('docs/images/*', 'early screenshots'),
]
# In, whatever EXCLUDE says: a test reads them (tests/test_node_crashes_40g.cpp).
INCLUDE = ('data/mcp/eval/results/node_bench/repros/',)
FORBIDDEN = [
    (r'/Users/(?!me/|me\b|\w*\.\.\.|you\b|<)\w+', "a folder on the owner's Mac"), (r'/Volumes/(?!")[\w ]+/', 'a drive'),
    (r'WD_BLACK|My Passport|claude-501|worktree-agent', 'a drive or a work folder'),
    (r'ghidra|逆向分析|反编译出', 'reverse-engineering notes'), (r'docs\.mcneel\.com', 'the research scripts'),
    (r'rhino8mac', 'interface research'), (r'[\w.+-]+@(gmail|icloud|qq|163|privaterelay)\.', 'an e-mail address'),
    (r'BEGIN [A-Z ]*PRIVATE KEY|sk-[A-Za-z0-9]{24,}|ghp_[A-Za-z0-9]{30,}|AKIA[0-9A-Z]{16}', 'a key'),
]
# Files that name a forbidden thing for a reason (this list itself).
ALLOW = {'tools/release/snapshot.py', 'tools/release/help_cards.py'}
# Third-party code kept as published: its authors' own copyright lines may give their e-mail addresses (three.js's
# meshopt libraries, miniz); only that check is skipped there, the others still run.
AUTHOR_EMAILS_OK = ('third_party/three/', 'third_party/miniz/', 'third_party/openskp/')
# Rapier's module (card THREE-PHYS) carries its WebAssembly inline as base64: by chance a stretch of it looks like a
# cloud key ("AKIA..."); only that check is skipped for it, the others still run.
INLINED_BINARY_OK = ('third_party/rapier/dist/',)
NAME, EMAIL = 'Wendong Wang', 'sophicfire@users.noreply.github.com'


def git(*args, cwd=ROOT, binary=False):
    r = subprocess.run(['git', '-c', 'core.quotepath=off', *args], cwd=cwd, capture_output=True)
    if r.returncode:
        sys.exit('snapshot.py: git %s: %s' % (' '.join(args[:3]), r.stderr.decode(errors='replace').strip()))
    return r.stdout if binary else r.stdout.decode()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--out', default=os.path.join(ROOT, 'dist', 'public', 'sophicfire'))
    ap.add_argument('--list', action='store_true', help='only say what would go in and what not')
    ap.add_argument('--no-commit', action='store_true')
    a = ap.parse_args()
    out = os.path.abspath(a.out)

    tracked, links = [], {}
    for e in git('ls-tree', '-r', '-z', 'HEAD', binary=True).decode().split('\0'):
        if e:
            meta, path = e.split('\t', 1)
            mode, _, sha = meta.split()
            if mode == '160000':
                links[path] = sha
            else:
                tracked.append(path)
    left, keep = [], []
    for p in tracked:
        why = None if p.startswith(INCLUDE) else next((w for pat, w in EXCLUDE if fnmatch.fnmatchcase(p, pat)), None)
        if not why and p.startswith('docs/commands/') and not p.endswith('.md'):
            why = 'working notes'
        (left.append((p, why)) if why else keep.append(p))

    cards = {}
    for p in [p for p in keep if p.startswith('docs/commands/')]:
        card = public_card(git('show', 'HEAD:' + p), os.path.basename(p)[:-3])
        if card:
            cards[p] = card
        else:
            keep.remove(p)
            left.append((p, 'working notes'))
    if a.list:
        print('\n'.join('%s\t%s' % x for x in sorted(left)))
        print('%d files in, %d left out' % (len(keep), len(left)))
        return

    if os.path.isdir(out):
        if not os.path.isdir(os.path.join(out, '.git')):
            sys.exit('snapshot.py: %s exists and is not a snapshot' % out)
        if git('remote', cwd=out).strip() and not os.environ.get('SF_SNAPSHOT_REMOTE_OK'):
            print('note: %s has a remote' % out)
        keep_set = set(keep)
        old = git('ls-files', '-z', cwd=out, binary=True).decode().split('\0')
        for p in old:
            f = os.path.join(out, p)
            if p and p not in links and p not in keep_set and os.path.isfile(f):
                os.remove(f)
    else:
        os.makedirs(out)
        git('init', '-q', '-b', 'main', cwd=out)

    # Written only when different, so a build there compiles only what changed.
    tar = subprocess.Popen(['git', 'archive', '--format=tar', 'HEAD'], cwd=ROOT, stdout=subprocess.PIPE)
    import tarfile
    want = set(keep)
    with tarfile.open(fileobj=tar.stdout, mode='r|') as t:
        for m in t:
            if m.name in want and m.isfile():
                dst = os.path.join(out, m.name)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                data = cards[m.name].encode() if m.name in cards else t.extractfile(m).read()
                same = False
                if os.path.isfile(dst):
                    with open(dst, 'rb') as f:
                        same = f.read() == data
                if not same:
                    with open(dst, 'wb') as f:
                        f.write(data)
                os.chmod(dst, 0o755 if m.mode & 0o100 else 0o644)
    if tar.wait():
        sys.exit('snapshot.py: git archive failed')

    bad = []
    for p in keep:
        with open(os.path.join(out, p), 'rb') as f:
            data = f.read()
        if b'\0' in data[:8000] or p in ALLOW:
            continue
        text = data.decode('utf-8', 'replace')
        for pat, what in FORBIDDEN:
            if what == 'an e-mail address' and p.startswith(AUTHOR_EMAILS_OK):
                continue
            if what == 'a key' and p.startswith(INLINED_BINARY_OK):
                continue
            for m in re.finditer(pat, text, re.I if 'ghidra' in pat else 0):
                bad.append('%s:%d: %s: %s' % (p, text.count('\n', 0, m.start()) + 1, what, m.group(0)[:60]))
    if bad:
        sys.exit('snapshot.py: these must not go out; nothing committed:\n  ' + '\n  '.join(bad[:60]) + '\n(%d places)' % len(bad))

    for path, sha in links.items():  # openNURBS: the same commit of the same public repository
        d = os.path.join(out, path)
        if not os.path.exists(os.path.join(d, '.git')):
            shutil.rmtree(d, ignore_errors=True)
            git('clone', '-q', '--no-hardlinks', os.path.join(ROOT, path), d, cwd=out)
            git('remote', 'set-url', 'origin', git('config', '-f', '.gitmodules', 'submodule.%s.url' % path).strip(), cwd=d)
        git('checkout', '-q', '--detach', sha, cwd=d)

    sparkle = os.path.join(ROOT, 'third_party', 'Sparkle')  # not committed (fetch_sparkle.sh gets it): for building here
    if os.path.isdir(sparkle) and not os.path.isdir(os.path.join(out, 'third_party', 'Sparkle')):
        shutil.copytree(sparkle, os.path.join(out, 'third_party', 'Sparkle'), symlinks=True)

    base = out.rstrip('/')
    with open(base + '-files.txt', 'w', encoding='utf-8') as f:
        f.write('\n'.join(sorted(keep) + ['%s (git submodule, %s)' % x for x in links.items()]) + '\n')
    with open(base + '-left-out.txt', 'w', encoding='utf-8') as f:
        f.write('\n'.join('%s\t%s' % x for x in sorted(left)) + '\n')
    size = sum(os.path.getsize(os.path.join(out, p)) for p in keep)
    print('%d files, %.0f MB; %d left out' % (len(keep), size / 1e6, len(left)))
    if a.no_commit:
        return
    git('add', '-A', cwd=out)
    if not git('status', '--porcelain', cwd=out).strip():
        print('no change since the last snapshot (%s)' % git('rev-parse', '--short', 'HEAD', cwd=out).strip())
        return
    version = re.search(r'project\(DNURBS VERSION (\d+\.\d+\.\d+)', open(os.path.join(out, 'CMakeLists.txt')).read()).group(1)
    # The same version made again before it was ever uploaded is still one commit.
    again = []
    has = subprocess.run(['git', 'log', '-1', '--format=%s'], cwd=out, capture_output=True, text=True)
    if has.returncode == 0 and has.stdout.strip() == 'Sophicfire ' + version and not git('branch', '-r', cwd=out).strip():
        again = ['--amend']
    git('-c', 'user.name=' + NAME, '-c', 'user.email=' + EMAIL, 'commit', '-q', *again, '-m',
        'Sophicfire %s' % version, cwd=out)
    print('commit %s in %s (no upload)' % (git('rev-parse', '--short', 'HEAD', cwd=out).strip(), out))


if __name__ == '__main__':
    main()
