# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 39M2c (docs/commands/batch39_plan.md §39M2): windows and odd cases, live in a test instance of Sophicfire of its
own (own socket, scratch settings, scratch Claude Desktop config; the user's Sophicfire is never touched). A watchdog
stops the instance above 1.5 GB or when one call takes more than 90 s.

1. Windows that waited for an answer (PlugIns, PlugInManager, PackageManager, Support, SystemInfo, Toolbar, Containers,
   Zoom1To1Calibrate, TextObject, Reset): each run_command comes back within 20 s, leaves no modal window, and says
   what the window would have shown or asked. TextObject makes its text from options (Text= Height= Output= ...); Reset
   asks in a window that does not hold the call (closed here with Cancel: nothing reset).
2. Query results (What, List, AreaMoments, VolumeMoments, Hydrostatics, Audit): the result is in the reply, no window.
3. RoundHole and GemOnSurface: two placed in one run, one undo takes both away.
4. ShowSelected: select takes a hidden object while it waits; Enter shows it.

    python3 tests/mcp/test_batch39m2c_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import re
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path.insert(0, os.path.join(ROOT, "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn39m2c-")
sock = os.path.join("/tmp", "m2c-%d.sock" % os.getpid())
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail).replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

    def __init__(self, inst):
        self.inst, self.peak, self.killed, self.call_started = inst, 0.0, "", None
        self.stop_flag = False
        threading.Thread(target=self.loop, daemon=True).start()

    def rss(self):
        try:
            return int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
        except (subprocess.CalledProcessError, ValueError, AttributeError):
            return 0.0

    def loop(self):
        while not self.stop_flag:
            mb = self.rss()
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.killed = "%.0f MB" % mb if mb > LIMIT_MB else "a call over %d s" % LIMIT_S
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Full").start()  # Full: Reset changes settings
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    t0 = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
    if "error" in r:
        text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
    return text, bool(res.get("isError")) or "error" in r, time.time() - t0


def run(line):
    return call("run_command", command=line)


def ctl(req, timeout=10):
    return evallib.ask(sock, req, timeout=timeout)


def windows():
    return ctl({"cmd": "windows", "controls": False}).get("windows", [])


def objects():
    t, _, _ = call("get_scene")
    return [json.loads(line) for line in t.splitlines() if line.startswith("{")]


def ids_now():
    return sorted(o["id"] for o in objects())


def clear():
    call("send_input", key="Escape")
    if objects():
        run("SelAll")
        run("Delete")


def new_ids(text):
    i = text.find("new object ids: [")
    if i < 0:
        return []
    return [int(v) for v in text[i + 17:text.find("]", i)].replace(",", " ").split()]


try:
    # ---- 1. windows that waited for an answer
    said = {
        "PlugIns": "Libraries",
        "PlugInManager": "-PlugInManager",
        "PackageManager": "package server",
        "Support": "SystemInfo",
        "SystemInfo": "openNURBS",
        "Toolbar": "Toolbar <name>",
        "Containers": "Containers <name>",
        "Zoom1To1Calibrate": "Zoom1To1Calibrate 98.5",
    }
    for name, word in said.items():
        t, err, secs = run(name)
        modal = [w for w in windows() if w.get("modal")]
        check(not err and secs < 20 and not modal and word in t,
              "1: %s comes back in %.1f s, no modal window, says '%s'" % (name, secs, word), (t[-600:], modal))
    clear()
    t, err, secs = run('TextObject Text="AB 12" Height=10 Output=Solids Thickness=2 0,0,0')
    made = new_ids(t)
    check(not err and secs < 20 and len(made) >= 3 and not windows(), "1: TextObject from options makes %d solids in %.1f s, no window" % (len(made), secs), t[-600:])
    kinds = {o["kind"] for o in objects()}
    check(kinds and all("Brep" in k or "polysurface" in k.lower() or "solid" in k.lower() for k in kinds), "1: the letters are solids (%s)" % kinds)
    call("undo")
    check(not objects(), "1: one undo takes the text away")
    t, err, secs = run("TextObject")
    check(secs < 20 and not windows() and "Text=" in t, "1: TextObject with no text: no window, says how to give it", t[-400:])
    call("send_input", key="Escape")
    t, err, secs = run("Reset")
    wins = windows()
    check(secs < 20 and not any(w.get("modal") for w in wins) and "Reset" in t and "waits for the user" in t,
          "1: Reset comes back in %.1f s, its question in a window that does not hold the call" % secs, (t[-500:], wins))
    pressed = ctl({"cmd": "press", "window": "Reset", "target": "Cancel"})
    time.sleep(0.5)
    check(pressed.get("ok") and not windows(), "1: the question's Cancel closes it, nothing reset", pressed)

    # ---- 2. query results in the reply
    clear()
    t, _, _ = run("Box 0,0,0 10,10,0 10")
    box = new_ids(t)
    call("select", ids=box)
    for name, word in [("What", "olysurface"), ("List", "ON_Brep"), ("AreaMoments", "First moments"), ("VolumeMoments", "First moments")]:
        call("select", ids=box)
        t, err, secs = run(name)
        check(not err and word in t and not windows(), "2: %s's result is in the reply ('%s'), no window" % (name, word), (t[-500:], windows()))
    call("select", ids=box)
    t, err, _ = run("Hydrostatics 5")
    check(not err and "Waterplane area" in t and not windows(), "2: Hydrostatics' table is in the reply, no window", (t[-600:], windows()))
    t, err, _ = run("Audit")
    check(not err and "Audit" in t and not windows(), "2: Audit's report is in the reply, no window", (t[-400:], windows()))

    # ---- 3. several placed in one run: one undo
    clear()
    t, _, _ = run("Box 0,0,0 20,20,0 10")
    plate = new_ids(t)[0]
    def volume():
        t, _, _ = call("get_object", id=plate)
        mt = re.search(r'"volume":\s*([\d.]+)', t)
        return round(float(mt.group(1)), 3) if mt else None

    before = volume()
    run("RoundHole Diameter=4 Depth=Through Direction=Normal Head=None")
    call("send_input", click=[5, 5, 10])
    call("send_input", click=[15, 15, 10])
    t, err, _ = call("send_input", key="Enter")
    holed = volume()
    t, _, _ = call("undo")
    after = volume()
    check(before and holed and holed < before - 200 and after == before,
          "3: RoundHole, two holes (volume %s -> %s), one undo takes both away (%s)" % (before, holed, after), t[-300:])
    clear()
    t, _, _ = run("Box 0,0,0 40,40,0 10")
    top = new_ids(t)[0]
    n0 = len(objects())
    run("GemOnSurface")
    call("send_input", click=[10, 10, 10])
    call("send_input", click=[30, 30, 10])
    call("send_input", key="Enter")
    n2 = len(objects())
    call("undo")
    check(n2 == n0 + 2 and len(objects()) == n0, "3: GemOnSurface, two gems, one undo takes both away (%d -> %d -> %d)" % (n0, n2, len(objects())))

    # ---- 4. ShowSelected through select
    clear()
    t, _, _ = run("Box 0,0,0 5,5,0 5")
    hid = new_ids(t)[0]
    call("select", ids=[hid])
    run("Hide")
    run("ShowSelected")
    t, err, _ = call("select", ids=[hid])
    check(not err and '"selected": 1' in t, "4: while ShowSelected waits, select takes the hidden object", t)
    t, err, _ = call("send_input", key="Enter")
    shown = [o for o in objects() if o["id"] == hid]
    check(not err and shown and not shown[0].get("hidden"), "4: Enter shows it", (t[-300:], shown))
finally:
    print("peak %.0f MB%s" % (dog.peak, (", killed: " + dog.killed) if dog.killed else ""))
    dog.stop_flag = True
    m.close()
    inst.stop()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
