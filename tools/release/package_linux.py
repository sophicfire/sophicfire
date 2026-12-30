#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""The Linux package (docs/commands/linux.md): run on Linux after the build; needs patchelf.

  python3 tools/release/package_linux.py --build build --qt ~/deps/qt/6.8.3/gcc_64 --occt ~/deps/occt --out dist

Makes dist/Sophicfire-<version>-linux-x86_64.tar.xz: one folder that runs from anywhere. In it: the program, the Qt, OCCT
and other libraries it uses (lib, plugins), the node packs, the fonts, three.js, esbuild, and every licence in ThirdParty.
What every desktop has already (the C and C++ libraries, OpenGL, X11, fontconfig ...) is not packed. Standard library only."""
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

# Every library that may ship, by the start of its file name, with its licence; one that is in neither list stops the packaging.
KNOWN = [
    (r'libQt6', 'Qt, LGPL 3'), (r'libicu', 'ICU, Unicode License (as it comes with Qt)'),
    (r'libTK(ernel|[A-Z])', 'Open CASCADE Technology, LGPL 2.1 with the Open CASCADE exception'),
    (r'libtbb', 'oneTBB, Apache 2.0'), (r'libxcb-', 'XCB, MIT/X11'), (r'libxkbcommon', 'libxkbcommon, MIT/X11'),
]
# The system's own: they belong to the machine's graphics driver, C library and desktop, and must not come from elsewhere.
SYSTEM = (r'(ld-linux|linux-vdso|libc|libm|libdl|librt|libpthread|libresolv|libutil|libstdc\+\+|libgcc_s|libGL|libEGL|libGLX|libOpenGL|'
          r'libGLdispatch|libX\w*|libX11-xcb|libxcb|libfontconfig|libfreetype|libexpat|libz|libbz2|libpng16|libbrotli\w*|libuuid|'
          r'libglib-2|libgthread-2|libgobject-2|libgio-2|libgmodule-2|libpcre2-8|libffi|libmount|libblkid|libselinux|libdbus-1|libsystemd|'
          r'libcap|libgcrypt|libgpg-error|liblz4|liblzma|libzstd|libgssapi_krb5|libkrb5|libkrb5support|libk5crypto|libcom_err|'
          r'libkeyutils|libbsd|libmd)[-.\d]*\.so')
# Of Qt's plug-ins, the ones used: X11 (a Wayland desktop runs it through XWayland), no screen, input methods, pictures, HTTPS.
PLUGINS = ['platforms/libqxcb.so', 'platforms/libqoffscreen.so', 'xcbglintegrations/*.so', 'platforminputcontexts/*.so', 'imageformats/*.so',
           'iconengines/*.so', 'platformthemes/libqxdgdesktopportal.so', 'tls/*.so']
NOT_USED = ('virtualkeyboard', 'libqpdf')  # their own Qt modules are not used

MENU = '''#!/bin/sh
# Puts Sophicfire in this user's applications menu (run again after moving the folder). Undo: delete the file it names.
here=$(cd "$(dirname "$0")" && pwd)
to="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
mkdir -p "$to"
cat > "$to/sophicfire.desktop" <<END
[Desktop Entry]
Type=Application
Name=Sophicfire
Comment=NURBS modeler
Comment[zh_CN]=NURBS 建模
Exec="$here/Sophicfire" %f
Icon=$here/sophicfire.svg
Categories=Graphics;3DGraphics;Engineering;
StartupWMClass=Sophicfire
END
echo "$to/sophicfire.desktop"
'''


def say(s):
    print('[package] ' + s, flush=True)


def fail(s):
    sys.exit('package_linux.py: ' + s)


def is_elf(p):
    with open(p, 'rb') as f:
        return f.read(4) == b'\x7fELF'


def uses(path, dirs):
    """The libraries a program or library is linked with, all levels: name -> where it was found."""
    env = {k: v for k, v in os.environ.items() if k != 'LD_LIBRARY_PATH'}
    if dirs:
        env['LD_LIBRARY_PATH'] = ':'.join(dirs)
    text = subprocess.run(['ldd', path], capture_output=True, text=True, env=env).stdout
    out = {}
    for line in text.splitlines():
        m = re.match(r'\s*(\S+) => (.+?)(?: \(0x|$)', line)
        if m:
            out[m.group(1)] = m.group(2).strip()
    return out


def licence_of_package(lib):
    """Debian's own record of a system library's licence."""
    real = os.path.realpath(lib)
    for p in (real, real.replace('/usr/lib/', '/lib/', 1), lib):
        r = subprocess.run(['dpkg', '-S', p], capture_output=True, text=True)
        if r.returncode == 0:
            package = r.stdout.split(':')[0]
            found = '/usr/share/doc/%s/copyright' % package
            if os.path.isfile(found):
                return package, found
    fail('no licence text of ' + lib)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ('build', 'qt', 'occt', 'out'):
        ap.add_argument('--' + name, required=True)
    a = ap.parse_args()
    a.qt, a.occt = os.path.abspath(os.path.expanduser(a.qt)), os.path.abspath(os.path.expanduser(a.occt))
    version = re.search(r'project\(DNURBS VERSION ([0-9.]+)', open(os.path.join(ROOT, 'CMakeLists.txt'), encoding='utf-8').read()).group(1)
    app = os.path.join(os.path.abspath(a.out), 'Sophicfire')
    shutil.rmtree(app, ignore_errors=True)
    lib = os.path.join(app, 'lib')
    os.makedirs(lib)
    exe = os.path.join(app, 'Sophicfire')
    shutil.copy2(os.path.join(a.build, 'Sophicfire'), exe)
    shutil.copytree(os.path.join(a.build, 'nodepacks'), os.path.join(app, 'nodepacks'),
                    ignore=lambda d, names: [n for n in names if os.path.isfile(os.path.join(d, n)) and not n.endswith('.so')])
    shutil.copytree(os.path.join(ROOT, 'assets', 'fonts'), os.path.join(app, 'fonts'))
    # three.js: also what scripts build models with. No render window here yet, so not Rapier, Tidewater or its page.
    shutil.copytree(os.path.join(ROOT, 'third_party', 'three'), os.path.join(app, 'render', 'three'))
    esbuild = os.path.join(ROOT, 'third_party', 'esbuild', 'linux-x64', 'esbuild')
    sha = hashlib.sha256(open(esbuild, 'rb').read()).hexdigest()
    if sha not in open(os.path.join(ROOT, 'third_party', 'esbuild', 'README.md'), encoding='utf-8').read():
        fail('esbuild is not the one its README.md records: ' + sha)
    os.makedirs(os.path.join(app, 'esbuild'))
    shutil.copy2(esbuild, os.path.join(app, 'esbuild'))
    os.chmod(os.path.join(app, 'esbuild', 'esbuild'), 0o755)
    shutil.copy2(os.path.join(ROOT, 'assets', 'app', 'DNURBS.svg'), os.path.join(app, 'sophicfire.svg'))
    with open(os.path.join(app, 'add-to-menu.sh'), 'w', encoding='utf-8') as f:
        f.write(MENU)
    os.chmod(os.path.join(app, 'add-to-menu.sh'), 0o755)

    # Qt's plug-ins and Chinese translations.
    for pattern in PLUGINS:
        found = [p for p in glob.glob(os.path.join(a.qt, 'plugins', pattern)) if not any(n in p for n in NOT_USED)]
        if not found:
            fail('no Qt plug-in ' + pattern)
        for p in found:
            to = os.path.join(app, 'plugins', os.path.relpath(p, os.path.join(a.qt, 'plugins')))
            os.makedirs(os.path.dirname(to), exist_ok=True)
            shutil.copy2(p, to)
    os.makedirs(os.path.join(app, 'translations'))
    for name in ('qt_zh_CN.qm', 'qtbase_zh_CN.qm'):
        p = os.path.join(a.qt, 'translations', name)
        if os.path.isfile(p):
            shutil.copy2(p, os.path.join(app, 'translations'))
    with open(os.path.join(app, 'qt.conf'), 'w') as f:
        f.write('[Paths]\nPrefix=.\nLibraries=lib\nPlugins=plugins\nTranslations=translations\n')

    # The libraries.
    occt_libs = sorted({os.path.dirname(p) for p in glob.glob(os.path.join(a.occt, '**', 'libTKernel.so*'), recursive=True)})
    dirs = [os.path.join(a.qt, 'lib')] + occt_libs
    packed, system, absent, unknown = {}, set(), set(), set()
    roots = [p for p in glob.glob(os.path.join(app, '**', '*'), recursive=True) if os.path.isfile(p) and is_elf(p) and 'esbuild' not in p]
    for root in roots:
        for name, where in uses(root, dirs).items():
            if re.match(SYSTEM, name):
                system.add(name)
            elif not where.startswith('/'):
                absent.add('%s (for %s)' % (name, os.path.relpath(root, app)))
            elif any(re.match(k, name) for k, _ in KNOWN):
                packed[name] = where
            else:
                unknown.add(name)
    if absent:
        fail('not found: ' + ', '.join(sorted(absent)))
    if unknown:
        fail('no licence recorded for: ' + ', '.join(sorted(unknown)))
    for name, where in packed.items():
        shutil.copy2(os.path.realpath(where), os.path.join(lib, name))
        os.chmod(os.path.join(lib, name), 0o755)
    # Each looks for the others in lib. Qt's own files say so already and stay as they came.
    for p in roots + [os.path.join(lib, n) for n in packed if not n.startswith(('libQt6', 'libicu'))]:
        if os.sep + 'plugins' + os.sep in p:
            continue
        rel = os.path.relpath(lib, os.path.dirname(p))
        subprocess.run(['patchelf', '--set-rpath', '$ORIGIN' if rel == '.' else '$ORIGIN/' + rel, p], check=True)
    for root in roots:  # as it stands now, with nothing of this machine's build folders to help
        for name, where in uses(root, []).items():
            if not re.match(SYSTEM, name) and not where.startswith(app + os.sep):
                fail('%s takes %s from %s' % (os.path.relpath(root, app), name, where))

    # Licences.
    third = os.path.join(app, 'ThirdParty')
    for d in ('Qt', 'OCCT', 'esbuild'):
        os.makedirs(os.path.join(third, d))
    shutil.copy2(os.path.join(ROOT, 'LICENSE'), os.path.join(app, 'LICENSE.txt'))
    shutil.copy2(os.path.join(ROOT, 'NOTICE'), os.path.join(app, 'NOTICE.txt'))
    for name in ('LGPL-3.0.txt', 'GPL-3.0.txt'):
        shutil.copy2(os.path.join(HERE, 'licenses', name), os.path.join(third, 'Qt'))
    text = open(os.path.join(HERE, 'licenses', 'Qt-README-linux.txt'), encoding='utf-8').read()
    with open(os.path.join(third, 'Qt', 'README.txt'), 'w', encoding='utf-8') as f:
        f.write(text + '\nThis copy of Sophicfire uses Qt %s.\n' % os.path.basename(os.path.dirname(a.qt)))
    for name in ('LICENSE_LGPL_21.txt', 'OCCT_LGPL_EXCEPTION.txt'):
        shutil.copy2(os.path.join(a.occt, name), os.path.join(third, 'OCCT'))
    shutil.copy2(os.path.join(ROOT, 'third_party', 'esbuild', 'LICENSE'), os.path.join(third, 'esbuild', 'LICENSE.txt'))
    lines = ['Libraries in this folder besides Sophicfire itself, unmodified (of those not from Qt, only the place where they look',
             'for each other was set), loaded when it starts.', '']
    for name in sorted(packed):
        licence = next(l for k, l in KNOWN if re.match(k, name))
        if not name.startswith(('libQt6', 'libicu', 'libTK')):
            package, found = licence_of_package(packed[name])
            to = os.path.join(third, re.sub(r'[\d.]+$', '', package) or package)
            os.makedirs(to, exist_ok=True)
            shutil.copy2(found, os.path.join(to, 'copyright.txt'))
        lines.append('lib/%s: %s' % (name, licence))
    lines += ['plugins/*: Qt plug-ins, LGPL 3', '', 'esbuild/esbuild: esbuild 0.21.5, MIT; unmodified, run as a process of its own (https://github.com/evanw/esbuild)',
              '', 'OCCT 7.9.3 source: https://github.com/Open-Cascade-SAS/OCCT/releases/tag/V7_9_3',
              'oneTBB, XCB and libxkbcommon: as in Ubuntu 24.04 (https://packages.ubuntu.com/noble/)']
    with open(os.path.join(third, 'BUNDLED.txt'), 'w', encoding='utf-8') as f:
        f.write('\n'.join(lines) + '\n')

    say('packed: ' + ' '.join(sorted(packed)))
    say("the system's: " + ' '.join(sorted(system)))
    base = os.path.join(os.path.abspath(a.out), 'Sophicfire-%s-linux-x86_64.tar.xz' % version)
    subprocess.run(['tar', '--owner=0', '--group=0', '-C', os.path.abspath(a.out), '-I', 'xz -6 -T0', '-cf', base, 'Sophicfire'], check=True)
    say('%s  %s  %.1f MB' % (hashlib.sha256(open(base, 'rb').read()).hexdigest(), os.path.basename(base), os.path.getsize(base) / 1048576))


if __name__ == '__main__':
    main()
