# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""2026-12-30, a user's report (docs/commands/feedback_0_5_0.md section 5): every window stood still for seconds while a
large model was saved, autosaved or checked. A closed mesh of 330 000 faces in a test instance of its own, asked every
50 ms whether it still answers:

1. MCP's check (printable with min_wall): the window answers, says it is computing, and refuses changes meanwhile;
2. autosave (after a minute, the shortest setting): answers; the file is whole and nothing temporary is left;
3. SaveAs: answers; the file is whole and its autosave is gone.

    python3 tests/mcp/test_no_stall_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import glob
import math
import os
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dnstall-")
sock = "/tmp/dnstall_%d.sock" % os.getpid()
LIMIT = 0.4  # seconds: what the report's probe called unresponsive
failed = 0


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:600]), flush=True)
    failed += 0 if ok else 1


def ball(path, rows, cols, step=0.001):
    # A coarse `step` for the coordinates: numbers that come back often, slow to compress (as the report's mesh is).
    with open(path, "w") as f:
        v = ["v 0 0 -50"]
        for i in range(1, rows):
            a = math.pi * i / rows - math.pi / 2
            for j in range(cols):
                b, r = 2 * math.pi * j / cols, 50
                p = (r * math.cos(a) * math.cos(b), r * math.cos(a) * math.sin(b), r * math.sin(a))
                v.append("v %.3f %.3f %.3f" % tuple(round(c / step) * step for c in p))
        v.append("v 0 0 50")
        at = lambda i, j: 2 + (i - 1) * cols + j % cols  # noqa: E731
        t = []
        for j in range(cols):
            t.append("f 1 %d %d" % (at(1, j + 1), at(1, j)))
            t.append("f %d %d %d" % (len(v), at(rows - 1, j), at(rows - 1, j + 1)))
            for i in range(1, rows - 1):
                t.append("f %d %d %d" % (at(i, j), at(i, j + 1), at(i + 1, j + 1)))
                t.append("f %d %d %d" % (at(i, j), at(i + 1, j + 1), at(i + 1, j)))
        f.write("\n".join(v + t) + "\n")
    return len(t)


class Probe:
    """Asks for the state every 50 ms: the longest wait, and the states seen."""

    def __enter__(self):
        self.stop, self.worst, self.computing, self.n = False, 0.0, None, 0
        self.t = threading.Thread(target=self.run)
        self.t.start()
        return self

    def run(self):
        while not self.stop:
            t = time.time()
            s = evallib.ask(sock, {"cmd": "state"})
            self.worst, self.n = max(self.worst, time.time() - t), self.n + 1
            self.computing = s.get("computing") or self.computing
            time.sleep(0.05)

    def __exit__(self, *exc):
        self.stop = True
        self.t.join()


def whole(path):
    """The saved file's object count, read by a second, headless instance."""
    other = evallib.Instance(app, sock + "2", os.path.join(scratch, "second"), headless=True)
    other.extra_args = ["--open", path]
    try:
        other.start(60)
        return evallib.ask(other.sock, {"cmd": "state"}).get("objects")
    finally:
        other.stop()


autosaves = os.path.join(scratch, "autosave")
ini = os.path.join(scratch, "settings", "Sophicfire", "Sophicfire.ini")
os.makedirs(os.path.dirname(ini))
os.makedirs(autosaves)
with open(ini, "w") as f:
    f.write("[%%General]\nLanguage=en\n\n[files]\nautosave=true\nautosaveMinutes=1\nautosaveFolder=%s\n" % autosaves)
obj, model = os.path.join(scratch, "ball.obj"), os.path.join(scratch, "ball.3dm")
faces = ball(obj, 330, 500)
inst = evallib.Instance(app, sock, scratch)
inst.start(90)
try:
    evallib.ask(sock, {"cmd": "run", "text": 'Import "%s"' % obj}, timeout=200)
    imported = time.time()
    evallib.wait_idle(sock)
    objects = evallib.ask(sock, {"cmd": "scene"}).get("objects", [])
    check(len(objects) == 1, "a mesh of %d faces is in the model" % faces, objects)

    refused = {}

    def meddle():
        time.sleep(1)
        refused.update(evallib.ask(sock, {"cmd": "run", "text": "Point 0,0,0"}))

    m = threading.Thread(target=meddle)
    with Probe() as p:
        m.start()
        t = time.time()
        r = evallib.ask(sock, {"cmd": "check", "ids": [objects[0]["id"]], "checks": ["printable"], "min_wall": 1}, timeout=200)
        took = time.time() - t
        m.join()
    check(r.get("ok") and "results" in r, "check answered after %.1f s" % took, r)
    check(took > 1.2 and p.worst < LIMIT, "check: the window answered throughout (longest wait %.0f ms of %d)" % (p.worst * 1000, p.n), took)
    check(p.computing and not refused.get("ok"), "check: it said it was computing and refused a command", (p.computing, refused))

    # A second window that is not worked on by the AI stands for the report's: it shares the thread, so the probe covers it.
    with Probe() as p:
        while time.time() < imported + 90 and not glob.glob(autosaves + "/*.json"):
            time.sleep(0.2)
    files = sorted(os.path.basename(f) for f in glob.glob(autosaves + "/*"))
    check(len(files) == 2 and files[0].endswith(".3dm"), "autosaved after %.0f s, nothing temporary left" % (time.time() - imported), files)
    check(p.worst < LIMIT, "autosave: the window answered throughout (longest wait %.0f ms of %d)" % (p.worst * 1000, p.n))
    if files and files[0].endswith(".3dm"):
        check(whole(os.path.join(autosaves, files[0])) == 1, "the autosave is whole")

    slow = os.path.join(scratch, "slow.obj")
    ball(slow, 330, 500, 0.125)
    evallib.ask(sock, {"cmd": "run", "text": 'Import "%s"' % slow}, timeout=200)
    evallib.wait_idle(sock)
    with Probe() as p:
        t = time.time()
        r = evallib.ask(sock, {"cmd": "run", "text": 'SaveAs "%s"' % model}, timeout=200)
        while time.time() < t + 60 and not (os.path.exists(model) and not evallib.ask(sock, {"cmd": "state"}).get("computing")):
            time.sleep(0.1)
        took = time.time() - t
    check(took > 0.6, "SaveAs is slow enough to tell (%.1f s)" % took)
    check(p.worst < LIMIT, "SaveAs (%.1f s): the window answered throughout (longest wait %.0f ms of %d)" % (took, p.worst * 1000, p.n), r)
    check(whole(model) == 2, "the saved file is whole")
    check(not glob.glob(autosaves + "/*"), "its autosave is gone", glob.glob(autosaves + "/*"))
    st = evallib.ask(sock, {"cmd": "look"})
    check("ball.3dm" in str(st) or "ball.3dm" in str(evallib.ask(sock, {"cmd": "history"})), "the window works on the saved file", st)
finally:
    inst.stop()
print("%d failed" % failed)
sys.exit(1 if failed else 0)
