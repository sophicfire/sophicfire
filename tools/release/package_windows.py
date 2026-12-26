#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""The Windows package (docs/commands/release.md, "Windows"): run on Windows after the build, from a developer prompt.

  python tools/release/package_windows.py --build build --qt C:/deps/qt/6.8.3/msvc2022_64 --occt C:/deps/occt --out dist

Makes dist/Sophicfire-<version>-windows-x64.zip and, when Inno Setup is there, dist/Sophicfire-<version>-windows-x64.exe
(an installer for this user alone, no administrator needed). In both: Sophicfire.exe and SophicfireEdgeWorker.exe, the Qt
and OCCT libraries they use, the node packs, the fonts, Microsoft's C++ runtime, and every licence in ThirdParty.
Standard library only. Nothing is signed."""
import argparse
import glob
import hashlib
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))

# Every library that may ship, by the start of its file name, with its licence; another one stops the packaging.
KNOWN = [
    (r'Qt6', 'Qt, LGPL 3'), (r'TK[A-Z]', 'Open CASCADE Technology, LGPL 2.1 with the Open CASCADE exception'),
    (r'tbb', 'oneTBB, Apache 2.0'), (r'jemalloc', 'jemalloc, BSD-2-Clause'),
    (r'(msvcp|vcruntime|concrt|vccorlib)', "Microsoft's C++ runtime, redistributable"),
]


def say(s):
    print('[package] ' + s, flush=True)


def imports(path):
    text = subprocess.run(['dumpbin', '/nologo', '/dependents', path], capture_output=True, text=True, check=True).stdout
    return re.findall(r'^\s+(\S+\.dll)\s*$', text, re.I | re.M)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ('build', 'qt', 'occt', 'out'):
        ap.add_argument('--' + name, required=True)
    ap.add_argument('--jemalloc-licence', help='COPYING from jemalloc\'s source')
    ap.add_argument('--webview2', help="the WebView2 SDK, unpacked (its loader is linked in; its licence goes with the package)")
    a = ap.parse_args()
    version = re.search(r'project\(DNURBS VERSION ([0-9.]+)', open(os.path.join(ROOT, 'CMakeLists.txt'), encoding='utf-8').read()).group(1)
    app = os.path.join(a.out, 'Sophicfire')
    shutil.rmtree(app, ignore_errors=True)
    os.makedirs(app)
    for exe in ('Sophicfire.exe', 'SophicfireEdgeWorker.exe'):
        shutil.copy2(os.path.join(a.build, exe), app)
    shutil.copytree(os.path.join(a.build, 'nodepacks'), os.path.join(app, 'nodepacks'),
                    ignore=lambda d, names: [n for n in names if os.path.isfile(os.path.join(d, n)) and not n.lower().endswith('.dll')])
    shutil.copytree(os.path.join(ROOT, 'assets', 'fonts'), os.path.join(app, 'fonts'))
    # The render window (card THREE-RENDER): three.js, Rapier, Tidewater (card ENV) and the page, beside the program (RenderWindow::threeRoot).
    render = os.path.join(app, 'render')
    for name, src in (('three', os.path.join(ROOT, 'third_party', 'three')), ('rapier', os.path.join(ROOT, 'third_party', 'rapier')),
                      ('tidewater', os.path.join(ROOT, 'third_party', 'tidewater')),
                      ('render_window', os.path.join(ROOT, 'data', 'render_window'))):
        shutil.copytree(src, os.path.join(render, name))
    # esbuild (card THREE-JS, item 1): rewrites newer JavaScript, beside the program (code/CodeTranspile.cpp, esbuildPath).
    esbuild = os.path.join(ROOT, 'third_party', 'esbuild', 'win32-x64', 'esbuild.exe')
    sha = hashlib.sha256(open(esbuild, 'rb').read()).hexdigest()
    if sha not in open(os.path.join(ROOT, 'third_party', 'esbuild', 'README.md'), encoding='utf-8').read():
        sys.exit('package_windows.py: esbuild.exe is not the one its README.md records: ' + sha)
    os.makedirs(os.path.join(app, 'esbuild'))
    shutil.copy2(esbuild, os.path.join(app, 'esbuild'))

    # Qt: its own tool; then out with the plug-ins Sophicfire does not use.
    subprocess.run([os.path.join(a.qt, 'bin', 'windeployqt.exe'), '--release', '--no-compiler-runtime', '--no-system-d3d-compiler',
                    '--no-system-dxc-compiler', '--no-opengl-sw', '--no-translations', os.path.join(app, 'Sophicfire.exe')], check=True)
    shutil.rmtree(os.path.join(app, 'qmltooling'), ignore_errors=True)
    tr = os.path.join(app, 'translations')
    os.makedirs(tr)
    for name in ('qt_zh_CN.qm', 'qtbase_zh_CN.qm'):
        p = os.path.join(a.qt, 'translations', name)
        if os.path.isfile(p):
            shutil.copy2(p, tr)

    # OCCT, TBB and the C++ runtime: what is imported, and what that imports.
    redist = os.environ.get('VCToolsRedistDir', '')
    places = {}
    for root in (a.occt, os.path.join(redist, 'x64')):
        for p in glob.glob(os.path.join(root, '**', '*.dll'), recursive=True):
            low = p.lower().replace('\\', '/')
            if '/bind/' in low or 'debug' in low or '/win32/' in low:
                continue
            places.setdefault(os.path.basename(p).lower(), p)
    todo = glob.glob(os.path.join(app, '**', '*.exe'), recursive=True) + glob.glob(os.path.join(app, '**', '*.dll'), recursive=True)
    have = {os.path.basename(p).lower() for p in todo}
    absent = set()
    while todo:
        for name in imports(todo.pop()):
            low = name.lower()
            if low in have or low.startswith('api-ms-'):
                continue
            if low in places:
                shutil.copy2(places[low], app)
                have.add(low)
                todo.append(os.path.join(app, os.path.basename(places[low])))
            elif not os.path.isfile(os.path.join(os.environ['SystemRoot'], 'System32', name)):
                absent.add(name)
    if absent:
        sys.exit('package_windows.py: not found: ' + ', '.join(sorted(absent)))

    # Licences.
    third = os.path.join(app, 'ThirdParty')
    for d in ('Qt', 'OCCT', 'oneTBB'):
        os.makedirs(os.path.join(third, d))
    shutil.copy2(os.path.join(ROOT, 'LICENSE'), os.path.join(app, 'LICENSE.txt'))
    shutil.copy2(os.path.join(ROOT, 'NOTICE'), os.path.join(app, 'NOTICE.txt'))
    for name in ('LGPL-3.0.txt', 'GPL-3.0.txt'):
        shutil.copy2(os.path.join(HERE, 'licenses', name), os.path.join(third, 'Qt'))
    qt_version = os.path.basename(os.path.dirname(os.path.abspath(a.qt)))
    text = open(os.path.join(HERE, 'licenses', 'Qt-README-windows.txt'), encoding='utf-8').read()
    open(os.path.join(third, 'Qt', 'README.txt'), 'w', encoding='utf-8').write(text + '\nThis copy of Sophicfire uses Qt %s.\n' % qt_version)
    for name, folder in (('LICENSE_LGPL_21.txt', 'OCCT'), ('OCCT_LGPL_EXCEPTION.txt', 'OCCT')):
        found = glob.glob(os.path.join(a.occt, '**', name), recursive=True)
        if not found:
            sys.exit('package_windows.py: no ' + name)
        shutil.copy2(found[0], os.path.join(third, folder))
    tbb = [p for p in glob.glob(os.path.join(a.occt, '**', '*tbb*', '**', 'LICENSE*'), recursive=True)]
    if not tbb:
        sys.exit("package_windows.py: no licence of oneTBB's")
    shutil.copy2(tbb[0], os.path.join(third, 'oneTBB', 'LICENSE.txt'))
    os.makedirs(os.path.join(third, 'esbuild'))
    shutil.copy2(os.path.join(ROOT, 'third_party', 'esbuild', 'LICENSE'), os.path.join(third, 'esbuild', 'LICENSE.txt'))
    if 'jemalloc.dll' in have:
        if not a.jemalloc_licence or 'jemalloc' not in open(a.jemalloc_licence, encoding='utf-8').read():
            sys.exit("package_windows.py: jemalloc.dll is used and OCCT's package holds no licence of it: give --jemalloc-licence")
        os.makedirs(os.path.join(third, 'jemalloc'))
        shutil.copy2(a.jemalloc_licence, os.path.join(third, 'jemalloc', 'COPYING.txt'))
    if a.webview2:
        lic = os.path.join(a.webview2, 'LICENSE.txt')
        if not os.path.isfile(lic):
            sys.exit('package_windows.py: no LICENSE.txt in the WebView2 SDK')
        os.makedirs(os.path.join(third, 'WebView2'))
        shutil.copy2(lic, os.path.join(third, 'WebView2', 'LICENSE.txt'))
        if os.path.isfile(os.path.join(a.webview2, 'NOTICE.txt')):
            shutil.copy2(os.path.join(a.webview2, 'NOTICE.txt'), os.path.join(third, 'WebView2', 'NOTICE.txt'))
    lines, unknown = ['Libraries in this folder besides Sophicfire itself, all unmodified and loaded when it starts.', ''], []
    for p in sorted(glob.glob(os.path.join(app, '**', '*.dll'), recursive=True)):
        rel = os.path.relpath(p, app).replace('\\', '/')
        if rel.startswith('nodepacks/'):
            continue
        lic = next((l for k, l in KNOWN if re.match(k, os.path.basename(p), re.I)), None)
        if not lic and '/' in rel and os.path.isfile(os.path.join(a.qt, 'plugins', rel)):
            lic = 'Qt plug-in, LGPL 3'
        if not lic:
            unknown.append(rel)
        lines.append('%s: %s' % (rel, lic))
    lines += ['', 'esbuild/esbuild.exe: esbuild 0.21.5, MIT; unmodified, run as a process of its own (https://github.com/evanw/esbuild)',
              '', 'OCCT 7.9.3 source: https://github.com/Open-Cascade-SAS/OCCT/releases/tag/V7_9_3',
              'oneTBB source: https://github.com/uxlfoundation/oneTBB/releases', 'jemalloc source: https://github.com/jemalloc/jemalloc/releases']
    open(os.path.join(third, 'BUNDLED.txt'), 'w', encoding='utf-8').write('\n'.join(lines) + '\n')
    if unknown:
        sys.exit('package_windows.py: no licence recorded for: ' + ', '.join(unknown))

    base = os.path.join(a.out, 'Sophicfire-%s-windows-x64' % version)
    made = [shutil.make_archive(base, 'zip', a.out, 'Sophicfire')]
    iscc = shutil.which('iscc') or os.path.join(os.environ.get('ProgramFiles(x86)', ''), 'Inno Setup 6', 'ISCC.exe')
    if os.path.isfile(iscc):
        subprocess.run([iscc, '/Q', '/DAppVersion=' + version, '/DAppFolder=' + os.path.abspath(app), '/O' + os.path.abspath(a.out),
                        '/F' + os.path.basename(base), os.path.join(HERE, 'windows_installer.iss')], check=True)
        made.append(base + '.exe')
    else:
        say('no Inno Setup here: no installer')
    for p in made:
        say('%s  %s  %.1f MB' % (hashlib.sha256(open(p, 'rb').read()).hexdigest(), os.path.basename(p), os.path.getsize(p) / 1048576))


if __name__ == '__main__':
    main()
