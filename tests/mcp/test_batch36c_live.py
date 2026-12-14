# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 36C (docs/commands/batch36_gaps.md): interface items, live in a test instance of DNURBS of its own (own socket,
scratch settings, scratch Claude Desktop config; the user's DNURBS is never touched). A watchdog stops the instance above
1.5 GB or when one call takes more than 90 s.

The Osnap row's OnCrv and OnSrf boxes: pressed, kept in the settings, used by a click in a viewport, still ticked after a
restart; Hide A / Hide C saved in a 3dm and opened again (Show A, Show C bring back their own objects).

    python3 tests/mcp/test_batch36c_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = tempfile.mkdtemp(prefix="dn36c-")
sock = os.path.join(tempfile.gettempdir(), "dn36c-%d.sock" % os.getpid())  # short: a socket path has a length limit
ini = os.path.join(scratch, "settings", "Sophicfire", "Sophicfire.ini")
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90
OTHER_SNAPS = ["End", "Near", "Point", "Mid", "Cen", "Int", "Perp", "Tan", "Quad", "Knot", "Vertex"]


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
        except (subprocess.CalledProcessError, ValueError):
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


class Session:
    def __init__(self):
        self.inst = evallib.Instance(app, sock, scratch, tier="Full").start()
        self.dog = Watchdog(self.inst)
        self.m = evallib.Mcp(app, sock, scratch)

    def close(self):
        self.dog.stop_flag = True
        self.m.close()
        self.inst.stop()

    def call(self, tool, **args):
        self.dog.call_started = time.time()
        try:
            r = self.m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
        finally:
            self.dog.call_started = None
        res = r.get("result", {})
        text = "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text")
        if "error" in r:
            text = "error: " + r["error"].get("message", "") + (("\n" + text) if text else "")
        return text

    def ctl(self, req):
        self.dog.call_started = time.time()
        try:
            return evallib.ask(sock, req, timeout=LIMIT_S + 10)
        finally:
            self.dog.call_started = None

    def scene(self):
        return {o["id"]: o for o in (json.loads(l) for l in self.call("get_scene").splitlines() if l.startswith("{"))}

    def run(self, cmd):
        return [int(x) for x in re.findall(r"^\s*new: id (\d+)", self.call("run_command", command=cmd), re.M)]


def ini_snaps():
    try:
        text = open(ini, encoding="utf-8").read()
    except OSError:
        return []
    m = re.search(r"^on=(.*)$", text.split("[osnap]", 1)[1] if "[osnap]" in text else "", re.M)
    return [s.strip() for s in m.group(1).split(",")] if m else []


def point_at(s, view, at):
    """A Point command clicked at a model point in a view; the new point's z (None when none was made)."""
    before = set(s.scene())
    s.call("run_command", command="Point")
    s.call("send_input", click=at, view=view)
    made = [o for i, o in s.scene().items() if i not in before]
    if not made:
        return None
    lo = made[0].get("min")
    return lo[2] if isinstance(lo, list) and len(lo) == 3 else made[0]


