# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 52D (docs/commands/batch52_structure.md, "52D"): the quick numbers live. A dome, a hyperbolic paraboloid, a
freeform roof and a twisted tower made by run_command; StructureLayout on them (one system, and 52A's candidates side by
side); the quick numbers read from the answer, from the summary dot's user text (struct.quick, get_object) and from the
schedule tool (card=structure: read, image=true, op=export to .png and .svg, light and dark). Passing and failing cases:
the dome's grid shell passes; the hypar's even quads warp past cold-bent glass; a diagrid module of ten storeys is past
its common range. A test instance of its own (socket /tmp/sf52d.sock, scratch settings and Claude Desktop config; the
user's Sophicfire is never touched); a watchdog stops it above 1.5 GB, when one call takes more than 90 s or after 90 s
with no call. The card images go to the shots folder.

    python3 tests/mcp/test_structure_52d_live.py build/Sophicfire.app/Contents/MacOS/Sophicfire [scratch folder] [shots folder]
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
scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="dn52d-")
shots = sys.argv[3] if len(sys.argv) > 3 else scratch
os.makedirs(scratch, exist_ok=True)
os.makedirs(shots, exist_ok=True)
sock = "/tmp/sf52d.sock"
failed = 0
LIMIT_MB, LIMIT_S, IDLE_S = 1500, 90, 90


def check(ok, what, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or not detail else "\n     " + str(detail)[:1500].replace("\n", "\n     ")))
    failed += 0 if ok else 1


class Watchdog:
    """Kills this test's own instance (its pid only) above LIMIT_MB resident, when one call runs longer than LIMIT_S, or
    after IDLE_S with no call."""

    def __init__(self, inst):
        self.inst, self.peak, self.call_started, self.stop_flag = inst, 0.0, None, False
        self.last = time.time()
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while not self.stop_flag:
            try:
                mb = int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(self.inst.proc.pid)]).strip() or 0) / 1024.0
            except (subprocess.CalledProcessError, ValueError, AttributeError):
                mb = 0.0
            self.peak = max(self.peak, mb)
            busy = self.call_started and time.time() - self.call_started > LIMIT_S
            idle = not self.call_started and time.time() - self.last > IDLE_S
            if (mb > LIMIT_MB or busy or idle) and self.inst.proc and self.inst.proc.poll() is None:
                print("watchdog: stopping the test instance (%.0f MB%s%s)" % (mb, ", a call too long" if busy else "", ", idle" if idle else ""))
                self.inst.proc.kill()
            time.sleep(0.25)


inst = evallib.Instance(app, sock, scratch, tier="Modeling").start()
dog = Watchdog(inst)
m = evallib.Mcp(app, sock, scratch)


def call_raw(tool, **args):
    dog.call_started = time.time()
    try:
        r = m.rpc("tools/call", {"name": tool, "arguments": args}, timeout=LIMIT_S + 10)
    finally:
        dog.call_started = None
        dog.last = time.time()
    return r.get("result", {})


def call(tool, **args):
    res = call_raw(tool, **args)
    return "\n".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(res)[:3000]


def ctl(req, timeout=LIMIT_S):
    dog.call_started = time.time()
    try:
        return evallib.ask(sock, req, timeout=timeout)
    finally:
        dog.call_started = None
        dog.last = time.time()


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


def clear():
    call("run_command", command="SelAll")
    call("run_command", command="Delete")


def new_ids(t):
    mm = re.search(r"new object ids: \[([^\]]*)\]", t)
    return [int(x) for x in mm.group(1).replace(",", " ").split()] if mm else []


def quicks():
    """The summary dots' struct.quick, by system."""
    out = {}
    for o in objects():
        if "Marks" not in str(o.get("layer", "")):
            continue
        t = call("get_object", id=o["id"])
        mm = re.search(r'"struct\.quick":\s*("(?:[^"\\]|\\.)*")', t)
        if mm:
            q = json.loads(json.loads(mm.group(1)))
            out[q["system"]] = q
    return out


def cards(name, system=None):
    """The structure cards written light and dark (.png, and .svg for the light one)."""
    ok = True
    for dark in (False, True):
        for ext in ("png", "svg") if not dark else ("png",):
            path = os.path.join(shots, "%s%s.%s" % (name, "_dark" if dark else "", ext))
            args = {"op": "export", "card": "structure", "path": path, "dark": dark}
            if system:
                args["system"] = system
            t = call("schedule", **args)
            ok = ok and "written:" in t and os.path.exists(path) and os.path.getsize(path) > 2000
    return ok


def view(name):
    call("run_command", command="SetView World Perspective")
    call("run_command", command="Zoom Extents")
    shot(name)


def srf_grid(nu, nv, pts):
    return "SrfPtGrid %d %d " % (nu, nv) + " ".join("%.3f,%.3f,%.3f" % p for p in pts)


