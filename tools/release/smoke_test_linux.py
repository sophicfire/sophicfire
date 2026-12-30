#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""The Linux package tried as a user's copy (docs/commands/linux.md): run on Linux, with xvfb-run for a screen in memory.

  xvfb-run -a -s "-screen 0 1920x1200x24" python3 tools/release/smoke_test_linux.py dist/Sophicfire-0.6.1-linux-x86_64.tar.xz --shots shots

Unpacks it into a folder with Chinese letters and spaces in its name and starts that Sophicfire three ways, with settings
and a control channel of its own: headless with a screen (pictures), headless with none, and with its window, in English and
Chinese. Checks the version, a filleted edge (OCCT), JavaScript (also newer syntax, through esbuild), Python, 3D text from
a system font, a model and a SketchUp file at paths with Chinese letters, a node pack, MCP, the menu entry and pictures.
Standard library only."""
import argparse
import base64
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'eval'))
import evallib  # noqa: E402

results = []


def check(ok, what, more=''):
    results.append(bool(ok))
    print('[smoke] %s %s%s' % ('PASS' if ok else 'FAIL', what, '' if ok or not more else ': ' + str(more)[:600]), flush=True)
    return ok


def answer_yes(sock, said, seconds=20):
    end = time.time() + seconds
    while time.time() < end:
        if any(w.get('modal') for w in evallib.ask(sock, {'cmd': 'windows'}).get('windows', [])):
            said.append(evallib.ask(sock, {'cmd': 'press', 'target': 'Yes'}))
            return
        time.sleep(0.2)
    said.append('no question came')


def colours(png):
    """How many different 8-byte pieces a PNG's pixels have: a window that drew nothing has very few."""
    import struct
    import zlib
    data, at = b'', 8
    while at < len(png):
        n, kind = struct.unpack('>I4s', png[at:at + 8])
        if kind == b'IDAT':
            data += png[at + 8:at + 8 + n]
        at += 12 + n
    raw = zlib.decompress(data)
    return len({raw[i:i + 8] for i in range(0, len(raw), 97)})


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('package')
    ap.add_argument('--shots', default='shots')
    a = ap.parse_args()
    version = re.search(r'-([0-9.]+)-linux', a.package).group(1)
    shots = os.path.abspath(a.shots)
    os.makedirs(shots, exist_ok=True)
    scratch = os.path.realpath(tempfile.mkdtemp(prefix='sf 试用 '))
    tarfile.open(a.package).extractall(scratch)
    folder = os.path.join(scratch, 'Sophicfire')
    exe = os.path.join(folder, 'Sophicfire')
    for k in [k for k in os.environ if k.startswith(('QT_', 'DNURBS_', 'LD_LIBRARY'))]:
        del os.environ[k]
    missing = [l.strip() for l in subprocess.run(['ldd', exe], capture_output=True, text=True).stdout.splitlines() if 'not found' in l]
    check(not missing, 'every library is there', missing)
    env = dict(os.environ, XDG_DATA_HOME=os.path.join(scratch, 'data'))
    out = subprocess.run([os.path.join(folder, 'add-to-menu.sh')], capture_output=True, text=True, env=env)
    entry = out.stdout.strip()
    check(os.path.isfile(entry) and 'Exec="%s"' % exe in open(entry, encoding='utf-8').read(), 'add-to-menu.sh writes a menu entry', out)

    def session(name, headless, lang=None):
        one = evallib.Instance(exe, '/tmp/sf-smoke-%s-%d.sock' % (name, os.getpid()), os.path.join(scratch, name), tier='Full', headless=headless)
        one.stderr_path = os.path.join(shots, 'stderr-%s.txt' % name)
        one.extra_args = ['--language', lang] if lang else []
        os.makedirs(one.scratch, exist_ok=True)
        one.start(timeout=120)
        check(True, 'starts and answers (%s, %.1f s)' % (name, one.started_seconds))
        ask = lambda req, t=120: evallib.ask(one.sock, req, t)  # noqa: E731

        def run(*lines):
            for line in lines:
                ask({'cmd': 'run', 'text': line})
                evallib.wait_idle(one.sock)
        return one, ask, run

    def fillet(one, ask, run, mcp, name):
        run('Box 0,0,0 60,40,0 20')
        objects = ask({'cmd': 'scene'}).get('objects', [])
        check(len(objects) == 1, 'Box makes a solid (%s)' % name)
        mcp.call('select_parts', {'id': objects[0]['id'] if objects else 1, 'edges': [0, 1, 2, 3]})
        before = json.dumps(ask({'cmd': 'object', 'ids': [o['id'] for o in objects]}))
        run('FilletEdge 4 Enter')
        ask({'cmd': 'key', 'key': 'Enter'})
        ask({'cmd': 'key', 'key': 'Enter'})
        evallib.wait_idle(one.sock)
        ids = [o['id'] for o in ask({'cmd': 'scene'}).get('objects', [])]
        check(json.dumps(ask({'cmd': 'object', 'ids': ids})) != before, 'FilletEdge rounds edges (%s)' % name)

    def picture(mcp, name):
        r = mcp.rpc('tools/call', {'name': 'screenshot', 'arguments': {'from': 'SW'}})
        images = [c for c in r.get('result', {}).get('content', []) if c.get('type') == 'image']
        png = base64.b64decode(images[0]['data']) if images else b''
        if png:
            open(os.path.join(shots, name), 'wb').write(png)
        return png, r

    # Headless, with a screen for it to draw on (nothing is shown there).
    one, ask, run = session('headless', True)
    try:
        mcp = evallib.Mcp(exe, one.sock, one.scratch)
        fillet(one, ask, run, mcp, 'headless')
        r = mcp.rpc('initialize', {'protocolVersion': '2025-06-18', 'capabilities': {}, 'clientInfo': {'name': 'sophicfire-test', 'version': '1'}})
        check(r.get('result', {}).get('serverInfo', {}).get('version') == version, 'MCP says it is version ' + version, r)
        js = json.dumps(ask({'cmd': 'code', 'action': 'run', 'seconds': 30, 'code': 'var s = 0; for (var i = 0; i < 200000; ++i) s += i % 7; print(s);'}, 90))
        check('599994' in js, 'JavaScript runs', js)
        js = json.dumps(ask({'cmd': 'code', 'action': 'run', 'seconds': 30, 'code': 'class K { #x = 40; get() { return {...{v: this.#x}}; } } let w = null; w ??= 2; print("got " + (new K().get().v + w));'}, 90))
        check('got 42' in js, 'newer JavaScript runs, rewritten by esbuild', js)
        png, r = picture(mcp, 'view.png')
        check(len(png) > 5000, 'a picture of the view (%d bytes)' % len(png), json.dumps(r)[:400])
        model = os.path.join(one.scratch, '模型 一.3dm')
        text, bad = mcp.call('save_as', {'path': model})
        check(os.path.isfile(model) and os.path.getsize(model) > 1000, 'saves to a path with Chinese letters', text)
        for kind, name in (('SketchUp', '草图 一.skp'), ('STEP', '零件 一.step')):
            path = os.path.join(one.scratch, name)
            run('SelNone', 'SelAll', 'Delete', 'Box 0,0,0 60,40,0 20', 'Export "%s"' % path)
            size = os.path.getsize(path) if os.path.isfile(path) else 0
            run('SelAll', 'Delete')
            none = ask({'cmd': 'scene'}).get('objects', [])
            run('Import "%s"' % path)
            back = ask({'cmd': 'scene'}).get('objects', [])
            check(size > 1000 and not none and len(back) == 1 and [round(x, 3) for x in back[0]['size']] == [60, 40, 20],
                  'a %s file is written and read back (%d bytes)' % (kind, size), json.dumps(ask({'cmd': 'state'}), ensure_ascii=False))
        kinds, bad = mcp.call('nodes_kinds', {'query': 'wind'})
        check(not bad and 'wind.field' in kinds, 'the Environment node pack is there', kinds)
        mcp.close()
        one.quit()
    finally:
        one.stop()

    # Headless on a machine without any screen (a server): everything but pictures.
    screen = os.environ.pop('DISPLAY', None)
    one, ask, run = session('no-screen', True)
    try:
        mcp = evallib.Mcp(exe, one.sock, one.scratch)
        fillet(one, ask, run, mcp, 'no screen')
        png, r = picture(mcp, 'view-no-screen.png')
        print('[smoke] a picture without a screen: %s' % ('%d bytes' % len(png) if png else json.dumps(r)[:300]), flush=True)
        check(ask({'cmd': 'state'}).get('ok'), 'still answers after being asked for a picture')
        mcp.close()
        one.quit()
    finally:
        one.stop()
        if screen:
            os.environ['DISPLAY'] = screen

    # As a user starts it, its window on the screen.
    for name, lang in (('window-en', 'en'), ('window-zh', 'zh_CN')):
        one, ask, run = session(name, False, lang)
        try:
            if lang == 'en':
                mcp = evallib.Mcp(exe, one.sock, one.scratch)
                said = []
                answering = threading.Thread(target=answer_yes, args=(one.sock, said))
                answering.start()
                text, bad = mcp.call('run_script', {'language': 'python', 'code': 'import dnurbs\nprint("圆" + str(6 * 7), dnurbs.state()["objects"])'})
                answering.join()
                check('圆42 0' in text, 'a Python script runs and reaches Sophicfire', '%s %s' % (said, text))
                mcp.close()
                js = json.dumps(ask({'cmd': 'code', 'action': 'run', 'seconds': 60, 'code':
                    "const { TextGeometry } = dn.three.addon('geometries/TextGeometry');\n"
                    "const g = new TextGeometry('Sf', { font: dn.three.font('Liberation Sans', { weight: 700 }), size: 30, depth: 6 });\n"
                    "const r = dn.addThree(new THREE.Mesh(g), { as: 'nurbs', yUp: false });\n"
                    "print('letters ' + r.made.length); dn.delete(r.made);"}, 120))
                check(re.search(r'letters ([1-9])', js), '3D text from a system font', js)
            run('Sphere 0,0,0 20', 'Zoom All Extents')
            time.sleep(3)
            shot = os.path.join(shots, 'screen-%s.png' % lang)
            subprocess.run(['import', '-window', 'root', shot], check=False)  # ImageMagick's
            n = colours(open(shot, 'rb').read()) if os.path.isfile(shot) else 0
            check(one.proc.poll() is None and n > 200, 'its window is drawn on the screen (%s): %d' % (lang, n))
        finally:
            one.stop()
    shutil.rmtree(scratch, ignore_errors=True)
    print('[smoke] %s (%d checks)' % ('all passed' if all(results) else 'FAILED', len(results)))
    return 0 if all(results) else 1


if __name__ == '__main__':
    sys.exit(main())
