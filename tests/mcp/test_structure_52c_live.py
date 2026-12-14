# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 52C (docs/commands/batch52_structure.md, "52C"): StructureLayout and CurvatureLines live. A dome, a freeform
roof, a hyperbolic paraboloid, a twisted tower and an elliptic bump made by run_command; StructureLayout run on them
with typed options through run_command (one system; 52A's candidates side by side with the comparison table); the
numbers read from the answer and from the summary dot's user text (get_object); the structure following its form a
second after the form changed (and one undo taking both back); CurvatureLines with its umbilics. A test instance of its
own (socket /tmp/sf52c.sock, scratch settings and Claude Desktop config; the user's Sophicfire is never touched); a
watchdog stops it above 1.5 GB or when one call takes more than 90 s. Screenshots go to the shots folder.

    python3 tests/mcp/test_structure_52c_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
"""
import base64
import json
import math
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "eval"))
import evallib  # noqa: E402

app = sys.argv[1] if len(sys.argv) > 1 else evallib.default_app()
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn52c-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf52c.sock"
failed = 0
LIMIT_MB, LIMIT_S = 1500, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, or when one call runs longer than LIMIT_S."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag = inst, 0.0, None, False
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            over = self.call_started and time.time() - self.call_started > LIMIT_S
            if (mb > LIMIT_MB or over) and self.inst.proc and self.inst.proc.poll() is None:
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
    res = r.get("result", {})
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(r)[:3000]


def ctl(req, timeout=LIMIT_S):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None


def shot(name):
    r = ctl({"cmd": "screenshot", "view": "Perspective"}, timeout=60)
    if r.get("ok") and r.get("png"):
        with open(os.path.join(shots, name + ".png"), "wb") as f:
            f.write(base64.b64decode(r["png"]))
        return True
    return False


def objects():
    rows = []
    for line in call("get_scene").splitlines():
        if line.startswith("{"):
            try:
                rows.append(json.loads(line))
            except ValueError:
                pass
    return [r for r in rows if "id" in r]


def ids_on(layer_part):
    return [o["id"] for o in objects() if layer_part in str(o.get("layer", ""))]


def clear():
    call("run_command", command="SelAll")
    call("run_command", command="Delete")


def new_ids(t):
    mm = re.search(r"new object ids: \[([^\]]*)\]", t)
    return [int(x) for x in mm.group(1).replace(",", " ").split()] if mm else []


def summaries():
    """The summary dots' user text, by system."""
    out = {}
    for i in ids_on("Marks"):
        o = call("get_object", id=i)
        if "struct.layout.total_length_m" in o:
            sysm = re.search(r'"struct\.layout\.system":\s*"([a-z_]+)"', o)
            out[sysm.group(1) if sysm else str(i)] = o
    return out


def number(text, key):
    mm = re.search(r'"%s":\s*"([-0-9.]+)"' % re.escape(key), text)
    return float(mm.group(1)) if mm else None


def view(name, wire=False):
    call("run_command", command="SetView World Perspective")
    call("run_command", command="Zoom Extents")
    shot(name)


def srf_grid(nu, nv, pts):
    return "SrfPtGrid %d %d " % (nu, nv) + " ".join("%.3f,%.3f,%.3f" % p for p in pts)


try:
    st = ctl({"cmd": "state"})
    check(isinstance(st, dict), "the test instance answers", st)
    call("run_command", command="Units Scale=No Meters")

    # ---- a dome: a steel grid shell
    clear()
    t = call("run_command", command="InterpCrv 15,0,0 13.86,0,5.74 10.61,0,10.61 5.74,0,13.86 0,0,15 Enter")
    crv = new_ids(t)
    call("select", ids=crv)
    t = call("run_command", command="Revolve 0,0,0 0,0,10 360")
    dome = new_ids(t)
    call("select", ids=crv)
    call("run_command", command="Delete")
    check(len(dome) == 1, "a revolved dome", t)
    call("select", ids=dome)
    t = call("run_command", command="StructureLayout System=steel_gridshell")
    check("Total member length" in t and "nodes" in t and "Concept only" in t, "StructureLayout's answer", t)
    s = summaries()
    check("steel_gridshell" in s, "the summary dot on ::Marks", s)
    before = number(s.get("steel_gridshell", ""), "struct.layout.total_length_m")
    check(before is not None and before > 500, "total member length in the user text", s)
    check(len(ids_on("Primary")) > 10, "members on the Primary layer", objects()[:5])
    view("52c_dome_gridshell")

    # ---- live: the dome scaled; the structure follows a second later; one undo takes both back
    call("select", ids=dome)
    t = call("run_command", command="Scale 0,0,0 1.3")
    time.sleep(2.5)
    s = summaries()
    after = number(s.get("steel_gridshell", ""), "struct.layout.total_length_m")
    check(after is not None and before is not None and after > 1.4 * before, "the structure redrawn after the form grew (%s -> %s m)" % (before, after), s)
    t = call("undo")
    time.sleep(2.0)
    s = summaries()
    back = number(s.get("steel_gridshell", ""), "struct.layout.total_length_m")
    check(back is not None and before is not None and abs(back - before) < 0.5, "one undo: the form and its structure back (%s m)" % back, t)

    # ---- the dome's candidates side by side (the single run above taken away first)
    old = [o["id"] for o in objects() if o["id"] not in dome]
    if old:
        call("select", ids=old)
        call("run_command", command="Delete")
    call("select", ids=dome)
    t = call("run_command", command="StructureLayout Generate=Candidates")
    check("Comparison" in t and "deviation" in t.lower(), "the comparison table", t)
    print(t)
    s = summaries()
    check(len(s) >= 3, "three or more systems drawn", list(s))
    view("52c_dome_candidates")

    # ---- a freeform roof: candidates
    clear()
    rows = [[0, 0, 0, 0, 0], [0, 9, 4, 9, 0], [0, 12, 5, 12, 0], [0, 9, 4, 9, 0], [0, 0, 0, 0, 0]]
    t = call("run_command", command=srf_grid(5, 5, [(10 * i, 6 * j, rows[j][i]) for j in range(5) for i in range(5)]))
    free = new_ids(t)
    check(len(free) == 1, "a freeform roof", t)
    call("select", ids=free)
    t = call("run_command", command="StructureLayout Generate=Candidates")
    check("Comparison" in t, "freeform: the comparison", t)
    print(t)
    view("52c_freeform_candidates")

    # ---- a hyperbolic paraboloid: candidates (shells, cable net)
    clear()
    t = call("run_command", command="SrfPt -14,-14,8 14,-14,0 14,14,8 -14,14,0")
    sad = new_ids(t)
    check(len(sad) == 1, "a hypar by four corners", t)
    call("select", ids=sad)
    t = call("run_command", command="StructureLayout Generate=Candidates")
    print(t)
    check("Comparison" in t, "hypar: the comparison", t)
    view("52c_hypar_candidates")

    # ---- a twisted tower: diagrid and regular + skin
    clear()
    pts = []
    for j in range(7):
        z, tw, sc = 12.0 * j, math.radians(9 * j), 1 - 0.035 * j
        for i in range(13):
            a = 2 * math.pi * i / 12
            x, y = 16 * sc * math.cos(a), 11 * sc * math.sin(a)
            pts.append((x * math.cos(tw) - y * math.sin(tw), x * math.sin(tw) + y * math.cos(tw), z))
    t = call("run_command", command=srf_grid(13, 7, pts))
    tower = new_ids(t)
    check(len(tower) == 1, "a twisted tower", t)
    call("select", ids=tower)
    t = call("run_command", command="StructureLayout System=diagrid_exoskeleton Storeys=4")
    check("diagrid" in t.lower() and "Total member length" in t, "the tower's diagrid", t)
    view("52c_tower_diagrid")
    call("select", ids=tower)
    t = call("run_command", command="StructureLayout Generate=Candidates")
    print(t)
    view("52c_tower_candidates")

    # ---- an elliptic bump: curvature lines with umbilics
    clear()
    pts = []
    for j in range(9):
        for i in range(9):
            x, y = -24 + 6 * i, -16 + 4 * j
            pts.append((x, y, 12 * (1 - (x / 30.0) ** 2 - (y / 21.0) ** 2)))
    t = call("run_command", command=srf_grid(9, 9, pts))
    bump = new_ids(t)
    call("select", ids=bump)
    t = call("run_command", command="CurvatureLines Spacing=2")
    print(t)
    mm = re.search(r"(\d+) along the larger curvature, (\d+) along the smaller.*?(\d+) umbilic", t)
    check(mm is not None and int(mm.group(1)) > 3 and int(mm.group(2)) > 3, "curvature lines in both families", t)
    check(mm is not None and int(mm.group(3)) >= 1, "umbilics found and marked", t)
    view("52c_curvature_lines")
    call("select", ids=bump)
    t = call("run_command", command="StructureLayout System=timber_gridshell_rigid")
    check("Total member length" in t, "a quad grid shell along the curvature lines", t)
    print(t)
    view("52c_bump_principal_gridshell")
finally:
    dog.stop_flag = True
    m.close()
    inst.stop()
    try:
        os.remove(sock)
    except OSError:
        pass
    print("peak %.0f MB" % dog.peak)
print("%d failed" % failed)
sys.exit(1 if failed else 0)