try:
    st = ctl({"cmd": "state"})
    check(isinstance(st, dict), "the test instance answers", st)
    call("run_command", command="Units Scale=No Meters")
    t = call("schedule", card="structure", image=True)
    check("no structure laid out" in t, "card=structure with nothing laid out says so", t)

    # ---- a dome: a steel grid shell, every check within its range
    clear()
    t = call("run_command", command="InterpCrv 15,0,0 13.86,0,5.74 10.61,0,10.61 5.74,0,13.86 0,0,15 Enter")
    crv = new_ids(t)
    call("select", ids=crv)
    t = call("run_command", command="Revolve 0,0,0 0,0,10 360")
    dome = new_ids(t)
    call("select", ids=crv)
    call("run_command", command="Delete")
    call("select", ids=dome)
    t = call("run_command", command="StructureLayout System=steel_gridshell")
    print(t)
    check("Quick numbers" in t and "Leave about" in t and "not a design" in t, "the answer ends with the quick numbers", t)
    q = quicks().get("steel_gridshell")
    check(q is not None and q.get("leave_mm", 0) > 100, "struct.quick on the summary dot (leave_mm)", q)
    check(q is not None and q["out_of_range"] == 0, "the dome's grid shell: every check within range", q and [c["text"] for c in q["checks"]])
    check(q is not None and q["panels"]["beyond"] == 0, "triangles: no warped panels", q and q.get("panels"))
    r = call_raw("schedule", card="structure", image=True)
    texts = "\n".join(c.get("text", "") for c in r.get("content", []) if c.get("type") == "text")
    imgs = [c for c in r.get("content", []) if c.get("type") == "image"]
    check("leave about" in texts and "Leave about" in texts and len(imgs) == 1, "schedule card=structure: the quick numbers and the card", texts[:600])
    check(cards("52d_card_dome"), "the dome's card written (.png, .svg, dark)")
    view("52d_dome_gridshell")

    # ---- a hyperbolic paraboloid: even quads warp past cold-bent glass; curvature lines flatter; candidates
    clear()
    t = call("run_command", command="SrfPt -14,-14,8 14,-14,0 14,14,8 -14,14,0")
    sad = new_ids(t)
    call("select", ids=sad)
    t = call("run_command", command="StructureLayout System=steel_gridshell Grid=Quads Spacing=3.5")
    check("OUT" in t or "beyond" in t, "hypar quads: the answer says the panels warp", t)
    q = quicks().get("steel_gridshell")
    check(q is not None and q["panels"]["beyond"] > 0 and q["panels"]["advice_key"] == "beyond", "hypar quads: panels beyond cold-bent glass", q and q.get("panels"))
    check(cards("52d_card_hypar_quads", "steel_gridshell"), "the hypar quads card written")
    view("52d_hypar_quads")
    clear()
    t = call("run_command", command="SrfPt -14,-14,8 14,-14,0 14,14,8 -14,14,0")
    sad = new_ids(t)
    call("select", ids=sad)
    t = call("run_command", command="StructureLayout Generate=Candidates")
    check("leave | out of range" in t, "the comparison table has leave and out-of-range", t)
    qs = quicks()
    check(len(qs) >= 3, "every candidate has its quick numbers", list(qs))
    check(cards("52d_cards_hypar_candidates"), "the hypar candidates' cards side by side")

    # ---- a freeform roof: candidates
    clear()
    rows = [[0, 0, 0, 0, 0], [0, 9, 4, 9, 0], [0, 12, 5, 12, 0], [0, 9, 4, 9, 0], [0, 0, 0, 0, 0]]
    t = call("run_command", command=srf_grid(5, 5, [(10 * i, 6 * j, rows[j][i]) for j in range(5) for i in range(5)]))
    free = new_ids(t)
    call("select", ids=free)
    t = call("run_command", command="StructureLayout Generate=Candidates")
    print(t)
    qs = quicks()
    check(len(qs) >= 3, "freeform: quick numbers for the candidates", list(qs))
    check(cards("52d_cards_freeform_candidates"), "the freeform roof's cards")
    view("52d_freeform_candidates")

    # ---- a twisted tower: a diagrid at four storeys a module, then ten (past the common range)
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
    call("select", ids=tower)
    t = call("run_command", command="StructureLayout System=diagrid_exoskeleton Storeys=4")
    q = quicks().get("diagrid_exoskeleton")
    mod = [c for c in (q or {}).get("checks", []) if c["id"] == "panel_m"]
    check(mod and mod[0]["ok"], "tower: a four-storey module within range", q and q.get("checks"))
    check(cards("52d_card_tower_diagrid", "diagrid_exoskeleton"), "the tower's card")
    view("52d_tower_diagrid")
    call("select", ids=tower)
    t = call("run_command", command="StructureLayout System=diagrid_exoskeleton Storeys=10")
    q = quicks().get("diagrid_exoskeleton")
    mod = [c for c in (q or {}).get("checks", []) if c["id"] == "panel_m"]
    check(mod and not mod[0]["ok"] and mod[0]["over"] > 0, "tower: a ten-storey module past its range, by how much", q and q.get("checks"))
    check("OUT" in t, "the answer marks it OUT", t)
    check(cards("52d_card_tower_diagrid_10", "diagrid_exoskeleton"), "the failing tower's card")
    t = call("schedule")
    check("structure diagrid_exoskeleton" in t and "out of the common range" in t, "schedule read lists the structure with its quick line", t)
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
