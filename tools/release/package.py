#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card RELEASE, step 1 (docs/commands/release.md): build Sophicfire in Release and make a self-contained Sophicfire.app.

    python3 tools/release/package.py [--skip-build] [--jobs N]

  1. cmake -DCMAKE_BUILD_TYPE=Release into build/release, then ninja the app (target dnurbs) only.
  2. A fresh copy of build/release/Sophicfire.app in dist/<version>/Sophicfire.app (the build's own copy is left alone).
  3. macdeployqt puts the Qt frameworks and plug-ins in it (the OCCT and TBB libraries are already there: the build's
     tools/occt/bundle_occt.cmake); the built-in node packs (Contents/PlugIns/nodepacks) are given to it as well.
  4. Qt's own Chinese words (qt_zh_CN.qm, qtbase_zh_CN.qm) in Contents/Resources/translations, found through qt.conf.
  5. Every Mach-O file checked: no reference or LC_RPATH to /opt/homebrew, /usr/local or the build folders (the
     /opt/homebrew/lib rpath the link left is taken out). LSMinimumSystemVersion is the newest minos of them all.
  6. Third-party licences: Qt's (LGPL 3 and the GPL 3 text it refers to, with where the sources are) and every other
     bundled library's licence files from its Homebrew keg, in Contents/Resources/ThirdParty.
  7. Info.plist checked: CFBundleShortVersionString and CFBundleVersion are project()'s version, the bundle id is
     org.sophicfire.app.

Signing is the next step (sign.sh); everything here is ad-hoc signed only (as the linker leaves it).
Prints the app's path last. Standard library only.
"""
import argparse
import glob
import json
import os
import plistlib
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HERE = os.path.dirname(os.path.abspath(__file__))
BUNDLE_ID = 'org.sophicfire.app'
BAD_PREFIXES = ('/opt/homebrew', '/usr/local', ROOT)


def say(text):
    print('[package] ' + text, flush=True)


def run(cmd, **kw):
    say('$ ' + ' '.join(cmd))
    subprocess.run(cmd, check=True, **kw)


def out(cmd):
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def project_version():
    text = open(os.path.join(ROOT, 'CMakeLists.txt'), encoding='utf-8').read()
    m = re.search(r'project\(DNURBS VERSION (\d+\.\d+\.\d+)', text)
    if not m:
        sys.exit('package.py: no project(DNURBS VERSION x.y.z ...) in CMakeLists.txt')
    return m.group(1)


def is_macho(path):
    if os.path.islink(path) or not os.path.isfile(path):
        return False
    with open(path, 'rb') as f:
        magic = f.read(4)
    return magic in (b'\xcf\xfa\xed\xfe', b'\xfe\xed\xfa\xcf', b'\xca\xfe\xba\xbe', b'\xbe\xba\xfe\xca')


def macho_files(app):
    for dirpath, _dirs, files in os.walk(app):
        for name in files:
            p = os.path.join(dirpath, name)
            if is_macho(p):
                yield p


def otool_lines(flag, path):
    """otool's answer without its heading lines: a universal file has one for each architecture, not only the first."""
    return [l for l in out(['otool', flag, path]).splitlines()[1:] if not re.search(r'\(architecture \w+\):$', l)]


def load_refs(path):
    """The libraries a Mach-O file loads (otool -L, its own id left out) and its LC_RPATHs."""
    lines = otool_lines('-L', path)
    refs = [l.strip().split(' (compatibility')[0] for l in lines if l.strip()]
    own = otool_lines('-D', path)
    refs = [r for r in refs if r not in own]
    loads = out(['otool', '-l', path])
    rpaths = re.findall(r'cmd LC_RPATH\n\s+cmdsize \d+\n\s+path (\S+)', loads)
    minos = re.findall(r'minos (\d+(?:\.\d+)*)', loads)
    return refs, rpaths, minos


def build(jobs):
    bdir = os.path.join(ROOT, 'build', 'release')
    run(['cmake', '-S', ROOT, '-B', bdir, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release'])
    run(['ninja', '-C', bdir, '-j', str(jobs), 'dnurbs'])
    return os.path.join(bdir, 'Sophicfire.app')


def qt_prefix():
    return out(['qmake', '-query', 'QT_INSTALL_PREFIX']).strip()


def deploy_translations(app):
    src = out(['qmake', '-query', 'QT_INSTALL_TRANSLATIONS']).strip()
    dst = os.path.join(app, 'Contents', 'Resources', 'translations')
    os.makedirs(dst, exist_ok=True)
    # qt_zh_CN.qm is a catalogue that loads qtbase_zh_CN.qm; Sophicfire uses no other Qt module with words of its own.
    for name in ('qt_zh_CN.qm', 'qtbase_zh_CN.qm'):
        p = os.path.join(src, name)
        if not os.path.exists(p):
            p = os.path.join('/opt/homebrew/opt/qttranslations/share/qt/translations', name)
        shutil.copyfile(p, os.path.join(dst, name))
    conf = os.path.join(app, 'Contents', 'Resources', 'qt.conf')
    text = open(conf, encoding='utf-8').read() if os.path.exists(conf) else '[Paths]\nPlugins = PlugIns\n'
    if 'Translations' not in text:
        text = text.rstrip('\n') + '\nTranslations = Resources/translations\n'
    open(conf, 'w', encoding='utf-8').write(text)


def keg_of(real_path):
    """/opt/homebrew/Cellar/<name>/<version>/... -> that keg's folder, else None."""
    m = re.match(r'(/opt/homebrew/Cellar/[^/]+/[^/]+)/', real_path)
    return m.group(1) if m else None


# What each bundled Homebrew library is used under (SPDX ids; for dual-licensed ones the non-GPL choice). A library
# not listed here stops the packaging until it is looked at and added (no unknown licence ships).
LICENCES = {
    'brotli': 'MIT', 'double-conversion': 'BSD-3-Clause', 'freetype': 'FTL (FreeType licence; not its GPL-2.0 option)',
    'gettext': 'LGPL-2.1-or-later (libintl)', 'glib': 'LGPL-2.1-or-later', 'graphite2': 'LGPL-2.1-or-later OR MPL-2.0 (used under MPL-2.0)',
    'harfbuzz': 'MIT-Modern-Variant', 'icu4c': 'Unicode-3.0', 'libb2': 'CC0-1.0', 'libpng': 'libpng-2.0', 'md4c': 'MIT',
    'openssl': 'Apache-2.0', 'pcre2': 'BSD-3-Clause WITH PCRE2-exception', 'zstd': 'BSD-3-Clause (not its GPL-2.0 option)',
    'dbus': 'AFL-2.1 (not its GPL-2.0 option)', 'jpeg-turbo': 'IJG AND BSD-3-Clause AND Zlib', 'libtiff': 'libtiff',
    'webp': 'BSD-3-Clause', 'xz': '0BSD (liblzma)', 'little-cms2': 'MIT', 'jasper': 'JasPer-2.0',
}


def formula_key(formula):
    return re.sub(r'@[\d.]+$', '', formula)


LICENCE_NAME = re.compile(r'^(LICEN[CS]E|COPYING|NOTICE|COPYRIGHT|AUTHORS|LGPL|OFL)', re.I)


def copy_keg_licences(keg, dst):
    copied = []
    for name in sorted(os.listdir(keg)):
        p = os.path.join(keg, name)
        if os.path.isfile(p) and LICENCE_NAME.match(name):
            shutil.copyfile(p, os.path.join(dst, name))
            copied.append(name)
    for sub in ('share/doc', 'share/licenses'):
        d = os.path.join(keg, sub)
        if not os.path.isdir(d):
            continue
        for dirpath, _dirs, files in os.walk(d):
            for name in files:
                if LICENCE_NAME.match(name):
                    shutil.copyfile(os.path.join(dirpath, name), os.path.join(dst, name))
                    copied.append(name)
    return copied


def deploy_licences(app, origins):
    """origins: the bundled files' names -> where macdeployqt took them from (real paths)."""
    third = os.path.join(app, 'Contents', 'Resources', 'ThirdParty')
    os.makedirs(third, exist_ok=True)
    readme = ['Third-party libraries bundled in Sophicfire.app besides OCCT and oneTBB (see README.txt for those).', '']
    # Qt (LGPL 3, dynamically linked frameworks).
    qt = os.path.join(third, 'Qt')
    os.makedirs(qt, exist_ok=True)
    for name in ('LGPL-3.0.txt', 'GPL-3.0.txt'):
        shutil.copyfile(os.path.join(HERE, 'licenses', name), os.path.join(qt, name))
    qt_version = out(['qmake', '-query', 'QT_VERSION']).strip()
    shutil.copyfile(os.path.join(HERE, 'licenses', 'Qt-README.txt'), os.path.join(qt, 'README.txt'))
    with open(os.path.join(qt, 'README.txt'), 'a', encoding='utf-8') as f:
        f.write('\nThis copy of Sophicfire uses Qt %s.\n' % qt_version)
    readme.append('Qt %s: Contents/Frameworks/Qt*.framework and Contents/PlugIns (LGPL 3; Qt/README.txt).' % qt_version)
    # Everything else, from its Homebrew keg.
    kegs = {}
    for name, real in sorted(origins.items()):
        keg = keg_of(real)
        if not keg:
            continue
        formula = keg.split('/')[4]
        if formula.startswith('qt') or formula in ('opencascade', 'tbb', 'onetbb'):
            continue
        kegs.setdefault(keg, []).append(name)
    missing, unknown = [], []
    for keg, names in sorted(kegs.items()):
        formula, version = keg.split('/')[4:6]
        dst = os.path.join(third, formula)
        os.makedirs(dst, exist_ok=True)
        copied = copy_keg_licences(keg, dst)
        lic = LICENCES.get(formula_key(formula))
        if not lic:
            unknown.append(formula)
        readme.append('%s %s: %s%s' % (formula, version, ', '.join(sorted(names)), ' (licence: %s)' % lic if lic else ''))
        if not copied:
            missing.append(formula)
            readme.append('    (no licence file in its Homebrew keg: see its source, https://formulae.brew.sh/formula/%s)' % formula)
    readme += ['', 'All are dynamically linked and their code is unmodified: only their install names were changed (so that',
               'they are found inside the app) and their symbol tables stripped. None of them is used under the GPL.']
    open(os.path.join(third, 'BUNDLED.txt'), 'w', encoding='utf-8').write('\n'.join(readme) + '\n')
    if unknown:
        sys.exit('package.py: bundled libraries with no licence recorded in LICENCES: ' + ', '.join(unknown))
    return missing


# Plug-ins macdeployqt brings that Sophicfire does not use, taken out with what only they need:
#   platforminputcontexts/ (Qt Virtual Keyboard: GPL 3, not LGPL; with QtQuick and the Qml modules it pulls in),
#   imageformats/libqpdf (Qt PDF, not used), networkinformation/libqglib (the glib backend; the Apple one stays).
UNWANTED_PLUGINS = ['platforminputcontexts', 'imageformats/libqpdf.dylib', 'networkinformation/libqglib.dylib']


def resolved_refs(app, path):
    """The files a Mach-O file loads, as paths (None for one that is not found); system libraries left out."""
    refs, rpaths, _ = load_refs(path)
    exe_dir = os.path.join(app, 'Contents', 'MacOS')
    here = os.path.dirname(path)

    def expand(p):
        return os.path.normpath(p.replace('@loader_path', here).replace('@executable_path', exe_dir))
    out = []
    for r in refs:
        if r.startswith(('/usr/lib/', '/System/')):
            continue
        if r.startswith('@rpath/'):
            found = None
            for rp in rpaths + ['@executable_path/../Frameworks']:
                c = expand(os.path.join(rp, r[len('@rpath/'):]))
                if os.path.exists(c):
                    found = c
                    break
            out.append(found)
        elif r.startswith('@'):
            c = expand(r)
            out.append(c if os.path.exists(c) else None)
        else:
            out.append(r if os.path.exists(r) else None)
    return out


def prune(app):
    plugins = os.path.join(app, 'Contents', 'PlugIns')
    for rel in UNWANTED_PLUGINS:
        p = os.path.join(plugins, rel)
        if os.path.isdir(p):
            shutil.rmtree(p)
        elif os.path.exists(p):
            os.remove(p)
    # What is still needed: everything the program and the remaining plug-ins load, followed through.
    fw = os.path.join(app, 'Contents', 'Frameworks')
    roots = [p for p in macho_files(app) if not p.startswith(fw + os.sep)]
    needed, pending, seen = set(), list(roots), set()
    while pending:
        f = pending.pop()
        if f in seen:
            continue
        seen.add(f)
        for target in resolved_refs(app, f):
            if target and target.startswith(fw + os.sep):
                needed.add(os.path.relpath(target, fw).split(os.sep)[0])
                pending.append(os.path.realpath(target))
    for entry in sorted(os.listdir(fw)):
        if entry not in needed:
            say('not needed, taken out: Frameworks/' + entry)
            p = os.path.join(fw, entry)
            shutil.rmtree(p) if os.path.isdir(p) else os.remove(p)


def fix_ids(app):
    """Library ids still naming Homebrew (macdeployqt leaves them): @rpath/<path under Frameworks>, cosmetic only."""
    fw = os.path.join(app, 'Contents', 'Frameworks')
    for p in macho_files(app):
        own = otool_lines('-D', p)
        if own and own[0].startswith(BAD_PREFIXES):
            rel = os.path.relpath(p, fw) if p.startswith(fw + os.sep) else os.path.basename(p)
            run(['install_name_tool', '-id', '@rpath/' + rel, p])


def check_bundle(app):
    problems, newest = [], (0,)
    for p in macho_files(app):
        for target in resolved_refs(app, p):
            if target is None or not os.path.realpath(target).startswith(os.path.realpath(app) + os.sep):
                if target is None or target.startswith(BAD_PREFIXES):
                    problems.append('%s loads something not in the app (%s)' % (os.path.relpath(p, app), target))
        own = otool_lines('-D', p)
        if own and own[0].startswith(BAD_PREFIXES):
            problems.append('%s has the id %s' % (os.path.relpath(p, app), own[0]))
        refs, rpaths, minos = load_refs(p)
        rel = os.path.relpath(p, app)
        for r in refs:
            if r.startswith(BAD_PREFIXES):
                problems.append('%s loads %s' % (rel, r))
        for r in rpaths:
            if r.startswith(BAD_PREFIXES):
                problems.append('%s has LC_RPATH %s' % (rel, r))
        for v in minos:
            t = tuple(int(x) for x in v.split('.'))
            newest = max(newest, t)
    return problems, '.'.join(str(x) for x in newest)


def strip_bad_rpaths(app):
    for p in macho_files(app):
        _refs, rpaths, _ = load_refs(p)
        for r in rpaths:
            if r.startswith(BAD_PREFIXES):
                run(['install_name_tool', '-delete_rpath', r, p])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--skip-build', action='store_true', help='use build/release/Sophicfire.app as it is')
    ap.add_argument('--jobs', type=int, default=6, help='ninja -j (default 6: the Mac stays usable)')
    a = ap.parse_args()

    version = project_version()
    built = os.path.join(ROOT, 'build', 'release', 'Sophicfire.app') if a.skip_build else build(a.jobs)
    if not os.path.isdir(built):
        sys.exit('package.py: %s not found (build it first, or leave out --skip-build)' % built)
    dist = os.path.join(ROOT, 'dist', version)
    app = os.path.join(dist, 'Sophicfire.app')
    if os.path.exists(app):
        shutil.rmtree(app)
    os.makedirs(dist, exist_ok=True)
    run(['ditto', built, app])

    # The rpath to Homebrew's lib folder the link left: out first, so macdeployqt and the check below see only the app.
    strip_bad_rpaths(app)

    exe = os.path.join(app, 'Contents', 'MacOS', 'Sophicfire')
    packs = os.path.join(app, 'Contents', 'PlugIns', 'nodepacks')
    cmd = [os.path.join(qt_prefix(), 'bin', 'macdeployqt'), app, '-always-overwrite', '-verbose=1']
    for name in sorted(os.listdir(packs)) if os.path.isdir(packs) else []:
        cmd.append('-executable=' + os.path.join(packs, name))
    run(cmd)
    prune(app)
    strip_bad_rpaths(app)
    fix_ids(app)
    # Where each bundled library came from, for the licences: the same file name in Homebrew's lib folder.
    origins = {}
    for name in sorted(os.listdir(os.path.join(app, 'Contents', 'Frameworks'))):
        if not name.endswith('.dylib'):
            continue
        found = [os.path.join('/opt/homebrew/lib', name)] + sorted(glob.glob('/opt/homebrew/opt/*/lib/' + name))
        found = [f for f in found if os.path.exists(f)]
        if found:
            origins[name] = os.path.realpath(found[0])
        elif not name.startswith(('libTK', 'libtbb')):
            sys.exit('package.py: where Frameworks/%s came from is not known (no licence for it)' % name)
    deploy_translations(app)
    missing = deploy_licences(app, origins)
    if missing:
        say('NOTE: no licence file found in the keg of: ' + ', '.join(missing) + ' (listed in ThirdParty/BUNDLED.txt)')

    # Leftovers that do not belong in a release.
    for dirpath, dirs, files in os.walk(app):
        for name in files:
            if name == '.DS_Store':
                os.remove(os.path.join(dirpath, name))
        for d in list(dirs):
            if d.endswith('.dSYM') or d == 'Headers':
                p = os.path.join(dirpath, d)
                os.unlink(p) if os.path.islink(p) else shutil.rmtree(p)  # a framework's Headers is a link
                dirs.remove(d)

    problems, minos = check_bundle(app)
    if problems:
        for p in problems:
            say('NOT SELF-CONTAINED: ' + p)
        sys.exit('package.py: the app still refers to files outside itself')

    plist_path = os.path.join(app, 'Contents', 'Info.plist')
    with open(plist_path, 'rb') as f:
        plist = plistlib.load(f)
    plist['LSMinimumSystemVersion'] = minos
    plist['NSHumanReadableCopyright'] = 'Copyright (c) 2026 Wendong Wang'
    if os.path.isdir(os.path.join(app, 'Contents', 'Frameworks', 'Sparkle.framework')):
        # Built with Sparkle in third_party (release.md, "Sparkle"): the appcast and the owner's public EdDSA key.
        conf = os.path.join(HERE, 'sparkle.json')
        if not os.path.exists(conf):
            sys.exit('package.py: Sparkle is built in but tools/release/sparkle.json (feed_url, public_ed_key) is missing')
        sp = json.load(open(conf, encoding='utf-8'))
        if not sp.get('feed_url') or not sp.get('public_ed_key'):
            sys.exit('package.py: tools/release/sparkle.json has no feed_url or public_ed_key yet (release.md, "Sparkle")')
        plist.update({'SUFeedURL': sp['feed_url'], 'SUPublicEDKey': sp['public_ed_key'],
                      'SUEnableSystemProfiling': False, 'SUAllowsAutomaticUpdates': False, 'SUVerifyUpdateBeforeExtraction': True, 'SURequireSignedFeed': True})
        third = os.path.join(app, 'Contents', 'Resources', 'ThirdParty', 'Sparkle')
        os.makedirs(third, exist_ok=True)
        shutil.copyfile(os.path.join(ROOT, 'third_party', 'Sparkle', 'LICENSE'), os.path.join(third, 'LICENSE'))
    os.chmod(plist_path, 0o644)  # the build leaves it read-only
    with open(plist_path, 'wb') as f:
        plistlib.dump(plist, f)
    bad = [k for k in ('CFBundleShortVersionString', 'CFBundleVersion') if plist.get(k) != version]
    if plist.get('CFBundleIdentifier') != BUNDLE_ID:
        bad.append('CFBundleIdentifier=%r' % plist.get('CFBundleIdentifier'))
    if bad:
        sys.exit('package.py: Info.plist does not match project() %s: %s' % (version, ', '.join(bad)))
    say('version %s, bundle id %s, needs macOS %s or later' % (version, BUNDLE_ID, minos))
    print(app)


if __name__ == '__main__':
    main()