s = Session()
dog_peak, dog_killed = 0.0, ""
try:
    # ---- the Osnap row: OnCrv and OnSrf boxes
    on = ini_snaps()
    for name in OTHER_SNAPS:  # the other persistent snaps off, so only OnCrv / OnSrf can move the point
        if name in on or not on:
            r = s.ctl({"cmd": "press", "window": "main", "target": name})
            if not r.get("ok"):
                print("   press %s: %s" % (name, r))
    on = ini_snaps()
    if any(n in on for n in OTHER_SNAPS):
        for name in [n for n in OTHER_SNAPS if n in on]:
            s.ctl({"cmd": "press", "window": "main", "target": name})
    print("   persistent snaps before:", ini_snaps())
    r = s.ctl({"cmd": "press", "window": "main", "target": "OnCrv"})
    check(r.get("ok"), "the Osnap row has an OnCrv box to press", r)
    check("OnCrv" in ini_snaps(), "OnCrv ticked is kept in the settings (osnap/on)", ini_snaps())
    line = s.run("Line 0,0,3 10,0,3")
    z = point_at(s, "Top", [5, 0.05, 0])
    check(isinstance(z, (int, float)) and abs(z - 3) < 1e-6, "with OnCrv a click in Top lands on the line at z 3", z)
    s.ctl({"cmd": "press", "window": "main", "target": "OnCrv"})
    check("OnCrv" not in ini_snaps(), "OnCrv unticked is kept too", ini_snaps())
    z = point_at(s, "Top", [5, 0.05, 0])
    check(isinstance(z, (int, float)) and abs(z) < 1e-6, "without it the click lands on the construction plane", z)
    r = s.ctl({"cmd": "press", "window": "main", "target": "OnSrf"})
    check(r.get("ok") and "OnSrf" in ini_snaps(), "the Osnap row's OnSrf box ticked and kept", (r, ini_snaps()))
    srf = s.run("SrfPt 20,0,5 30,0,5 30,10,5 20,10,5")
    z = point_at(s, "Top", [25, 5, 0])
    check(isinstance(z, (int, float)) and abs(z - 5) < 1e-6, "with OnSrf a click in Top lands on the surface at z 5", z)

    # ---- Hide A / Hide C saved and opened again
    # The Visibility toolbar's Hide A / Hide C buttons (the command with its set, as the button runs it).
    s.call("select", ids=line)
    r = s.ctl({"cmd": "click", "id": "edit.hide.a"})
    s.call("select", ids=srf)
    r2 = s.ctl({"cmd": "click", "id": "edit.hide.c"})
    sc = s.scene()
    check(all(sc.get(i, {}).get("hidden") for i in line + srf), "the Hide A and Hide C buttons hid the line and the surface", (r, r2))
    path = os.path.join(scratch, "sets.3dm")
    # Card 39K-bug: through MCP SaveAs takes the path on its line (no save window for an MCP client).
    t = s.call("run_command", command="SaveAs %s" % path)
    pressed = {}
    for _ in range(50):  # the question a file command asks (window mcpAsk): allowed as the user would
        pressed = s.ctl({"cmd": "press", "window": "mcpAsk", "target": "Yes"})
        if pressed.get("ok"):
            break
        time.sleep(0.2)
    print("   allow SaveAs:", pressed)
    for _ in range(50):
        if os.path.exists(path):
            break
        time.sleep(0.2)
    check(os.path.exists(path), "SaveAs wrote the model", t[:200])
    s.close()

    # ---- a new session: the boxes as left, the sets back with the file
    s = Session()
    check("OnSrf" in ini_snaps() and "OnCrv" not in ini_snaps(), "after a restart OnSrf is still ticked, OnCrv not", ini_snaps())
    t = s.call("run_command", command="-Open %s" % path)
    sc = s.scene()
    hidden = sorted(i for i, o in sc.items() if o.get("hidden"))
    print("   opened: %d objects, hidden %s" % (len(sc), hidden))
    check(len(hidden) == 2, "the model opens with the line and the surface hidden", hidden)

    def hidden_after(button):  # Show A / Show C: the right click on the Hide A / Hide C buttons
        r = s.ctl({"cmd": "click", "id": button, "right": True})
        return r, [o.get("min", [0, 0, 0])[2] for o in s.scene().values() if o.get("hidden")]
    r, left = hidden_after("edit.show.a")
    check(len(left) == 1 and abs(left[0] - 5) < 1e-6, "Show A after opening brings back the line only (the surface at z 5 stays hidden)", (r, left))
    r, left = hidden_after("edit.show.c")
    check(not left, "Show C brings back the surface", (r, left))
    srf_now = [i for i, o in s.scene().items() if o.get("kind") in ("Brep", "Surface")]
    z = point_at(s, "Top", [25, 5, 0])
    check(isinstance(z, (int, float)) and abs(z - 5) < 1e-6, "after the restart OnSrf still works in Top (z 5)", (z, srf_now))
finally:
    print("peak memory %.0f MB%s" % (s.dog.peak, (", killed: " + s.dog.killed) if s.dog.killed else ""))
    check(not s.dog.killed, "the watchdog did not have to stop the instance")
    s.close()
    shutil.rmtree(scratch, ignore_errors=True)
sys.exit(1 if failed else 0)
