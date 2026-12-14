#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card RELEASE, step 4 (docs/commands/release.md): the app from the .dmg runs on a clean path.

    python3 tools/release/smoke_test.py <Sophicfire-x.y.z.dmg> [--keep]

  1. Mounts the image read-only (not shown in Finder), checks the app's signature there, copies the app out as a person
     dragging it to Applications would (to a scratch folder), and unmounts it.
  2. Starts that copy headless with its own socket in /tmp, its own scratch settings (DNURBS_SETTINGS_DIR), a scratch
     Claude Desktop config (DNURBS_CLAUDE_DESKTOP_CONFIG) and recovery folder, and no DYLD_ / QT_ variables. Nothing of
     the everyday Sophicfire, its control.sock or ~/Library/Application Support/Sophicfire is touched.
  3. Through the control socket: state answers with the version of the image; a Box is made (the openNURBS core); a
     JavaScript run_code with a hot loop runs (Qt's JavaScript engine under the hardened runtime, no JIT entitlement).
  4. lsof on the process: every library it has open is inside the app or the system (nothing from Homebrew).
  5. Quits it by its process id (SIGTERM, then SIGKILL after 20 s) and removes the scratch folder (--keep keeps it).

Exits 0 when all passed. Standard library only.
"""
import argparse
import json
import os
import plistlib
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time

results = []


def check(ok, what):
    results.append(ok)
    print('[smoke] %s %s' % ('PASS' if ok else 'FAIL', what), flush=True)
    return ok


def ask(path, request, timeout=60):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(timeout)
    s.connect(path)
    s.sendall((json.dumps(request) + '\n').encode())
    buf = b''
    while not buf.endswith(b'\n'):
        chunk = s.recv(1 << 20)
        if not chunk:
            break
        buf += chunk
    s.close()
    return json.loads(buf) if buf else {}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('dmg')
    ap.add_argument('--keep', action='store_true', help='keep the scratch folder')
    a = ap.parse_args()

    scratch = tempfile.mkdtemp(prefix='sf-release-smoke-')
    mnt = os.path.join(scratch, 'mnt')
    os.makedirs(mnt)
    apps = os.path.join(scratch, 'Applications')
    os.makedirs(apps)
    sock = '/tmp/sf-release-smoke-%d.sock' % os.getpid()
    proc = None
    try:
        subprocess.run(['hdiutil', 'attach', a.dmg, '-readonly', '-nobrowse', '-noautoopen', '-mountpoint', mnt],
                       check=True, capture_output=True)
        try:
            mounted = os.path.join(mnt, 'Sophicfire.app')
            check(os.path.isdir(mounted) and os.path.islink(os.path.join(mnt, 'Applications')),
                  'the image holds Sophicfire.app and the Applications link')
            v = subprocess.run(['codesign', '--verify', '--deep', '--strict', mounted], capture_output=True, text=True)
            check(v.returncode == 0, 'signature valid on the image (%s)' % (v.stderr.strip() or 'ok'))
            subprocess.run(['ditto', mounted, os.path.join(apps, 'Sophicfire.app')], check=True)
        finally:
            subprocess.run(['hdiutil', 'detach', mnt, '-quiet'], check=False)

        app = os.path.join(apps, 'Sophicfire.app')
        with open(os.path.join(app, 'Contents', 'Info.plist'), 'rb') as f:
            version = plistlib.load(f)['CFBundleShortVersionString']
        exe = os.path.join(app, 'Contents', 'MacOS', 'Sophicfire')
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(('DYLD_', 'QT_', 'DNURBS_')) and k not in ('PYTHONPATH',)}
        env['DNURBS_SETTINGS_DIR'] = os.path.join(scratch, 'settings')
        env['DNURBS_CLAUDE_DESKTOP_CONFIG'] = os.path.join(scratch, 'claude_desktop_config.json')
        os.makedirs(env['DNURBS_SETTINGS_DIR'])
        log = open(os.path.join(scratch, 'app.log'), 'w')
        proc = subprocess.Popen([exe, '--headless', '--control-socket', sock, '--recovery-dir', os.path.join(scratch, 'rec')],
                                env=env, stdout=log, stderr=subprocess.STDOUT, cwd=scratch)
        print('[smoke] started pid %d, socket %s' % (proc.pid, sock), flush=True)

        state, t0 = None, time.time()
        while time.time() - t0 < 180 and proc.poll() is None:
            if os.path.exists(sock):
                try:
                    state = ask(sock, {'cmd': 'state'}, 10)
                    break
                except OSError:
                    pass
            time.sleep(1)
        if not check(bool(state), 'answers on its control socket (%.0f s)' % (time.time() - t0)):
            return 1
        about = ask(sock, {'cmd': 'run', 'text': 'Box 0,0,0 10,10,0 10'}, 60)
        time.sleep(1)
        scene = ask(sock, {'cmd': 'scene'}, 60)
        objs = scene.get('objects', [])
        check(len(objs) >= 1, 'Box made an object (%d in the scene; run answered %s)' % (len(objs), 'ok' if about.get('ok', True) else about))
        js = ask(sock, {'cmd': 'code', 'action': 'run',
                        'code': 'var s = 0; for (var i = 0; i < 200000; ++i) s += i % 7; print(s);', 'seconds': 30}, 90)
        # 599994 = sum(i % 7 for i < 200000): the loop really ran (hot enough for the JIT, which has no entitlement).
        check(proc.poll() is None and js.get('ok') is not False and '599994' in json.dumps(js),
              'JavaScript run_code ran with the hardened runtime (printed 599994: %s)' % ('yes' if '599994' in json.dumps(js) else json.dumps(js, ensure_ascii=False)[:300]))

        lsof = subprocess.run(['lsof', '-p', str(proc.pid)], capture_output=True, text=True).stdout
        outside = sorted({l.split()[-1] for l in lsof.splitlines() if ('.dylib' in l or '.framework' in l)
                          and l.split()[-1].startswith(('/opt/homebrew', '/usr/local'))})
        inside = sum(1 for l in lsof.splitlines() if app in l)
        check(not outside, 'every loaded library is the app\'s or the system\'s (%d files open inside the app)%s'
              % (inside, '' if not outside else ': ' + ', '.join(outside)))
        print('[smoke] the image\'s app is version %s' % version, flush=True)
    finally:
        if proc and proc.poll() is None:
            os.kill(proc.pid, signal.SIGTERM)
            for _ in range(40):
                if proc.poll() is not None:
                    break
                time.sleep(0.5)
            if proc.poll() is None:
                os.kill(proc.pid, signal.SIGKILL)
                proc.wait()
            print('[smoke] quit pid %d' % proc.pid, flush=True)
        if os.path.exists(sock):
            os.remove(sock)
        if a.keep:
            print('[smoke] kept ' + scratch)
        else:
            shutil.rmtree(scratch, ignore_errors=True)
    ok = all(results)
    print('[smoke] %s (%d checks)' % ('all passed' if ok else 'FAILED', len(results)))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
