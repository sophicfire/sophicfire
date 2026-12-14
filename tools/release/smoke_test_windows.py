#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""The Windows package tried as a user's copy (docs/commands/release.md, "Windows"): run on Windows.

  python tools/release/smoke_test_windows.py dist/Sophicfire-0.1.0-windows-x64.zip --shots shots [--gl C:/mesa]

Unpacks the zip into a folder with Chinese letters and spaces in its name, starts that Sophicfire with settings of its own
and a control channel of its own, and checks: the version, a solid with a filleted edge (OCCT, in its own process),
JavaScript, a Python script if Python is there, a model saved to and read from a path with Chinese letters, a node pack,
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
        model = os.path.join(scratch, '模型 一.3dm')
        text, bad = mcp.call('save_as', {'path': model})
        check(os.path.isfile(model) and os.path.getsize(model) > 1000, 'saves to a path with Chinese letters' + ('' if not bad else ': ' + text[:200]))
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
    ways = [('en', 'en', {}), ('zh_CN', 'zh_CN', {})]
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
            run('Sphere 0,0,0 20', 'Zoom All Extents')
            time.sleep(3)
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
    shutil.rmtree(scratch, ignore_errors=True)
    print('[smoke] %s (%d checks)' % ('all passed' if all(results) else 'FAILED', len(results)))
    return 0 if all(results) else 1


if __name__ == '__main__':
    sys.exit(main())
