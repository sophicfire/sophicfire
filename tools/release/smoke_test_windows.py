#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""The Windows package tried as a user's copy (docs/commands/release.md, "Windows"): run on Windows.

  python tools/release/smoke_test_windows.py dist/Sophicfire-0.1.0-windows-x64.zip --shots shots [--gl C:/mesa]

Unpacks the zip into a folder with Chinese letters and spaces in its name, starts that Sophicfire with settings of its own
and a control channel of its own, and checks: the version, a solid with a filleted edge (OCCT, in its own process),
JavaScript, a Python script if Python is there, a model saved to a path with Chinese letters, a SketchUp file
written to and read from one, a node pack,
MCP, and pictures of the window and of a view. --gl: a folder with Mesa's opengl32sw.dll, for a machine without a graphics
card; it is put beside the unpacked copy only. Standard library only."""
import argparse
import base64
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import zipfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'eval'))
import evallib  # noqa: E402

results = []


def check(ok, what):
    results.append(bool(ok))
    print('[smoke] %s %s' % ('PASS' if ok else 'FAIL', what), flush=True)
    return ok


def answer_yes(sock, said, seconds=20):
    end = time.time() + seconds
    while time.time() < end:
        if any(w.get('modal') for w in evallib.ask(sock, {'cmd': 'windows'}).get('windows', [])):
            said.append(evallib.ask(sock, {'cmd': 'press', 'target': 'Yes'}))
            return
        time.sleep(0.2)
    said.append('no question came')


def real_drag(at, by, button, shift=False):
    """The mouse itself, through Windows (SendInput's older sibling): what a hand on a mouse gives the program."""
    import ctypes
    u = ctypes.windll.user32
    down, up = {'middle': (0x20, 0x40), 'right': (0x08, 0x10)}[button]
    u.SetCursorPos(int(at[0]), int(at[1]))
    time.sleep(0.3)
    if shift:
        u.keybd_event(0x10, 0, 0, 0)
        time.sleep(0.1)
    u.mouse_event(down, 0, 0, 0, 0)
    time.sleep(0.2)
    for k in range(1, 11):
        u.SetCursorPos(int(at[0] + by[0] * k / 10), int(at[1] + by[1] * k / 10))
        time.sleep(0.05)
    u.mouse_event(up, 0, 0, 0, 0)
    if shift:
        u.keybd_event(0x10, 0, 2, 0)
    time.sleep(0.5)


def window_middle(title):
    """The middle of the program's window whose title has `title`, brought to the front."""
    import ctypes
    from ctypes import wintypes
    u, found = ctypes.windll.user32, []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def each(h, _):
        name = ctypes.create_unicode_buffer(300)
        u.GetWindowTextW(h, name, 300)
        if u.IsWindowVisible(h) and title in name.value:
            found.append(h)
        return True
    u.EnumWindows(each, 0)
    if not found:
        return None
    u.SetForegroundWindow(found[0])
    r = wintypes.RECT()
    u.GetWindowRect(found[0], ctypes.byref(r))
    return (r.left + r.right) // 2, (r.top + r.bottom) // 2


def mouse_pans_views(ask):
    """The middle button and Shift + right-drag pan the viewports (the user, 2026-12-30: on Windows neither did)."""
    for view in ('Top', 'Perspective'):
        def place():
            return ask({'cmd': 'view', 'name': view, 'action': 'move', 'at': [0, 0, 0], 'real': True})
        # The last two: a Shift + right-drag once left the view turning, and the middle button then panned nothing.
        for button, shift in (('middle', False), ('right', True), ('right', True), ('middle', False)):
            a = place()
            if a.get('global'):
                real_drag((a['global'][0] + 20, a['global'][1] + 20), (60, 30), button, shift)
            b = place()
            d = [y - x for x, y in zip(a.get('screen', []), b.get('screen', []))]
            check(len(d) == 2 and abs(d[0] - 60) < 8 and abs(d[1] - 30) < 8,
                  '%s%s-drag pans %s: %s' % ('Shift + ' if shift else '', button, view, d or json.dumps(b)[:200]))


def mouse_pans_render_window(ask):
    """The same in the render window's page: the camera moves and still looks the same way."""
    ask({'cmd': 'render_window', 'op': 'set_scene', 'code':
         "import * as THREE from 'three';\nexport default function setup(sf) {\n  sf.scene.background = new THREE.Color(0.6, 0.7, 0.8);\n"
         "  setInterval(() => { const c = sf.camera, d = c.getWorldDirection(new THREE.Vector3());\n"
         "    console.warn('eye ' + [...c.position.toArray(), ...d.toArray()].map((v) => v.toFixed(4)).join(' ')); }, 1000);\n}\n"}, 120)

    def eye():
        time.sleep(3)
        log = (ask({'cmd': 'render_window', 'op': 'status'}, 60).get('status') or {}).get('log', [])
        lines = [x['text'] for x in log if x['text'].startswith('eye ')]
        return [float(v) for v in lines[-1].split()[1:]] if lines else []
    at = window_middle('Render')
    for button, shift in (('middle', False), ('right', True)):
        a = eye()
        if at:
            real_drag(at, (90, 40), button, shift)
        b = eye()
        ok = len(a) == len(b) == 6 and max(abs(x - y) for x, y in zip(a[:3], b[:3])) > 0.001 and max(abs(x - y) for x, y in zip(a[3:], b[3:])) < 0.002
        check(ok, '%s%s-drag pans the render window%s' % ('Shift + ' if shift else '', button, '' if ok else ': %s %s %s' % (at, a, b)))


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('zip')
    ap.add_argument('--shots', default='shots')
    ap.add_argument('--gl')
    a = ap.parse_args()
    version = re.search(r'-([0-9.]+)-windows', a.zip).group(1)
    shots = os.path.abspath(a.shots)
    os.makedirs(shots, exist_ok=True)
    scratch = os.path.realpath(tempfile.mkdtemp(prefix='sf 试用 '))
    zipfile.ZipFile(a.zip).extractall(scratch)
    folder = os.path.join(scratch, 'Sophicfire')
    if a.gl:
        for n in os.listdir(a.gl):
            shutil.copy2(os.path.join(a.gl, n), folder)
    exe = os.path.join(folder, 'Sophicfire.exe')
    for k in [k for k in os.environ if k.startswith(('QT_', 'DNURBS_'))]:
        del os.environ[k]
    if a.gl:
        os.environ['QT_OPENGL'] = 'software'  # Qt then takes opengl32sw.dll
    os.environ['PATH'] = ';'.join(p for p in os.environ['PATH'].split(';') if not re.search(r'deps|\\Qt|occt|VC\\', p, re.I))
    one = evallib.Instance(exe, 'sf-smoke-%d' % os.getpid(), scratch, tier='Full', headless=True)
    one.stderr_path = os.path.join(shots, 'stderr.txt')
    ask = lambda req, t=120: evallib.ask(one.sock, req, t)  # noqa: E731

    def run(*lines):
        for line in lines:
            ask({'cmd': 'run', 'text': line})
            evallib.wait_idle(one.sock)

    try:
        one.start(timeout=180)
        check(True, 'starts and answers (%.1f s)' % one.started_seconds)
        run('Box 0,0,0 60,40,0 20')
        objects = ask({'cmd': 'scene'}).get('objects', [])
        check(len(objects) == 1, 'Box makes a solid')
        mcp = evallib.Mcp.__new__(evallib.Mcp)
        env = dict(os.environ, DNURBS_CONTROL_SOCKET=one.sock, DNURBS_CLAUDE_DESKTOP_CONFIG=os.path.join(scratch, 'claude_desktop_config.json'),
                   DNURBS_SETTINGS_DIR=os.path.join(scratch, 'settings'))
        mcp.p = subprocess.Popen([exe, '--mcp'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env,
                                 encoding='utf-8')
        mcp.n = 0
        r = mcp.rpc('initialize', {'protocolVersion': '2025-06-18', 'capabilities': {}, 'clientInfo': {'name': 'sophicfire-test', 'version': '1'}})
        check('result' in r, 'MCP answers')
        check(r.get('result', {}).get('serverInfo', {}).get('version') == version, 'says it is version ' + version)
        mcp.p.stdin.write(json.dumps({'jsonrpc': '2.0', 'method': 'notifications/initialized'}) + '\n')
        mcp.p.stdin.flush()
        text, bad = mcp.call('list_edges', {'id': objects[0]['id']} if objects else {})
        check(not bad, 'MCP lists the edges')
        text, bad = mcp.call('select_parts', {'id': objects[0]['id'] if objects else 1, 'edges': [0, 1, 2, 3]})
        before = json.dumps(ask({'cmd': 'object', 'ids': [o['id'] for o in objects]}))
        run('FilletEdge 4 Enter')
        ask({'cmd': 'key', 'key': 'Enter'})
        ask({'cmd': 'key', 'key': 'Enter'})
        evallib.wait_idle(one.sock)
        ids = [o['id'] for o in ask({'cmd': 'scene'}).get('objects', [])]
        check(json.dumps(ask({'cmd': 'object', 'ids': ids})) != before, 'FilletEdge rounds edges')
        js = json.dumps(ask({'cmd': 'code', 'action': 'run', 'seconds': 30, 'code': 'var s = 0; for (var i = 0; i < 200000; ++i) s += i % 7; print(s);'}, 90))
        check('599994' in js, 'JavaScript runs')
        # Newer syntax goes through the package's own esbuild (card THREE-JS, item 1).
        js = json.dumps(ask({'cmd': 'code', 'action': 'run', 'seconds': 30, 'code': 'class K { #x = 40; get() { return {...{v: this.#x}}; } } let w = null; w ??= 2; print("got " + (new K().get().v + w));'}, 90))
        check('got 42' in js, 'newer JavaScript runs, rewritten by esbuild' + ('' if 'got 42' in js else ': ' + js[:400]))
        model = os.path.join(scratch, '模型 一.3dm')
        text, bad = mcp.call('save_as', {'path': model})
        check(os.path.isfile(model) and os.path.getsize(model) > 1000, 'saves to a path with Chinese letters' + ('' if not bad else ': ' + text[:200]))
        # A SketchUp file there and back, each way in a process of its own (docs/commands/skp.md).
        skp = os.path.join(scratch, '草图 一.skp').replace('\\', '/')
        run('SelNone', 'SelAll', 'Delete', 'Box 0,0,0 60,40,0 20', 'Export "%s"' % skp)
        size = os.path.getsize(skp) if os.path.isfile(skp) else 0
        run('SelAll', 'Delete')
        none = ask({'cmd': 'scene'}).get('objects', [])
        run('Import "%s"' % skp)
        back = ask({'cmd': 'scene'}).get('objects', [])
        check(size > 1000 and not none and len(back) == 1 and [round(x, 3) for x in back[0]['size']] == [60, 40, 20],
              'a SketchUp file is written and read back (%d bytes)' % size + ('' if back else ': ' + json.dumps(ask({'cmd': 'state'}), ensure_ascii=False)[:600]))
        kinds, bad = mcp.call('nodes_kinds', {'query': 'wind'})
        check(not bad and 'wind.field' in kinds, 'the Environment node pack is there' + ('' if 'wind.field' in kinds else ': ' + kinds[:300]))
        r = mcp.rpc('tools/call', {'name': 'screenshot', 'arguments': {'from': 'SW'}})
        images = [c for c in r.get('result', {}).get('content', []) if c.get('type') == 'image']
        if images:
            open(os.path.join(shots, 'view.png'), 'wb').write(base64.b64decode(images[0]['data']))
        check(bool(images), 'a picture of the view' + ('' if images else ': ' + json.dumps(r)[:300]))
        mcp.close()
        one.quit()
    finally:
        one.stop()

    # The same program as a user starts it: its window on the screen, in English and in Chinese. What Qt says of OpenGL goes to window-<name>.txt beside the pictures.
    def screen(name):
        p = os.path.join(shots, name).replace('\\', '/')
        ps = ("Add-Type -AssemblyName System.Windows.Forms,System.Drawing; $b=[System.Windows.Forms.Screen]::PrimaryScreen.Bounds; "
              "$i=New-Object System.Drawing.Bitmap $b.Width,$b.Height; [System.Drawing.Graphics]::FromImage($i).CopyFromScreen(0,0,0,0,$i.Size); $i.Save('%s')" % p)
        subprocess.run(['powershell', '-NoProfile', '-Command', ps], capture_output=True, text=True)

    ways = [('en', 'en', {'DNURBS_RENDER_SOFTWARE': '1'}), ('zh_CN', 'zh_CN', {})]  # the cloud's machines have no graphics card for WebGL
    for name, lang, env in ways:
        one = evallib.Instance(exe, 'sf-smoke-%s-%d' % (name, os.getpid()), os.path.join(scratch, name), tier='Full', headless=False)
        one.extra_args = ['--language', lang]
        one.stderr_path = os.path.join(shots, 'window-%s.txt' % name)
        env = dict(env, QT_FORCE_STDERR_LOGGING='1', QT_LOGGING_RULES='qt.qpa.gl=true;qt.rhi.*=true;qt.widgets.*=false')
        os.environ.update(env)
        try:
            one.start(timeout=180)
            if name == 'en':  # the question is answered as a user would
                mcp = evallib.Mcp(exe, one.sock, one.scratch)
                said = []
                answering = threading.Thread(target=answer_yes, args=(one.sock, said))
                answering.start()
                text, bad = mcp.call('run_script', {'language': 'python', 'code': 'import dnurbs\nprint("圆" + str(6 * 7), dnurbs.state()["objects"])'})
                answering.join()
                check('圆42 0' in text, 'a Python script runs and reaches Sophicfire' + ('' if '圆42 0' in text else ': %s %s' % (said, text[:300])))
                mcp.close()
                js = json.dumps(ask({'cmd': 'code', 'action': 'run', 'seconds': 60, 'code':
                    "const { TextGeometry } = dn.three.addon('geometries/TextGeometry');\n"
                    "const g = new TextGeometry('Sf', { font: dn.three.font('Arial', { weight: 700 }), size: 30, depth: 6 });\n"
                    "const r = dn.addThree(new THREE.Mesh(g), { as: 'nurbs', yUp: false });\n"
                    "print('letters ' + r.made.length); dn.delete(r.made);"}, 120))
                made = re.search(r'letters ([1-9])', js)
                check(bool(made), '3D text from a Windows font' + ('' if made else ': ' + js[:300]))
            run('Sphere 0,0,0 20', 'Zoom All Extents')
            time.sleep(3)
            if name == 'en':
                mouse_pans_views(ask)
            if name == 'en':  # the render window (WebView2): its page, a picture of it, a short video
                r = ask({'cmd': 'render_window', 'op': 'open', 'scene': 'Studio'}, 240)
                check(not r.get('error'), 'the render window opens' + ('' if not r.get('error') else ': ' + json.dumps(r)[:400]))
                time.sleep(5)
                screen('render-screen.png')  # what is on the screen, beside what the page gives back
                diag = ("import * as THREE from 'three';\nexport default function setup(sf) {\n"
                        "  const gl = sf.renderer.getContext(); const x = gl.getExtension('WEBGL_debug_renderer_info');\n"
                        "  console.log('webgl: ' + gl.getParameter(gl.VERSION) + ' / ' + (x ? gl.getParameter(x.UNMASKED_RENDERER_WEBGL) : gl.getParameter(gl.RENDERER)));\n"
                        "  sf.scene.background = new THREE.Color(1, 0, 0);\n}\n")
                ask({'cmd': 'render_window', 'op': 'set_scene', 'code': diag}, 120)
                time.sleep(3)
                r = ask({'cmd': 'render_window', 'op': 'screenshot', 'width': 400, 'height': 250}, 240)
                if r.get('png'):
                    open(os.path.join(shots, 'render-red.png'), 'wb').write(base64.b64decode(r['png']))
                screen('render-red-screen.png')
                open(os.path.join(shots, 'render-diag.json'), 'w', encoding='utf-8').write(json.dumps(ask({'cmd': 'render_window', 'op': 'status'}, 60), indent=1))
                ask({'cmd': 'render_window', 'op': 'set_scene', 'code': 'Studio'}, 120)
                time.sleep(3)
                r = ask({'cmd': 'render_window', 'op': 'screenshot', 'width': 800, 'height': 500}, 240)
                png = base64.b64decode(r.get('png', '')) if r.get('png') else b''
                if png:
                    open(os.path.join(shots, 'render-window.png'), 'wb').write(png)
                check(len(png) > 20000, 'a picture of the render window (%d bytes)' % len(png) + ('' if png else ': ' + json.dumps(r)[:400]))
                st = ask({'cmd': 'render_window', 'op': 'status'}, 60)
                open(os.path.join(shots, 'render-status.json'), 'w', encoding='utf-8').write(json.dumps(st, indent=1, ensure_ascii=False))
                video = os.path.join(scratch, 'render.mp4')
                r = ask({'cmd': 'render_window', 'op': 'record', 'path': video, 'seconds': 1, 'fps': 10, 'width': 640, 'height': 360}, 300)
                size = os.path.getsize(video) if os.path.isfile(video) else 0
                if size:
                    shutil.copy2(video, os.path.join(shots, 'render.mp4'))
                check(size > 2000, 'the render window records a video (%d bytes)' % size + ('' if size else ': ' + json.dumps(r)[:400]))
                mouse_pans_render_window(ask)
                # Card WEBGPU: a WebGPU scene (Wind): the page comes up again for it, on WebGPU or through WebGL 2.
                # (a machine without a graphics card is slow to bring it up: looked at again for a while)
                wind = open(os.path.join(os.path.dirname(exe), 'render', 'render_window', 'examples', 'webgpu_wind.js'), encoding='utf-8').read()  # as packaged
                r = ask({'cmd': 'render_window', 'op': 'set_scene', 'code': wind}, 240)
                st = r.get('status') or {}
                scene_ok = bool((r.get('scene') or {}).get('ok')) and st.get('renderer') == 'webgpu' and st.get('backend') in ('webgpu', 'webgl2')
                end = time.time() + 90
                while not scene_ok and time.time() < end:
                    time.sleep(5)
                    st = ask({'cmd': 'render_window', 'op': 'status'}, 120).get('status') or {}
                    scene_ok = st.get('renderer') == 'webgpu' and st.get('backend') in ('webgpu', 'webgl2') and not st.get('sceneError')
                time.sleep(3)
                r2 = ask({'cmd': 'render_window', 'op': 'screenshot', 'width': 800, 'height': 500}, 240)
                png2 = base64.b64decode(r2['png']) if r2.get('png') else b''
                if png2:
                    open(os.path.join(shots, 'render-webgpu.png'), 'wb').write(png2)
                check(scene_ok and len(png2) > 20000, 'a WebGPU scene in the render window (backend %s, %d bytes)' % (st.get('backend'), len(png2))
                      + ('' if scene_ok else ': ' + json.dumps(r)[:600]))
                ask({'cmd': 'render_window', 'op': 'close'}, 60)
            p = os.path.join(shots, 'screen-%s.png' % name).replace('\\', '/')
            ps = ("Add-Type -AssemblyName System.Windows.Forms,System.Drawing; $b=[System.Windows.Forms.Screen]::PrimaryScreen.Bounds; "
                  "$i=New-Object System.Drawing.Bitmap $b.Width,$b.Height; [System.Drawing.Graphics]::FromImage($i).CopyFromScreen(0,0,0,0,$i.Size); "
                  "$i.Save('%s'); $n=@{}; for($x=0;$x -lt $b.Width;$x+=7){for($y=40;$y -lt $b.Height-60;$y+=7){$n[$i.GetPixel($x,$y).ToArgb()]=1}}; $n.Count" % p)
            out = subprocess.run(['powershell', '-NoProfile', '-Command', ps], capture_output=True, text=True).stdout.split()
            colours = int(out[-1]) if out and out[-1].isdigit() else 0
            check(one.proc.poll() is None and colours > 20, 'its window is drawn on the screen (%s): %d colours' % (name, colours))
        finally:
            one.stop()
            for k in env:
                os.environ.pop(k, None)
    # Card ENV: an environment scene (Coast), in a program of its own whose WebGPU is Chromium's software one: that the page
    # and its engine are in the package, every shader is taken by Chromium and Windows, and nothing fails while it is
    # built. Not how fast it is or how it looks on a graphics card.
    # Windows's own software Direct3D 12 (WARP): an up-to-date WebView2 uses it as it does a graphics card, with the same
    # limits. Then without it: the window must say why there is no environment.
    tries = ['webgpu', '1']
    said, built = False, False
    for k, flags in enumerate(tries):
        env = {'DNURBS_RENDER_SOFTWARE': flags}
        one = evallib.Instance(exe, 'sf-smoke-env%d-%d' % (k, os.getpid()), os.path.join(scratch, 'env%d' % k), tier='Full', headless=False)
        one.extra_args = ['--language', 'en']
        one.stderr_path = os.path.join(shots, 'window-env.txt')
        os.environ.update(env)
        try:
            one.start(timeout=180)
            run('Box 0,0,0 12000,9000,0 6000')
            r = ask({'cmd': 'render_window', 'op': 'open', 'scene': 'Coast'}, 300)
            st, began, error = {}, time.time(), ''
            while time.time() - began < 900 and not built and not error:
                time.sleep(5)
                r = ask({'cmd': 'render_window', 'op': 'status'}, 300)
                st = r.get('status') or st
                built = bool((st.get('environment') or {}).get('built'))
                error = (st.get('sceneError') or {}).get('text', '') or ('the program ended' if one.proc.poll() is not None else '')
            open(os.path.join(shots, 'environment-status-%d.json' % k), 'w', encoding='utf-8').write(json.dumps(r, indent=1, ensure_ascii=False))
            screen('environment-screen-%d.png' % k)
            if 'needs WebGPU' in error:
                said = True
                why = [x['text'].split('\n')[0] for x in st.get('log', []) if x.get('level') == 'error'][:1]
                print('[smoke] no software WebGPU with "%s": %s' % (flags, why), flush=True)
                continue
            print('[smoke] ' + ' '.join(x['text'] for x in st.get('log', []) if x['text'].startswith('WebGPU (')), flush=True)
            errors = [x['text'][:400] for x in st.get('log', []) if x.get('level') == 'error']
            check(built and not errors, 'an environment scene is built (%.0f s, software WebGPU, "%s")' % (time.time() - began, flags)
                  + ('' if built and not errors else ': %s %s %s' % (error, errors, json.dumps(r)[:1500])))
            if built:
                for name, eye, target in (('environment', [-18000, -32000, 5000], [6000, 4000, 2500]), ('environment-sea', [30000, 30000, 14000], [0, -60000, 0])):
                    ask({'cmd': 'view', 'action': 'camera', 'eye': eye, 'target': target, 'lens': 28})
                    time.sleep(25)
                    screen(name + '.png')  # the window itself: a picture of its own takes minutes here
                # The mouse here too: looked at in the pictures (before: environment-sea.png).
                at = window_middle('Render')
                for button, shift in (('middle', False), ('right', True)):
                    if at:
                        real_drag(at, (250, 60), button, shift)
                    time.sleep(25)
                    screen('environment-%s-drag.png' % button)
                wind = open(os.path.join(folder, 'render', 'render_window', 'examples', 'webgpu_wind.js'), encoding='utf-8').read()
                ask({'cmd': 'render_window', 'op': 'set_scene', 'code': wind}, 240)
                began, st, errors, there = time.time(), {}, [], False
                while time.time() - began < 300 and not errors and not there:   # drawn by the processor: 40 s was not always enough
                    time.sleep(15)
                    st = ask({'cmd': 'render_window', 'op': 'status'}, 300).get('status') or {}
                    errors = [x['text'][:400] for x in st.get('log', []) if x.get('level') == 'error']
                    if st.get('sceneError'):
                        errors.append(str(st['sceneError'])[:400])
                    there = st.get('renderer') == 'webgpu' and st.get('backend') == 'webgpu'   # an environment's page says renderer environment
                time.sleep(15)   # and it goes on without an error
                st = ask({'cmd': 'render_window', 'op': 'status'}, 300).get('status') or st
                errors += [x['text'][:400] for x in st.get('log', []) if x.get('level') == 'error']
                check(there and st.get('backend') == 'webgpu' and not errors and not st.get('sceneError'),
                      'the Wind scene on software WebGPU (%.0f s)' % (time.time() - began)
                      + ('' if there and not errors else ': %s %s' % (errors[:4], json.dumps(st)[:1500])))
            break
        finally:
            one.stop()
            for name in env:
                os.environ.pop(name, None)
    else:
        check(said, 'without WebGPU the window says what an environment scene needs')
        print('[smoke] NOT CHECKED: an environment scene on Windows (no software WebGPU on this machine)', flush=True)
    shutil.rmtree(scratch, ignore_errors=True)
    print('[smoke] %s (%d checks)' % ('all passed' if all(results) else 'FAILED', len(results)))
    return 0 if all(results) else 1


if __name__ == '__main__':
    sys.exit(main())
